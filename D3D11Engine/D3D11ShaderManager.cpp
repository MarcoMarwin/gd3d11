#include "pch.h"
#include "D3D11ShaderManager.h"
#include "D3D11VShader.h"
#include "D3D11PShader.h"
#include "D3D11GShader.h"
#include "D3D11CShader.h"
#include "D3D11ConstantBuffer.h"
#include "GothicGraphicsState.h"
#include "ConstantBufferStructs.h"
#include "GothicAPI.h"
#include "Engine.h"
#include "ThreadPool.h"

#include "D3D11GraphicsEngineBase.h"
#include "RuntimeDllLoader.h"
#include <d3dcompiler.h>
#include "D3D11FileRelativeInclude.h"
#include "ShaderCacheHash.h"

#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "d3dcompiler.lib")
#pragma comment(lib, "dxguid.lib")

// Patch HLSL-Compiler for http://support.microsoft.com/kb/2448404
#if D3DX_VERSION == 0xa2b
#pragma ruledisable 0x0802405f
#endif

#include <cstring>
#include <filesystem>
#include <fstream>
#include <unordered_map>

const int NUM_MAX_BONES = 96;

extern bool FeatureLevel10Compatibility;
extern bool FeatureRTArrayIndexFromAnyShader;
#if !defined(BUILD_GOTHIC_2_6_fix) && !defined(BUILD_1_12F)
extern bool haveWindAnimations;
#endif

namespace {

constexpr uint32_t SHADER_DISK_CACHE_MAGIC = 0x43425844u; // 'DXBC'
constexpr uint32_t SHADER_DISK_CACHE_VERSION = 1u;
constexpr uint32_t SHADER_DISK_CACHE_MAX_BYTECODE = 64u * 1024u * 1024u;
constexpr uint32_t SHADER_DISK_CACHE_MAX_DEPS = 1024u;
constexpr uint32_t SHADER_DISK_CACHE_MAX_PATH_CHARS = 32768u;

#pragma pack(push, 1)
struct ShaderDiskCacheHeader {
    uint32_t Magic;
    uint32_t Version;
    uint64_t KeyHash;
    uint32_t BytecodeSize;
    uint32_t DependencyCount;
};
#pragma pack(pop)

bool ReadFileBytesNoThrow( const std::filesystem::path& path, std::vector<uint8_t>& outBytes ) {
    std::ifstream file( path, std::ios::binary );
    if ( !file ) {
        return false;
    }

    file.seekg( 0, std::ios::end );
    const std::streamoff size = file.tellg();
    file.seekg( 0, std::ios::beg );

    if ( size < 0 || size > static_cast<std::streamoff>(SHADER_DISK_CACHE_MAX_BYTECODE) ) {
        return false;
    }

    outBytes.resize( static_cast<size_t>(size) );
    if ( size > 0 ) {
        file.read( reinterpret_cast<char*>(outBytes.data()), size );
        if ( !file ) {
            outBytes.clear();
            return false;
        }
    }
    return true;
}

uint64_t GetD3DCompilerVersionStamp() {
    static const uint64_t s_stamp = []() -> uint64_t {
        uint64_t h = ShaderCacheHash::FNV1A_OFFSET_BASIS;
        HMODULE hMod = GetModuleHandleW( L"d3dcompiler_47.dll" );
        if ( hMod ) {
            wchar_t modulePath[MAX_PATH] = {};
            const DWORD len = GetModuleFileNameW( hMod, modulePath, MAX_PATH );
            if ( len > 0 && len < MAX_PATH ) {
                std::error_code ec;
                const std::filesystem::path p( modulePath );
                const auto fsize = std::filesystem::file_size( p, ec );
                if ( !ec ) {
                    ShaderCacheHash::HashCombinePod( h, fsize );
                }
                const auto ftime = std::filesystem::last_write_time( p, ec );
                if ( !ec ) {
                    const auto ticks = ftime.time_since_epoch().count();
                    ShaderCacheHash::HashCombinePod( h, ticks );
                }
            }
        }
        return h;
    }();
    return s_stamp;
}

uint64_t ComputeShaderCacheKey(
    const WCHAR* szFileName,
    const std::vector<uint8_t>& mainSourceBytes,
    LPCSTR szEntryPoint,
    LPCSTR szShaderModel,
    const std::vector<D3D_SHADER_MACRO>& macros,
    DWORD dwShaderFlags )
{
    uint64_t h = ShaderCacheHash::FNV1A_OFFSET_BASIS;
    const std::wstring normName = szFileName ? std::filesystem::path( szFileName ).lexically_normal().generic_wstring() : std::wstring();
    ShaderCacheHash::HashCombineBytes( h, normName.data(), normName.size() * sizeof( wchar_t ) );
    ShaderCacheHash::HashCombineBytes( h, mainSourceBytes.data(), mainSourceBytes.size() );
    ShaderCacheHash::HashCombineCString( h, szEntryPoint );
    ShaderCacheHash::HashCombineCString( h, szShaderModel );
    ShaderCacheHash::HashCombinePod( h, dwShaderFlags );

    const uint8_t fl10 = FeatureLevel10Compatibility ? 1u : 0u;
    const uint8_t rtArray = FeatureRTArrayIndexFromAnyShader ? 1u : 0u;
    ShaderCacheHash::HashCombinePod( h, fl10 );
    ShaderCacheHash::HashCombinePod( h, rtArray );
    ShaderCacheHash::HashCombinePod( h, GetD3DCompilerVersionStamp() );

    for ( const auto& macro : macros ) {
        if ( !macro.Name && !macro.Definition ) {
            break;
        }
        ShaderCacheHash::HashCombineCString( h, macro.Name );
        ShaderCacheHash::HashCombineCString( h, macro.Definition );
    }
    return h;
}

bool TryLoadCachedShaderBlob(
    const std::filesystem::path& cacheFile,
    uint64_t expectedKey,
    const std::filesystem::path& startDir,
    ID3DBlob** ppBlobOut )
{
    std::error_code ec;
    if ( !std::filesystem::exists( cacheFile, ec ) ) {
        return false;
    }

    std::ifstream in( cacheFile, std::ios::binary );
    if ( !in ) {
        return false;
    }

    ShaderDiskCacheHeader header = {};
    in.read( reinterpret_cast<char*>(&header), sizeof( header ) );
    if ( !in || header.Magic != SHADER_DISK_CACHE_MAGIC || header.Version != SHADER_DISK_CACHE_VERSION
        || header.KeyHash != expectedKey || header.BytecodeSize == 0
        || header.BytecodeSize > SHADER_DISK_CACHE_MAX_BYTECODE
        || header.DependencyCount > SHADER_DISK_CACHE_MAX_DEPS ) {
        return false;
    }

    std::vector<uint8_t> bytecode( header.BytecodeSize );
    in.read( reinterpret_cast<char*>(bytecode.data()), header.BytecodeSize );
    if ( !in ) {
        return false;
    }

    std::vector<uint8_t> depBytes;
    for ( uint32_t i = 0; i < header.DependencyCount; ++i ) {
        uint32_t pathCharCount = 0;
        uint64_t recordedHash = 0;
        in.read( reinterpret_cast<char*>(&pathCharCount), sizeof( pathCharCount ) );
        in.read( reinterpret_cast<char*>(&recordedHash), sizeof( recordedHash ) );
        if ( !in || pathCharCount == 0 || pathCharCount > SHADER_DISK_CACHE_MAX_PATH_CHARS ) {
            return false;
        }

        std::wstring depPathStr( pathCharCount, L'\0' );
        in.read( reinterpret_cast<char*>(depPathStr.data()), static_cast<std::streamsize>(pathCharCount * sizeof( wchar_t )) );
        if ( !in ) {
            return false;
        }

        std::filesystem::path depPath( depPathStr );
        if ( depPath.is_relative() && !startDir.empty() ) {
            depPath = (startDir / depPath).lexically_normal();
        }
        if ( !ReadFileBytesNoThrow( depPath, depBytes ) ) {
            return false;
        }
        if ( ShaderCacheHash::HashBytes( depBytes.data(), depBytes.size() ) != recordedHash ) {
            return false;
        }
    }

    Microsoft::WRL::ComPtr<ID3DBlob> blob;
    if ( FAILED( D3DCreateBlob( header.BytecodeSize, blob.GetAddressOf() ) ) || !blob ) {
        return false;
    }

    std::memcpy( blob->GetBufferPointer(), bytecode.data(), header.BytecodeSize );
    *ppBlobOut = blob.Detach();
    return true;
}

void SaveCachedShaderBlob(
    const std::filesystem::path& cacheFile,
    uint64_t cacheKey,
    const std::filesystem::path& startDir,
    ID3DBlob* blob,
    const std::vector<D3D11FileRelativeInclude::Dependency>& dependencies )
{
    if ( !blob || !blob->GetBufferPointer() || blob->GetBufferSize() == 0 ) {
        return;
    }
    if ( dependencies.size() > SHADER_DISK_CACHE_MAX_DEPS ) {
        return;
    }

    std::error_code ec;
    std::filesystem::create_directories( cacheFile.parent_path(), ec );
    if ( ec ) {
        return;
    }

    const std::filesystem::path tmpPath = cacheFile.wstring() + L".tmp."
        + std::to_wstring( GetCurrentProcessId() ) + L"." + std::to_wstring( GetCurrentThreadId() );

    {
        std::ofstream out( tmpPath, std::ios::binary | std::ios::trunc );
        if ( !out ) {
            return;
        }

        ShaderDiskCacheHeader header = {};
        header.Magic = SHADER_DISK_CACHE_MAGIC;
        header.Version = SHADER_DISK_CACHE_VERSION;
        header.KeyHash = cacheKey;
        header.BytecodeSize = static_cast<uint32_t>(blob->GetBufferSize());
        header.DependencyCount = static_cast<uint32_t>(dependencies.size());

        out.write( reinterpret_cast<const char*>(&header), sizeof( header ) );
        out.write( reinterpret_cast<const char*>(blob->GetBufferPointer()), static_cast<std::streamsize>(blob->GetBufferSize()) );

        for ( const auto& dep : dependencies ) {
            std::filesystem::path storedPath = dep.Path;
            if ( !startDir.empty() ) {
                std::error_code relEc;
                std::filesystem::path rel = std::filesystem::relative( dep.Path, startDir, relEc );
                if ( !relEc && !rel.empty() ) {
                    storedPath = rel;
                }
            }
            const std::wstring wpath = storedPath.generic_wstring();
            const uint32_t charCount = static_cast<uint32_t>(wpath.size());
            out.write( reinterpret_cast<const char*>(&charCount), sizeof( charCount ) );
            out.write( reinterpret_cast<const char*>(&dep.Hash), sizeof( dep.Hash ) );
            if ( charCount > 0 ) {
                out.write( reinterpret_cast<const char*>(wpath.data()), static_cast<std::streamsize>(charCount * sizeof( wchar_t )) );
            }
        }

        out.flush();
        if ( !out ) {
            out.close();
            DeleteFileW( tmpPath.c_str() );
            return;
        }
    }

    if ( !MoveFileExW( tmpPath.c_str(), cacheFile.c_str(), MOVEFILE_REPLACE_EXISTING ) ) {
        DeleteFileW( tmpPath.c_str() );
    }
}

} // namespace

D3D11ShaderManager::D3D11ShaderManager()
    : VShaders( static_cast<size_t>(VShaderID::COUNT) )
    , PShaders( static_cast<size_t>(PShaderID::COUNT) )
    , GShaders( static_cast<size_t>(GShaderID::COUNT) )
    , CShaders( static_cast<size_t>(CShaderID::COUNT) )
    , ShaderCategoriesToReloadNextFrame( ShaderCategory::None )
{
}

D3D11ShaderManager::~D3D11ShaderManager() {
    DeleteShaders();
}

//--------------------------------------------------------------------------------------
// Find and compile the specified shader
//--------------------------------------------------------------------------------------
HRESULT D3D11ShaderManager::CompileShaderFromFile( const CHAR* szFileName, LPCSTR szEntryPoint, LPCSTR szShaderModel, ID3DBlob** ppBlobOut, const std::vector<D3D_SHADER_MACRO>& makros ) {
    auto shaderFile = Toolbox::ToWideChar( szFileName );

    return CompileShaderFromFile(
        shaderFile.c_str(),
        szEntryPoint,
        szShaderModel,
        ppBlobOut,
        makros);
}

HRESULT D3D11ShaderManager::CompileShaderFromFile( const WCHAR* szFileName, LPCSTR szEntryPoint, LPCSTR szShaderModel, ID3DBlob** ppBlobOut, const std::vector<D3D_SHADER_MACRO>& makros ) {
    EnsureD3DCompilerLoaded();
    HRESULT hr = S_OK;

    DWORD dwShaderFlags = D3DCOMPILE_ENABLE_STRICTNESS;
#if defined(DEBUG_D3D11)
    // Set the D3DCOMPILE_DEBUG flag to embed debug information in the shaders.
    // Setting this flag improves the shader debugging experience, but still allows
    // the shaders to be optimized and to run exactly the way they will run in
    // the release configuration of this program.
    dwShaderFlags |= D3DCOMPILE_DEBUG
    // | D3DCOMPILE_SKIP_OPTIMIZATION | D3DCOMPILE_DEBUG_NAME_FOR_SOURCE // Very expensive, only use to debug shaders
    ;
#else
#endif
    dwShaderFlags |= D3DCOMPILE_OPTIMIZATION_LEVEL3
    ;

    // Build the final macro list, adding the required null terminator for D3DCompileFromFile
    std::vector<D3D_SHADER_MACRO> m = makros;
    m.push_back( {nullptr, nullptr} );

    Microsoft::WRL::ComPtr<ID3DBlob> pErrorBlob;

    const std::filesystem::path startDir = Engine::GAPI ? std::filesystem::path( Engine::GAPI->GetStartDirectory() ) : std::filesystem::path();
    std::filesystem::path shaderPath( szFileName );

    // absolute path
    if ( !startDir.empty() ) {
        shaderPath = startDir / shaderPath;
    }

    std::vector<uint8_t> mainSourceBytes;
    const bool haveMainSource = ReadFileBytesNoThrow( shaderPath, mainSourceBytes );
    const uint64_t cacheKey = haveMainSource ? ComputeShaderCacheKey( szFileName, mainSourceBytes, szEntryPoint, szShaderModel, m, dwShaderFlags ) : 0;
    const std::filesystem::path cacheFile = (!startDir.empty() && haveMainSource)
        ? (startDir / L"system" / L"GD3D11" / L"cache" / L"shaders" / (ShaderCacheHash::ToHexString( cacheKey ) + ".dxbc"))
        : std::filesystem::path();

    if ( !cacheFile.empty() && TryLoadCachedShaderBlob( cacheFile, cacheKey, startDir, ppBlobOut ) ) {
        return S_OK;
    }

    D3D11FileRelativeInclude includeHandler( shaderPath.parent_path() );

    hr = D3DCompileFromFile( shaderPath.wstring().c_str(), &m[0], &includeHandler, szEntryPoint, szShaderModel, dwShaderFlags, 0, ppBlobOut, &pErrorBlob);

    if ( FAILED( hr ) ) {
        LogInfo() << "Shader compilation failed!";
        if ( pErrorBlob.Get() ) {
            LogErrorBox() << reinterpret_cast<char*>(pErrorBlob->GetBufferPointer()) << "\n\n (You can ignore the next error from Gothic about too small video memory!)";
        }

        return hr;
    }

    if ( !cacheFile.empty() && ppBlobOut && *ppBlobOut ) {
        SaveCachedShaderBlob( cacheFile, cacheKey, startDir, *ppBlobOut, includeHandler.GetDependencies() );
    }

    return S_OK;
}

/** Creates list with ShaderInfos */
XRESULT D3D11ShaderManager::Init() {
    Shaders = std::vector<ShaderInfo>();
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Ex>( "VS_Ex.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExDepth>( "VS_ExDepth.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_POS_ONLY )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExNode>( "VS_ExNode.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Decal>( "VS_Decal.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_DecalInstanced>( "VS_DecalInstanced.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_15_VS_DecalInstanced )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExWater>( "VS_ExWater.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 )
        .with_category( ShaderCategory::Water )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
#ifdef BUILD_GOTHIC_2_6_fix
            list.push_back( {"SHD_WATERANI", "1"} );
#else
            list.push_back( {"SHD_WATERANI", "0"} );
#endif
        }) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ParticlePoint>( "VS_ParticlePoint.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_11_VS_ParticlePoint ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ParticlePointShaded>( "VS_ParticlePointShaded.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_13 )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExWS>( "VS_ExWS.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExSkeletal>( "VS_ExSkeletal.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_3_VS_ExSkeletal )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
            list.push_back( { "SKINNING_STRUCTURED", FeatureLevel10Compatibility ? "0" : "1" } );
        } ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExSkeletalVN>( "VS_ExSkeletalVN.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_3_VS_ExSkeletal )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
            list.push_back( { "SKINNING_STRUCTURED", FeatureLevel10Compatibility ? "0" : "1" } );
        } ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_TransformedEx>( "VS_TransformedEx.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 ) );
    
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_TransformedEx_MAX_Z>( "VS_TransformedEx.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 )
        .with_macros( { {"OVERRIDE_MAX_Z", "1"} } ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExPointLight>( "VS_ExPointLight.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_XYZRHW_DIF_T1>( "VS_XYZRHW_DIF_T1.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_7_VS_XYZRHW_DIF_T1 ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_XYZRHW_DIF_T1_MAX_Z>( "VS_XYZRHW_DIF_T1.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_7_VS_XYZRHW_DIF_T1 )
        .with_macros( { {"OVERRIDE_MAX_Z", "1"} }));

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExInstancedObj>( "VS_ExInstancedObj.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_10_VS_ExInstancedObj )
        .with_alt_layout( VERTEX_INPUT_LAYOUT_10_VS_ExInstancedObj_NoMotion )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
#ifdef BUILD_GOTHIC_2_6_fix
		// Wind and character interaction are runtime-controlled through WindParams.
		// Keep one variant resident so the F11 menu never needs to recompile it.
		list.push_back( {"SHD_WIND", "1"} );
		list.push_back( {"SHD_INFLUENCE", "1"} );
		list.push_back( {"WIND_META_SRV", !FeatureLevel10Compatibility ? "1" : "0"} );
#elif defined(BUILD_1_12F)
		list.push_back( {"SHD_WIND", "0"} );
		list.push_back( {"SHD_INFLUENCE", "0"} );
		list.push_back( {"WIND_META_SRV", "0"} );
#else
		const char* windVariant = haveWindAnimations ? "1" : "0";
		list.push_back( {"SHD_WIND", windVariant} );
		list.push_back( {"SHD_INFLUENCE", windVariant} );
		list.push_back( {"WIND_META_SRV", (!FeatureLevel10Compatibility && haveWindAnimations) ? "1" : "0"} );
#endif
        }) );


    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExInstanced>( "VS_ExInstanced.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_4_VS_ExInstanced ) );
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Lines>( "VS_Lines.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_6_Lines )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Lines_XYZRHW>( "VS_Lines_XYZRHW.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_6_Lines )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Lines>( "PS_Lines.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_LinesSel>( "PS_LinesSel.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Simple>( "PS_Simple.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Simple_FF>( "PS_Simple.hlsl" )
        .with_macros( { { "USE_FFDATA", "1" } } ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Simple_WorldCube>( "PS_Simple.hlsl" )
        .with_macros( { { "USE_FFDATA", "1" } } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Rain>( "PS_Rain.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Rain_Snow>( "PS_Rain.hlsl" )
        .with_macros( { { "SNOW_FEATURE", "1" } }));

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Transparency>( "PS_Transparency.hlsl" )  );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_TransparencySkel>( "PS_TransparencySkel.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_World>( "PS_World.hlsl" ).with_macros({ {"MOTION_VECTORS", "1"}})  );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_World_NoMV>( "PS_World.hlsl" )  );


    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Water>( "PS_Water.hlsl" )
        .with_category( ShaderCategory::Water )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_WetGroundSSR>( "PS_PFX_WetGroundSSR.hlsl" )
        .with_category( ShaderCategory::Water ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_ParticleDistortion>( "PS_ParticleDistortion.hlsl" )  );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_ParticleSimple>( "PS_ParticleSimple.hlsl" )  );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_ParticleSimple_FF>( "PS_ParticleSimple.hlsl" )
        .with_macros( { { "USE_FFDATA", "1" } } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_ApplyParticleDistortion>( "PS_PFX_ApplyParticleDistortion.hlsl" ) );



    Shaders.push_back( ShaderInfo::make<VShaderID::VS_PFX>( "VS_PFX.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_CinemaScope>( "VS_CinemaScope.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Simple>( "PS_PFX_Simple.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Simple_R8>( "PS_PFX_Simple_R8.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_AOComposite>( "PS_PFX_AOComposite.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_VelocityDebug>( "PS_PFX_VelocityDebug.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_GaussBlur>( "PS_PFX_GaussBlur.hlsl" )  );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_BloomCombine>( "PS_PFX_BloomCombine.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Heightfog>( "PS_PFX_Heightfog.hlsl" )
        .with_category( ShaderCategory::SkyEffects ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_LowClouds>( "PS_PFX_LowClouds.hlsl" )
        .with_category( ShaderCategory::SkyEffects ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_LowCloudComposite>( "PS_PFX_LowCloudComposite.hlsl" )
        .with_category( ShaderCategory::SkyEffects ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_UnderwaterFinal>( "PS_PFX_UnderwaterFinal.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Alpha_Blend>( "PS_PFX_Alpha_Blend.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_CinemaScope>( "PS_PFX_CinemaScope.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_DistanceBlur>( "PS_PFX_DistanceBlur.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_LumConvert>( "PS_PFX_LumConvert.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_LumAdapt>( "PS_PFX_LumAdapt.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_HDR>( "PS_PFX_HDR.hlsl" )
        .with_category(ShaderCategory::Tonemapping) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_GodRayMask>( "PS_PFX_GodRayMask.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_GodRayZoom>( "PS_PFX_GodRayZoom.hlsl" ) );

    // PostFX Composition uber shader
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Composition>( "PS_PFX_Composition.hlsl" )
        .with_category( ShaderCategory::Other )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
            // The texture sample is runtime-gated by CompositionControl. This
            // keeps the composition shader resident while Godrays are toggled.
            list.push_back( { "COMPOSE_GODRAYS", "1" } );
            const auto& s = Engine::GAPI->GetRendererState().RendererSettings;
            list.push_back( { "COMPOSE_HEIGHTFOG", s.DrawFog ? "1" : "0" } );
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Tonemap>( "PS_PFX_Tonemap.hlsl" )
        .with_category(ShaderCategory::Tonemapping) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_AtmosphereGround>( "PS_AtmosphereGround.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Atmosphere>( "PS_Atmosphere.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_AtmosphereOuter>( "PS_AtmosphereOuter.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_SkyCubemap>( "PS_SkyCubemap.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_FixedFunctionPipe>( "PS_FixedFunctionPipe.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Video>( "PS_Video.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DS_PointLight>( "PS_DS_PointLight.hlsl" )
        .with_category( ShaderCategory::LightsAndShadows ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DS_PointLightDynShadow>( "PS_DS_PointLightDynShadow.hlsl" )
        .with_category( ShaderCategory::LightsAndShadows ) );

    // Shadow macro builder shared by all shader variants that sample CSM data
    ShaderInfo::MacroBuilder shadowMacroBuilder = [](std::vector<D3D_SHADER_MACRO>& list) {
        const auto& s = Engine::GAPI->GetRendererState().RendererSettings;

        const bool useSimpleShadowFallback =
            FeatureLevel10Compatibility || s.DebugSettings.FeatureSet.UseShadowAtlas;
        // Shadow Quality and the Advanced CSM controls are runtime-controlled
        // through the shadow constant buffer. Keep one shadow-capable variant
        // resident so changing them never requires a shader reload.
        list.push_back( {"SHD_ENABLE",           "1"} );
        // Compile both kernels once; quality is selected at runtime.
        list.push_back( {"SHD_FILTER_16TAP_PCF", "1"} );
        list.push_back( {"SHD_FILTER_PCSS",      useSimpleShadowFallback ? "0" : "1"} );
        static_assert( MAX_CSM_CASCADES == 4, "Update MAX_CSM_CASCADES shader macro literal" );
        list.push_back( {"MAX_CSM_CASCADES",     "4"} );
        list.push_back( {"SHADOW_ATLAS",         (FeatureLevel10Compatibility || s.DebugSettings.FeatureSet.UseShadowAtlas) ? "1" : "0"} );
        list.push_back( {"SHD_GATHER_PCF",       useSimpleShadowFallback ? "0" : "1"} );
        list.push_back( {"FP_USE_SHADOW_MASK",   s.DebugSettings.FeatureSet.UseScreenSpaceShadowMask ? "1" : "0"} );
        // Tap counts and sample rotation are selected at runtime.
        list.push_back( {"SHD_BLUE_NOISE",        "1"} );
        list.push_back( {"PCSS_BLOCKER_TAPS",     "8"} );
        list.push_back( {"PCSS_FILTER_TAPS_NEAR", "16"} );
        list.push_back( {"PCF_FILTER_TAPS_NEAR",  "16"} );
        list.push_back( {"PCF_FILTER_TAPS_FAR",   "4"} );
    };

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DS_AtmosphericScattering>( "PS_DS_AtmosphericScattering.hlsl" )
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
            // Surface-detail selection is done at material binding time; this
            // macro is not a menu-dependent shader permutation.
            list.push_back( { "SURFACE_DETAILS_ENABLED", "1" } );
        } )
        .with_macros( shadowMacroBuilder )
        .with_category( ShaderCategory::LightsAndShadows ) );

    Shaders.push_back( ShaderInfo::make<GShaderID::GS_VertexNormals>( "GS_VertexNormals.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Diffuse>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "0"},
            {"ALPHATEST", "0"}
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PortalDiffuse>( "PS_PortalDiffuse.hlsl" ) ); //forest portals, doors, etc.
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_WaterfallFoam>( "PS_WaterfallFoam.hlsl" ) );     //foam on at the base of waterfalls
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_WaterMask>( "PS_WaterMask.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DS_AtmosphericScattering_Rain>( "PS_DS_AtmosphericScattering.hlsl" )
        .with_macros( { { "APPLY_RAIN_EFFECTS", "1" } })
        .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
            list.push_back( { "SURFACE_DETAILS_ENABLED", "1" } );
        } )
        .with_macros( shadowMacroBuilder )
        .with_category( ShaderCategory::LightsAndShadows ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_LinDepth>( "PS_LinDepth.hlsl" )  );


    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseNormalmapped>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "1"},
            {"ALPHATEST", "0"},
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseNormalmappedFxMap>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "1"},
            {"ALPHATEST", "0"},
            {"FXMAP", "1"}
        } ) );


    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseAlphaTest>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "0"},
            {"ALPHATEST", "1"},
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseAlphaTestShadows>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "0"},
            {"ALPHATEST_SHADOWS", "1"},
            } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_WindowCutoutDepth>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "0"},
            {"WINDOW_DEPTH_ONLY", "1"},
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseNormalmappedAlphaTest>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "1"},
            {"ALPHATEST", "1"},
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_DiffuseNormalmappedAlphaTestFxMap>( "PS_Diffuse.hlsl" )
        .with_macros( {
            {"NORMALMAPPING", "1"},
            {"ALPHATEST", "1"},
            {"FXMAP", "1"}
        } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Preview_White>( "PS_Preview.hlsl" )
        .with_macros( { {"RENDERMODE", "0"} }));

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Preview_Textured>( "PS_Preview.hlsl" )
        .with_macros( { {"RENDERMODE", "1"} } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Preview_TexturedLit>( "PS_Preview.hlsl" )
        .with_macros( { {"RENDERMODE", "2"} } ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Sharpen>( "PS_PFX_Sharpen.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_GammaCorrectInv>( "PS_PFX_GammaCorrectInv.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_OutputDither>( "PS_PFX_OutputDither.hlsl" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_DoF_FocusResolve>( "PS_PFX_DoF_FocusResolve.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_DoF>( "PS_PFX_DoF.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_DoF_Gauss>( "PS_PFX_DoF.hlsl" )
        .with_macros( {{ "DOF_GAUSS_BLUR", "1" }} ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_DoF_Composite>( "PS_PFX_DoF_Composite.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_MotionBlur>( "PS_PFX_MotionBlur.hlsl" ) );

    if ( FeatureRTArrayIndexFromAnyShader ) {
        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExLayered>( "VS_ExLayered.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_1 ) );

        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExNodeLayered>( "VS_ExNodeLayered.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_1 )  );

        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExSkeletalLayered>( "VS_ExSkeletalLayered.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_3_VS_ExSkeletal )
            .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
                list.push_back( { "SKINNING_STRUCTURED", FeatureLevel10Compatibility ? "0" : "1" } );
            } ) ); // cbPerCubeRender for layered rendering
    }
    /*else: always compile fallback shaders*/
    {
        Shaders.push_back( ShaderInfo::make<GShaderID::GS_Cubemap>( "GS_Cubemap.hlsl" )  );

        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExCube>( "VS_ExCube.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_1 )  );

        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExNodeCube>( "VS_ExNodeCube.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_1 )  );

        Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExSkeletalCube>( "VS_ExSkeletalCube.hlsl" )
            .with_layout( VERTEX_INPUT_LAYOUT_3_VS_ExSkeletal )
            .with_macros( [](std::vector<D3D_SHADER_MACRO>& list) {
                list.push_back( { "SKINNING_STRUCTURED", FeatureLevel10Compatibility ? "0" : "1" } );
            } ) );
    }

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_ExNodeInstanced>( "VS_ExNodeInstanced.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_14_VS_ExNodeInstanced )
        .with_alt_layout( VERTEX_INPUT_LAYOUT_14_VS_ExNodeInstanced_NoMotion ) );

    Shaders.push_back( ShaderInfo::make<GShaderID::GS_ParticleStreamOut>( "VS_AdvanceRain.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_13 ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_AdvanceRain>( "VS_AdvanceRain.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_13 ) );

    // Velocity Buffer Shader
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Velocity>( "PS_PFX_Velocity.hlsl" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_SkyVelocity>( "PS_PFX_SkyVelocity.hlsl" ) );

    if ( !FeatureLevel10Compatibility ) {
        Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_CAS>( "PS_PFX_CAS.hlsl" ));
    }

    if ( !FeatureLevel10Compatibility ) {

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_AdvanceRain>( "CS_AdvanceRain.hlsl" ));

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_LightCulling>( "CS_LightCulling.hlsl" )
        .with_macros( {
            { "TILE_SIZE", TO_LITERAL( TILE_SIZE ) },
        }));

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_TiledShading>( "CS_TiledShading.hlsl" ));

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_GodRayMask>( "CS_PFX_GodRayMask.hlsl" ));

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_GodRayZoom>( "CS_PFX_GodRayZoom.hlsl" ));
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_GodRayVolumetric>( "CS_PFX_GodRayZoom.hlsl" )
            .with_entrypoint( "CSVolumetric" )
            .with_macros( { { "VOLUMETRIC_GODRAYS", "1" } } ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_GodRayTemporal>( "CS_PFX_GodRayZoom.hlsl" )
            .with_entrypoint( "CSTemporal" )
            .with_macros( { { "TEMPORAL_GODRAYS", "1" } } ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_GodRayCombine>( "CS_PFX_GodRayZoom.hlsl" )
            .with_entrypoint( "CSCombine" )
            .with_macros( { { "COMBINE_GODRAYS", "1" } } ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_DoF_FocusResolve>( "CS_PFX_DoF_FocusResolve.hlsl" ));
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_DoF>( "CS_PFX_DoF.hlsl" ));
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_DoF_Gauss>( "CS_PFX_DoF.hlsl" )
            .with_macros( {{ "DOF_GAUSS_BLUR", "1" }} ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_DoF_Composite>( "CS_PFX_DoF_Composite.hlsl" ));

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Prefilter>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSPrefilterDepths16x16" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Low>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSGTAOLow" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Medium>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSGTAOMedium" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_High>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSGTAOHigh" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Ultra>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSGTAOUltra" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Denoise>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSDenoisePass" ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_DenoiseLast>( "CS_PFX_XeGTAO.hlsl" ).with_entrypoint( "CSDenoiseLastPass" ) );

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_Sharpen>( "CS_PFX_Sharpen.hlsl" ));


        // Forward+ pixel shader variants
        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_Diffuse>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "0" },
                { "ALPHATEST", "0" },
            }).with_category(ShaderCategory::LightsAndShadows));

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_DiffuseNormalmapped>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "1" },
                { "ALPHATEST", "0" },
            } ).with_category( ShaderCategory::LightsAndShadows ) );

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_DiffuseNormalmappedFxMap>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "1" },
                { "ALPHATEST", "0" },
                { "FXMAP", "1" },
            } ).with_category( ShaderCategory::LightsAndShadows ) );

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_DiffuseAlphaTest>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "0" },
                { "ALPHATEST", "1" },
            } ).with_category( ShaderCategory::LightsAndShadows ) );

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_DiffuseNormalmappedAlphaTest>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "1" },
                { "ALPHATEST", "1" },
            } ).with_category( ShaderCategory::LightsAndShadows ) );

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_DiffuseNormalmappedAlphaTestFxMap>( "PS_Diffuse.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_macros( {
                { "FORWARD_PLUS", "1" },
                { "NORMALMAPPING", "1" },
                { "ALPHATEST", "1" },
                { "FXMAP", "1" },
            } ).with_category( ShaderCategory::LightsAndShadows ) );

        Shaders.push_back( ShaderInfo::make<PShaderID::PS_FP_ShadowMask>( "PS_FP_ShadowMask.hlsl" )
            .with_macros(shadowMacroBuilder)
            .with_category( ShaderCategory::LightsAndShadows ) );
    }

    return XR_SUCCESS;
}

static size_t HashCombine( size_t seed, size_t val ) noexcept {
    return seed ^ (val + 0x9e3779b9 + (seed << 6) + (seed >> 2));
}

static size_t ComputeShaderHash( const ShaderInfo& si ) {
    size_t h = 0;

    // Hash file last-modified timestamp
    std::string fullPath = Engine::GAPI->GetStartDirectory() + "\\system\\GD3D11\\Shaders\\" + si.fileName;
    std::error_code ec;
    auto lwt = std::filesystem::last_write_time( std::filesystem::path( fullPath ), ec );
    if ( !ec ) {
        h = HashCombine( h, static_cast<size_t>(lwt.time_since_epoch().count()) );
    }

    // Hash per-shader macros
    for ( const auto& macro : si.shaderMakros ) {
        if ( macro.Name )       h = HashCombine( h, std::hash<std::string_view>{}( macro.Name ) );
        if ( macro.Definition ) h = HashCombine( h, std::hash<std::string_view>{}( macro.Definition ) );
    }

    // Hash dynamic macros via the per-shader builder (only macros this shader actually uses).
    // Shaders without a builder have no renderer-setting-dependent macros to hash.
    if ( si.macroBuilder ) {
        std::vector<D3D_SHADER_MACRO> dynamicMakros;
        si.macroBuilder( dynamicMakros );
        for ( const auto& macro : dynamicMakros ) {
            if ( macro.Name )       h = HashCombine( h, std::hash<std::string_view>{}( macro.Name ) );
            if ( macro.Definition ) h = HashCombine( h, std::hash<std::string_view>{}( macro.Definition ) );
        }
    }

    h = HashCombine( h, FeatureLevel10Compatibility ? 1u : 0u );

    return h;
}

XRESULT D3D11ShaderManager::CompileShader( ShaderInfo& si ) {
    // Compute hash (file timestamp + per-shader macros + global renderer macros).
    // Skip recompilation when the shader is already loaded and nothing has changed.
    size_t newHash = ComputeShaderHash( si );

    auto IsKnown = [&]() -> bool {
        switch ( si.type ) {
        case ShaderType::Vertex:     return IsVShaderKnown( si.shaderIndex );
        case ShaderType::Pixel:      return IsPShaderKnown( si.shaderIndex );
        case ShaderType::Geometry:   return IsGShaderKnown( si.shaderIndex );
        case ShaderType::Compute:    return IsCShaderKnown( si.shaderIndex );
        default: return false;
        }
    };

    if ( IsKnown() && newHash != 0 && si.compiledHash == newHash ) {
        return XR_SUCCESS;
    }

    // Build compile-time macro list: static shaderMakros merged with any dynamic builder macros.
    std::vector<D3D_SHADER_MACRO> compileMakros = si.shaderMakros;
    if ( si.macroBuilder ) {
        si.macroBuilder( compileMakros );
    }
    compileMakros.push_back( { "FEATURE_LEVEL_10", FeatureLevel10Compatibility ? "1" : "0" } );

    //Check if shader src-file exists
    std::string fileName = Engine::GAPI->GetStartDirectory() + "\\system\\GD3D11\\Shaders\\" + si.fileName;
    std::error_code ec;
    if ( std::filesystem::exists(fileName, ec)) {
        //Check shader's type
        if ( si.type == ShaderType::Vertex ) {
            // See if this is a reload
            D3D11VShader* vs = new D3D11VShader();
            if ( IsVShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != vs->LoadShader( si, compileMakros, ("system\\GD3D11\\Shaders\\" + si.fileName).c_str() ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete vs;
                } else {
                    UpdateVShader( si.shaderIndex, vs );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( vs->LoadShader( si, compileMakros, ("system\\GD3D11\\Shaders\\" + si.fileName).c_str() ) );
                UpdateVShader( si.shaderIndex, vs );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Pixel ) {
            // See if this is a reload
            D3D11PShader* ps = new D3D11PShader();
            if ( IsPShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != ps->LoadShader( si, compileMakros, ("system\\GD3D11\\Shaders\\" + si.fileName).c_str() ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete ps;
                } else {
                    UpdatePShader( si.shaderIndex, ps );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( ps->LoadShader( si, compileMakros, ("system\\GD3D11\\Shaders\\" + si.fileName).c_str() ) );
                UpdatePShader( si.shaderIndex, ps );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Geometry ) {
            // See if this is a reload
            D3D11GShader* gs = new D3D11GShader();
            if ( IsGShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != gs->LoadShader( ("system\\GD3D11\\Shaders\\" + si.fileName).c_str(), compileMakros, si.layout != 0, si.layout ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete gs;
                } else {
                    // Compilation succeeded, switch the shader
                    UpdateGShader( si.shaderIndex, gs );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( gs->LoadShader( ("system\\GD3D11\\Shaders\\" + si.fileName).c_str(), compileMakros, si.layout != 0, si.layout ) );
                UpdateGShader( si.shaderIndex, gs );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Compute ) {
            // See if this is a reload
            D3D11CShader* cs = new D3D11CShader();
            if ( IsCShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != cs->LoadShader( ("system\\GD3D11\\Shaders\\" + si.fileName).c_str(), !si.entryPoint.empty() ? si.entryPoint.c_str() : nullptr, compileMakros ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete cs;
                } else {
                    UpdateCShader( si.shaderIndex, cs );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( cs->LoadShader( ("system\\GD3D11\\Shaders\\" + si.fileName).c_str(), !si.entryPoint.empty() ? si.entryPoint.c_str() : nullptr, compileMakros ) );
                UpdateCShader( si.shaderIndex, cs );
                si.compiledHash = newHash;
            }
        }
    }
    return XR_SUCCESS;
}

/** Loads/Compiles Shaderes from list */
XRESULT D3D11ShaderManager::LoadShaders( ShaderCategory categories ) {
    // Temporarily disable multi-core shader compilation

    /*size_t numThreads = std::thread::hardware_concurrency();
    if ( numThreads > 1 ) {
        numThreads = numThreads - 1;
    }
    auto compilationTP = std::make_unique<ThreadPool>( numThreads );
    LogInfo() << "Compiling/Reloading shaders with " << compilationTP->getNumThreads() << " threads";
    */
    LogInfo() << "Compiling/Reloading shaders";
    for ( ShaderInfo& si : Shaders ) {
        // Determine shader type category
        ShaderCategory shaderTypeCategory = ShaderCategory::None;
        if ( si.type == ShaderType::Vertex ) {
            shaderTypeCategory = ShaderCategory::Vertex;
        } else if ( si.type == ShaderType::Pixel ) {
            shaderTypeCategory = ShaderCategory::Pixel;
        } else if ( si.type == ShaderType::Geometry ) {
            shaderTypeCategory = ShaderCategory::Geometry;
        } else if ( si.type == ShaderType::Compute ) {
            shaderTypeCategory = ShaderCategory::Compute;
        }

        // Check if shader type matches requested categories
        bool typeMatches = HasCategory( categories, shaderTypeCategory );

        // Check if shader content category matches requested categories
        bool contentMatches = HasCategory( categories, si.contentCategory );

        if ( !typeMatches && !contentMatches ) {
            // Skip if neither type nor content category matches
            continue;
        }

        CompileShader( si );
    }

    return XR_SUCCESS;
}

/** Deletes all shaders and loads them again */
XRESULT D3D11ShaderManager::ReloadShaders( ShaderCategory categories ) {
    ShaderCategoriesToReloadNextFrame |= categories;

    return XR_SUCCESS;
}

/** Called on frame start */
XRESULT D3D11ShaderManager::OnFrameStart() {
    if ( ShaderCategoriesToReloadNextFrame != ShaderCategory::None ) {
        LoadShaders( ShaderCategoriesToReloadNextFrame );
        ShaderCategoriesToReloadNextFrame = ShaderCategory::None;
    }

    return XR_SUCCESS;
}

/** Deletes all shaders */
XRESULT D3D11ShaderManager::DeleteShaders() {
    for ( auto& shader : VShaders ) {
        shader.reset();
    }
    for ( auto& shader : PShaders ) {
        shader.reset();
    }
    for ( auto& shader : GShaders ) {
        shader.reset();
    }
    for ( auto& shader : CShaders ) {
        shader.reset();
    }

    return XR_SUCCESS;
}

void D3D11ShaderManager::UpdateShaderInfo( ShaderInfo& shader ) {
    for ( size_t i = 0; i < Shaders.size(); i++ ) {
        if ( Shaders[i].type == shader.type && Shaders[i].shaderIndex == shader.shaderIndex ) {
            Shaders[i] = shader;
            CompileShader( Shaders[i] );
            return;
        }
    }
    Shaders.push_back( shader );
    CompileShader( Shaders.back() );
}
