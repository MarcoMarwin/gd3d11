#include "pch.h"
#include "D3D11ShaderManager.h"
#include "D3D11VShader.h"
#include "D3D11PShader.h"
#include "D3D11GShader.h"
#include "D3D11CShader.h"
#include "D3D11HDShader.h"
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
#include <mutex>
#include <unordered_map>

const int NUM_MAX_BONES = 96;

extern bool FeatureLevel10Compatibility;
extern bool FeatureRTArrayIndexFromAnyShader;
#if !defined(BUILD_GOTHIC_2_6_fix) && !defined(BUILD_1_12F)
extern bool haveWindAnimations;
#endif

namespace {
    constexpr uint32_t kShaderDiskCacheMagic = 0x43534447u; // "GDSC"
    constexpr uint32_t kShaderDiskCacheVersion = 1u;
    constexpr uint32_t kShaderDiskCacheArgsRevision = 1u;

    struct CachedShaderDep {
        std::string RelPath;
        uint64_t Hash = 0;
    };

    struct CachedShaderEntry {
        uint64_t Key = 0;
        std::vector<CachedShaderDep> Deps;
        std::vector<uint8_t> Bytecode;
    };

    struct ShaderDiskCacheState {
        std::mutex Mutex;
        bool Loaded = false;
        bool Dirty = false;
        std::string LoadedPath;
        std::unordered_map<uint64_t, CachedShaderEntry> Entries;
        int Hits = 0;
        int Misses = 0;
    };

    ShaderDiskCacheState& GetShaderDiskCache() {
        static ShaderDiskCacheState s_cache;
        return s_cache;
    }

    std::string GetShaderDiskCachePath() {
        if ( Engine::GAPI ) {
            return Engine::GAPI->GetStartDirectory() + "\\system\\Remaster\\ShaderCache.bin";
        }
        return "system\\Remaster\\ShaderCache.bin";
    }

    bool ReadFileBytes( const std::filesystem::path& path, std::vector<uint8_t>& outBytes ) {
        std::ifstream in( path, std::ios::binary | std::ios::ate );
        if ( !in ) {
            return false;
        }
        const std::ifstream::pos_type sizePos = in.tellg();
        if ( sizePos < 0 ) {
            return false;
        }
        const size_t size = static_cast<size_t>(sizePos);
        outBytes.resize( size );
        in.seekg( 0, std::ios::beg );
        if ( size > 0 && !in.read( reinterpret_cast<char*>(outBytes.data()), static_cast<std::streamsize>(size) ) ) {
            outBytes.clear();
            return false;
        }
        return true;
    }

    uint64_t GetD3DCompilerHash() {
        static uint64_t s_hash = []() -> uint64_t {
            HMODULE hMod = nullptr;
            if ( !GetModuleHandleExA( GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                reinterpret_cast<LPCSTR>(&D3DCompileFromFile), &hMod ) || !hMod ) {
                return 0;
            }
            char path[MAX_PATH] = {};
            if ( !GetModuleFileNameA( hMod, path, MAX_PATH ) ) {
                return 0;
            }
            std::vector<uint8_t> bytes;
            if ( !ReadFileBytes( std::filesystem::path( path ), bytes ) || bytes.empty() ) {
                return 0;
            }
            return ShaderCacheHash::HashBytes( bytes.data(), bytes.size() );
        }();
        return s_hash;
    }

    uint64_t ComputeShaderDiskCacheKey(
        const std::filesystem::path& shaderPath,
        const std::vector<uint8_t>& sourceBytes,
        LPCSTR entryPoint,
        LPCSTR target,
        const std::vector<D3D_SHADER_MACRO>& macros,
        DWORD shaderFlags )
    {
        uint64_t h = ShaderCacheHash::FNV1A_OFFSET_BASIS;
        const std::string normName = shaderPath.filename().string();
        ShaderCacheHash::HashCombineString( h, normName );
        ShaderCacheHash::HashCombineBytes( h, sourceBytes.data(), sourceBytes.size() );
        ShaderCacheHash::HashCombineCString( h, entryPoint );
        ShaderCacheHash::HashCombineCString( h, target );
        for ( const auto& macro : macros ) {
            if ( !macro.Name ) {
                continue;
            }
            ShaderCacheHash::HashCombineCString( h, macro.Name );
            ShaderCacheHash::HashCombineCString( h, macro.Definition );
        }
        ShaderCacheHash::HashCombinePod( h, shaderFlags );
        ShaderCacheHash::HashCombinePod( h, kShaderDiskCacheArgsRevision );
        ShaderCacheHash::HashCombinePod( h, GetD3DCompilerHash() );
        return h;
    }

    void EnsureShaderDiskCacheLoadedLocked( ShaderDiskCacheState& cache ) {
        const std::string cachePath = GetShaderDiskCachePath();
        if ( cache.Loaded && cache.LoadedPath == cachePath ) {
            return;
        }
        cache.Loaded = true;
        cache.LoadedPath = cachePath;
        cache.Entries.clear();
        cache.Dirty = false;

        std::ifstream in( std::filesystem::path( cachePath ), std::ios::binary );
        if ( !in ) {
            return;
        }
        auto readPod = [&]( auto& val ) -> bool {
            return static_cast<bool>(in.read( reinterpret_cast<char*>(&val), sizeof( val ) ));
        };

        uint32_t magic = 0;
        uint32_t version = 0;
        uint32_t entryCount = 0;
        if ( !readPod( magic ) || magic != kShaderDiskCacheMagic
            || !readPod( version ) || version != kShaderDiskCacheVersion
            || !readPod( entryCount ) || entryCount > 4096u ) {
            return;
        }

        for ( uint32_t i = 0; i < entryCount; ++i ) {
            CachedShaderEntry entry;
            uint32_t depCount = 0;
            if ( !readPod( entry.Key ) || !readPod( depCount ) || depCount > 512u ) {
                cache.Entries.clear();
                return;
            }
            entry.Deps.resize( depCount );
            for ( uint32_t d = 0; d < depCount; ++d ) {
                uint32_t pathLen = 0;
                if ( !readPod( pathLen ) || pathLen == 0 || pathLen > 1024u ) {
                    cache.Entries.clear();
                    return;
                }
                entry.Deps[d].RelPath.resize( pathLen );
                if ( !in.read( entry.Deps[d].RelPath.data(), static_cast<std::streamsize>(pathLen) )
                    || !readPod( entry.Deps[d].Hash ) ) {
                    cache.Entries.clear();
                    return;
                }
            }
            uint32_t blobSize = 0;
            if ( !readPod( blobSize ) || blobSize == 0 || blobSize > (64u << 20) ) {
                cache.Entries.clear();
                return;
            }
            entry.Bytecode.resize( blobSize );
            if ( !in.read( reinterpret_cast<char*>(entry.Bytecode.data()), static_cast<std::streamsize>(blobSize) ) ) {
                cache.Entries.clear();
                return;
            }
            cache.Entries[entry.Key] = std::move( entry );
        }
    }

    bool TryLoadShaderBlobFromDiskCache( uint64_t key, const std::filesystem::path& startDir, ID3DBlob** ppBlobOut ) {
        CachedShaderEntry entryCopy;
        {
            ShaderDiskCacheState& cache = GetShaderDiskCache();
            std::lock_guard<std::mutex> lock( cache.Mutex );
            EnsureShaderDiskCacheLoadedLocked( cache );
            auto it = cache.Entries.find( key );
            if ( it == cache.Entries.end() ) {
                return false;
            }
            entryCopy = it->second;
        }

        for ( const auto& dep : entryCopy.Deps ) {
            std::filesystem::path depPath( dep.RelPath );
            if ( depPath.is_relative() && !startDir.empty() ) {
                depPath = startDir / depPath;
            }
            std::vector<uint8_t> depBytes;
            if ( !ReadFileBytes( depPath, depBytes ) ) {
                return false;
            }
            if ( ShaderCacheHash::HashBytes( depBytes.data(), depBytes.size() ) != dep.Hash ) {
                return false;
            }
        }

        Microsoft::WRL::ComPtr<ID3DBlob> blob;
        if ( FAILED( D3DCreateBlob( entryCopy.Bytecode.size(), blob.GetAddressOf() ) ) || !blob ) {
            return false;
        }
        std::memcpy( blob->GetBufferPointer(), entryCopy.Bytecode.data(), entryCopy.Bytecode.size() );
        *ppBlobOut = blob.Detach();
        return true;
    }

    void StoreShaderBlobInDiskCache(
        uint64_t key,
        const std::filesystem::path& startDir,
        const std::vector<D3D11FileRelativeInclude::Dependency>& deps,
        ID3DBlob* blob )
    {
        if ( !blob || blob->GetBufferSize() == 0 ) {
            return;
        }
        CachedShaderEntry entry;
        entry.Key = key;
        entry.Deps.reserve( deps.size() );
        std::error_code ec;
        for ( const auto& dep : deps ) {
            CachedShaderDep d;
            if ( !startDir.empty() ) {
                std::filesystem::path rel = std::filesystem::relative( dep.Path, startDir, ec );
                d.RelPath = (!ec && !rel.empty()) ? rel.string() : dep.Path.lexically_normal().string();
            } else {
                d.RelPath = dep.Path.lexically_normal().string();
            }
            d.Hash = dep.Hash;
            entry.Deps.push_back( std::move( d ) );
        }
        const uint8_t* ptr = static_cast<const uint8_t*>(blob->GetBufferPointer());
        entry.Bytecode.assign( ptr, ptr + blob->GetBufferSize() );

        ShaderDiskCacheState& cache = GetShaderDiskCache();
        std::lock_guard<std::mutex> lock( cache.Mutex );
        EnsureShaderDiskCacheLoadedLocked( cache );
        cache.Entries[key] = std::move( entry );
        cache.Dirty = true;
    }

    void FlushShaderDiskCache() {
        ShaderDiskCacheState& cache = GetShaderDiskCache();
        std::lock_guard<std::mutex> lock( cache.Mutex );
        const int hits = cache.Hits;
        const int misses = cache.Misses;
        cache.Hits = 0;
        cache.Misses = 0;

        if ( cache.Dirty && !cache.LoadedPath.empty() ) {
            const std::string tmpPath = cache.LoadedPath + ".tmp";
            std::ofstream out( std::filesystem::path( tmpPath ), std::ios::binary | std::ios::trunc );
            if ( out ) {
                auto writePod = [&]( const auto& val ) {
                    out.write( reinterpret_cast<const char*>(&val), sizeof( val ) );
                };
                writePod( kShaderDiskCacheMagic );
                writePod( kShaderDiskCacheVersion );
                const uint32_t entryCount = static_cast<uint32_t>(cache.Entries.size());
                writePod( entryCount );
                for ( const auto& kv : cache.Entries ) {
                    const CachedShaderEntry& e = kv.second;
                    writePod( e.Key );
                    const uint32_t depCount = static_cast<uint32_t>(e.Deps.size());
                    writePod( depCount );
                    for ( const auto& dep : e.Deps ) {
                        const uint32_t pathLen = static_cast<uint32_t>(dep.RelPath.size());
                        writePod( pathLen );
                        if ( pathLen > 0 ) {
                            out.write( dep.RelPath.data(), static_cast<std::streamsize>(pathLen) );
                        }
                        writePod( dep.Hash );
                    }
                    const uint32_t blobSize = static_cast<uint32_t>(e.Bytecode.size());
                    writePod( blobSize );
                    if ( blobSize > 0 ) {
                        out.write( reinterpret_cast<const char*>(e.Bytecode.data()), static_cast<std::streamsize>(blobSize) );
                    }
                }
                out.flush();
                const bool writeOk = static_cast<bool>(out);
                out.close();
                if ( writeOk && MoveFileExA( tmpPath.c_str(), cache.LoadedPath.c_str(), MOVEFILE_REPLACE_EXISTING ) ) {
                    cache.Dirty = false;
                }
            }
        }

        if ( hits > 0 || misses > 0 ) {
            LogInfo() << "ShaderCache.bin: " << hits << " cached, " << misses << " compiled";
        }
    }
}

D3D11ShaderManager::D3D11ShaderManager()
    : VShaders( static_cast<size_t>(VShaderID::COUNT) )
    , PShaders( static_cast<size_t>(PShaderID::COUNT) )
    , GShaders( static_cast<size_t>(GShaderID::COUNT) )
    , CShaders( static_cast<size_t>(CShaderID::COUNT) )
    , HDShaders( static_cast<size_t>(HDShaderID::COUNT) )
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

    std::vector<uint8_t> sourceBytes;
    const bool hasSourceBytes = ReadFileBytes( shaderPath, sourceBytes );
    uint64_t cacheKey = 0;
    if ( hasSourceBytes ) {
        cacheKey = ComputeShaderDiskCacheKey( shaderPath, sourceBytes, szEntryPoint, szShaderModel, m, dwShaderFlags );
        if ( TryLoadShaderBlobFromDiskCache( cacheKey, startDir, ppBlobOut ) ) {
            ShaderDiskCacheState& cache = GetShaderDiskCache();
            std::lock_guard<std::mutex> lock( cache.Mutex );
            ++cache.Hits;
            return S_OK;
        }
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

    if ( hasSourceBytes && ppBlobOut && *ppBlobOut ) {
        StoreShaderBlobInDiskCache( cacheKey, startDir, includeHandler.GetDependencies(), *ppBlobOut );
        ShaderDiskCacheState& cache = GetShaderDiskCache();
        std::lock_guard<std::mutex> lock( cache.Mutex );
        ++cache.Misses;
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

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_OceanTess>( "VS_OceanTess.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_1 )
        .with_category( ShaderCategory::Water ) );

    Shaders.push_back( ShaderInfo::make<HDShaderID::HD_OceanTess>( "OceanTess.hlsl" )
        .with_category( ShaderCategory::Water ) );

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


    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Lines>( "VS_Lines.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_6_Lines )  );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_Lines_XYZRHW>( "VS_Lines_XYZRHW.hlsl" )
        .with_layout( VERTEX_INPUT_LAYOUT_6_Lines )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Lines>( "PS_Lines.hlsl" ) );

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
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_FootprintScroll>( "PS_PFX_Footprint.hlsl" )
        .with_entrypoint( "VSMainScroll" ) );
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_FootprintStamp>( "PS_PFX_Footprint.hlsl" )
        .with_entrypoint( "VSMainStamp" ) );
    Shaders.push_back( ShaderInfo::make<VShaderID::VS_UnderwaterBubbles>( "PS_PFX_UnderwaterBubbles.hlsl" )
        .with_entrypoint( "VSMain" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_FootprintScroll>( "PS_PFX_Footprint.hlsl" )
        .with_entrypoint( "PSMainScroll" ) );
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_FootprintStamp>( "PS_PFX_Footprint.hlsl" )
        .with_entrypoint( "PSMainStamp" ) );

    Shaders.push_back( ShaderInfo::make<VShaderID::VS_CinemaScope>( "VS_CinemaScope.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Simple>( "PS_PFX_Simple.hlsl" ) );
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
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_UnderwaterBubbles>( "PS_PFX_UnderwaterBubbles.hlsl" )
        .with_entrypoint( "PSMain" ) );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_Alpha_Blend>( "PS_PFX_Alpha_Blend.hlsl" )  );

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_CinemaScope>( "PS_PFX_CinemaScope.hlsl" )  );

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

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Simple_Window>( "PS_Simple.hlsl" )
        .with_macros( shadowMacroBuilder )
        .with_macros( {
            { "USE_FFDATA", "1" },
            { "WINDOW_GLASS", "1" },
            { "WINDOW_POINT_LIGHTS", !FeatureLevel10Compatibility ? "1" : "0" },
            { "TILE_SIZE", TO_LITERAL( TILE_SIZE ) },
        } )
        .with_category( ShaderCategory::LightsAndShadows ) );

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

    Shaders.push_back( ShaderInfo::make<PShaderID::PS_Preview_Textured>( "PS_Preview.hlsl" )
        .with_macros( { {"RENDERMODE", "1"} } ) );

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
    Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_SkyVelocity>( "PS_PFX_SkyVelocity.hlsl" ) );

    if ( !FeatureLevel10Compatibility ) {
        Shaders.push_back( ShaderInfo::make<PShaderID::PS_PFX_CAS>( "PS_PFX_CAS.hlsl" ));
    }

    if ( !FeatureLevel10Compatibility ) {

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_AdvanceRain>( "CS_AdvanceRain.hlsl" ));
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_ActorRainExposure>( "CS_ActorRainExposure.hlsl" ));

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
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_XeGTAO_Temporal>( "CS_PFX_XeGTAO_Temporal.hlsl" ).with_entrypoint( "CSTemporalPass" ) );

        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_Bloom_Prefilter>( "CS_PFX_Bloom_Downsample.hlsl" )
            .with_macros( { { "BLOOM_PREFILTER", "1" } } ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_Bloom_Downsample>( "CS_PFX_Bloom_Downsample.hlsl" )
            .with_macros( { { "BLOOM_PREFILTER", "0" } } ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_PFX_Bloom_Upsample>( "CS_PFX_Bloom_Upsample.hlsl" ) );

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

        // FFT Ocean Simulation (SM 5.0 compute shaders)
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanSpectrum>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_SPECTRUM", "1" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanEvolve>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_EVOLVE", "1" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanFFT128>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_FFT", "1" }, { "OCEAN_N", "128" }, { "OCEAN_LOG2N", "7" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanFFT256>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_FFT", "1" }, { "OCEAN_N", "256" }, { "OCEAN_LOG2N", "8" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanResolve>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_RESOLVE", "1" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_OceanMip>( "CS_Ocean.hlsl" )
            .with_macros( { { "OCEAN_PASS_MIP", "1" } } )
            .with_category( ShaderCategory::Water ) );
        Shaders.push_back( ShaderInfo::make<CShaderID::CS_LowCloudNoise>( "CS_LowCloudNoise.hlsl" )
            .with_category( ShaderCategory::SkyEffects ) );
    }

    return XR_SUCCESS;
}

static size_t HashCombine( size_t seed, size_t val ) noexcept {
    return seed ^ (val + 0x9e3779b9 + (seed << 6) + (seed >> 2));
}

static size_t ComputeShaderHash( const ShaderInfo& si ) {
    size_t h = 0;

    // Hash file last-modified timestamp
    std::string fullPath = Engine::GAPI->GetStartDirectory() + "\\system\\Remaster\\Shaders\\" + si.fileName;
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
        case ShaderType::HullDomain: return IsHDShaderKnown( si.shaderIndex );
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
    std::string fileName = Engine::GAPI->GetStartDirectory() + "\\system\\Remaster\\Shaders\\" + si.fileName;
    std::error_code ec;
    if ( std::filesystem::exists(fileName, ec)) {
        //Check shader's type
        if ( si.type == ShaderType::Vertex ) {
            // See if this is a reload
            D3D11VShader* vs = new D3D11VShader();
            if ( IsVShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != vs->LoadShader( si, compileMakros, ("system\\Remaster\\Shaders\\" + si.fileName).c_str() ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete vs;
                } else {
                    UpdateVShader( si.shaderIndex, vs );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( vs->LoadShader( si, compileMakros, ("system\\Remaster\\Shaders\\" + si.fileName).c_str() ) );
                UpdateVShader( si.shaderIndex, vs );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Pixel ) {
            // See if this is a reload
            D3D11PShader* ps = new D3D11PShader();
            if ( IsPShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != ps->LoadShader( si, compileMakros, ("system\\Remaster\\Shaders\\" + si.fileName).c_str() ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete ps;
                } else {
                    UpdatePShader( si.shaderIndex, ps );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( ps->LoadShader( si, compileMakros, ("system\\Remaster\\Shaders\\" + si.fileName).c_str() ) );
                UpdatePShader( si.shaderIndex, ps );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Geometry ) {
            // See if this is a reload
            D3D11GShader* gs = new D3D11GShader();
            if ( IsGShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != gs->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), compileMakros, si.layout != 0, si.layout ) ) {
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

                XLE( gs->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), compileMakros, si.layout != 0, si.layout ) );
                UpdateGShader( si.shaderIndex, gs );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::Compute ) {
            // See if this is a reload
            D3D11CShader* cs = new D3D11CShader();
            if ( IsCShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != cs->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), !si.entryPoint.empty() ? si.entryPoint.c_str() : nullptr, compileMakros ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;

                    delete cs;
                } else {
                    UpdateCShader( si.shaderIndex, cs );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( cs->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), !si.entryPoint.empty() ? si.entryPoint.c_str() : nullptr, compileMakros ) );
                UpdateCShader( si.shaderIndex, cs );
                si.compiledHash = newHash;
            }
        } else if ( si.type == ShaderType::HullDomain ) {
            D3D11HDShader* hds = new D3D11HDShader();
            if ( IsHDShaderKnown( si.shaderIndex ) ) {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Reloading shader: " << si.name;

                if ( XR_SUCCESS != hds->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), compileMakros ) ) {
                    LogError() << "Failed to reload shader: " << si.fileName;
                    delete hds;
                } else {
                    UpdateHDShader( si.shaderIndex, hds );
                    si.compiledHash = newHash;
                }
            } else {
                if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
                    LogInfo() << "Loading shader: " << si.name;

                XLE( hds->LoadShader( ("system\\Remaster\\Shaders\\" + si.fileName).c_str(), compileMakros ) );
                UpdateHDShader( si.shaderIndex, hds );
                si.compiledHash = newHash;
            }
        }
    }
    return XR_SUCCESS;
}

/** Loads/Compiles Shaderes from list */
XRESULT D3D11ShaderManager::LoadShaders( ShaderCategory categories ) {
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
        } else if ( si.type == ShaderType::HullDomain ) {
            shaderTypeCategory = ShaderCategory::HullDomain;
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

    FlushShaderDiskCache();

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
    for ( auto& shader : HDShaders ) {
        shader.reset();
    }

    return XR_SUCCESS;
}
