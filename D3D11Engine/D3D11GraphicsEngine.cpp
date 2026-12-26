#include "D3D11GraphicsEngine.h"
#include "AsyncVisualExtractor.h"
#include "D3D11DeferredRenderer.h"
#include "D3D11ShadowMap.h"

#include "AlignedAllocator.h"
#include "D3D11Effect.h"
#include "D3D11Ocean.h"
#include "D3D11GShader.h"
#include "D3D11LineRenderer.h"
#include "D3D11PShader.h"
#include "D3D11PfxRenderer.h"
#include "D3D11PipelineStateCache.h"
#include "D3D11PipelineStates.h"
#include "D3D11PointLight.h"
#include "D3D11ShaderManager.h"
#include "D3D11VShader.h"
#include "D3D11IndirectBuffer.h"
#include "D3D11ConstantBuffer.h"
#include "GMesh.h"
#include "RuntimeDllLoader.h"
#include "GSky.h"
#include "RenderToTextureBuffer.h"
#include "ShoreField.h"
#include "zCParticleFX.h"
#include "zCDecal.h"
#include "zCMaterial.h"
#include "zCQuadMark.h"
#include "zCTexture.h"
#include "zCView.h"
#include "zCCamera.h"
#include "zCVobLight.h"
#include "oCNPC.h"
#include "oCGame.h"
#include "zCBspTree.h"
#include "zCMesh.h"
#include <DDSTextureLoader.h>
#include <ScreenGrab.h>
#include <wincodec.h>
#include <SpriteFont.h>
#include <SpriteBatch.h>
#include <locale>
#include <codecvt>
#include <cmath>
#include <array>
#include <functional>
#include <limits>
#include <wrl\client.h>
#include "D3D11_Helpers.h"

#include "D3D11DXVK.h"
#include "D3D11NVAPI.h"
#include "D3D11IGDEXT.h"
#include "D3D11AGS.h"

#include "SteamOverlay.h"
#include <dxgi1_6.h>

#include "D3D11PFX_FSR3.h"
#include "D3D11TemporalState.h"
#include "ImGuiShim.h"
#include "zCModel.h"
#include "zCMorphMesh.h"
#include "zCPolygon.h"
#include "zCOption.h"
#include "RenderGraph.h"
#include "D3D11Upscaling.h"
#include <meshoptimizer/src/meshoptimizer.h>

namespace wrl = Microsoft::WRL;

const XMFLOAT4 UNDERWATER_COLOR_MOD = XMFLOAT4( 0.5f, 0.7f, 1.0f, 1.0f );
constexpr float kOceanWaterlineBandMargin = 80.0f;

static const GUID IID_IDXGIVkInteropAdapter = { 0x3A6D8F2C, 0xB0E8, 0x4AB4, { 0xB4, 0xDC, 0x4F, 0xD2, 0x48, 0x91, 0xBF, 0xA5 } };
static const GUID IID_IDXGIDeviceRenderDoc = { 0xa7aa6116, 0x9c8d, 0x4bba, { 0x90, 0x83, 0xb4, 0xd8, 0x16, 0xb7, 0x1b, 0x78 } };

constexpr float inv255f = (1.f / 255.f);
// Negative alpha values encode renderer draw classes.
// Keep ordinary VOBs above -0.5; water uses -0.25.
constexpr float WATER_VOB_MATERIAL_CLASS_MARKER = -0.25f;
constexpr float BUILD_213_CHARACTER_INTERACTION_RANGE = 50.0f;
float vobAnimation_WindStrength = 1.0f;

constexpr DXGI_FORMAT VERTEX_INDEX_DXGI_FORMAT = sizeof( VERTEX_INDEX ) == sizeof( unsigned short ) ? DXGI_FORMAT_R16_UINT : DXGI_FORMAT_R32_UINT;

bool NativeSupport16BitTextures = false;
bool FeatureLevel10Compatibility = false;
bool FeatureRTArrayIndexFromAnyShader = false;

VS_ExConstantBuffer_Wind g_windBuffer;

namespace {

bool IsAnimatedSkeletalShadowCaster( const SkeletalVobInfo* vob ) {
    if ( !vob || !vob->Vob || !Engine::GAPI ) {
        return false;
    }

    if ( IsNpcOrAttachedVob( vob->Vob ) ) {
        return true;
    }

    const auto& pointlightCasters = Engine::GAPI->GetPointlightAnimatedSkeletalMeshVobs();
    return std::find( pointlightCasters.begin(), pointlightCasters.end(), vob ) != pointlightCasters.end();
}

void CollectPointlightAnimatedVobCasters(
    FXMVECTOR position, FXMVECTOR vRangeSquared, bool indoor, bool isOutdoor,
    std::list<VobInfo*>& result ) {
    for ( VobInfo* vobInfo : Engine::GAPI->GetPointlightAnimatedVobCasters() ) {
        if ( !vobInfo || !vobInfo->VisualInfo || !vobInfo->Vob
            || !vobInfo->Vob->GetShowVisual() ) {
            continue;
        }

        vobInfo->UpdateState();
        if ( XMVector3Greater(
            XMVector3LengthSq( position - vobInfo->Vob->GetPositionWorldXM() ),
            vRangeSquared ) ) {
            continue;
        }

        if ( isOutdoor && vobInfo->IsIndoorVob != indoor ) {
            continue;
        }

        result.emplace_back( vobInfo );
    }
}

}

struct SkyVelocityConstantBuffer {
    XMFLOAT4X4 InvViewProj;
    XMFLOAT4X4 PrevViewProj;
    XMFLOAT2 JitterOffset;
    XMFLOAT2 Padding;
};
static void UpdateCharacterInteractionPositions( VS_ExConstantBuffer_Wind& windBuff ) {
    windBuff.characterInteractionRange = BUILD_213_CHARACTER_INTERACTION_RANGE;
    for ( int i = 0; i < MAX_CHARACTER_INTERACTION_INFLUENCERS; ++i ) {
        windBuff.interactionPositions[i] = float4( 0, 0, 0, 0 );
    }

    if ( !Engine::GAPI->GetRendererState().RendererSettings.HeroAffectsObjects ) {
        return;
    }

    zCVob* player = Engine::GAPI->GetPlayerVob();
    if ( !player ) {
        return;
    }

    const XMFLOAT3 playerPosition = player->GetPositionWorld();
    windBuff.interactionPositions[0] = float4( playerPosition.x, playerPosition.y, playerPosition.z, 1.0f );

    // Reserve slot 0 for the hero.
    const XMFLOAT3 interactionSelectionCenter = Engine::GAPI->GetCameraPosition();
    const float NpcInteractionSearchRadius = 1200.0f;
    Engine::GAPI->CollectNearbyNpcInteractionPositions(
        interactionSelectionCenter,
        NpcInteractionSearchRadius,
        MAX_CHARACTER_INTERACTION_NPCS,
        &windBuff.interactionPositions[1] );
}

static bool MaterialAllowsNormalmap( const MaterialInfo* info ) {
    return !info || info->buffer.NormalmapStrength > 0.0001f;
}

static bool MaterialAllowsDisplacement( const MaterialInfo* info ) {
    return !info || info->buffer.DisplacementFactor > 0.0001f;
}

static ID3D11ShaderResourceView* GetMaterialNormalmapSRV( MyDirectDrawSurface7* surface, const MaterialInfo* info ) {
    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( !surface || !settings.GetEffectiveNormalmaps() || settings.GetEffectiveNormalmapStrength() <= 0.0001f
        || !MaterialAllowsNormalmap( info ) || !surface->GetNormalmap() ) {
        return nullptr;
    }
    return surface->GetNormalmap()->GetShaderResourceView().Get();
}

static ID3D11ShaderResourceView* GetParallaxDisplacementSRV( MyDirectDrawSurface7* surface, const MaterialInfo* info ) {
    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( !surface || !settings.GetEffectiveDisplacementMaps() || settings.GetEffectiveDisplacementStrength() <= 0.0001f
        || !MaterialAllowsDisplacement( info ) || !surface->GetDisplacementmap() ) {
        return nullptr;
    }
    return surface->GetDisplacementmap()->GetShaderResourceView().Get();
}

static bool IsOilLampEmissiveTexture( const zCTexture* texture ) {
    if ( !texture )
        return false;

    const std::string name = texture->GetNameWithoutExt();
    return _stricmp( name.c_str(), "NW_MISC_OILLAMP_02" ) == 0;
}

static MaterialInfo::Buffer GetEffectiveMaterialBuffer(
    const MaterialInfo* info, MyDirectDrawSurface7* surface,
    bool oilLampEmissive = false, bool windowGlassSplit = false, bool forceSnowMaterial = false ) {
    MaterialInfo defaults;
    MaterialInfo::Buffer buffer = info ? info->buffer : defaults.buffer;

    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    const float normalmapStrength = settings.GetEffectiveNormalmapStrength();
    const float displacementStrength = settings.GetEffectiveDisplacementStrength();

    if ( !surface || !settings.GetEffectiveNormalmaps() || !surface->GetNormalmap()
        || buffer.NormalmapStrength <= 0.0001f || normalmapStrength <= 0.0001f ) {
        buffer.NormalmapStrength = 0.0f;
    } else {
        buffer.NormalmapStrength = std::clamp( buffer.NormalmapStrength * normalmapStrength, 0.0f, 3.0f );
    }

    if ( !surface || !settings.GetEffectiveDisplacementMaps() || !surface->GetDisplacementmap()
        || buffer.DisplacementFactor <= 0.0001f || displacementStrength <= 0.0001f ) {
        buffer.DisplacementFactor = 0.0f;
    } else {
        buffer.DisplacementFactor = std::clamp( buffer.DisplacementFactor * displacementStrength, 0.0f, 1.0f );
    }

    // Transient renderer marker; deliberately not part of Materials.json.
    buffer.Padding0 = oilLampEmissive ? 1.0f : 0.0f;
    buffer.Padding1 = windowGlassSplit ? 1.0f : 0.0f;
    buffer.Padding2 = forceSnowMaterial && buffer.Padding2 < 1.5f
        ? 2.0f
        : (buffer.Padding2 > 0.01f ? buffer.Padding2 : 0.0f);

    return buffer;
}

static void UpdateRefractionViewProjection( RefractionInfoConstantBuffer& buffer ) {
    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    XMMATRIX proj = XMLoadFloat4x4( &Engine::GAPI->GetProjectionMatrix() );
    const XMMATRIX viewProj = XMMatrixMultiply( proj, view );
    XMStoreFloat4x4( &buffer.RI_ViewProj, viewProj );
    XMStoreFloat4x4( &buffer.RI_InvViewProj, XMMatrixInverse( nullptr, viewProj ) );
}

typedef void( __cdecl* PFN_DRAWMULTIINDEXEDINSTANCEDINDIRECT )(ID3D11DeviceContext* context, unsigned int drawCount,
    ID3D11Buffer* buffer, unsigned int alignedByteOffsetForArgs, unsigned int alignedByteStrideForArgs);
typedef void( __cdecl* PFN_BEGINUAVOVERLAP )(ID3D11DeviceContext* context);
typedef void( __cdecl* PFN_ENDUAVOVERLAP )(ID3D11DeviceContext* context);

PFN_DRAWMULTIINDEXEDINSTANCEDINDIRECT DrawMultiIndexedInstancedIndirect = nullptr;
PFN_BEGINUAVOVERLAP BeginUAVOverlap = nullptr;
PFN_ENDUAVOVERLAP EndUAVOverlap = nullptr;

static std::unique_ptr<D3D11NVAPI> nvapiDevice;
static std::unique_ptr<D3D11IGDEXT> igdextDevice;
static std::unique_ptr<D3D11AGS> agsDevice;

extern bool userHaveAMDGPU;

namespace
{
    static ID3D11ShaderResourceView* s_nullSRVs[16] = { nullptr };

    struct WaterMaterialInfoConstantBuffer {
        float WM_OceanClimate;
        float WM_DisableRainEffects;
        float WM_OceanWaterTintStrength;
        float WM_IsOceanWater;
        XMFLOAT3 WM_OceanWaterTint;
        float WM_IsWaterfall;
        float WM_CameraUnderwater;
        float WM_AnimateWater;
        float WM_ShoreFieldState;
        float WM_CoveragePass;
        XMFLOAT4 WM_ShoreFieldMapping;
    };
    static_assert( sizeof( WaterMaterialInfoConstantBuffer ) == 64 );

    struct WaterDisplacementConstantBuffer {
        XMFLOAT4 WD_Wakes[40];       // world X/Z, velocity X/Z
        XMFLOAT4 WD_WakeParams[40];  // strength, mode, speed, age
        XMFLOAT4 WD_Params;          // event count, normal strength, max radius, padding
    };
    static_assert( sizeof( WaterDisplacementConstantBuffer ) == 1296 );

    struct WaterAnimationTimeConstantBuffer {
        float M_TotalTime;
        float M_WaterWaveTime;
        float M_Padding0;
        float M_Padding1;
    };
    static_assert( sizeof( WaterAnimationTimeConstantBuffer ) == 16 );



    std::string NormalizeVisualStemForMarker( std::string name ) {
        const size_t slash = name.find_last_of( "\\/" );
        if ( slash != std::string::npos ) {
            name.erase( 0, slash + 1 );
        }
        const size_t dot = name.find_last_of( '.' );
        if ( dot != std::string::npos ) {
            name.resize( dot );
        }
        for ( char& c : name ) {
            if ( c >= 'a' && c <= 'z' ) {
                c = static_cast<char>(c - 'a' + 'A');
            }
        }
        return name;
    }

    // -------------------------------------------------------------------------
    // Vegetation classification: Grass & Korn
    // -------------------------------------------------------------------------

    // Grass & low bushes: culled by F11 Grass Details slider, backlit by SSS, shears in wind.
    bool IsGrass( const std::string& stem ) {
        static constexpr const char* grassMarkers[] = {
            "NW_NATURE_GRASSGROUP",
            "OW_NATURE_BUSH_02",
            "OW_NATURE_BUSH_03",
            "OW_GRASS_WINTER",
            "NW_NATURE_WATERGRASS_56P",
            "NW_NATG5"
        };
        for ( const char* marker : grassMarkers ) {
            if ( stem.rfind( marker, 0 ) == 0 ) {
                return true;
            }
        }
        return false;
    }

    // Wheat / grain crops (farm fields): backlit by SSS, shears in wind, protected from culling.
    bool IsKorn( const std::string& stem ) {
        static constexpr const char* kornMarkers[] = {
            "NW_KORN",
            "NW_NATURE_PLANT_03"
        };
        for ( const char* marker : kornMarkers ) {
            if ( stem.rfind( marker, 0 ) == 0 ) {
                return true;
            }
        }
        return false;
    }

    // Visual-level feature evaluators:
    // 1. Grass Details culling: only true grass & low bushes are culled (farm fields stay intact).
    bool IsGrassDetailsCullVisual( const std::string& visualName ) {
        const std::string stem = NormalizeVisualStemForMarker( visualName );
        return IsGrass( stem );
    }

    // 2. SSS (two-sided backlight transmission): both grass and wheat glow translucently in sunlight.
    bool IsTwoSidedBacklitVegetationVisual( const std::string& visualName ) {
        const std::string stem = NormalizeVisualStemForMarker( visualName );
        return IsGrass( stem ) || IsKorn( stem );
    }

    // 3. Wind physics: both grass and wheat anchor to the terrain ground polygon and shear elastisch.
    bool IsGrassWindVisual( const std::string& visualName ) {
        const std::string stem = NormalizeVisualStemForMarker( visualName );
        return IsGrass( stem ) || IsKorn( stem );
    }

    // Tree & bush foliage cards in RainShadowmap: skip permeable leaf canopies so snow
    // blankets the ground beneath trees cleanly without Bayer hatching, while opaque
    // trunks, roofs, awnings, bridges and walls remain 100% watertight.
    bool IsRainPermeableFoliage( const MeshVisualInfo* visual, zCTexture* tx, MyDirectDrawSurface7* surface, bool isWindowGlass ) {
        if ( isWindowGlass ) {
            return false;
        }
        if ( surface && surface->GetTextureType() == ETextureType::TX_LEAF ) {
            return true;
        }
        static constexpr const char* foliageTokens[] = {
            "TREETOP", "TREES", "_TREE", "TREE_", "BUSH", "LEAF", "LEAVES",
            "NEEDLE", "FOLIAGE", "PINE", "OAK", "BIRCH", "SPRUCE", "FERN", "IVY"
        };
        if ( visual ) {
            const std::string stem = NormalizeVisualStemForMarker( visual->VisualName );
            if ( stem.rfind( "TREE", 0 ) == 0 ) {
                return true;
            }
            for ( const char* token : foliageTokens ) {
                if ( stem.find( token ) != std::string::npos ) {
                    return true;
                }
            }
        }
        if ( tx ) {
            const std::string texStem = NormalizeVisualStemForMarker( std::string( tx->GetNameWithoutExtView() ) );
            if ( texStem.rfind( "TREE", 0 ) == 0 ) {
                return true;
            }
            for ( const char* token : foliageTokens ) {
                if ( texStem.find( token ) != std::string::npos ) {
                    return true;
                }
            }
        }
        return false;
    }

    bool IsWindowGlassVisual( const std::string& visualName ) {
        const std::string stem = NormalizeVisualStemForMarker( visualName );
        static constexpr const char* windowVisuals[] = {
            "NW_CITY_WINDOW_STONE_OUT_01",
            "NW_CITY_WINDOW_WOOD_IN_01",
            "NW_CITY_WINDOW_WOOD_IN_02",
            "NW_CITY_WINDOW_WOOD_OUT_01",
        };
        for ( const char* candidate : windowVisuals ) {
            if ( stem == candidate ) {
                return true;
            }
        }
        return false;
    }

    bool IsCityWindowSceneReady() {
        if ( !Engine::GAPI ) {
            return false;
        }
        if ( !Engine::GAPI->IsWorldRenderCacheReady() ) {
            return false;
        }
        const WorldInfo* loadedWorld = Engine::GAPI->GetLoadedWorldInfo();
        if ( !loadedWorld || !loadedWorld->BspTree ) {
            return false;
        }
        const oCGame* game = oCGame::GetGame();
        return game && game->_zCSession_world;
    }

    bool IsCityWindowFeatureReady() {
        return IsCityWindowSceneReady()
            && Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveCityWindowTransparency();
    }

    bool IsIndoorWindowVisual( const std::string& visualName ) {
        const std::string stem = NormalizeVisualStemForMarker( visualName );
        return stem == "NW_CITY_WINDOW_WOOD_IN_01"
            || stem == "NW_CITY_WINDOW_WOOD_IN_02";
    }

    bool IsSunDaylightActive() {
        if ( !Engine::GAPI || !Engine::GAPI->GetSky() ) {
            return false;
        }
        return Engine::GAPI->GetSky()->GetAtmosphereCB().AC_SunVisibility > 0.001f;
    }

    float GetWorldNightTransitionWeight( float sunHeight, float nightAtmosphereEnabled ) {
        const float temporalNightWeight = std::clamp( -sunHeight * 10.0f, 0.0f, 1.0f );
        return temporalNightWeight * std::clamp( nightAtmosphereEnabled, 0.0f, 1.0f );
    }

    float GetLegacyAmbientNightWeight( float sunHeight, float nightAtmosphereEnabled ) {
        const float legacyNightWeight = std::clamp(
            ( -sunHeight + 0.08f ) * 2.5f, 0.0f, 1.0f );
        return legacyNightWeight * std::clamp( nightAtmosphereEnabled, 0.0f, 1.0f );
    }

    float GetAmbientNightTransitionWeight( float sunHeight, float nightAtmosphereEnabled ) {
        return std::max(
            GetLegacyAmbientNightWeight( sunHeight, nightAtmosphereEnabled ),
            GetWorldNightTransitionWeight( sunHeight, nightAtmosphereEnabled ) );
    }

    struct WindowGlassEnvironment {
        XMFLOAT3 Tint = XMFLOAT3( 1.0f, 1.0f, 1.0f );
        float RainFactor = 0.0f;
        float TwilightFactor = 0.0f;
    };

    WindowGlassEnvironment GetWindowGlassEnvironment() {
        float daylightFactor = 1.0f;
        float overcastFactor = 0.0f;
        float cloudOvercastFactor = 0.0f;
        float liquidRainFactor = 0.0f;
        float snowFactor = 0.0f;
        float twilightFactor = 0.0f;
        if ( Engine::GAPI ) {
            if ( GSky* sky = Engine::GAPI->GetSky() ) {
                const auto& atmosphere = sky->GetAtmosphereCB();
                const float linearDaylight = std::clamp(
                    (atmosphere.AC_LightPos.y + 0.08f) / 0.20f, 0.0f, 1.0f );
                daylightFactor = linearDaylight * linearDaylight * (3.0f - 2.0f * linearDaylight);
                twilightFactor = 4.0f * daylightFactor * (1.0f - daylightFactor);
                overcastFactor = std::clamp( atmosphere.AC_RainFXWeight, 0.0f, 1.0f );
                cloudOvercastFactor = std::clamp( std::max( atmosphere.AC_RainFXWeight, atmosphere.AC_Pad5.x ), 0.0f, 1.0f );
                liquidRainFactor = std::clamp( atmosphere.AC_Pad12, 0.0f, overcastFactor );
                snowFactor = std::clamp( std::max( atmosphere.AC_Pad6, atmosphere.AC_Pad13 ), 0.0f, 1.0f );
            }
        }

        // Tint window glass with the current time-of-day, overcast, and winter snow conditions.
        const XMFLOAT3 clearDayTint( 0.86f, 0.89f, 0.92f );
        const XMFLOAT3 sunsetTint( 0.98f, 0.68f, 0.44f );
        const XMFLOAT3 rainyDayTint( 0.54f, 0.58f, 0.65f );
        const XMFLOAT3 snowDayTint( 0.78f, 0.84f, 0.92f );
        const XMFLOAT3 nightTint( 0.24f, 0.30f, 0.44f );
        XMFLOAT3 weatherTint(
            std::lerp( rainyDayTint.x, snowDayTint.x, snowFactor ),
            std::lerp( rainyDayTint.y, snowDayTint.y, snowFactor ),
            std::lerp( rainyDayTint.z, snowDayTint.z, snowFactor ) );
        const float weatherBlend = std::max( std::max( overcastFactor, cloudOvercastFactor * 0.65f ), snowFactor * 0.75f );
        XMFLOAT3 dayTint(
            std::lerp( clearDayTint.x, weatherTint.x, weatherBlend ),
            std::lerp( clearDayTint.y, weatherTint.y, weatherBlend ),
            std::lerp( clearDayTint.z, weatherTint.z, weatherBlend ) );
        const float warmGlow = twilightFactor * (1.0f - cloudOvercastFactor);
        dayTint = XMFLOAT3(
            std::lerp( dayTint.x, sunsetTint.x, warmGlow ),
            std::lerp( dayTint.y, sunsetTint.y, warmGlow ),
            std::lerp( dayTint.z, sunsetTint.z, warmGlow ) );

        WindowGlassEnvironment env;
        env.Tint = XMFLOAT3(
            std::lerp( nightTint.x, dayTint.x, daylightFactor ),
            std::lerp( nightTint.y, dayTint.y, daylightFactor ),
            std::lerp( nightTint.z, dayTint.z, daylightFactor ) );
        env.RainFactor = liquidRainFactor;
        env.TwilightFactor = warmGlow;
        return env;
    }

    bool IsWindowGlassMaterial( const MeshVisualInfo* visual, const zCTexture* texture ) {
        if ( !visual || !texture || !IsWindowGlassVisual( visual->VisualName ) ) {
            return false;
        }
        const std::string textureName = texture->GetNameWithoutExt();
        return _stricmp( textureName.c_str(), "OBJ_CITY_WINDOWSTONE_01" ) == 0;
    }

    bool GetWindowGlassLocalBounds( MeshVisualInfo* visual, XMVECTOR& localMin, XMVECTOR& localMax ) {
        if ( !visual ) {
            return false;
        }

        if ( visual->WindowGlassBoundsInitialized ) {
            if ( visual->HasWindowGlassBounds ) {
                localMin = XMLoadFloat3( &visual->WindowGlassBounds.Min );
                localMax = XMLoadFloat3( &visual->WindowGlassBounds.Max );
            }
            return visual->HasWindowGlassBounds;
        }
        visual->WindowGlassBoundsInitialized = true;

        XMFLOAT3 minValues( FLT_MAX, FLT_MAX, FLT_MAX );
        XMFLOAT3 maxValues( -FLT_MAX, -FLT_MAX, -FLT_MAX );
        bool foundVertex = false;
        for ( const auto& [material, meshes] : visual->Meshes ) {
            zCTexture* texture = material ? material->GetTextureSingle() : nullptr;
            if ( !texture || _stricmp( texture->GetNameWithoutExt().c_str(),
                "OBJ_CITY_WINDOWSTONE_01" ) != 0 ) {
                continue;
            }
            for ( const MeshInfo* mesh : meshes ) {
                if ( !mesh ) {
                    continue;
                }
                for ( const ExVertexStruct& vertex : mesh->Vertices ) {
                    minValues.x = std::min( minValues.x, vertex.Position.x );
                    minValues.y = std::min( minValues.y, vertex.Position.y );
                    minValues.z = std::min( minValues.z, vertex.Position.z );
                    maxValues.x = std::max( maxValues.x, vertex.Position.x );
                    maxValues.y = std::max( maxValues.y, vertex.Position.y );
                    maxValues.z = std::max( maxValues.z, vertex.Position.z );
                    foundVertex = true;
                }
            }
        }
        if ( !foundVertex ) {
            return false;
        }
        visual->WindowGlassBounds.Min = minValues;
        visual->WindowGlassBounds.Max = maxValues;
        visual->HasWindowGlassBounds = true;
        localMin = XMLoadFloat3( &minValues );
        localMax = XMLoadFloat3( &maxValues );
        return true;
    }



    bool IsOceanWaterTexture( zCTexture* texture ) {
        if ( !texture ) {
            return false;
        }

        const std::string stem = NormalizeVisualStemForMarker( texture->GetNameWithoutExt() );
        return stem.rfind( "NW_WATER_LAKE", 0 ) == 0;
    }

    bool IsWaterfallWaterTexture( zCTexture* texture ) {
        if ( !texture ) {
            return false;
        }

        const std::string stem = NormalizeVisualStemForMarker( texture->GetNameWithoutExt() );
        return stem.find( "WFALL" ) != std::string::npos
            || stem.find( "WATERFALL" ) != std::string::npos
            || stem.find( "WASSERFALL" ) != std::string::npos;
    }


    void FillWaterMaterialInfo( WaterMaterialInfoConstantBuffer& wmcb, zCTexture* texture ) {
        const WorldInfo* world = Engine::GAPI->GetLoadedWorldInfo();
        const bool addonWorldOcean = world
            && NormalizeVisualStemForMarker( world->WorldName ) == "ADDONWORLD";
        // Standard worlds use the cooler, more subdued Baltic-like ocean
        // palette. AddonWorld uses the clearer Caribbean-like palette.
        wmcb.WM_OceanClimate = addonWorldOcean ? 1.0f : 0.0f;
        wmcb.WM_DisableRainEffects = 0.0f;
        wmcb.WM_OceanWaterTintStrength = addonWorldOcean ? 0.18f : 0.18f;
        wmcb.WM_IsOceanWater = IsOceanWaterTexture( texture ) ? 1.0f : 0.0f;
        // Preserve chroma without changing exposure.
        wmcb.WM_OceanWaterTint = addonWorldOcean
            ? XMFLOAT3( 0.86f, 1.10f, 1.03f )
            : XMFLOAT3( 0.90f, 1.03f, 1.08f );
        wmcb.WM_IsWaterfall = IsWaterfallWaterTexture( texture ) ? 1.0f : 0.0f;
        // Used by ocean water; legacy water ignores it.
        wmcb.WM_CameraUnderwater = Engine::GAPI->IsUnderWater() ? 1.0f : 0.0f;
        const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
        wmcb.WM_AnimateWater = rendererSettings.GetEffectiveWaterAnimation() ? 1.0f : 0.0f;
        wmcb.WM_CoveragePass = 0.0f;
        if ( ShoreField* shoreField = Engine::GAPI->GetShoreField() ) {
            wmcb.WM_ShoreFieldState = wmcb.WM_AnimateWater;
            wmcb.WM_ShoreFieldMapping = shoreField->GetMapping();
        } else {
            wmcb.WM_ShoreFieldState = 0.0f;
            wmcb.WM_ShoreFieldMapping = XMFLOAT4( 0.0f, 0.0f, 0.0f, 0.0f );
        }
    }

    void FillWaterDisplacementInfo( WaterDisplacementConstantBuffer& wdcb ) {
        const auto& wakes = Engine::GAPI->GetWaterDisplacementWakes();
        constexpr size_t MaxWakesPerActor = 10;
        constexpr size_t MaxSelectedActors = 4; // hero + three nearest NPCs
        constexpr size_t MaxShaderWakes = MaxWakesPerActor * MaxSelectedActors;

        std::array<zCVob*, MaxSelectedActors> selectedOwners = {};
        size_t selectedOwnerCount = 0;

        auto isSelectedOwner = [&selectedOwners, &selectedOwnerCount]( zCVob* owner ) {
            for ( size_t i = 0; i < selectedOwnerCount; ++i ) {
                if ( selectedOwners[i] == owner ) {
                    return true;
                }
            }
            return false;
        };

        const XMFLOAT3 cameraPosition = Engine::GAPI->GetCameraPosition();
        const auto distanceToCameraSquared = [&cameraPosition]( zCVob* owner ) {
            const XMFLOAT3 position = owner->GetPositionWorld();
            const float dx = position.x - cameraPosition.x;
            const float dy = position.y - cameraPosition.y;
            const float dz = position.z - cameraPosition.z;
            return dx * dx + dy * dy + dz * dz;
        };

        // The hero always gets the first actor group when he has an active
        // wake. The remaining groups are selected exclusively by camera
        // distance, so distant NPCs cannot displace a nearby NPC because of
        // wake strength or event age.
        zCVob* hero = Engine::GAPI->GetPlayerVob();
        if ( hero ) {
            for ( const WaterDisplacementWake& candidate : wakes ) {
                if ( candidate.Owner == hero ) {
                    selectedOwners[selectedOwnerCount++] = hero;
                    break;
                }
            }
        }

        while ( selectedOwnerCount < MaxSelectedActors ) {
            zCVob* nearestOwner = nullptr;
            float nearestDistanceSquared = std::numeric_limits<float>::max();

            for ( const WaterDisplacementWake& candidate : wakes ) {
                zCVob* owner = candidate.Owner;
                if ( !owner || owner == hero || isSelectedOwner( owner ) ) {
                    continue;
                }

                const float distanceSquared = distanceToCameraSquared( owner );
                if ( distanceSquared < nearestDistanceSquared ) {
                    nearestOwner = owner;
                    nearestDistanceSquared = distanceSquared;
                }
            }

            if ( !nearestOwner ) {
                break;
            }
            selectedOwners[selectedOwnerCount++] = nearestOwner;
        }

        size_t selectedCount = 0;
        for ( size_t ownerIndex = 0;
              ownerIndex < selectedOwnerCount && selectedCount < MaxShaderWakes;
              ++ownerIndex ) {
            const zCVob* owner = selectedOwners[ownerIndex];
            size_t ownerWakeCount = 0;
            for ( const WaterDisplacementWake& wake : wakes ) {
                if ( wake.Owner != owner || ownerWakeCount >= MaxWakesPerActor ) {
                    continue;
                }

                wdcb.WD_Wakes[selectedCount] = XMFLOAT4(
                    wake.Position.x, wake.Position.z,
                    wake.Velocity.x, wake.Velocity.z );
                const float speed = std::sqrt(
                    wake.Velocity.x * wake.Velocity.x
                    + wake.Velocity.z * wake.Velocity.z );
                wdcb.WD_WakeParams[selectedCount] = XMFLOAT4(
                    wake.Strength, wake.Mode, speed, wake.Age );
                ++ownerWakeCount;
                ++selectedCount;
            }
        }

        wdcb.WD_Params = XMFLOAT4(
            static_cast<float>( selectedCount ), 1.05f, 360.0f, 0.0f );
    }

    float4 ComputeTransparencyTextureFactor( zCMaterial* material ) {
        const float4 defaultFactor( 1.0f, 1.0f, 1.0f, 1.0f );
        if ( !material ) {
            return defaultFactor;
        }

        if ( material->GetEnvMapEnabled() ) {
            const float intensity = std::clamp( material->GetEnvMapStrength(), 0.0f, 1.0f );
            const uint8_t alpha = static_cast<uint8_t>( intensity * 255.0f );
            return zColor( 255, 255, 255, alpha ).ToFloat4();
        }

        zColor materialColor( material->GetColor() );
        return materialColor.bgra.alpha < 255
            ? materialColor.ToFloat4()
            : defaultFactor;
    }

    bool EnsureStructuredMatrixBuffer(
        std::unique_ptr<D3D11VertexBuffer>& buffer,
        UINT matrixCount,
        const char* debugName
    ) {
        const UINT safeMatrixCount = std::max<UINT>( matrixCount, 1u );
        const UINT requiredBytes = safeMatrixCount * static_cast<UINT>(sizeof( XMFLOAT4X4 ));

        if ( !buffer || buffer->GetSizeInBytes() < requiredBytes ) {
            auto newBuffer = std::make_unique<D3D11VertexBuffer>();
            if ( XR_SUCCESS != newBuffer->Init(
                nullptr,
                requiredBytes,
                D3D11VertexBuffer::B_SHADER_RESOURCE,
                D3D11VertexBuffer::U_DEFAULT,
                D3D11VertexBuffer::CA_NONE,
                debugName ? debugName : "SkeletalBoneStructuredBuffer",
                sizeof( XMFLOAT4X4 ) ) ) {
                return false;
            }

            SetDebugName( newBuffer->GetVertexBuffer().Get(), debugName ? debugName : "SkeletalBoneStructuredBuffer" );
            if ( debugName ) {
                SetDebugName( newBuffer->GetShaderResourceView().Get(), std::string( debugName ) + "_SRV" );
            }

            buffer = std::move( newBuffer );
        }

        return true;
    }

    bool UploadStructuredMatrixBuffer(
        std::unique_ptr<D3D11VertexBuffer>& buffer,
        const std::vector<XMFLOAT4X4>& matrices,
        const char* debugName
    ) {
        const UINT matrixCount = static_cast<UINT>(matrices.size());
        if ( !EnsureStructuredMatrixBuffer( buffer, matrixCount, debugName ) ) {
            return false;
        }

        if ( matrices.empty() ) {
            static const XMFLOAT4X4 identity = {
                1, 0, 0, 0,
                0, 1, 0, 0,
                0, 0, 1, 0,
                0, 0, 0, 1,
            };
            return XR_SUCCESS == buffer->UpdateBufferSubresource( &identity, sizeof( identity ) );
        }

        return XR_SUCCESS == buffer->UpdateBufferSubresource(
            matrices.data(),
            matrixCount * static_cast<UINT>(sizeof( XMFLOAT4X4 )) );
    }

    void PrintD3DFeatureLevel( D3D_FEATURE_LEVEL lvl ) {
        std::map<D3D_FEATURE_LEVEL, std::string> dxFeatureLevelsMap = {
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_12_1, "D3D_FEATURE_LEVEL_12_1"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_12_0, "D3D_FEATURE_LEVEL_12_0"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_11_1, "D3D_FEATURE_LEVEL_11_1"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_11_0, "D3D_FEATURE_LEVEL_11_0"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_10_1, "D3D_FEATURE_LEVEL_10_1"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_10_0, "D3D_FEATURE_LEVEL_10_0"},
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_3 , "D3D_FEATURE_LEVEL_9_3" },
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_2 , "D3D_FEATURE_LEVEL_9_2" },
            {D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_1 , "D3D_FEATURE_LEVEL_9_1" },
        };
        LogInfo() << "D3D_FEATURE_LEVEL: " << dxFeatureLevelsMap.at( lvl );
    }

    FORCEINLINE uint64_t BuildSortKeyBase( zCMaterial* mat ) {
        const uint64_t isAlpha = mat->GetAniTexture()->HasAlphaChannel() ? 1ULL : 0ULL;
        const uint64_t sortKeyBase = (isAlpha << 63);
        const uint64_t texPtr = reinterpret_cast<uint64_t>(mat->GetAniTexture());
        return sortKeyBase | (texPtr << 16);
    }

    XMFLOAT3 GetBoundingBoxCenter( const zTBBox3D& bbox ) {
        return XMFLOAT3(
            (bbox.Min.x + bbox.Max.x) * 0.5f,
            (bbox.Min.y + bbox.Max.y) * 0.5f,
            (bbox.Min.z + bbox.Max.z) * 0.5f );
    }

    float ComputeWorldMeshDistanceSqFromCamera(
        const WorldMeshSectionInfo* section,
        const WorldMeshInfo* mesh,
        FXMVECTOR cameraPosition ) {
        const zTBBox3D* sourceBounds = nullptr;
        if ( mesh && mesh->HasBoundingBox ) {
            sourceBounds = &mesh->BoundingBox;
        } else if ( section ) {
            sourceBounds = &section->BoundingBox;
        }

        if ( !sourceBounds ) {
            return 0.0f;
        }

        const XMFLOAT3 center = GetBoundingBoxCenter( *sourceBounds );
        float distanceSq = 0.0f;
        XMStoreFloat( &distanceSq, XMVector3LengthSq( XMLoadFloat3( &center ) - cameraPosition ) );
        return distanceSq;
    }
}

void D3D11GraphicsEngine::BindPerObjectMaterialCB( UINT slot, const void* data, UINT sizeInBytes ) {
    if ( CanUsePooledMaterialCB() ) {
        auto allocation = PerObjectMaterialInfoPooledBuffer->Allocate( GetContext().Get(), data, sizeInBytes, m_SupportsConstantBufferNoOverwrite );
        PerObjectMaterialInfoPooledBuffer->BindPS( slot, allocation );
        return;
    }

    if ( !m_FallbackMaterialCB ) {
        m_FallbackMaterialCB = std::make_unique<D3D11ConstantBuffer>( static_cast<int>( sizeInBytes ), nullptr );
    }
    if ( m_FallbackMaterialCB ) {
        m_FallbackMaterialCB->UpdateBuffer( data, sizeInBytes );
        m_FallbackMaterialCB->BindToPixelShader( static_cast<int>( slot ) );
    }
}

D3D11GraphicsEngine::D3D11GraphicsEngine() :
    DebugPointlight(nullptr),
    m_LastFrameLimit(0),
    RenderingStage(DES_MAIN),
    InverseUnitSphereMesh(nullptr),
    QuadVertexBuffer(nullptr),
    QuadIndexBuffer(nullptr),
    CachedRefreshRate{0, 0},
    frameLatencyWaitableObject(nullptr),
    m_ConfiguredMaximumFrameLatency(0),
    SaveScreenshotNextFrame(false),
    m_flipWithTearing(false),
    m_swapchainflip(false),
    m_lowlatency(false),
    m_HDR(false),
    m_isWindowActive(false),
    m_FrameNeedsJitter(false),
    m_previousResolutionScalePercent(-1),
    m_resizeInProgress(false)
{
    Effects = std::make_unique<D3D11Effect>();
    TemporalState = std::make_unique<D3D11TemporalState>();
    LineRenderer = std::make_unique<D3D11LineRenderer>();

    m_FrameLimiter = std::make_unique<FpsLimiter>();
    m_PausedFrameLimiter = std::make_unique<FpsLimiter>();

    // Initialize previous view-proj matrix to identity for motion vectors
    XMStoreFloat4x4(&m_PrevViewProjMatrix, XMMatrixIdentity());

    // Match the resolution with the current desktop resolution
    Resolution = m_scaledResolution =
        Engine::GAPI->GetRendererState().RendererSettings.LoadedResolution;
    m_swapchainResolution = Resolution;
    unionCurrentCustomFontMultiplier = 1.0;
}

D3D11GraphicsEngine::~D3D11GraphicsEngine() {
    m_DynamicCBPoolReady = false;
    // Release pointlight handles before their PFX and shadow owners.
    if ( Engine::GAPI ) {
        Engine::GAPI->ReleasePointlightResources();
    }

    // Release post-processing and its vendor contexts before D3D device teardown.
    PfxRenderer.reset();
    // ShadowMaps owns the tiled cube arrays and keeps device/context references.
    // Destroy it while the D3D device is still valid, especially before the AMD
    // path detaches and explicitly destroys that device below.
    ShadowMaps.reset();
    // Release effects and GPU render-target pools while the device is still alive
    // (before ReportLiveDeviceObjects and AMD AGS Device.Detach()).
    Effects.reset();
    DynamicSkyCubemap.reset();
    DynamicWorldCubemap.reset();
    PendingWorldCubemap.reset();
    DynamicWorldDepthBuffer.reset();
    m_FootprintTrackMaps[0].reset();
    m_FootprintTrackMaps[1].reset();
    m_FootprintMaxBlendState.Reset();
    ReflectionCube.Reset();
    GothicDepthBufferStateInfo::DeleteCachedObjects();
    GothicBlendStateInfo::DeleteCachedObjects();
    GothicRasterizerStateInfo::DeleteCachedObjects();
    m_DecalReactiveBlendStates.clear();
    DynamicConstantBufferPool.reset();
    PerObjectMaterialInfoPooledBuffer.reset();

    SAFE_DELETE( InverseUnitSphereMesh );

    SAFE_DELETE( QuadVertexBuffer );

    if ( frameLatencyWaitableObject ) {
        CloseHandle( frameLatencyWaitableObject );
        frameLatencyWaitableObject = nullptr;
    }
    SAFE_DELETE( QuadIndexBuffer );

    ID3D11Debug* d3dDebug = nullptr;
    if ( Device ) {
        Device->QueryInterface( __uuidof(ID3D11Debug), reinterpret_cast<void**>(&d3dDebug) );
    }

    if ( d3dDebug ) {
        d3dDebug->ReportLiveDeviceObjects( D3D11_RLDO_DETAIL );
        d3dDebug->Release();
    }

    // Delete Vendor-Specific stuff here
    nvapiDevice.reset();
    igdextDevice.reset();
    if ( agsDevice ) {
        // Amd likes to be special :)
        agsDevice->DestroyD3D11Device( Device.Detach(), Context.Detach() );
        agsDevice.reset();
    }

    // Hooks may still run during GothicAPI teardown.
    if ( Engine::GraphicsEngine == this ) {
        Engine::GraphicsEngine = nullptr;
    }

}

ID3D11ShaderResourceView* D3D11GraphicsEngine::GetWindowGlassReplacementSRV() {
    // Loading screens and the main menu can reach this before the world cache exists.
    if ( !IsCityWindowFeatureReady() ) {
        return nullptr;
    }

    if ( WindowGlassReplacementTexture ) {
        return WindowGlassReplacementTexture->GetShaderResourceView().Get();
    }

    const std::filesystem::path replacementPath = std::filesystem::absolute(
        R"(system\Remaster\Textures\City_Window.dds)" );
    if ( !Toolbox::FileExists( replacementPath.string() ) ) {
        static bool reportedMissing = false;
        if ( !reportedMissing ) {
            reportedMissing = true;
            LogWarn() << "Window glass replacement is missing: " << replacementPath.string();
        }
        return nullptr;
    }

    auto replacement = std::make_unique<D3D11Texture>();
    if ( XR_SUCCESS != replacement->Init( replacementPath.string() ) ) {
        LogWarn() << "Failed to load window glass replacement: " << replacementPath.string();
        return nullptr;
    }

    WindowGlassReplacementTexture = std::move( replacement );
    LogInfo() << "Loaded VOB-scoped window glass replacement: " << replacementPath.string();
    return WindowGlassReplacementTexture->GetShaderResourceView().Get();
}

void D3D11GraphicsEngine::EnsureFrameVobVisibilityCollected() {
    auto& cache = m_FrameGeometryCache;
    if ( cache.vobVisibilityCollected )
        return;

    cache.visibleWindowVobs.clear();
    const auto& renderSettings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( !renderSettings.DrawVOBs && !renderSettings.EnableDynamicLighting )
        return;

    const WorldInfo* loadedWorld = Engine::GAPI->GetLoadedWorldInfo();
    if ( !loadedWorld || !loadedWorld->BspTree
        || !Engine::GAPI->IsWorldRenderCacheReady() ) {
        // Wait until the world cache is published.
        return;
    }

    cache.vobVisibilityCollected = true;

    const uint64_t worldGeneration = Engine::GAPI->GetCityWindowConfigurationGeneration();
    if ( m_CollectedVobWorldGeneration != worldGeneration ) {
        // Camera lists contain raw VOB pointers and must be rebuilt after a reconfiguration.
        m_CollectedCameraVobs.clear();
        m_CollectedCameraMobs.clear();
        m_CollectedVobWorldGeneration = worldGeneration;
    }

    if ( !renderSettings.FixViewFrustum || m_CollectedCameraVobs.empty() ) {
        m_FrameLights.clear();
        ZoneScopedN( "D3D11GraphicsEngine::EnsureFrameVobVisibilityCollected" );
        Engine::GAPI->CollectVisibleVobs( m_CollectedCameraVobs, m_FrameLights,
            m_CollectedCameraMobs, EGothicCullFlags::CullAll,
            EBspTreeCollectFlags::COLLECT_ALL_MUTATE );
    }
    cache.cachedMobs = m_CollectedCameraMobs;

    if ( renderSettings.DrawVOBs ) {
        cache.visibleWindowVobs.reserve( std::min(
            m_CollectedCameraVobs.size(), WindowCutoutVolumeCache.size() ) );
        for ( VobInfo* vobInfo : m_CollectedCameraVobs ) {
            if ( vobInfo && vobInfo->CityWindowValidationInitialized )
                cache.visibleWindowVobs.push_back( vobInfo );
        }
        std::sort( cache.visibleWindowVobs.begin(), cache.visibleWindowVobs.end(),
            std::less<VobInfo*>{} );
    }
}

void D3D11GraphicsEngine::RebuildWindowCutoutVolumeCache() {
    // Gothic mods occasionally contain invalid or enormously padded visual
    // bounding boxes. Never allow one of those to turn into a world-sized
    // pixel-shader discard volume.
    constexpr float MinWindowExtent = 0.05f;
    constexpr float MaxWindowExtent = 500.0f;
    constexpr float MaxWindowDepthExtent = 150.0f;
    constexpr float WallReachPadding = 100.0f;

    WindowCutoutVolumeCache.clear();
    WindowCutoutVolumeCache.reserve( 64 );
    for ( const auto& [visual, registeredVobs] : Engine::GAPI->GetVobsByVisual() ) {
        (void)visual;
        for ( BaseVobInfo* baseVob : registeredVobs ) {
            auto* vobInfo = dynamic_cast<VobInfo*>( baseVob );
            auto* visualInfo = vobInfo
                ? dynamic_cast<MeshVisualInfo*>( vobInfo->VisualInfo )
                : nullptr;
            if ( !vobInfo || !vobInfo->Vob || !vobInfo->VobSection || !visualInfo
                || !IsWindowGlassVisual( visualInfo->VisualName ) ) {
                continue;
            }

            // These four window VOB types are static world geometry. Cache
            // their transformed glass OBB once per world; final visibility and
            // camera-distance decisions remain dynamic below.
            const XMMATRIX world = XMMatrixTranspose( vobInfo->Vob->GetWorldMatrixXM() );
            XMVECTOR localMin;
            XMVECTOR localMax;
            if ( !GetWindowGlassLocalBounds( visualInfo, localMin, localMax ) ) {
                continue;
            }
            const XMVECTOR localCenter = (localMin + localMax) * 0.5f;
            const XMVECTOR localExtents = (localMax - localMin) * 0.5f;

            XMVECTOR axisXScaled = XMVector3TransformNormal( XMVectorSet( 1, 0, 0, 0 ), world );
            XMVECTOR axisYScaled = XMVector3TransformNormal( XMVectorSet( 0, 1, 0, 0 ), world );
            XMVECTOR axisZScaled = XMVector3TransformNormal( XMVectorSet( 0, 0, 1, 0 ), world );
            const float scaleX = XMVectorGetX( XMVector3Length( axisXScaled ) );
            const float scaleY = XMVectorGetX( XMVector3Length( axisYScaled ) );
            const float scaleZ = XMVectorGetX( XMVector3Length( axisZScaled ) );
            if ( scaleX <= 0.0001f || scaleY <= 0.0001f || scaleZ <= 0.0001f ) {
                continue;
            }

            const XMVECTOR axisX = XMVector3Normalize( axisXScaled );
            const XMVECTOR axisY = XMVector3Normalize( axisYScaled );
            const XMVECTOR axisZ = XMVector3Normalize( axisZScaled );
            float extents[3] = {
                XMVectorGetX( localExtents ) * scaleX,
                XMVectorGetY( localExtents ) * scaleY,
                XMVectorGetZ( localExtents ) * scaleZ,
            };
            const size_t thinAxis = extents[0] <= extents[1]
                ? (extents[0] <= extents[2] ? 0u : 2u)
                : (extents[1] <= extents[2] ? 1u : 2u);
            const XMVECTOR center = XMVector3TransformCoord( localCenter, world );
            XMFLOAT3 centerValues;
            XMStoreFloat3( &centerValues, center );
            if ( !std::isfinite( centerValues.x ) || !std::isfinite( centerValues.y )
                || !std::isfinite( centerValues.z )
                || !std::isfinite( extents[0] ) || !std::isfinite( extents[1] )
                || !std::isfinite( extents[2] )
                || extents[0] < 0.0f || extents[1] < 0.0f || extents[2] < 0.0f
                || extents[0] > MaxWindowExtent || extents[1] > MaxWindowExtent
                || extents[2] > MaxWindowExtent ) {
                continue;
            }
            for ( size_t axis = 0; axis < 3; ++axis ) {
                if ( axis != thinAxis && extents[axis] < MinWindowExtent ) {
                    extents[axis] = 0.0f;
                }
            }
            if ( extents[(thinAxis + 1) % 3] == 0.0f
                || extents[(thinAxis + 2) % 3] == 0.0f
                || extents[thinAxis] > MaxWindowDepthExtent ) {
                continue;
            }
            extents[thinAxis] += WallReachPadding;

            WindowCutoutVolume volume = {};
            XMStoreFloat4( &volume.CenterExtentX, XMVectorSetW( center, extents[0] ) );
            XMStoreFloat4( &volume.AxisXExtentY, XMVectorSetW( axisX, extents[1] ) );
            XMStoreFloat4( &volume.AxisYExtentZ, XMVectorSetW( axisY, extents[2] ) );
            XMStoreFloat4( &volume.AxisZPadding, axisZ );
            WindowCutoutVolumeCache.push_back( { vobInfo, volume, static_cast<uint32_t>(thinAxis) } );
        }
    }
}

unsigned int D3D11GraphicsEngine::UpdateAndBindWindowCutouts( bool daylightPass ) {
    constexpr size_t MaxWindowCutouts = 32;
    constexpr float MaxWindowDistance = 12000.0f;

    // Loading and menu frames may render after Gothic has published a BSP
    // pointer but before BuildBspVobMapCache has completed. Never inspect or
    // retain window VOB pointers during that interval.
    if ( !Engine::GAPI || !Engine::GAPI->IsWorldRenderCacheReady() ) {
        UnbindWindowCutouts();
        return 0;
    }

    const uint64_t windowGeneration = Engine::GAPI->GetCityWindowConfigurationGeneration();
    if ( WindowCutoutCacheGeneration != windowGeneration ) {
        RebuildWindowCutoutVolumeCache();
        WindowCutoutCacheGeneration = windowGeneration;
    }
    if ( !daylightPass && !WindowCutoutVolumeCache.empty() )
        EnsureFrameVobVisibilityCollected();

    struct Candidate {
        float DistanceSq;
        WindowCutoutVolume Volume;
    };
    static thread_local std::vector<Candidate> candidates;
    candidates.clear();
    candidates.reserve( std::min( WindowCutoutVolumeCache.size(), MaxWindowCutouts + 1 ) );
    const XMVECTOR cameraPosition = Engine::GAPI->GetCameraPositionXM();
    XMVECTOR distanceOrigin = cameraPosition;
    if ( daylightPass && Engine::GAPI->GetCameraReplacementPtr() ) {
        oCGame* game = oCGame::GetGame();
        if ( zCVob* camVob = game ? game->_zCSession_camVob : nullptr ) {
            distanceOrigin = camVob->GetPositionWorldXM();
        }
    }

    for ( const CachedWindowCutoutVolume& cached : WindowCutoutVolumeCache ) {
        VobInfo* vobInfo = cached.Vob;
        if ( !vobInfo || !vobInfo->Vob
            || !vobInfo->Vob->GetShowVisual()
            || (vobInfo->CityWindowValidationInitialized
                && !vobInfo->CityWindowTransparencyValid) ) {
            continue;
        }
        auto* visualInfo = dynamic_cast<MeshVisualInfo*>(vobInfo->VisualInfo);
        if ( daylightPass && visualInfo && IsIndoorWindowVisual( visualInfo->VisualName ) ) {
            continue;
        }

        if ( !daylightPass && !std::binary_search(
            m_FrameGeometryCache.visibleWindowVobs.begin(),
            m_FrameGeometryCache.visibleWindowVobs.end(), vobInfo,
            std::less<VobInfo*>{} ) ) {
            continue;
        }

        // The pane itself deliberately remains visible up to ten degrees into
        // its back side. Its world cutout must not share that tolerance: as
        // soon as the camera crosses the pane plane, stop removing world
        // geometry behind it. The unnormalised dot product is sufficient for
        // this exact 0-degree test and adds no square root per window.
        if ( vobInfo->CityWindowFacingInitialized ) {
            const XMVECTOR toCamera = cameraPosition
                - XMLoadFloat3( &vobInfo->CityWindowCenter );
            const float cutoutFacing = XMVectorGetX( XMVector3Dot(
                toCamera, XMLoadFloat3( &vobInfo->CityWindowFrontNormal ) ) );
            if ( cutoutFacing < 0.0f ) {
                continue;
            }
        }

        const XMVECTOR worldPosition = vobInfo->Vob->GetPositionWorldXM();
        const float distanceSq = XMVectorGetX( XMVector3LengthSq( worldPosition - distanceOrigin ) );
        if ( distanceSq > MaxWindowDistance * MaxWindowDistance ) {
            continue;
        }
        candidates.push_back( { distanceSq, cached.Volume } );
    }

    if ( candidates.size() > MaxWindowCutouts ) {
        std::nth_element( candidates.begin(), candidates.begin() + MaxWindowCutouts, candidates.end(),
            []( const Candidate& a, const Candidate& b ) { return a.DistanceSq < b.DistanceSq; } );
        candidates.resize( MaxWindowCutouts );
    }

    WindowCutoutConstants constants = {};
    XMStoreFloat4x4( &constants.InvView, XMMatrixInverse( nullptr,
        XMLoadFloat4x4( &Engine::GAPI->GetRendererState().TransformState.TransformView ) ) );
    constants.Count = static_cast<unsigned int>(candidates.size());
    for ( size_t i = 0; i < candidates.size(); ++i ) {
        constants.Volumes[i] = candidates[i].Volume;
    }

    constexpr unsigned int TileCountX = 16;
    constexpr unsigned int TileCountY = 9;
    constants.TileCountX = TileCountX;
    constants.TileCountY = TileCountY;
    UINT viewportCount = 1;
    D3D11_VIEWPORT viewport = {};
    GetContext()->RSGetViewports( &viewportCount, &viewport );
    uint32_t* tileMasks = reinterpret_cast<uint32_t*>( constants.TileMasks );
    auto addToAllTiles = [&]( uint32_t bit ) {
        for ( unsigned int tile = 0; tile < TileCountX * TileCountY; ++tile ) {
            tileMasks[tile] |= bit;
        }
    };

    if ( viewportCount == 1 && viewport.Width > 0.0f && viewport.Height > 0.0f ) {
        constants.PixelToTile = XMFLOAT2( TileCountX / viewport.Width, TileCountY / viewport.Height );
        constants.TileOrigin = XMFLOAT2( viewport.TopLeftX, viewport.TopLeftY );
        const XMMATRIX view = XMMatrixTranspose( XMLoadFloat4x4(
            &Engine::GAPI->GetRendererState().TransformState.TransformView ) );
        const XMMATRIX projection = XMMatrixTranspose(
            XMLoadFloat4x4( &Engine::GAPI->GetProjectionMatrix() ) );
        const XMMATRIX identity = XMMatrixIdentity();

        for ( size_t i = 0; i < candidates.size(); ++i ) {
            const WindowCutoutVolume& volume = candidates[i].Volume;
            const XMVECTOR center = XMLoadFloat4( &volume.CenterExtentX );
            const XMVECTOR axes[3] = {
                XMLoadFloat4( &volume.AxisXExtentY ),
                XMLoadFloat4( &volume.AxisYExtentZ ),
                XMLoadFloat4( &volume.AxisZPadding ),
            };
            const float extents[3] = {
                volume.CenterExtentX.w,
                volume.AxisXExtentY.w,
                volume.AxisYExtentZ.w,
            };
            float minX = FLT_MAX;
            float minY = FLT_MAX;
            float maxX = -FLT_MAX;
            float maxY = -FLT_MAX;
            bool useAllTiles = false;
            for ( int x = -1; x <= 1; x += 2 ) {
                for ( int y = -1; y <= 1; y += 2 ) {
                    for ( int z = -1; z <= 1; z += 2 ) {
                        XMVECTOR corner = center
                            + axes[0] * (extents[0] * static_cast<float>(x))
                            + axes[1] * (extents[1] * static_cast<float>(y))
                            + axes[2] * (extents[2] * static_cast<float>(z));
                        XMFLOAT3 projected;
                        XMStoreFloat3( &projected, XMVector3Project( corner,
                            viewport.TopLeftX, viewport.TopLeftY, viewport.Width, viewport.Height,
                            viewport.MinDepth, viewport.MaxDepth, projection, view, identity ) );
                        if ( !std::isfinite( projected.x ) || !std::isfinite( projected.y )
                            || !std::isfinite( projected.z ) || projected.z <= 0.0f ) {
                            useAllTiles = true;
                            continue;
                        }
                        minX = std::min( minX, projected.x );
                        minY = std::min( minY, projected.y );
                        maxX = std::max( maxX, projected.x );
                        maxY = std::max( maxY, projected.y );
                    }
                }
            }

            const uint32_t bit = 1u << static_cast<uint32_t>(i);
            if ( useAllTiles || minX > maxX || minY > maxY ) {
                addToAllTiles( bit );
                continue;
            }
            int minTileX = static_cast<int>(std::floor(
                (minX - viewport.TopLeftX) * TileCountX / viewport.Width)) - 1;
            int minTileY = static_cast<int>(std::floor(
                (minY - viewport.TopLeftY) * TileCountY / viewport.Height)) - 1;
            int maxTileX = static_cast<int>(std::floor(
                (maxX - viewport.TopLeftX) * TileCountX / viewport.Width)) + 1;
            int maxTileY = static_cast<int>(std::floor(
                (maxY - viewport.TopLeftY) * TileCountY / viewport.Height)) + 1;
            minTileX = std::clamp( minTileX, 0, static_cast<int>(TileCountX) - 1 );
            minTileY = std::clamp( minTileY, 0, static_cast<int>(TileCountY) - 1 );
            maxTileX = std::clamp( maxTileX, 0, static_cast<int>(TileCountX) - 1 );
            maxTileY = std::clamp( maxTileY, 0, static_cast<int>(TileCountY) - 1 );
            for ( int tileY = minTileY; tileY <= maxTileY; ++tileY ) {
                for ( int tileX = minTileX; tileX <= maxTileX; ++tileX ) {
                    tileMasks[tileY * TileCountX + tileX] |= bit;
                }
            }
        }
    } else {
        for ( size_t i = 0; i < candidates.size(); ++i ) {
            addToAllTiles( 1u << static_cast<uint32_t>(i) );
        }
        constants.PixelToTile = XMFLOAT2( 0.0f, 0.0f );
    }

    if ( !WindowCutoutConstantsBuffer ) {
        WindowCutoutConstantsBuffer = std::make_unique<D3D11ConstantBuffer>( sizeof( constants ), &constants );
    } else {
        WindowCutoutConstantsBuffer->UpdateBuffer( &constants );
    }
    WindowCutoutConstantsBuffer->BindToPixelShader( 6 );
    return constants.Count;
}

void D3D11GraphicsEngine::UnbindWindowCutouts() {
    WindowCutoutConstants constants = {};
    constants.TileCountX = 1;
    constants.TileCountY = 1;
    if ( WindowCutoutConstantsBuffer ) {
        WindowCutoutConstantsBuffer->UpdateBuffer( &constants )->BindToPixelShader( 6 );
    }
}

void D3D11GraphicsEngine::DrawWindowReveals() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context || !ShaderManager
        || !Engine::GAPI->IsWorldRenderCacheReady()
        || !Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh
        || !IsCityWindowFeatureReady() ) {
        return;
    }

    const uint64_t windowGeneration = Engine::GAPI->GetCityWindowConfigurationGeneration();
    if ( WindowCutoutCacheGeneration != windowGeneration ) {
        RebuildWindowCutoutVolumeCache();
        WindowCutoutCacheGeneration = windowGeneration;
    }
    if ( WindowCutoutVolumeCache.empty() ) {
        return;
    }

    EnsureFrameVobVisibilityCollected();
    if ( m_FrameGeometryCache.visibleWindowVobs.empty() ) {
        return;
    }

    if ( !WindowRevealTexture && !WindowRevealTextureAttempted ) {
        WindowRevealTextureAttempted = true;
        const std::filesystem::path revealPath = std::filesystem::absolute(
            R"(system\Remaster\Textures\City_Wood.dds)" );
        if ( Toolbox::FileExists( revealPath.string() ) ) {
            auto tex = std::make_unique<D3D11Texture>();
            if ( XR_SUCCESS == tex->Init( revealPath.string() ) ) {
                WindowRevealTexture = std::move( tex );
            } else {
                LogWarn() << "Failed to load window reveal texture: " << revealPath.string();
            }
        } else {
            LogWarn() << "Window reveal texture is missing: " << revealPath.string();
        }
    }
    if ( !WindowRevealTexture ) {
        return;
    }

    constexpr size_t MaxWindowReveals = 32;
    constexpr float MaxWindowDistanceSq = 12000.0f * 12000.0f;
    constexpr float RevealStartDepth = 1.5f;
    constexpr float RevealDepthLength = 28.0f;
    constexpr float RevealUEnd = 0.30f;
    constexpr float TextureWorldScale = 100.0f;

    struct RevealCandidate {
        float DistanceSq;
        const CachedWindowCutoutVolume* Cached;
    };
    static thread_local std::vector<RevealCandidate> candidates;
    candidates.clear();

    const XMVECTOR cameraPosition = Engine::GAPI->GetCameraPositionXM();
    for ( const CachedWindowCutoutVolume& cached : WindowCutoutVolumeCache ) {
        VobInfo* vobInfo = cached.Vob;
        if ( !vobInfo || !vobInfo->Vob || !vobInfo->Vob->GetShowVisual()
            || (vobInfo->CityWindowValidationInitialized && !vobInfo->CityWindowTransparencyValid) ) {
            continue;
        }
        if ( !std::binary_search(
            m_FrameGeometryCache.visibleWindowVobs.begin(),
            m_FrameGeometryCache.visibleWindowVobs.end(),
            vobInfo,
            std::less<VobInfo*>{} ) ) {
            continue;
        }
        if ( vobInfo->CityWindowFacingInitialized ) {
            const XMVECTOR toCamera = cameraPosition - XMLoadFloat3( &vobInfo->CityWindowCenter );
            const float facing = XMVectorGetX( XMVector3Dot( toCamera, XMLoadFloat3( &vobInfo->CityWindowFrontNormal ) ) );
            if ( facing < 0.0f ) {
                continue;
            }
        }
        const XMVECTOR center = XMVectorSetW( XMLoadFloat4( &cached.Volume.CenterExtentX ), 0.0f );
        const float distSq = XMVectorGetX( XMVector3LengthSq( center - cameraPosition ) );
        if ( distSq <= MaxWindowDistanceSq ) {
            candidates.push_back( { distSq, &cached } );
        }
    }

    if ( candidates.empty() ) {
        return;
    }
    if ( candidates.size() > MaxWindowReveals ) {
        std::partial_sort( candidates.begin(), candidates.begin() + MaxWindowReveals, candidates.end(),
            []( const RevealCandidate& a, const RevealCandidate& b ) { return a.DistanceSq < b.DistanceSq; } );
        candidates.resize( MaxWindowReveals );
    }

    static thread_local std::vector<ExVertexStruct> vertices;
    vertices.clear();
    vertices.reserve( candidates.size() * 24 );

    auto emitQuad = [&]( const XMVECTOR& p00, const XMVECTOR& p10, const XMVECTOR& p11, const XMVECTOR& p01,
        const float2& uv00, const float2& uv10, const float2& uv11, const float2& uv01,
        const XMVECTOR& inwardNormal, DWORD frontColor, DWORD backColor ) {
        XMFLOAT3 n{};
        XMStoreFloat3( &n, inwardNormal );
        auto makeVert = [&]( const XMVECTOR& p, const float2& uv, DWORD col ) {
            ExVertexStruct v{};
            XMStoreFloat3( reinterpret_cast<XMFLOAT3*>(&v.Position), p );
            v.Normal = float3( n.x, n.y, n.z );
            v.TexCoord = uv;
            v.TexCoord2 = float2( 0.0f, 0.0f );
            v.Color = col;
            return v;
        };

        const XMVECTOR triNormal = XMVector3Cross( p10 - p00, p11 - p00 );
        const bool flipWinding = XMVectorGetX( XMVector3Dot( triNormal, inwardNormal ) ) < 0.0f;

        const ExVertexStruct v00 = makeVert( p00, uv00, frontColor );
        const ExVertexStruct v10 = makeVert( p10, uv10, frontColor );
        const ExVertexStruct v11 = makeVert( p11, uv11, backColor );
        const ExVertexStruct v01 = makeVert( p01, uv01, backColor );

        if ( !flipWinding ) {
            vertices.push_back( v00 ); vertices.push_back( v10 ); vertices.push_back( v11 );
            vertices.push_back( v00 ); vertices.push_back( v11 ); vertices.push_back( v01 );
        } else {
            vertices.push_back( v00 ); vertices.push_back( v11 ); vertices.push_back( v10 );
            vertices.push_back( v00 ); vertices.push_back( v01 ); vertices.push_back( v11 );
        }
    };

    const XMVECTOR worldUp = XMVectorSet( 0.0f, 1.0f, 0.0f, 0.0f );
    for ( const RevealCandidate& rc : candidates ) {
        const WindowCutoutVolume& vol = rc.Cached->Volume;
        const uint32_t thinAxis = rc.Cached->ThinAxis % 3u;
        const uint32_t uIdx = (thinAxis + 1u) % 3u;
        const uint32_t vIdx = (thinAxis + 2u) % 3u;

        const XMVECTOR axes[3] = {
            XMVectorSetW( XMLoadFloat4( &vol.AxisXExtentY ), 0.0f ),
            XMVectorSetW( XMLoadFloat4( &vol.AxisYExtentZ ), 0.0f ),
            XMVectorSetW( XMLoadFloat4( &vol.AxisZPadding ), 0.0f ),
        };
        const float exts[3] = { vol.CenterExtentX.w, vol.AxisXExtentY.w, vol.AxisYExtentZ.w };
        const XMVECTOR center = XMVectorSetW( XMLoadFloat4( &vol.CenterExtentX ), 0.0f );

        // Pick horizontal and vertical opening axes so wood grain runs along each board.
        const bool uIsVert = std::abs( XMVectorGetX( XMVector3Dot( axes[uIdx], worldUp ) ) )
            > std::abs( XMVectorGetX( XMVector3Dot( axes[vIdx], worldUp ) ) );
        const uint32_t horizIdx = uIsVert ? vIdx : uIdx;
        const uint32_t vertIdx = uIsVert ? uIdx : vIdx;

        const XMVECTOR horizAxis = axes[horizIdx];
        XMVECTOR vertAxis = axes[vertIdx];
        if ( XMVectorGetY( vertAxis ) < 0.0f ) {
            vertAxis = -vertAxis;
        }
        const float halfW = exts[horizIdx];
        const float halfH = exts[vertIdx];
        if ( halfW <= 0.5f || halfH <= 0.5f ) {
            continue;
        }

        // Reveal always extends behind the glass plane (away from the camera).
        XMVECTOR depthDir = axes[thinAxis];
        if ( XMVectorGetX( XMVector3Dot( depthDir, cameraPosition - center ) ) > 0.0f ) {
            depthDir = -depthDir;
        }

        const XMVECTOR frontOffset = depthDir * RevealStartDepth;
        const XMVECTOR backOffset = depthDir * (RevealStartDepth + RevealDepthLength);
        const XMVECTOR hw = horizAxis * halfW;
        const XMVECTOR hh = vertAxis * halfH;

        const float vHoriz = (2.0f * halfW) / TextureWorldScale;
        const float vVert = (2.0f * halfH) / TextureWorldScale;
        constexpr DWORD FrontColor = 0xFFE6E6E6;
        constexpr DWORD BackColor = 0xFF8C8C8C;

        // Top plank (vertical grain in City_Wood.dds mapped along plank length V)
        emitQuad(
            center - hw + hh + frontOffset, center + hw + hh + frontOffset,
            center + hw + hh + backOffset,  center - hw + hh + backOffset,
            float2( 0.0f, 0.0f ), float2( 0.0f, vHoriz ), float2( RevealUEnd, vHoriz ), float2( RevealUEnd, 0.0f ),
            -vertAxis, FrontColor, BackColor );
        // Bottom plank (vertical grain in City_Wood.dds mapped along plank length V)
        emitQuad(
            center - hw - hh + frontOffset, center + hw - hh + frontOffset,
            center + hw - hh + backOffset,  center - hw - hh + backOffset,
            float2( 0.0f, 0.0f ), float2( 0.0f, vHoriz ), float2( RevealUEnd, vHoriz ), float2( RevealUEnd, 0.0f ),
            vertAxis, FrontColor, BackColor );
        // Left post (vertical grain in City_Wood.dds mapped along post height V)
        emitQuad(
            center - hw - hh + frontOffset, center - hw + hh + frontOffset,
            center - hw + hh + backOffset,  center - hw - hh + backOffset,
            float2( 0.0f, 0.0f ), float2( 0.0f, vVert ), float2( RevealUEnd, vVert ), float2( RevealUEnd, 0.0f ),
            horizAxis, FrontColor, BackColor );
        // Right post (vertical grain in City_Wood.dds mapped along post height V)
        emitQuad(
            center + hw - hh + frontOffset, center + hw + hh + frontOffset,
            center + hw + hh + backOffset,  center + hw - hh + backOffset,
            float2( 0.0f, 0.0f ), float2( 0.0f, vVert ), float2( RevealUEnd, vVert ), float2( RevealUEnd, 0.0f ),
            -horizAxis, FrontColor, BackColor );
    }

    if ( vertices.empty() ) {
        return;
    }

    const UINT vertexCount = static_cast<UINT>(vertices.size());
    if ( !WindowRevealVertexBuffer || WindowRevealVertexCapacity < vertexCount ) {
        WindowRevealVertexBuffer.Reset();
        WindowRevealVertexCapacity = std::max<UINT>( vertexCount, 32u * 24u );
        D3D11_BUFFER_DESC desc = {};
        desc.ByteWidth = WindowRevealVertexCapacity * sizeof( ExVertexStruct );
        desc.Usage = D3D11_USAGE_DYNAMIC;
        desc.BindFlags = D3D11_BIND_VERTEX_BUFFER;
        desc.CPUAccessFlags = D3D11_CPU_ACCESS_WRITE;
        if ( FAILED( Device->CreateBuffer( &desc, nullptr, WindowRevealVertexBuffer.ReleaseAndGetAddressOf() ) ) ) {
            WindowRevealVertexCapacity = 0;
            return;
        }
    }

    D3D11_MAPPED_SUBRESOURCE mapped = {};
    if ( FAILED( Context->Map( WindowRevealVertexBuffer.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &mapped ) ) ) {
        return;
    }
    std::memcpy( mapped.pData, vertices.data(), vertexCount * sizeof( ExVertexStruct ) );
    Context->Unmap( WindowRevealVertexBuffer.Get(), 0 );

    UnbindWindowCutouts();
    auto& rs = Engine::GAPI->GetRendererState();
    XMStoreFloat4x4( &rs.TransformState.TransformWorld, XMMatrixIdentity() );
    rs.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
    rs.RasterizerState.SetDirty();
    rs.DepthState.DepthBufferEnabled = true;
    rs.DepthState.DepthWriteEnabled = true;
    rs.DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_GREATER_EQUAL;
    rs.DepthState.SetDirty();
    rs.BlendState.BlendEnabled = false;
    rs.BlendState.SetDirty();

    SetActiveVertexShader( VShaderID::VS_Ex );
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();
    SetupVS_ExPerInstanceConstantBuffer();

    SetActivePixelShader( PShaderID::PS_Diffuse );
    if ( ActivePS ) {
        ActivePS->Apply();
    }
    MaterialInfo::Buffer materialBuffer{};
    materialBuffer.SpecularIntensity = 0.05f;
    materialBuffer.SpecularPower = 20.0f;
    materialBuffer.Color = float4( 1.0f, 1.0f, 1.0f, 0.0f );
    BindPerObjectMaterialCB( 2, &materialBuffer, sizeof( materialBuffer ) );

    ID3D11ShaderResourceView* srvs[3] = {
        WindowRevealTexture->GetShaderResourceView().Get(),
        nullptr,
        nullptr
    };
    ID3D11ShaderResourceView* nullDispSrv = nullptr;
    Context->PSSetShaderResources( 0, 3, srvs );
    Context->PSSetShaderResources( 13, 1, &nullDispSrv );

    UpdateRenderStates();
    UINT stride = sizeof( ExVertexStruct );
    UINT offset = 0;
    Context->IASetVertexBuffers( 0, 1, WindowRevealVertexBuffer.GetAddressOf(), &stride, &offset );
    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    Context->Draw( vertexCount, 0 );
}

void __cdecl Stub_DrawMultiIndexedInstancedIndirect(
    ID3D11DeviceContext* context, unsigned int drawCount, ID3D11Buffer* buffer,
    unsigned int alignedByteOffsetForArgs, unsigned int alignedByteStrideForArgs ) {
    for ( unsigned int i = 0; i < drawCount; ++i ) {
        context->DrawIndexedInstancedIndirect( buffer, alignedByteOffsetForArgs );
        alignedByteOffsetForArgs += alignedByteStrideForArgs;
    }
}

void __cdecl Stub_BeginUAVOverlap( ID3D11DeviceContext* context ) {
    (void)context;
}

void __cdecl Stub_EndUAVOverlap( ID3D11DeviceContext* context ) {
    (void)context;
}

void __cdecl DXVK_DrawMultiIndexedInstancedIndirect(
    ID3D11DeviceContext* context, unsigned int drawCount, ID3D11Buffer* buffer,
    unsigned int alignedByteOffsetForArgs, unsigned int alignedByteStrideForArgs ) {
    ID3D11VkExtContext* DXVKContext;
    if ( SUCCEEDED( context->QueryInterface( __uuidof(ID3D11VkExtContext), reinterpret_cast<void**>(&DXVKContext) ) ) ) {
        DXVKContext->MultiDrawIndexedIndirect( drawCount, buffer, alignedByteOffsetForArgs, alignedByteStrideForArgs );
        DXVKContext->Release();
    }
}

void __cdecl DXVK_BeginUAVOverlap( ID3D11DeviceContext* context ) {
    ID3D11VkExtContext* DXVKContext;
    if ( SUCCEEDED( context->QueryInterface( __uuidof(ID3D11VkExtContext), reinterpret_cast<void**>(&DXVKContext) ) ) ) {
        DXVKContext->SetBarrierControl( D3D11_VK_BARRIER_CONTROL_IGNORE_WRITE_AFTER_WRITE );
        DXVKContext->Release();
    }
}

void __cdecl DXVK_EndUAVOverlap( ID3D11DeviceContext* context ) {
    ID3D11VkExtContext* DXVKContext;
    if ( SUCCEEDED( context->QueryInterface( __uuidof(ID3D11VkExtContext), reinterpret_cast<void**>(&DXVKContext) ) ) ) {
        DXVKContext->SetBarrierControl( 0u );
        DXVKContext->Release();
    }
}

void __cdecl IGDEXT_DrawMultiIndexedInstancedIndirect(
    ID3D11DeviceContext* context, unsigned int drawCount, ID3D11Buffer* buffer,
    unsigned int alignedByteOffsetForArgs, unsigned int alignedByteStrideForArgs ) {
    igdextDevice->DrawMultiIndexedInstancedIndirect( context, drawCount, buffer, alignedByteOffsetForArgs, alignedByteStrideForArgs );
}

void __cdecl IGDEXT_BeginUAVOverlap( ID3D11DeviceContext* ) {
    igdextDevice->BeginUAVOverlap();
}

void __cdecl IGDEXT_EndUAVOverlap( ID3D11DeviceContext* ) {
    igdextDevice->EndUAVOverlap();
}

void __cdecl AGS_DrawMultiIndexedInstancedIndirect(
    ID3D11DeviceContext* context, unsigned int drawCount, ID3D11Buffer* buffer,
    unsigned int alignedByteOffsetForArgs, unsigned int alignedByteStrideForArgs ) {
    agsDevice->DrawMultiIndexedInstancedIndirect( context, drawCount, buffer, alignedByteOffsetForArgs, alignedByteStrideForArgs );
}

void __cdecl AGS_BeginUAVOverlap( ID3D11DeviceContext* context ) {
    agsDevice->BeginUAVOverlap( context );
}

void __cdecl AGS_EndUAVOverlap( ID3D11DeviceContext* context ) {
    agsDevice->EndUAVOverlap( context );
}

void D3D11GraphicsEngine::CreateAndBindDefaultSampler() {
    HRESULT hr;

    float scaleRatio = static_cast<float>(GetScaledResolution().x) / static_cast<float>(GetBackbufferResolution().x);
    // Calculate raw bias, but clamp it to a maximum of 0.0f to protect Supersampling
    float mipBias = std::min(0.0f, std::log2(scaleRatio));

    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.MipLODBias = mipBias;
    samplerDesc.MaxAnisotropy = 16;
    samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samplerDesc.BorderColor[0] = 1.0f;
    samplerDesc.BorderColor[1] = 1.0f;
    samplerDesc.BorderColor[2] = 1.0f;
    samplerDesc.BorderColor[3] = 1.0f;
    samplerDesc.MinLOD = -3.402823466e+38F;  // -FLT_MAX
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;   // FLT_MAX

    LE( GetDevice()->CreateSamplerState( &samplerDesc, DefaultSamplerState.GetAddressOf() ) );
    GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
    GetContext()->VSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
    SetDebugName( DefaultSamplerState.Get(), "DefaultSamplerState" );
}

/** Called when the game created it's window */
XRESULT D3D11GraphicsEngine::Init() {
    EnsureD3DCompilerLoaded();

    // Load dynamically necessary libraries
    typedef HRESULT( WINAPI* PFN_CREATE_DXGI_FACTORY )(REFIID riid, void** ppFactory);
    typedef HRESULT( WINAPI* PFN_CREATE_DXGI_FACTORY2 )(UINT flags, REFIID riid, void** ppFactory);
    typedef HRESULT( WINAPI* PFN_D3D11_CREATE_DEVICE )(IDXGIAdapter* pAdapter, D3D_DRIVER_TYPE DriverType, HMODULE Software, UINT Flags, CONST D3D_FEATURE_LEVEL* pFeatureLevels, UINT FeatureLevels, UINT SDKVersion, ID3D11Device** ppDevice, D3D_FEATURE_LEVEL* pFeatureLevel, ID3D11DeviceContext** ppImmediateContext);

    HMODULE dxgiHandle = LoadLibraryA( "dxgi.dll" );
    HMODULE d3d11Handle = LoadLibraryA( "d3d11.dll" );
    if ( !dxgiHandle || !d3d11Handle ) {
        LogErrorBox() << "Minimum supported Operating System by GD3D11 is Windows 7 SP1 with Platform Update.";
        exit( 2 );
    }

    PFN_CREATE_DXGI_FACTORY CreateDXGIFactoryFunc = reinterpret_cast<PFN_CREATE_DXGI_FACTORY>( GetProcAddress( dxgiHandle, "CreateDXGIFactory1" ) );
    PFN_CREATE_DXGI_FACTORY2 CreateDXGIFactory2Func = reinterpret_cast<PFN_CREATE_DXGI_FACTORY2>( GetProcAddress( dxgiHandle, "CreateDXGIFactory2") );
    PFN_D3D11_CREATE_DEVICE D3D11CreateDeviceFunc = reinterpret_cast<PFN_D3D11_CREATE_DEVICE>( GetProcAddress( d3d11Handle, "D3D11CreateDevice" ) );
    if ( !D3D11CreateDeviceFunc || ( !CreateDXGIFactory2Func && !CreateDXGIFactoryFunc ) ) {
        LogErrorBox() << "Minimum supported Operating System by GD3D11 is Windows 7 SP1 with Platform Update.";
        exit( 2 );
    }

    HRESULT hr;
    LogInfo() << "Initializing Device...";

    // Create DXGI factory
    UINT factoryFlags = 0;
#ifdef DEBUG_D3D11
    factoryFlags |= DXGI_CREATE_FACTORY_DEBUG;
#endif
    hr = (CreateDXGIFactory2Func ? CreateDXGIFactory2Func( factoryFlags, __uuidof(IDXGIFactory2), reinterpret_cast<void**>( DXGIFactory2.ReleaseAndGetAddressOf() ) )
        : CreateDXGIFactoryFunc( __uuidof(IDXGIFactory2), reinterpret_cast<void**>( DXGIFactory2.ReleaseAndGetAddressOf() ) ));
    if ( FAILED( hr ) ) {
        LogErrorBox() << "CreateDXGIFactory failed with code: " << hr << "!\n"
            "Minimum supported Operating System by GD3D11 is Windows 7 SP1 with Platform Update.";
        exit( 2 );
    }

    bool haveAdapter = false;
    Microsoft::WRL::ComPtr<IDXGIAdapter1> DXGIAdapter1;
    Microsoft::WRL::ComPtr<IDXGIFactory6> DXGIFactory6;
    hr = DXGIFactory2.As( &DXGIFactory6 );
    if ( SUCCEEDED( hr )
        && ((factoryFlags & DXGI_CREATE_FACTORY_DEBUG) == 0) // Breaks when using Graphics debugging (e.g. from Visual Studio)
    ) {
        // Windows 10, version 1803 - only
        UINT adapterIndex = 0;
        while ( DXGIFactory6->EnumAdapterByGpuPreference( adapterIndex++, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE,
            IID_PPV_ARGS( DXGIAdapter1.ReleaseAndGetAddressOf() ) ) != DXGI_ERROR_NOT_FOUND ) {
            DXGI_ADAPTER_DESC1 desc;
            DXGIAdapter1->GetDesc1( &desc );

            if ( desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) {
                // Don't select the Basic Render Driver adapter.
                continue;
            }
            haveAdapter = true;
            break;
        }
    } else {
        // Let's rate devices by their VRAM and vendors and hope we'll get atleast discrete GPU
        std::map<uint64_t, UINT> candidates;
        for ( UINT adapterIndex = 0; DXGIFactory2->EnumAdapters1( adapterIndex, DXGIAdapter1.ReleaseAndGetAddressOf() ) != DXGI_ERROR_NOT_FOUND; ++adapterIndex ) {
            DXGI_ADAPTER_DESC1 desc;
            DXGIAdapter1->GetDesc1( &desc );

            if ( desc.Flags & DXGI_ADAPTER_FLAG_SOFTWARE ) {
                // Don't select the Basic Render Driver adapter.
                continue;
            }

            uint64_t deviceRating = static_cast<uint64_t>(desc.DedicatedVideoMemory);
            if ( desc.VendorId == 0x10DE ) { // Rate NVIDIA GPU's highest
                deviceRating += 0x200000000;
            } else if ( desc.VendorId == 0x1002 ) { // Rate AMD GPU's higher than Intel IGPU
                deviceRating += 0x100000000;
            }
            candidates.emplace( deviceRating, adapterIndex );
        }

        if ( !candidates.empty() ) {
            LE( DXGIFactory2->EnumAdapters1( candidates.rbegin()->second, DXGIAdapter1.ReleaseAndGetAddressOf() ) ); // Get first suitable adapter
            haveAdapter = true;
        }
    }

    if ( !haveAdapter ) {
        LogErrorBox() << "Couldn't find any suitable GPU on your device, so it can't run GD3D11!\n"
            "It has to be at least Featurelevel 10.0 compatible, "
            "which requires at least:\n"
            " *	Nvidia GeForce 8xxx or higher\n"
            " *	AMD Radeon HD 2xxx or higher\n\n"
            "The game will now close.";
        exit( 2 );
    }

    DXGIAdapter1.As( &DXGIAdapter2 );
    // Find out what we are rendering on to write it into the logfile
    DXGI_ADAPTER_DESC2 adpDesc;
    DXGIAdapter2->GetDesc2( &adpDesc );
    std::wstring wDeviceDescription( adpDesc.Description );
    std::string deviceDescription( wDeviceDescription.begin(), wDeviceDescription.end() );
    DeviceDescription = deviceDescription;
    LogInfo() << "Rendering on: " << deviceDescription.c_str();

    bool dxvkAvailable = false;
    IUnknown* dxgiVKInterop = nullptr;
    HRESULT result = DXGIAdapter2->QueryInterface( IID_IDXGIVkInteropAdapter, reinterpret_cast<void**>(&dxgiVKInterop) );
    if ( SUCCEEDED( result ) ) {
        dxvkAvailable = true;
        dxgiVKInterop->Release();
    }

    if ( !dxvkAvailable && Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.EnableDriverExtensions ) {
        if ( adpDesc.VendorId == 0x10DE ) {
            nvapiDevice.reset( new D3D11NVAPI );
            if ( !nvapiDevice->InitNVAPI() ) {
                nvapiDevice.reset();
            } else {
                if ( void* NvAPI_D3D11_MultiDrawIndexedInstancedIndirect = nvapiDevice->GetDrawMultiIndexedInstancedIndirect() ) {
                    DrawMultiIndexedInstancedIndirect = reinterpret_cast<PFN_DRAWMULTIINDEXEDINSTANCEDINDIRECT>(NvAPI_D3D11_MultiDrawIndexedInstancedIndirect);
                }

                void* NvAPI_D3D11_BeginUAVOverlap = nvapiDevice->GetBeginUAVOverlap();
                void* NvAPI_D3D11_EndUAVOverlap = nvapiDevice->GetEndUAVOverlap();
                if ( NvAPI_D3D11_BeginUAVOverlap && NvAPI_D3D11_EndUAVOverlap ) {
                    BeginUAVOverlap = reinterpret_cast<PFN_BEGINUAVOVERLAP>(NvAPI_D3D11_BeginUAVOverlap);
                    EndUAVOverlap = reinterpret_cast<PFN_ENDUAVOVERLAP>(NvAPI_D3D11_EndUAVOverlap);
                }
            }
        } else if ( adpDesc.VendorId == 0x1002 ) {
            agsDevice.reset( new D3D11AGS );
            if ( !agsDevice->InitAGS() ) {
                agsDevice.reset();
            }
            userHaveAMDGPU = true;
        }
    }

    D3D_FEATURE_LEVEL maxFeatureLevel = D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_1;
    D3D_FEATURE_LEVEL featureLevels[] = {
        D3D_FEATURE_LEVEL_12_1,
        D3D_FEATURE_LEVEL_12_0,
        D3D_FEATURE_LEVEL_11_1,
        D3D_FEATURE_LEVEL_11_0,
        D3D_FEATURE_LEVEL_10_1,
        D3D_FEATURE_LEVEL_10_0,
        D3D_FEATURE_LEVEL_9_3,
        D3D_FEATURE_LEVEL_9_2,
        D3D_FEATURE_LEVEL_9_1
    };

    // Create D3D11-Device
    int flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
#ifdef DEBUG_D3D11
    flags |= D3D11_CREATE_DEVICE_DEBUG;
#endif

    Microsoft::WRL::ComPtr<ID3D11Device> Device11;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> Context11;

    const size_t featureLevelCount = sizeof( featureLevels ) / sizeof( &featureLevels[0] );
    if ( agsDevice ) {
        for ( size_t i = 0; i < featureLevelCount; ++i ) {
            hr = agsDevice->CreateD3D11Device( DXGIAdapter2.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, &featureLevels[i], featureLevelCount - i,
                D3D11_SDK_VERSION, Device11.GetAddressOf(), &maxFeatureLevel, Context11.GetAddressOf() );
            if ( SUCCEEDED( hr ) ) {
                break;
            }

            maxFeatureLevel = D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_1;
        }
    } else {
        for ( size_t i = 0; i < featureLevelCount; ++i ) {
            hr = D3D11CreateDeviceFunc( DXGIAdapter2.Get(), D3D_DRIVER_TYPE_UNKNOWN, nullptr, flags, &featureLevels[i], featureLevelCount - i,
                D3D11_SDK_VERSION, Device11.GetAddressOf(), &maxFeatureLevel, Context11.GetAddressOf() );
            if ( SUCCEEDED( hr ) ) {
                break;
            }

            maxFeatureLevel = D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_9_1;
        }
    }

    if ( FAILED( hr ) ) {
        LogErrorBox() << "D3D11CreateDevice failed with code: " << std::hex << hr << "!";
        exit( 2 );
    }

    PrintD3DFeatureLevel( maxFeatureLevel );
    if ( maxFeatureLevel < D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_10_0 ) {
        LogErrorBox() << "Your GPU (" << deviceDescription.c_str()
            << ") does not support Direct3D 11, so it can't run GD3D11!\n"
            "It has to be at least Featurelevel 10.0 compatible, "
            "which requires at least:\n"
            " *	Nvidia GeForce 8xxx or higher\n"
            " *	AMD Radeon HD 2xxx or higher\n\n"
            "The game will now close.";
        exit( 2 );
    }

    if ( dxvkAvailable && Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.EnableDriverExtensions) {
        Microsoft::WRL::ComPtr<ID3D11VkExtDevice> DXVKDevice;
        if ( SUCCEEDED( Device11.As( &DXVKDevice ) ) ) {
            if ( DXVKDevice->GetExtensionSupport( D3D11_VK_EXT_MULTI_DRAW_INDIRECT ) ) {
                DrawMultiIndexedInstancedIndirect = DXVK_DrawMultiIndexedInstancedIndirect;
            }

            if ( DXVKDevice->GetExtensionSupport( D3D11_VK_EXT_BARRIER_CONTROL ) ) {
                BeginUAVOverlap = DXVK_BeginUAVOverlap;
                EndUAVOverlap = DXVK_EndUAVOverlap;
            }
        }
    } else if ( nvapiDevice ) {
        nvapiDevice->RegisterDevice( Device11.Get() );
    } else if ( agsDevice ) {
        if ( agsDevice->IsDrawMultiIndexedInstancedIndirectAvailable() ) {
            DrawMultiIndexedInstancedIndirect = AGS_DrawMultiIndexedInstancedIndirect;
        }

        if ( agsDevice->IsUAVOverlapAvailable() ) {
            BeginUAVOverlap = AGS_BeginUAVOverlap;
            EndUAVOverlap = AGS_EndUAVOverlap;
        }
    } else if ( adpDesc.VendorId == 0x8086 ) {
        // Intel extension is initialized late
        // because we need ID3D11Device object
        igdextDevice.reset( new D3D11IGDEXT );
        if ( !igdextDevice->InitIGDEXT( Device11.Get() ) ) {
            igdextDevice.reset();
        } else {
            if ( igdextDevice->IsDrawMultiIndexedInstancedIndirectAvailable() ) {
                DrawMultiIndexedInstancedIndirect = IGDEXT_DrawMultiIndexedInstancedIndirect;
            }

            if ( igdextDevice->IsUAVOverlapAvailable() ) {
                BeginUAVOverlap = IGDEXT_BeginUAVOverlap;
                EndUAVOverlap = IGDEXT_EndUAVOverlap;
            }
        }
    }


    if ( FAILED( Device11.As( &Device ) ) || FAILED( Context11.As( &Context ) ) || !Device || !Context ) {
        LogError() << "Failed to acquire ID3D11Device1 / ID3D11DeviceContext1 interfaces (Windows 7 SP1 Platform Update required).";
        return XR_FAILED;
    }
    s_tracyD3D11Ctx = TracyD3D11Context( Device.Get(), Context.Get() );

    Context.As( &m_UserDefinedAnnotation );

    // Check for Windows 10 support; older feature-level documentation is unreliable.
    NativeSupport16BitTextures = Toolbox::IsWindowsVersionOrGreater( HIBYTE( _WIN32_WINNT_WIN10 ), LOBYTE( _WIN32_WINNT_WIN10 ), 0 );
    FeatureLevel10Compatibility = (maxFeatureLevel < D3D_FEATURE_LEVEL::D3D_FEATURE_LEVEL_11_0);

    if ( Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.ForceFeatureLevel10 ) {
        FeatureLevel10Compatibility = true;
    }

    if ( FeatureLevel10Compatibility ) {
        ApplyFeatureLevel10Downgrades( Engine::GAPI->GetRendererState().RendererSettings );
    }

    {
        D3D11_FEATURE_DATA_D3D11_OPTIONS options1 = {};
        if ( SUCCEEDED( Device->CheckFeatureSupport( D3D11_FEATURE_D3D11_OPTIONS, &options1, sizeof( options1 ) ) ) ) {
            m_SupportsConstantBufferNoOverwrite = options1.MapNoOverwriteOnDynamicConstantBuffer != FALSE;
            m_SupportsConstantBufferOffsetting = options1.ConstantBufferOffsetting != FALSE;
        } else {
            m_SupportsConstantBufferNoOverwrite = false;
            m_SupportsConstantBufferOffsetting = false;
        }

        auto checkUavSupport = [&]( DXGI_FORMAT fmt, bool requireTypedLoad ) -> bool {
            if ( FeatureLevel10Compatibility )
                return false;
            UINT formatSupport = 0;
            if ( FAILED( Device->CheckFormatSupport( fmt, &formatSupport ) ) )
                return false;
            const UINT requiredBase = D3D11_FORMAT_SUPPORT_RENDER_TARGET
                | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE
                | D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW;
            if ( (formatSupport & requiredBase) != requiredBase )
                return false;
            if ( !requireTypedLoad )
                return true;

            D3D11_FEATURE_DATA_D3D11_OPTIONS2 options2 = {};
            if ( FAILED( Device->CheckFeatureSupport( D3D11_FEATURE_D3D11_OPTIONS2, &options2, sizeof( options2 ) ) )
                || !options2.TypedUAVLoadAdditionalFormats ) {
                return false;
            }
            D3D11_FEATURE_DATA_FORMAT_SUPPORT2 support2 = {};
            support2.InFormat = fmt;
            if ( FAILED( Device->CheckFeatureSupport( D3D11_FEATURE_FORMAT_SUPPORT2, &support2, sizeof( support2 ) ) ) )
                return false;
            return (support2.OutFormatSupport2 & D3D11_FORMAT_SUPPORT2_UAV_TYPED_LOAD) != 0;
        };

        m_SupportsR16F_UAV = checkUavSupport( DXGI_FORMAT_R16G16B16A16_FLOAT, false );
        const bool supportsTypedUAVLoadR16F = checkUavSupport( DXGI_FORMAT_R16G16B16A16_FLOAT, true );

        UINT r11FormatSupport = 0;
        const HRESULT supportResult = Device->CheckFormatSupport(
            DXGI_FORMAT_R11G11B10_FLOAT, &r11FormatSupport );
        const UINT requiredSupport = D3D11_FORMAT_SUPPORT_RENDER_TARGET
            | D3D11_FORMAT_SUPPORT_SHADER_SAMPLE
            | ( !FeatureLevel10Compatibility
                ? D3D11_FORMAT_SUPPORT_TYPED_UNORDERED_ACCESS_VIEW
                : 0 );
        m_CompressedBackBufferSupported = SUCCEEDED( supportResult )
            && (r11FormatSupport & requiredSupport) == requiredSupport;
        const bool supportsTypedUAVLoadR11G11B10F = checkUavSupport( DXGI_FORMAT_R11G11B10_FLOAT, true );

        auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
        if ( settings.CompressBackBuffer && !m_CompressedBackBufferSupported ) {
            settings.CompressBackBuffer = false;
            LogWarn() << "R11G11B10_FLOAT is not fully supported for the HDR backbuffer; "
                "falling back to R16G16B16A16_FLOAT.";
        } else if ( settings.CompressBackBuffer ) {
            LogInfo() << "Using compressed HDR backbuffer format R11G11B10_FLOAT.";
        }

        const DXGI_FORMAT activeBackBufferFmt = GetBackBufferFormat();
        m_SupportsTiledDeferredUAVLoad = ( activeBackBufferFmt == DXGI_FORMAT_R11G11B10_FLOAT )
            ? supportsTypedUAVLoadR11G11B10F
            : supportsTypedUAVLoadR16F;
    }
    FetchDisplayModeList();

    ComPtr<IUnknown> renderdoc = nullptr;
    result = Device.AsIID( IID_IDXGIDeviceRenderDoc, &renderdoc );
    if ( SUCCEEDED( result ) ) {
        // Don't use extensions if they are available
        // renderdoc doesn't like them
        DrawMultiIndexedInstancedIndirect = Stub_DrawMultiIndexedInstancedIndirect;
        BeginUAVOverlap = Stub_BeginUAVOverlap;
        EndUAVOverlap = Stub_EndUAVOverlap;
    }

    if ( !DrawMultiIndexedInstancedIndirect ) {
        DrawMultiIndexedInstancedIndirect = Stub_DrawMultiIndexedInstancedIndirect;
    }

    Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseMDI =
        !FeatureLevel10Compatibility
        && DrawMultiIndexedInstancedIndirect != Stub_DrawMultiIndexedInstancedIndirect;

    if ( !BeginUAVOverlap || !EndUAVOverlap ) {
        BeginUAVOverlap = Stub_BeginUAVOverlap;
        EndUAVOverlap = Stub_EndUAVOverlap;
    }

    D3D11_FEATURE_DATA_D3D11_OPTIONS3 options3 = {};
    hr = Device->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS3, &options3, sizeof( options3 ) );
    if ( !FeatureLevel10Compatibility && SUCCEEDED( hr ) ) {
        FeatureRTArrayIndexFromAnyShader = options3.VPAndRTArrayIndexFromAnyShaderFeedingRasterizer;
        Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseLayeredRendering = FeatureRTArrayIndexFromAnyShader;
    } else {
        FeatureRTArrayIndexFromAnyShader = false;
        Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseLayeredRendering = false;
    }

    LogInfo() << "Creating ShaderManager";
    ShaderManager = std::make_unique<D3D11ShaderManager>();
    ShaderManager->Init();
    ShaderManager->LoadShaders();

    TempVertexBuffer = std::make_unique<D3D11VertexBuffer>();
    TempVertexBuffer->Init(
        nullptr, DRAWVERTEXARRAY_BUFFER_SIZE, D3D11VertexBuffer::B_VERTEXBUFFER,
        D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
    SetDebugName( TempVertexBuffer->GetShaderResourceView().Get(), "TempVertexBuffer->ShaderResourceView" );
    SetDebugName( TempVertexBuffer->GetVertexBuffer().Get(), "TempVertexBuffer->VertexBuffer" );

    TempPolysVertexBuffer = std::make_unique<D3D11VertexBuffer>();
    TempPolysVertexBuffer->Init(
        nullptr, POLYS_BUFFER_SIZE, D3D11VertexBuffer::B_VERTEXBUFFER,
        D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
    SetDebugName( TempPolysVertexBuffer->GetShaderResourceView().Get(), "TempVertexBuffer->ShaderResourceView" );
    SetDebugName( TempPolysVertexBuffer->GetVertexBuffer().Get(), "TempVertexBuffer->VertexBuffer" );

    TempParticlesVertexBuffer = std::make_unique<D3D11VertexBuffer>();
    TempParticlesVertexBuffer->Init(
        nullptr, PARTICLES_BUFFER_SIZE, D3D11VertexBuffer::B_VERTEXBUFFER,
        D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
    SetDebugName( TempParticlesVertexBuffer->GetShaderResourceView().Get(), "TempVertexBuffer->ShaderResourceView" );
    SetDebugName( TempParticlesVertexBuffer->GetVertexBuffer().Get(), "TempVertexBuffer->VertexBuffer" );

    DynamicInstancingBuffer = std::make_unique<D3D11VertexBuffer>();
    DynamicInstancingBuffer->Init(
        nullptr, INSTANCING_BUFFER_SIZE, D3D11VertexBuffer::B_VERTEXBUFFER,
        D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
    SetDebugName( DynamicInstancingBuffer->GetShaderResourceView().Get(), "DynamicInstancingBuffer->ShaderResourceView" );
    SetDebugName( DynamicInstancingBuffer->GetVertexBuffer().Get(), "DynamicInstancingBuffer->VertexBuffer" );

    NodeAttachmentInstancingBuffer = std::make_unique<D3D11VertexBuffer>();
    NodeAttachmentInstancingBuffer->Init(
        nullptr, sizeof( NodeAttachmentInstanceData ) * 1024, D3D11VertexBuffer::B_VERTEXBUFFER,
        D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
    SetDebugName( NodeAttachmentInstancingBuffer->GetVertexBuffer().Get(), "NodeAttachmentInstancingBuffer" );

    CreateAndBindDefaultSampler();

    D3D11_SAMPLER_DESC samplerDesc{};
    samplerDesc.Filter = D3D11_FILTER_ANISOTROPIC;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.MipLODBias = 0.0f;
    samplerDesc.MaxAnisotropy = 16;
    samplerDesc.ComparisonFunc = D3D11_COMPARISON_NEVER;
    samplerDesc.BorderColor[0] = 1.0f;
    samplerDesc.BorderColor[1] = 1.0f;
    samplerDesc.BorderColor[2] = 1.0f;
    samplerDesc.BorderColor[3] = 1.0f;
    samplerDesc.MinLOD = -3.402823466e+38F;  // -FLT_MAX
    samplerDesc.MaxLOD = D3D11_FLOAT32_MAX;   // FLT_MAX

    LE( GetDevice()->CreateSamplerState( &samplerDesc, LinearSamplerState.GetAddressOf() ) );
    SetDebugName( LinearSamplerState.Get(), "LinearSamplerState" );

    samplerDesc.Filter = D3D11_FILTER_COMPARISON_MIN_MAG_MIP_LINEAR;

    samplerDesc.ComparisonFunc = D3D11_COMPARISON_LESS_EQUAL;
    // Shadow sampler and shadowmap resources moved into D3D11ShadowMap

    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    GetDevice()->CreateSamplerState( &samplerDesc, ClampSamplerState.GetAddressOf() );
    SetDebugName( ClampSamplerState.Get(), "ClampSamplerState" );

    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_WRAP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_WRAP;
    GetDevice()->CreateSamplerState( &samplerDesc, CubeSamplerState.GetAddressOf() );
    SetDebugName( CubeSamplerState.Get(), "CubeSamplerState" );

    samplerDesc.Filter = D3D11_FILTER_MIN_MAG_MIP_POINT;
    samplerDesc.AddressU = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressV = D3D11_TEXTURE_ADDRESS_CLAMP;
    samplerDesc.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    GetDevice()->CreateSamplerState( &samplerDesc, PointSamplerState.GetAddressOf() );
    SetDebugName( PointSamplerState.Get(), "PointSamplerState" );

    SetActivePixelShader( PShaderID::PS_Simple );
    SetActiveVertexShader( VShaderID::VS_Ex );

    DistortionTexture = std::make_unique<D3D11Texture>();
    DistortionTexture->Init( "system\\Remaster\\Textures\\Distortion.dds" );
    BlueNoiseTexture = std::make_unique<D3D11Texture>();
    BlueNoiseTexture->Init( "system\\Remaster\\Textures\\BlueNoise.dds" );
    WhiteTexture = std::make_unique<D3D11Texture>();
    uint32_t whitePixel = 0xFFFFFFFF;
    WhiteTexture->Init( {1,1}, D3D11Texture::ETextureFormat::TF_B8G8R8A8, 1, &whitePixel, "FULL_WHITE_ALPHA_OPAQUE.static-memory");

    InverseUnitSphereMesh = new GMesh;
    InverseUnitSphereMesh->LoadMesh( "system\\Remaster\\meshes\\icoSphere.obj" );

    // Create distance-buffers
    D3D11ConstantBuffer* infiniteRangeConstantBuffer;
    D3D11ConstantBuffer* outdoorSmallVobsConstantBuffer;
    D3D11ConstantBuffer* outdoorVobsConstantBuffer;
    CreateConstantBuffer( &infiniteRangeConstantBuffer, nullptr, sizeof( float4 ) );
    CreateConstantBuffer( &outdoorSmallVobsConstantBuffer, nullptr, sizeof( float4 ) );
    CreateConstantBuffer( &outdoorVobsConstantBuffer, nullptr, sizeof( float4 ) );
    InfiniteRangeConstantBuffer.reset( infiniteRangeConstantBuffer );
    OutdoorSmallVobsConstantBuffer.reset( outdoorSmallVobsConstantBuffer );
    OutdoorVobsConstantBuffer.reset(outdoorVobsConstantBuffer);

    PerObjectMaterialInfoPooledBuffer = std::make_unique<ConstantBufferPool>();
    PerObjectMaterialInfoPooledBuffer->Initialize( GetDevice().Get(), 4 * 1024 * 1024, "PerObjectMaterialCB", m_SupportsConstantBufferNoOverwrite );

    DynamicConstantBufferPool = std::make_unique<ConstantBufferPool>();
    DynamicConstantBufferPool->Initialize( GetDevice().Get(), 4 * 1024 * 1024, "DynamicShaderCB", m_SupportsConstantBufferNoOverwrite );
    m_DynamicCBPoolReady = true;

    // Init inf-buffer now
    static const float4 infiniteRange( FLT_MAX, 0, 0, 0 );
    InfiniteRangeConstantBuffer->UpdateBuffer( &infiniteRange );
    SetDebugName( InfiniteRangeConstantBuffer->Get().Get(), "InfiniteRangeConstantBuffer" );
    SetDebugName( OutdoorSmallVobsConstantBuffer->Get().Get(), "OutdoorSmallVobsConstantBuffer" );
    SetDebugName( OutdoorVobsConstantBuffer->Get().Get(), "OutdoorVobsConstantBuffer" );
    // Initialize dynamic sky cubemap (water) and dynamic world cubemap (puddles in rain)
    CreateDynamicSkyCubemapResources();
    CreateDynamicWorldCubemapResources();

    // Init quad buffers
    ExVertexStruct vx[6];
    ZeroMemory( vx, sizeof( vx ) );

    const float scale = 1.0f;
    vx[0].Position = float3( -scale * 0.5f, -scale * 0.5f, 0.0f );
    vx[1].Position = float3( scale * 0.5f, -scale * 0.5f, 0.0f );
    vx[2].Position = float3( -scale * 0.5f, scale * 0.5f, 0.0f );

    vx[0].TexCoord = float2( 0, 0 );
    vx[1].TexCoord = float2( 1, 0 );
    vx[2].TexCoord = float2( 0, 1 );

    vx[0].Color = 0xFFFFFFFF;
    vx[1].Color = 0xFFFFFFFF;
    vx[2].Color = 0xFFFFFFFF;

    vx[3].Position = float3( scale * 0.5f, -scale * 0.5f, 0.0f );
    vx[4].Position = float3( scale * 0.5f, scale * 0.5f, 0.0f );
    vx[5].Position = float3( -scale * 0.5f, scale * 0.5f, 0.0f );

    vx[3].TexCoord = float2( 1, 0 );
    vx[4].TexCoord = float2( 1, 1 );
    vx[5].TexCoord = float2( 0, 1 );

    vx[3].Color = 0xFFFFFFFF;
    vx[4].Color = 0xFFFFFFFF;
    vx[5].Color = 0xFFFFFFFF;

    CreateVertexBuffer( &QuadVertexBuffer );
    QuadVertexBuffer->Init( vx, 6 * sizeof( ExVertexStruct ),
        D3D11VertexBuffer::EBindFlags::B_VERTEXBUFFER,
        D3D11VertexBuffer::EUsageFlags::U_IMMUTABLE );

    VERTEX_INDEX indices[] = { 0, 1, 2, 3, 4, 5 };
    CreateVertexBuffer( &QuadIndexBuffer );
    QuadIndexBuffer->Init( indices, sizeof( indices ),
        D3D11VertexBuffer::EBindFlags::B_INDEXBUFFER,
        D3D11VertexBuffer::EUsageFlags::U_IMMUTABLE );

    // Create shadow map manager
    ShadowMaps = std::make_unique<D3D11ShadowMap>();
    int initialShadowSize = Engine::GAPI->GetRendererState().RendererSettings.ShadowMapSize;
    ShadowMaps->Init( Device, Context, initialShadowSize );

    // Select active scene renderer based on setting
    SelectActiveRenderer();

    SteamOverlay::Init();

    Effects->LoadRainResources();

    return XR_SUCCESS;
}

void D3D11GraphicsEngine::SelectActiveRenderer() {
    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    auto mode = settings.RendererMode;
    if ( !FeatureLevel10Compatibility && mode == GothicRendererSettings::RM_ForwardPlus ) {
        ActiveSceneRenderer = &ForwardPlusRenderer;
        settings.EnableTiledLighting = true;
    } else {
        if ( FeatureLevel10Compatibility && mode == GothicRendererSettings::RM_ForwardPlus ) {
            settings.RendererMode = GothicRendererSettings::RM_Deferred;
        }
        ActiveSceneRenderer = &DeferredRenderer;
    }
}

namespace {
    BOOL CALLBACK EnumWindowsKillSplashProc( HWND hwnd, LPARAM lParam ) {
        // Verify the window belongs to the current process
        DWORD windowPid;
        GetWindowThreadProcessId( hwnd, &windowPid );

        if ( windowPid != GetCurrentProcessId() ) {
            return TRUE; // continue
        }

        char windowTitle[256];
        // Get the window text
        if ( GetWindowTextA( hwnd, windowTitle, sizeof( windowTitle ) ) ) {
            // Check if the title matches "Union Splash"
            if ( std::string( windowTitle ) == "Union Splash" ) {
                std::cout << "Found 'Union Splash'. Closing window handle..." << std::endl;

                // PostMessage is safer than SendMessage as it doesn't block
                PostMessage( hwnd, WM_CLOSE, 0, 0 );

                // Return FALSE to stop enumerating once found
                return FALSE;
            }
        }
        return TRUE; // Continue searching
    }
}

/** Called when the game created its window */
XRESULT D3D11GraphicsEngine::SetWindow( HWND hWnd ) {
    if ( !OutputWindow ) {
        LogInfo() << "Creating swapchain";
        OutputWindow = hWnd;

        // Force activate the window on startup
        {
            EnumWindows( EnumWindowsKillSplashProc, 0 );

            HWND hCurWnd = GetForegroundWindow();
            DWORD dwMyID = GetCurrentThreadId();
            DWORD dwCurID = GetWindowThreadProcessId( hCurWnd, NULL );
            m_isWindowActive = true;

            ShowWindow( hWnd, SW_RESTORE );
            AttachThreadInput( dwCurID, dwMyID, TRUE );
            SetWindowPos( hWnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_SHOWWINDOW );
            SetWindowPos( hWnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOSIZE | SWP_NOMOVE | SWP_SHOWWINDOW );
            SetForegroundWindow( hWnd );
            AttachThreadInput( dwCurID, dwMyID, FALSE );
            SetFocus( hWnd );
            SetActiveWindow( hWnd );
        }

        INT2 res = Resolution;

#ifdef BUILD_SPACER
        RECT r;
        GetClientRect( hWnd, &r );

        res.x = r.right;
        res.y = r.bottom;
#endif
        if ( res.x != 0 && res.y != 0 ) OnResize( res );

#ifndef BUILD_SPACER_NET

        // We need to update clip cursor here because we hook the window too late to receive proper window message
        UpdateClipCursor( hWnd );

        // Force hide mouse cursor
        while ( ShowCursor( false ) >= 0 );
#endif
    }

    return XR_SUCCESS;
}

/** Reset BackBuffer */
void D3D11GraphicsEngine::OnResetBackBuffer() {
    auto res = GetResolution();
    const DXGI_FORMAT fmt = GetBackBufferFormat();
    const bool allowHDRUav = !FeatureLevel10Compatibility
        && (fmt == DXGI_FORMAT_R11G11B10_FLOAT ? m_CompressedBackBufferSupported : m_SupportsR16F_UAV);
    HDRBackBuffer = std::make_unique<RenderToTextureBuffer>( GetDevice().Get(), res.x, res.y, fmt, nullptr, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 1, 1,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | (allowHDRUav ? D3D11_BIND_UNORDERED_ACCESS : 0));
    SetDebugName( HDRBackBuffer->GetShaderResView().Get(), "Backbuffer->ShaderResourceView" );
    SetDebugName( HDRBackBuffer->GetRenderTargetView().Get(), "Backbuffer->RenderTargetView" );
}

void D3D11GraphicsEngine::EnsureUpscaledHDRBuffer() {
    if ( Engine::IsShuttingDown() || !Device ) {
        return;
    }
    const INT2 targetRes = GetBackbufferResolution();
    const DXGI_FORMAT fmt = GetBackBufferFormat();
    if ( UpscaledHDRBuffer
        && UpscaledHDRBuffer->GetSizeX() == static_cast<UINT>(targetRes.x)
        && UpscaledHDRBuffer->GetSizeY() == static_cast<UINT>(targetRes.y)
        && UpscaledHDRBuffer->GetTextureFormat() == fmt ) {
        return;
    }
    const bool allowHDRUav = !FeatureLevel10Compatibility
        && (fmt == DXGI_FORMAT_R11G11B10_FLOAT ? m_CompressedBackBufferSupported : m_SupportsR16F_UAV);
    UpscaledHDRBuffer = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), targetRes.x, targetRes.y, fmt, nullptr, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 1, 1,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | (allowHDRUav ? D3D11_BIND_UNORDERED_ACCESS : 0) );
    SetDebugName( UpscaledHDRBuffer->GetShaderResView().Get(), "UpscaledHDRBuffer->SRV" );
    SetDebugName( UpscaledHDRBuffer->GetRenderTargetView().Get(), "UpscaledHDRBuffer->RTV" );
}

/** Get BackBuffer Format */
DXGI_FORMAT D3D11GraphicsEngine::GetBackBufferFormat() {
    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    return settings.CompressBackBuffer && m_CompressedBackBufferSupported
        ? DXGI_FORMAT_R11G11B10_FLOAT
        : DXGI_FORMAT_R16G16B16A16_FLOAT;
}


void ApplyWindowStyle(HWND window, WindowModes windowMode) {
    if (windowMode == WindowModes::WINDOW_MODE_WINDOWED) {
        // Standard window styles for a Win32 window in windowed mode
        LONG style = WS_OVERLAPPEDWINDOW | WS_VISIBLE;
        style &= ~(WS_MAXIMIZEBOX | WS_THICKFRAME); // no maximize and no resizing
        SetWindowLong(window, GWL_STYLE, style);

        LONG exStyle = WS_EX_APPWINDOW;
        SetWindowLong(window, GWL_EXSTYLE, exStyle);
    } else {
        // Remove frame border for fullscreen modes
        LONG style = GetWindowLong(window, GWL_STYLE);
        style &= ~(WS_CAPTION | WS_THICKFRAME);
        SetWindowLong(window, GWL_STYLE, style);

        LONG exStyle = GetWindowLong(window, GWL_EXSTYLE);
        exStyle &= ~(WS_EX_DLGMODALFRAME | WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE | WS_EX_STATICEDGE);
        SetWindowLong(window, GWL_EXSTYLE, exStyle);
    }
}

void D3D11GraphicsEngine::SyncGothicResolutionState( bool refreshCamera ) {
    const INT2 realResolution = GetBackbufferResolution();
    if ( realResolution.x <= 0 || realResolution.y <= 0 ) {
        return;
    }

    zCView::SetWindowMode( realResolution.x, realResolution.y, 32 );
    zCView::SetVirtualMode(
        static_cast<int>(realResolution.x),
        static_cast<int>(realResolution.y),
        32 );

    POINT virtualSize = { 8192, 8192 };
    zCViewDraw::GetScreen().SetVirtualSize( virtualSize );

    if ( refreshCamera ) {
        if ( zCCamera* camera = zCCamera::GetCamera() ) {
            camera->UpdateViewport( realResolution );
            camera->Activate();
            camera->UpdateViewport( realResolution );
            SetViewport( ViewportInfo( 0, 0, realResolution ) );
        }
    }
}
XRESULT D3D11GraphicsEngine::RecreateBuffers() {
    if ( !Engine::GAPI || !Device || !Context ) {
        return XR_FAILED;
    }

    INT2 bbres = GetBackbufferResolution();

    static INT2 lastRoundedTextureResolution{};

    auto resolutionScalePct = Engine::GAPI->GetRendererState().RendererSettings.ResolutionScalePercent;
    if ( resolutionScalePct != 100 ) {
        resolutionScalePct = std::clamp( resolutionScalePct, 25, 200 );
        Engine::GAPI->GetRendererState().RendererSettings.ResolutionScalePercent = resolutionScalePct;

        float scale = static_cast<float>(resolutionScalePct) / 100.0f;

        m_scaledResolution = INT2{
            static_cast<INT>(static_cast<float>(bbres.x) * scale),
            static_cast<INT>(static_cast<float>(bbres.y) * scale)
        };
    } else {
        m_scaledResolution = bbres;
    }


    auto roundedTextureResolution = GetResolution( );
    if ( roundedTextureResolution.x <= 0 || roundedTextureResolution.y <= 0
        || Resolution.x <= 0 || Resolution.y <= 0 ) {
        return XR_FAILED;
    }

    const bool renderBuffersAlive = DepthStencilBuffer && DepthStencilBufferCopy
        && VelocityBuffer && Backbuffer && m_SwapchainDepthStencilBuffer;
    if ( lastRoundedTextureResolution == roundedTextureResolution && renderBuffersAlive ) {
        // same resolution, just adjusting the viewport
        return XR_SUCCESS;
    }
    lastRoundedTextureResolution = roundedTextureResolution;

    // Release pointlight pool handles before resizing PFX resources.
    if ( Engine::GAPI ) {
        Engine::GAPI->ReleasePointlightShadowResources();
    }

    // Adjust DefaultSampler with negative LOD bias for upscaling
    CreateAndBindDefaultSampler();

    // Recreate DepthStencilBuffer
    DepthStencilBuffer = std::make_unique<RenderToDepthStencilBuffer>(
        GetDevice().Get(), roundedTextureResolution.x, roundedTextureResolution.y, DXGI_FORMAT_R32_TYPELESS, nullptr,
        DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT );

    DepthStencilBufferCopy = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), roundedTextureResolution.x, roundedTextureResolution.y, DXGI_FORMAT_R32_TYPELESS, nullptr,
        DXGI_FORMAT_R32_FLOAT, DXGI_FORMAT_R32_FLOAT );

    // Create PFX-Renderer
    if ( !PfxRenderer ) PfxRenderer = std::make_unique<D3D11PfxRenderer>();

    PfxRenderer->OnResize( roundedTextureResolution );

    VelocityBuffer = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), roundedTextureResolution.x, roundedTextureResolution.y, DXGI_FORMAT_R16G16_FLOAT );

    SetDebugName( VelocityBuffer->GetTexture().Get(), "VelocityBuffer->TEX" );
    SetDebugName( VelocityBuffer->GetShaderResView().Get(), "VelocityBuffer->SRV" );
    SetDebugName( VelocityBuffer->GetRenderTargetView().Get(), "VelocityBuffer->RTV" );

    OnResetBackBuffer();
    UpscaledHDRBuffer.reset();
    {
        const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
        if ( settings.ResolutionScalePercent != 100
            || settings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3
            || settings.AntiAliasingMode == GothicRendererSettings::AA_FSR3 ) {
            EnsureUpscaledHDRBuffer();
        }
    }

    Backbuffer = std::make_unique<RenderToTextureBuffer>( GetDevice().Get(), Resolution.x, Resolution.y, DXGI_FORMAT_R16G16B16A16_FLOAT, nullptr, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 1, 1,
    D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE | ((!FeatureLevel10Compatibility && m_SupportsR16F_UAV) ? D3D11_BIND_UNORDERED_ACCESS : 0) );

    m_SwapchainDepthStencilBuffer = std::make_unique<RenderToDepthStencilBuffer>(
        GetDevice().Get(), Resolution.x, Resolution.y, DXGI_FORMAT_R32_TYPELESS, nullptr,
        DXGI_FORMAT_D32_FLOAT, DXGI_FORMAT_R32_FLOAT );

    SetDebugName( Backbuffer->GetTexture().Get(), "Backbuffer->TEX" );
    SetDebugName( Backbuffer->GetShaderResView().Get(), "Backbuffer->SRV" );
    SetDebugName( Backbuffer->GetRenderTargetView().Get(), "Backbuffer->RTV" );

    int s = std::min<int>( std::max<int>( Engine::GAPI->GetRendererState().RendererSettings.ShadowMapSize, 512 ), (FeatureLevel10Compatibility ? 8192 : 16384) );
    if ( !ShadowMaps ) {
        ShadowMaps = std::make_unique<D3D11ShadowMap>();
        ShadowMaps->Init( Device, Context, s );
    } else {
        ShadowMaps->Resize( s );
    }

    return XR_SUCCESS;
}



/** Called on window resize/resolution change */
XRESULT D3D11GraphicsEngine::OnResize( INT2 newSize ) {
    // WM_SIZE can report zero while minimized; keep valid resources alive.
    if ( newSize.x <= 0 || newSize.y <= 0 ) {
        return XR_SUCCESS;
    }

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context || !DXGIFactory2
        || !OutputWindow || !IsWindow( OutputWindow ) ) {
        return XR_FAILED;
    }

    if ( m_resizeInProgress )
    {
        NewResolution = newSize;
        return XR_SUCCESS;
    }

    HRESULT hr;

    INT2 requestedSwapchainSize = newSize;
#ifndef BUILD_SPACER
    if ( Engine::GAPI->GetRendererState().RendererSettings.StretchWindow ) {
        RECT desktopRect = {};
        if ( GetClientRect( GetDesktopWindow(), &desktopRect ) ) {
            requestedSwapchainSize.x = std::max( desktopRect.right - desktopRect.left, 1L );
            requestedSwapchainSize.y = std::max( desktopRect.bottom - desktopRect.top, 1L );
        }
    }
#endif

    if ( memcmp( &Resolution, &newSize, sizeof( newSize ) ) == 0
        && memcmp( &m_swapchainResolution, &requestedSwapchainSize, sizeof( requestedSwapchainSize ) ) == 0
        && SwapChain.Get() )
        return XR_SUCCESS;  // Don't resize if neither logical nor physical output changed.

    m_resizeInProgress = true;
    struct ResizeScope final
    {
        bool& Active;
        ~ResizeScope() { Active = false; }
    } resizeScope{ m_resizeInProgress };

    ID3D11DeviceContext* resizeContext = GetContext().Get();
    if ( resizeContext )
    {
        ID3D11RenderTargetView* nullRenderTarget = nullptr;
        resizeContext->OMSetRenderTargets( 1, &nullRenderTarget, nullptr );

        ID3D11ShaderResourceView* nullShaderResources[16] = {};
        resizeContext->PSSetShaderResources( 0, 16, nullShaderResources );
        resizeContext->VSSetShaderResources( 0, 16, nullShaderResources );
        resizeContext->GSSetShaderResources( 0, 16, nullShaderResources );
        resizeContext->CSSetShaderResources( 0, 16, nullShaderResources );

        ID3D11UnorderedAccessView* nullUnorderedAccessViews[ D3D11_PS_CS_UAV_REGISTER_COUNT] = {};
        resizeContext->CSSetUnorderedAccessViews( 0, D3D11_PS_CS_UAV_REGISTER_COUNT, nullUnorderedAccessViews, nullptr );

        resizeContext->Flush();
    }

    Resolution = newSize;
    NewResolution = newSize;
    m_swapchainResolution = requestedSwapchainSize;
    INT2 bbres = GetBackbufferResolution();

    SyncGothicResolutionState( true );

#ifndef BUILD_SPACER
    BOOL isFullscreen = 0;
    if ( SwapChain.Get() ) LE( SwapChain->GetFullscreenState( &isFullscreen, nullptr ) );

    if ( isFullscreen ) {
        DXGI_MODE_DESC newMode = {};
        newMode.Width = newSize.x;
        newMode.Height = newSize.y;
        newMode.RefreshRate.Numerator = CachedRefreshRate.Numerator;
        newMode.RefreshRate.Denominator = CachedRefreshRate.Denominator;
        newMode.Format = DXGI_FORMAT_ENGINE_SWAPCHAIN ;
        SwapChain->ResizeTarget( &newMode );

        RECT desktopRect;
        GetClientRect( GetDesktopWindow(), &desktopRect );
        SetWindowPos( OutputWindow, nullptr, 0, 0, desktopRect.right, desktopRect.bottom, SWP_SHOWWINDOW );
    } else if ( Engine::GAPI->GetRendererState().RendererSettings.StretchWindow ) {
        RECT desktopRect;
        GetClientRect( GetDesktopWindow(), &desktopRect );
        ApplyWindowStyle(OutputWindow, WindowModes::WINDOW_MODE_FULLSCREEN_BORDERLESS);
        SetWindowPos( OutputWindow, nullptr, 0, 0, desktopRect.right, desktopRect.bottom,
                      SWP_SHOWWINDOW | SWP_FRAMECHANGED );
    } else {
        ApplyWindowStyle(OutputWindow, WindowModes::WINDOW_MODE_WINDOWED);

        RECT windowSize = { 0, 0, bbres.x, bbres.y };
        const DWORD style = static_cast<DWORD>(GetWindowLongPtr( OutputWindow, GWL_STYLE ));
        const DWORD exStyle = static_cast<DWORD>(GetWindowLongPtr( OutputWindow, GWL_EXSTYLE ));
        AdjustWindowRectEx( &windowSize, style, FALSE, exStyle );
        const int outerWidth = windowSize.right - windowSize.left;
        const int outerHeight = windowSize.bottom - windowSize.top;

        RECT rect;
        if ( GetWindowRect( OutputWindow, &rect ) ) {
            SetWindowPos( OutputWindow, nullptr, rect.left, rect.top, outerWidth, outerHeight, SWP_SHOWWINDOW | SWP_FRAMECHANGED );
        } else {
            SetWindowPos( OutputWindow, nullptr, 0, 0, outerWidth, outerHeight, SWP_SHOWWINDOW | SWP_FRAMECHANGED );
        }
    }
#endif

    // Release all referenced buffer resources before we can resize the swapchain. Needed!
    BackbufferRTV.Reset();
    DepthStencilBuffer.reset();

    UINT scflags = m_flipWithTearing ? DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING : DXGI_SWAP_CHAIN_FLAG_ALLOW_MODE_SWITCH;
    if ( frameLatencyWaitableObject ) {
        CloseHandle( frameLatencyWaitableObject );
        frameLatencyWaitableObject = nullptr;
    }
    m_ConfiguredMaximumFrameLatency = 0;

    static UINT lastSwapchainFlags = scflags;

    if ( !SwapChain.Get() ) {
        static std::map<DXGI_SWAP_EFFECT, std::string> swapEffectMap = {
            {DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_DISCARD, "DXGI_SWAP_EFFECT_DISCARD"},
            {DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL, "DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL"},
            {DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_FLIP_DISCARD, "DXGI_SWAP_EFFECT_FLIP_DISCARD"},
        };

        auto& displaySettings = Engine::GAPI->GetRendererState().RendererSettings;
        displaySettings.DisplayFlip = true;
        m_swapchainflip = true;
        if ( m_swapchainflip && Engine::GAPI->GetRendererState().RendererSettings.StretchWindow ) {
            ApplyWindowStyle(OutputWindow, WindowModes::WINDOW_MODE_FULLSCREEN_BORDERLESS);
        }

        DXGI_SWAP_CHAIN_DESC1 scd = {};
        DXGI_SWAP_EFFECT swapEffect = DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_DISCARD;
        if ( m_swapchainflip ) {
            Microsoft::WRL::ComPtr<IDXGIFactory5> factory5;
            if ( SUCCEEDED( DXGIFactory2.As( &factory5 ) ) ) {
                BOOL allowTearing = FALSE;
                if ( factory5.Get() && SUCCEEDED( factory5->CheckFeatureSupport( DXGI_FEATURE_PRESENT_ALLOW_TEARING, &allowTearing, sizeof( allowTearing ) ) ) ) {
                    m_flipWithTearing = allowTearing != 0;
                }
            }

            Microsoft::WRL::ComPtr<IDXGIFactory4> factory4;
            if ( SUCCEEDED( DXGIFactory2.As( &factory4 ) ) ) {
                swapEffect = DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_FLIP_DISCARD;
            } else {
                swapEffect = DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;
            }
        }

        LogInfo() << "SwapChain Mode: " << swapEffectMap.at( swapEffect );
        if ( m_swapchainflip ) {
            LogInfo() << "SwapChain: DXGI_FEATURE_PRESENT_ALLOW_TEARING = " << (m_flipWithTearing ? "Enabled" : "Disabled");
        }

        LogInfo() << "Creating new swapchain! (Format: " << DXGI_FORMAT_ENGINE_SWAPCHAIN << " )";

        if ( m_swapchainflip ) {
            scd.BufferCount = 2;
            if ( m_flipWithTearing ) scflags |= DXGI_SWAP_CHAIN_FLAG_ALLOW_TEARING;
        } else {
            scd.BufferCount = 1;
        }

        Microsoft::WRL::ComPtr<IDXGIDevice3> pDXGIDevice3;
        m_lowlatency = Engine::GAPI->GetRendererState().RendererSettings.LowLatency;
        if ( FAILED( Device.As( &pDXGIDevice3 ) ) // DXGI 1.3 required
            || swapEffect == DXGI_SWAP_EFFECT::DXGI_SWAP_EFFECT_DISCARD ) { // Doesn't work with fullscreen exclusive on D3D11
            LogWarn() << "Low-latency display mode is unavailable; using regular borderless mode.";

            m_lowlatency = false;
            Engine::GAPI->GetRendererState().RendererSettings.LowLatency = false;
        }

        if ( m_lowlatency ) {
            scflags |= DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT;
        }

        lastSwapchainFlags = scflags;
        scd.SwapEffect = swapEffect;
        scd.Flags = scflags;
        scd.Format = DXGI_FORMAT_ENGINE_SWAPCHAIN ;
        scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT | DXGI_USAGE_SHADER_INPUT;
        scd.SampleDesc.Count = 1;
        scd.SampleDesc.Quality = 0;
        scd.Height = m_swapchainResolution.y;
        scd.Width = m_swapchainResolution.x;

        hr = DXGIFactory2->CreateSwapChainForHwnd( GetDevice().Get(), OutputWindow, &scd, nullptr, nullptr, SwapChain.GetAddressOf() );
        if ( FAILED( hr ) ) {
            LogError() << "Failed to create Swapchain! Program will now exit! HR: " << std::hex << hr;
            exit( 0 );
        }

        if ( m_swapchainflip ) {
            LE( DXGIFactory2->MakeWindowAssociation( OutputWindow, DXGI_MWA_NO_WINDOW_CHANGES ) );
        } else {
            // Perform fullscreen transition
            // According to microsoft guide it is the best practice
            // because the swapchain is created in accordance to desktop resolution
            // and we can have different resolution in fullscreen exclusive
            bool windowed = Engine::GAPI->HasCommandlineParameter( "ZWINDOW" ) ||
                Engine::GAPI->GetIntParamFromConfig( "zStartupWindowed" );
            if ( !windowed ) {
                DXGI_MODE_DESC newMode = {};
                newMode.Width = newSize.x;
                newMode.Height = newSize.y;
                newMode.RefreshRate.Numerator = CachedRefreshRate.Numerator;
                newMode.RefreshRate.Denominator = CachedRefreshRate.Denominator;
                newMode.Format = DXGI_FORMAT_ENGINE_SWAPCHAIN ;
                SwapChain->ResizeTarget( &newMode );
                SwapChain->SetFullscreenState( true, nullptr );
            }
        }

        if ( Engine::ImGuiHandle ) {
            Engine::ImGuiHandle->Init( OutputWindow, GetDevice(), GetContext() );
        }
    } else {
        LogInfo() << "Resizing swapchain  (Format: DXGI_FORMAT_SWAPCHAIN )";
        GetContext()->ClearState();
        D3D11PipelineStateCache::InvalidateAll();
        hr = SwapChain->ResizeBuffers( 0, m_swapchainResolution.x, m_swapchainResolution.y, DXGI_FORMAT_ENGINE_SWAPCHAIN, lastSwapchainFlags );
        if ( FAILED( hr ) ) {
            LogError() << "Failed to resize swapchain! HRESULT: " << std::hex << hr;
            Logging::FlushSync();
            return XR_FAILED;
        }
    }

    if ( m_lowlatency ) {
        wrl::ComPtr<IDXGISwapChain2> swapChain2;
        if ( SUCCEEDED( SwapChain.As( &swapChain2 ) )
            && SUCCEEDED( swapChain2->SetMaximumFrameLatency( 1 ) ) ) {
            m_ConfiguredMaximumFrameLatency = 1;
            frameLatencyWaitableObject = swapChain2->GetFrameLatencyWaitableObject();
        }
        if ( frameLatencyWaitableObject ) {
            ZoneScopedN( "OnResize::frameLatencyWaitableObject" );
            DWORD waitResult = WAIT_IO_COMPLETION;
            while ( waitResult == WAIT_IO_COMPLETION ) {
                waitResult = WaitForSingleObjectEx( frameLatencyWaitableObject, INFINITE, true );
            }
            if ( waitResult == WAIT_FAILED ) {
                LogError() << "Frame-latency wait failed during resize. GetLastError: " << GetLastError();
                m_lowlatency = false;
                Engine::GAPI->GetRendererState().RendererSettings.LowLatency = false;
            } else if ( waitResult != WAIT_OBJECT_0 ) {
                LogWarn() << "Unexpected frame-latency wait result during resize: " << waitResult;
                m_lowlatency = false;
                Engine::GAPI->GetRendererState().RendererSettings.LowLatency = false;
            }
        } else {
            LogWarn() << "Low-latency waitable object is unavailable; using regular borderless mode.";
            m_lowlatency = false;
            Engine::GAPI->GetRendererState().RendererSettings.LowLatency = false;
        }
    }

    // Successfully resized swapchain, re-get buffers
    wrl::ComPtr<ID3D11Texture2D> backbuffer;
    m_HDR = Engine::GAPI->GetRendererState().RendererSettings.HDR_Monitor;
    UpdateColorSpace_SwapChain();
    hr = SwapChain->GetBuffer( 0, __uuidof(ID3D11Texture2D), reinterpret_cast<void**>(backbuffer.GetAddressOf()) );
    if ( FAILED( hr ) || !backbuffer ) {
        LogError() << "Failed to get swapchain backbuffer after resize! HRESULT: " << std::hex << hr;
        return XR_FAILED;
    }

    // Recreate RenderTargetView
    BackbufferRTV.Reset();
    hr = GetDevice()->CreateRenderTargetView( backbuffer.Get(), nullptr, BackbufferRTV.GetAddressOf() );
    if ( FAILED( hr ) || !BackbufferRTV ) {
        LogError() << "Failed to create swapchain render-target view after resize! HRESULT: " << std::hex << hr;
        return XR_FAILED;
    }

    if ( RecreateBuffers() != XR_SUCCESS ) {
        LogError() << "Failed to recreate renderer buffers after swapchain resize.";
        Logging::FlushSync();
        return XR_FAILED;
    }

    if ( !HDRBackBuffer || !HDRBackBuffer->GetRenderTargetView() || !DepthStencilBuffer || !DepthStencilBuffer->GetDepthStencilView() ) {
        LogError() << "Renderer buffers are incomplete after swapchain resize.";
        Logging::FlushSync();
        return XR_FAILED;
    }

    // Bind our newly created resources
    GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(),
        DepthStencilBuffer->GetDepthStencilView().Get() );

    // Set the viewport
    SetViewport( ViewportInfo( 0, 0, m_scaledResolution.x, m_scaledResolution.y ) );
    SetDefaultStates( true );

    if ( Engine::ImGuiHandle ) {
        Engine::ImGuiHandle->OnResize( newSize );
    }

    return XR_SUCCESS;
}

bool D3D11GraphicsEngine::ShouldUploadInstanceMotionVectors() const {
    if ( !Engine::GAPI ) {
        return false;
    }
    const auto& rs = Engine::GAPI->GetRendererState().RendererSettings;
    return rs.AntiAliasingMode == GothicRendererSettings::AA_FSR3
        && rs.Upscaler == GothicRendererSettings::UPSCALER_FSR_3;
}

unsigned int D3D11GraphicsEngine::VobInstanceUploadStride() const {
    return static_cast<unsigned int>(ShouldUploadInstanceMotionVectors() ? sizeof( VobInstanceInfo ) : kVobInstanceStrideNoMotion);
}

unsigned int D3D11GraphicsEngine::NodeAttachmentUploadStride() const {
    return static_cast<unsigned int>(ShouldUploadInstanceMotionVectors() ? sizeof( NodeAttachmentInstanceData ) : kNodeAttachmentStrideNoMotion);
}

void D3D11GraphicsEngine::WaitForTransientPoolFence( Microsoft::WRL::ComPtr<ID3D11Query>& fence, bool& fencePending ) {
    if ( !fencePending ) {
        return;
    }

    BOOL signaled = FALSE;
    while ( GetContext()->GetData( fence.Get(), &signaled, sizeof( signaled ), 0 ) != S_OK ) {
        Sleep( 0 );
    }

    fencePending = false;
}

void D3D11GraphicsEngine::BeginFrameTransientBufferPools() {
    for ( FrameIndirectBufferPool* pool : { &m_MainWorldIndirectPool, &m_ShadowWorldIndirectPool } ) {
        pool->FrameIndex = (pool->FrameIndex + 1) % kTransientPoolFrameCount;
        auto& slot = pool->Slots[pool->FrameIndex];
        WaitForTransientPoolFence( slot.Fence, slot.FencePending );
        slot.Offset = 0;
    }

    for ( FrameInstancingBufferPool* pool : { &m_MainVobInstancingPool, &m_ShadowVobInstancingPool,
        &m_MainNodeAttachmentInstancingPool, &m_ShadowNodeAttachmentInstancingPool, &m_UIVertexPool, &m_DecalInstancingPool } ) {
        pool->FrameIndex = (pool->FrameIndex + 1) % kTransientPoolFrameCount;
        auto& slot = pool->Slots[pool->FrameIndex];
        WaitForTransientPoolFence( slot.Fence, slot.FencePending );
        slot.Offset = 0;
    }

    if ( PerObjectMaterialInfoPooledBuffer ) {
        PerObjectMaterialInfoPooledBuffer->BeginFrame();
    }
    if ( DynamicConstantBufferPool ) {
        DynamicConstantBufferPool->BeginFrame();
    }
}

void D3D11GraphicsEngine::EndFrameTransientBufferPools() {
    D3D11_QUERY_DESC queryDesc = {};
    queryDesc.Query = D3D11_QUERY_EVENT;

    for ( FrameIndirectBufferPool* pool : { &m_MainWorldIndirectPool, &m_ShadowWorldIndirectPool } ) {
        auto& slot = pool->Slots[pool->FrameIndex];
        if ( !slot.Buffer ) {
            continue;
        }
        if ( !slot.Fence ) {
            GetDevice()->CreateQuery( &queryDesc, &slot.Fence );
        }
        if ( slot.Fence ) {
            GetContext()->End( slot.Fence.Get() );
            slot.FencePending = true;
        }
    }

    for ( FrameInstancingBufferPool* pool : { &m_MainVobInstancingPool, &m_ShadowVobInstancingPool,
        &m_MainNodeAttachmentInstancingPool, &m_ShadowNodeAttachmentInstancingPool, &m_UIVertexPool, &m_DecalInstancingPool } ) {
        auto& slot = pool->Slots[pool->FrameIndex];
        if ( !slot.Buffer ) {
            continue;
        }
        if ( !slot.Fence ) {
            GetDevice()->CreateQuery( &queryDesc, &slot.Fence );
        }
        if ( slot.Fence ) {
            GetContext()->End( slot.Fence.Get() );
            slot.FencePending = true;
        }
    }

    if ( PerObjectMaterialInfoPooledBuffer ) {
        PerObjectMaterialInfoPooledBuffer->EndFrame();
    }
    if ( DynamicConstantBufferPool ) {
        DynamicConstantBufferPool->EndFrame();
    }
}

D3D11GraphicsEngine::FrameIndirectAllocation D3D11GraphicsEngine::AcquireFrameIndirectAllocation( FrameIndirectBufferPool& pool,
    const void* initData,
    unsigned int sizeInBytes,
    const char* debugName ) {
    if ( sizeInBytes == 0 ) {
        return {};
    }

    auto& slot = pool.Slots[pool.FrameIndex];
    const uint32_t requiredCapacity = slot.Offset + sizeInBytes;
    if ( !slot.Buffer || slot.Capacity < requiredCapacity ) {
        const uint32_t newCapacity = std::max<uint32_t>( requiredCapacity + requiredCapacity / 2, 1024u * 1024u );
        auto newBuffer = std::make_unique<D3D11IndirectBuffer>();
        if ( newBuffer->Init( nullptr, newCapacity,
            D3D11IndirectBuffer::B_INDEXBUFFER,
            D3D11IndirectBuffer::U_DYNAMIC,
            D3D11IndirectBuffer::CA_WRITE,
            (debugName ? debugName : std::string()) + std::to_string( pool.FrameIndex ) ) != XR_SUCCESS ) {
            return {};
        }

        if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog ) {
            LogInfo() << "(Re-)created frame indirect ring buffer: " << (debugName ? debugName : "<unnamed>")
                << pool.FrameIndex << " (" << newCapacity << " bytes)";
        }

        slot.Buffer = std::move( newBuffer );
        slot.Capacity = newCapacity;
    }

    void* mappedData = nullptr;
    UINT mappedSize = 0;
    if ( slot.Buffer->Map( D3D11IndirectBuffer::M_WRITE_NO_OVERWRITE, &mappedData, &mappedSize ) != XR_SUCCESS ) {
        return {};
    }
    memcpy( static_cast<uint8_t*>(mappedData) + slot.Offset, initData, sizeInBytes );
    slot.Buffer->Unmap();

    FrameIndirectAllocation alloc;
    alloc.Buffer = slot.Buffer.get();
    alloc.OffsetInBytes = slot.Offset;
    slot.Offset = (slot.Offset + sizeInBytes + 3u) & ~3u;
    return alloc;
}

D3D11GraphicsEngine::FrameInstancingAllocation D3D11GraphicsEngine::AcquireFrameInstancingAllocation( FrameInstancingBufferPool& pool,
    unsigned int sizeInBytes,
    const char* debugName ) {
    if ( sizeInBytes == 0 ) {
        return {};
    }

    auto& slot = pool.Slots[pool.FrameIndex];
    const uint32_t requiredCapacity = slot.Offset + sizeInBytes;
    if ( !slot.Buffer || slot.Capacity < requiredCapacity ) {
        const uint32_t newCapacity = std::max<uint32_t>( requiredCapacity + requiredCapacity / 2, 2u * 1024u * 1024u );
        auto newBuffer = std::make_unique<D3D11VertexBuffer>();
        if ( newBuffer->Init( nullptr, newCapacity,
            D3D11VertexBuffer::B_VERTEXBUFFER,
            D3D11VertexBuffer::U_DYNAMIC,
            D3D11VertexBuffer::CA_WRITE,
            (debugName ? debugName : std::string( "FrameInstancingBuffer" )) + std::to_string( pool.FrameIndex ) ) != XR_SUCCESS ) {
            return {};
        }

        if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog ) {
            LogInfo() << "(Re-)created frame instancing ring buffer: " << (debugName ? debugName : "FrameInstancingBuffer")
                << pool.FrameIndex << " (" << newCapacity << " bytes)";
        }
        SetDebugName( newBuffer->GetVertexBuffer().Get(), debugName ? debugName : "FrameInstancingBuffer" );

        slot.Buffer = std::move( newBuffer );
        slot.Capacity = newCapacity;
    }

    FrameInstancingAllocation alloc;
    alloc.Buffer = slot.Buffer.get();
    alloc.OffsetInBytes = slot.Offset;
    // Preserve 16-byte alignment for subsequent per-slice vertex buffer bindings.
    slot.Offset = (slot.Offset + sizeInBytes + 15u) & ~15u;
    return alloc;
}
static const char* beginFrameEventName = "Frame";

void D3D11GraphicsEngine::WaitForFrameLatencyWaitable() {
    if ( !m_lowlatency || !frameLatencyWaitableObject || Engine::IsShuttingDown() ) {
        return;
    }
    ZoneScopedN( "FrameLatencyWaitable" );
    DWORD waitResult = WAIT_IO_COMPLETION;
    while ( waitResult == WAIT_IO_COMPLETION ) {
        waitResult = WaitForSingleObjectEx( frameLatencyWaitableObject, 1000, TRUE );
    }
    if ( waitResult == WAIT_FAILED ) {
        LogError() << "Frame-latency wait failed. GetLastError: " << GetLastError();
        m_lowlatency = false;
        if ( Engine::GAPI ) {
            Engine::GAPI->GetRendererState().RendererSettings.LowLatency = false;
        }
    }
}

int D3D11GraphicsEngine::ResolveFrameLimit() const {
    if ( !Engine::GAPI ) {
        return 0;
    }
    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool windowInactive = !m_isWindowActive || ( OutputWindow && IsIconic( OutputWindow ) );
    int limit = ( windowInactive && settings.EnableInactiveFpsLock ) ? 20 : settings.FpsLimit;
    if ( settings.EnableVSync && !windowInactive ) {
        // Keep F11 VSync behavior free unless user caps below or pauses; still cap paused menus.
        limit = 0;
    }
    if ( Engine::GAPI->IsIngameMenuPaused()
        && !settings.BinkVideoRunning && !Engine::GAPI->IsInSavingLoadingState() ) {
        const int pausedLimit = std::clamp( settings.PausedFpsLimit,
            GothicRendererSettings::PausedFpsLimitMin, GothicRendererSettings::PausedFpsLimitMax );
        limit = limit != 0 ? std::min( limit, pausedLimit ) : pausedLimit;
    }
    return limit;
}

void D3D11GraphicsEngine::FrameLimiterBeginFrame() {
    if ( !m_FrameLimiter ) {
        return;
    }
    if ( const int limit = ResolveFrameLimit(); limit != 0 ) {
        m_FrameLimiter->SetLimit( limit );
        m_FrameLimiter->Start();
    } else {
        m_FrameLimiter->Reset();
    }
}

void D3D11GraphicsEngine::FrameLimiterEndFrame() {
    if ( !m_FrameLimiter || !Engine::GAPI ) {
        return;
    }
    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( !settings.BinkVideoRunning && !Engine::GAPI->IsInSavingLoadingState() ) {
        m_FrameLimiter->Wait();
    }
}

void D3D11GraphicsEngine::PausedFrameLimiterBeginFrame() {
    const bool mainLoopTicked = ( g_MainLoopFrameTick != m_LastSeenMainLoopTick );
    m_LastSeenMainLoopTick = g_MainLoopFrameTick;
    m_PacingPausedFrame = false;

    if ( !g_MainLoopFramePacingInstalled || mainLoopTicked || !Engine::GAPI || !m_PausedFrameLimiter ) {
        return;
    }
    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( settings.BinkVideoRunning || Engine::GAPI->IsInSavingLoadingState() ) {
        return;
    }
    if ( !Engine::GAPI->IsIngameMenuPaused() ) {
        return;
    }
    const int limit = ResolveFrameLimit();
    if ( limit == 0 ) {
        return;
    }
    m_PacingPausedFrame = true;
    WaitForFrameLatencyWaitable();
    m_PausedFrameLimiter->SetLimit( limit );
    m_PausedFrameLimiter->Start();
}

void D3D11GraphicsEngine::PausedFrameLimiterEndFrame() {
    if ( !m_PacingPausedFrame || !m_PausedFrameLimiter ) {
        return;
    }
    m_PacingPausedFrame = false;
    m_PausedFrameLimiter->Wait();
}

/** Called when the game wants to render a new frame */
XRESULT D3D11GraphicsEngine::OnBeginFrame() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context
        || !ShaderManager || !PfxRenderer || !Backbuffer || !Backbuffer->GetRenderTargetView()
        || !BackbufferRTV || !DepthStencilBuffer || !DepthStencilBuffer->GetDepthStencilView()
        || !DepthStencilBufferCopy || !DepthStencilBufferCopy->GetShaderResView()
        || !HDRBackBuffer || !HDRBackBuffer->GetRenderTargetView()
        || !PerObjectMaterialInfoPooledBuffer
        || !m_FrameLimiter ) {
        return XR_FAILED;
    }

    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );

    if ( m_previousResolutionScalePercent < 0 ) {
        m_previousResolutionScalePercent = rendererState.RendererSettings.ResolutionScalePercent;
    }

    rendererState.RendererInfo.RenderStage = STAGE_DRAW_UNKNOWN;
    D3D11PipelineStateCache::InvalidateAll();
    BeginFrameTransientBufferPools();

    if ( NewResolution.x > 0 && NewResolution.y > 0 && NewResolution != Resolution ) {
        if ( OnResize( NewResolution ) != XR_SUCCESS ) {
            return XR_FAILED;
        }
        m_previousResolutionScalePercent = rendererState.RendererSettings.ResolutionScalePercent;

    } else if ( rendererState.RendererSettings.ResolutionScalePercent != m_previousResolutionScalePercent ) {
        if ( RecreateBuffers() == XR_SUCCESS ) {
            m_previousResolutionScalePercent = rendererState.RendererSettings.ResolutionScalePercent;
        }
    }

#ifdef BUILD_SPACER_NET
    rendererState.RendererSettings.EnableInactiveFpsLock = false;
#endif //  BUILD_SPACERNET
    if ( !g_MainLoopFramePacingInstalled ) {
        WaitForFrameLatencyWaitable();
        FrameLimiterBeginFrame();
        FrameMarkStart( beginFrameEventName );
    }
    PausedFrameLimiterBeginFrame();

    SteamOverlay::Update();
#ifdef BUILD_1_12F
    // Keep hidden windows visible on the 1.12f path.
    if ( OutputWindow && IsWindow( OutputWindow )
        && !(GetWindowLongA( OutputWindow, GWL_STYLE ) & WS_VISIBLE) ) {
        ShowWindow( OutputWindow, SW_SHOW );
    }
#endif

    // Manage deferred texture loads here
    // We don't need counting loaded mip maps because
    // gothic unlocks all mip maps only when loading is successful
    // this means we can't have half-loaded textures
    Engine::GAPI->EnterResourceCriticalSection();

    auto& stagingTextures = Engine::GAPI->GetStagingTextures();
    for ( auto& [res, texture] : stagingTextures ) {
        if ( !texture || !res.second ) {
            if ( res.second ) res.second->Release();
            if ( texture ) texture->Release();
            continue;
        }
        GetContext()->CopySubresourceRegion( texture, res.first, 0, 0, 0, res.second, 0, nullptr );
        res.second->Release();
        texture->Release();
    }
    stagingTextures.clear();

    auto& mipMaps = Engine::GAPI->GetMipMapGeneration();
    for ( D3D11Texture* texture : mipMaps ) {
        texture->GenerateMipMaps();
    }
    mipMaps.clear();

    Engine::GAPI->SetFrameProcessedTexturesReady();
    Engine::GAPI->LeaveResourceCriticalSection();

    // Drain completed async skeletal visual extraction tasks and release held Gothic refs on main thread.
    AsyncVisualExtractor::DrainFinished();

    // Notify the shader manager
    ShaderManager->OnFrameStart();

    // UI sprites use counter-clockwise winding.
    SetDefaultStates();
    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rendererState.RasterizerState.SetDirty();
    UpdateRenderStates();
    GetContext()->PSSetSamplers( 0, 1, ClampSamplerState.GetAddressOf() );

    // Bind the backbuffer before the initial menu UI.

    SetViewport( ViewportInfo( 0, 0, GetBackbufferResolution() ) );
    GetContext()->OMSetRenderTargets( 1, Backbuffer->GetRenderTargetView().GetAddressOf(), nullptr);

    // Reset Render States for HUD
    Engine::GAPI->ResetRenderStates();

    SetActivePixelShader( PShaderID::PS_Simple );
    SetActiveVertexShader( VShaderID::VS_Ex );

    return XR_SUCCESS;
}

/** Called when the game ended it's frame */
XRESULT D3D11GraphicsEngine::OnEndFrame() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context || !SwapChain || !PfxRenderer
        || !PerObjectMaterialInfoPooledBuffer || !m_FrameLimiter ) {
        PresentPending = false;
        return XR_FAILED;
    }
    auto& renderInfo = Engine::GAPI->GetRendererState().RendererInfo;
    renderInfo.RenderStage = STAGE_DRAW_PRESENT;
    Present();

    RenderedVobs.clear();
    GetPfxRenderer()->OnEndFrame();
    Engine::GAPI->ResetVobFrameStats();
    EndFrameTransientBufferPools();
    if ( !g_MainLoopFramePacingInstalled ) {
        FrameMarkEnd( beginFrameEventName );
        FrameLimiterEndFrame();
    }
    PausedFrameLimiterEndFrame();
    return XR_SUCCESS;
}

/** Called when the game wants to clear the bound rendertarget */
XRESULT D3D11GraphicsEngine::Clear( const float4& color ) {
    const Microsoft::WRL::ComPtr<ID3D11DeviceContext1>& context = GetContext();
    if ( Engine::IsShuttingDown() || !context || !DepthStencilBuffer
        || !m_SwapchainDepthStencilBuffer || !HDRBackBuffer || !Backbuffer
        || !DepthStencilBuffer->GetDepthStencilView()
        || !m_SwapchainDepthStencilBuffer->GetDepthStencilView()
        || !HDRBackBuffer->GetRenderTargetView() || !Backbuffer->GetRenderTargetView() ) {
        return XR_FAILED;
    }
    context->ClearDepthStencilView( DepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );
    context->ClearDepthStencilView( m_SwapchainDepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );

    const float clearColor[4] = { 0.f, 0.f, 0.f, 0.f };
    context->ClearRenderTargetView( HDRBackBuffer->GetRenderTargetView().Get(), clearColor );
    context->ClearRenderTargetView( Backbuffer->GetRenderTargetView().Get(), clearColor );

    return XR_SUCCESS;
}

/** Fetches a list of available display modes */
XRESULT D3D11GraphicsEngine::FetchDisplayModeList() {
#pragma warning(push)
#pragma warning(disable: 6320)
    // First try to get display resolutions through DXGI
    // if it for some reason fails get resolutions through WinApi
    __try {
        XRESULT result = FetchDisplayModeListDXGI();
        if ( result == XR_FAILED || CachedDisplayModes.size() <= 1 ) {
            CachedDisplayModes.clear();
            result = FetchDisplayModeListWindows();
        }
        return result;
    } __except ( EXCEPTION_EXECUTE_HANDLER ) {
        return FetchDisplayModeListWindows();
    }
#pragma warning(pop)
}

XRESULT D3D11GraphicsEngine::FetchDisplayModeListDXGI() {
    if ( !DXGIAdapter2 ) {
        CachedDisplayModes.emplace_back( Resolution.x, Resolution.y );
        return XR_FAILED;
    }

    Microsoft::WRL::ComPtr<IDXGIOutput> output11;
    Microsoft::WRL::ComPtr<IDXGIOutput1> output;

    DXGIAdapter2->EnumOutputs( 0, output11.GetAddressOf() );
    HRESULT hr = output11.As( &output );
    if ( !output.Get() || FAILED( hr ) ) {
        CachedDisplayModes.emplace_back( Resolution.x, Resolution.y );
        return XR_FAILED;
    }

    UINT numModes = 0;
    hr = output->GetDisplayModeList1( DXGI_FORMAT_ENGINE_SWAPCHAIN , 0, &numModes, nullptr );
    if ( FAILED( hr ) || numModes == 0 ) {
        CachedDisplayModes.emplace_back( Resolution.x, Resolution.y );
        return XR_FAILED;
    }

    std::unique_ptr<DXGI_MODE_DESC1[]> displayModes = std::make_unique<DXGI_MODE_DESC1[]>( numModes );
    hr = output->GetDisplayModeList1( DXGI_FORMAT_ENGINE_SWAPCHAIN , 0, &numModes, displayModes.get() );
    if ( FAILED( hr ) ) {
        CachedDisplayModes.emplace_back( Resolution.x, Resolution.y );
        return XR_FAILED;
    }

    DEVMODEA devMode = {};
    devMode.dmSize = sizeof( DEVMODEA );
    DWORD currentRefreshRate = 0;
    if ( EnumDisplaySettingsA( nullptr, ENUM_CURRENT_SETTINGS, &devMode ) ) {
        currentRefreshRate = devMode.dmDisplayFrequency;
    }

    CachedDisplayModes.reserve( numModes );
    for ( UINT i = 0; i < numModes; i++ ) 	{
        DXGI_MODE_DESC1& displayMode = displayModes[i];
        if ( static_cast<UINT>(Resolution.x) == displayMode.Width && static_cast<UINT>(Resolution.y) == displayMode.Height ) {
            DWORD displayRefreshRate = static_cast<DWORD>(displayMode.RefreshRate.Numerator / displayMode.RefreshRate.Denominator);
            if ( currentRefreshRate >= (displayRefreshRate - 2) && currentRefreshRate <= (displayRefreshRate + 2) ) {
                CachedRefreshRate.Numerator = displayMode.RefreshRate.Numerator;
                CachedRefreshRate.Denominator = displayMode.RefreshRate.Denominator;
            }
        }

        if ( displayMode.Width >= 800 && displayMode.Height >= 600 ) {
            DisplayModeInfo info( static_cast<int>(displayMode.Width), static_cast<int>(displayMode.Height) );
            auto it = std::find_if( CachedDisplayModes.begin(), CachedDisplayModes.end(),
                [&info]( DisplayModeInfo& a ) { return (a.Width == info.Width && a.Height == info.Height); } );
            if ( it == CachedDisplayModes.end() ) {
                CachedDisplayModes.push_back( info );
            }
        }
    }
    CachedDisplayModes.shrink_to_fit();
    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::FetchDisplayModeListWindows() {
    for ( DWORD i = 0;; ++i ) {
        DEVMODEA devmode = {};
        devmode.dmSize = sizeof( DEVMODEA );
        devmode.dmDriverExtra = 0;
        if ( !EnumDisplaySettingsA( nullptr, i, &devmode ) || (devmode.dmFields & DM_BITSPERPEL) != DM_BITSPERPEL )
            break;

        if ( devmode.dmBitsPerPel < 24 )
            continue;

        if ( devmode.dmPelsWidth >= 800 && devmode.dmPelsHeight >= 600 ) {
            DisplayModeInfo info( static_cast<int>(devmode.dmPelsWidth), static_cast<int>(devmode.dmPelsHeight) );
            auto it = std::find_if( CachedDisplayModes.begin(), CachedDisplayModes.end(),
                [&info]( DisplayModeInfo& a ) { return (a.Width == info.Width && a.Height == info.Height); } );
            if ( it == CachedDisplayModes.end() ) {
                CachedDisplayModes.push_back( info );
            }
        }
    }
    return XR_SUCCESS;
}

/** Returns a list of available display modes */
XRESULT
D3D11GraphicsEngine::GetDisplayModeList( std::vector<DisplayModeInfo>* modeList,
    bool includeSuperSampling ) {
    modeList->reserve( CachedDisplayModes.size() );
    for ( DisplayModeInfo& mode : CachedDisplayModes ) {
        modeList->push_back( mode );
    }
    if ( includeSuperSampling ) {
        // Put supersampling resolutions in, up to just below 8k
        int i = 2;
        DisplayModeInfo ssBase = modeList->back();
        while ( ssBase.Width * i < 8192 && ssBase.Height * i < 8192 ) {
            DisplayModeInfo info( static_cast<int>(ssBase.Width * i), static_cast<int>(ssBase.Height * i) );
            modeList->push_back( info );
            ++i;
        }
    }

    return XR_SUCCESS;
}

void RenderVelocity(D3D11GraphicsEngine* engine,
    const GothicRendererSettings& settings,
    const ComPtr<ID3D11RenderTargetView>& rtv)
{
    auto ps = engine->GetShaderManager().GetPShader(PShaderID::PS_PFX_VelocityDebug);

    VelocityDebugConstantBuffer cb = {};
    cb.Amplification = 100;

    ps->GetBuffer( "VelocityDebugCB" ).Update( &cb ).Bind();
    ps->Apply();

    engine->GetPfxRenderer()->CopyTextureToRTV(
        engine->GetVelocityBuffer()->GetShaderResView(),
        rtv,
        engine->GetBackbufferResolution(),
        /* useCustomPS: */ true);
}

/** Presents the current frame to the screen */
XRESULT D3D11GraphicsEngine::Present() {
    ZoneScoped;
    auto failPresent = [this]() {
        PresentPending = false;
        TracyD3D11Collect( s_tracyD3D11Ctx );
        return XR_FAILED;
    };

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context || !SwapChain
        || !PfxRenderer || !ShaderManager || !Backbuffer || !BackbufferRTV
        || !Backbuffer->GetShaderResView() || !Backbuffer->GetRenderTargetView()
        || !DepthStencilBuffer || !DepthStencilBufferCopy
        || !DepthStencilBuffer->GetTexture() || !DepthStencilBufferCopy->GetTexture()
        || !m_FrameLimiter
        || m_swapchainResolution.x <= 0 || m_swapchainResolution.y <= 0
        || GetBackbufferResolution().x <= 0 || GetBackbufferResolution().y <= 0 ) {
        return failPresent();
    }

    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;

    INT2 presentContentSize = m_swapchainResolution;
    INT2 presentContentOffset( 0, 0 );
    const INT2 logicalFrameSize = GetBackbufferResolution();
    const bool aspectFitPresentation =
        logicalFrameSize.x != m_swapchainResolution.x
        || logicalFrameSize.y != m_swapchainResolution.y;

    if ( aspectFitPresentation ) {
        const float sourceAspect = static_cast<float>(logicalFrameSize.x) / static_cast<float>(logicalFrameSize.y);
        const float targetAspect = static_cast<float>(m_swapchainResolution.x) / static_cast<float>(m_swapchainResolution.y);
        if ( targetAspect > sourceAspect ) {
            presentContentSize.y = m_swapchainResolution.y;
            presentContentSize.x = std::max( 1, static_cast<int>(std::lround(
                static_cast<float>(presentContentSize.y) * sourceAspect )) );
            presentContentOffset.x = (m_swapchainResolution.x - presentContentSize.x) / 2;
        } else if ( targetAspect < sourceAspect ) {
            presentContentSize.x = m_swapchainResolution.x;
            presentContentSize.y = std::max( 1, static_cast<int>(std::lround(
                static_cast<float>(presentContentSize.x) / sourceAspect )) );
            presentContentOffset.y = (m_swapchainResolution.y - presentContentSize.y) / 2;
        }
    }

    TextureHandle fittedPresentation;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> presentationRTV = BackbufferRTV;
    if ( aspectFitPresentation ) {
        fittedPresentation = PfxRenderer->GetBackbufferTempBuffer();
        if ( !fittedPresentation || !fittedPresentation->GetRenderTargetView() ) {
            return failPresent();
        }
        presentationRTV = fittedPresentation->GetRenderTargetView();
    }

    if ( !presentationRTV ) {
        return failPresent();
    }

    SetViewport( ViewportInfo( 0, 0, GetBackbufferResolution() ) );
    SetDefaultStates();
    UpdateRenderStates();

    {
        auto _ = RecordGraphicsEvent( GE_NAME( "Blit onto Swapchain" ) );
        SetActivePixelShader( PShaderID::PS_PFX_GammaCorrectInv );
        if ( !ActivePS ) {
            return failPresent();
        }
        ActivePS->Apply();

        GammaCorrectConstantBuffer gcb = {};
        gcb.G_Gamma = Engine::GAPI->GetGammaValue();
        gcb.G_Brightness = Engine::GAPI->GetBrightnessValue();
        gcb.G_Pad = Engine::GAPI->GetSaturationValue();
        gcb.G_OutputDitherStrength = aspectFitPresentation ? 0.0f : 1.0f / 255.0f;
        ActivePS->GetBuffer( "GammaCorrectConstantBuffer" ).Update( &gcb ).Bind();

        BlueNoiseTexture->BindToPixelShader( 1 );

        PfxRenderer->CopyTextureToRTV( Backbuffer->GetShaderResView(), presentationRTV, {}, true );

        ID3D11ShaderResourceView* nullOutputNoise = nullptr;
        GetContext()->PSSetShaderResources( 1, 1, &nullOutputNoise );

        static int show_velocity = 0;
        if ( settings.DebugSettings.Velocity.DisplayVelocity || show_velocity == 2 ) {
            RenderVelocity( this, settings, presentationRTV );
        }

        GetContext()->OMSetRenderTargets( 1, presentationRTV.GetAddressOf(), nullptr );
    }

    if ( Engine::ImGuiHandle ) {
        SetDefaultStates();
        UpdateRenderStates();
        if ( Engine::ImGuiHandle->Initiated ) {
            Engine::ImGuiHandle->RenderLoop();
        }
    }

    if ( aspectFitPresentation ) {
        // ImGui is part of the logical frame. Scale that completed frame uniformly
        // into the physical borderless swapchain and keep the unused area black.
        ID3D11ShaderResourceView* nullPresentationSRV = nullptr;
        GetContext()->PSSetShaderResources( 0, 1, &nullPresentationSRV );
        GetContext()->OMSetRenderTargets( 0, nullptr, nullptr );
        SetDefaultStates();
        UpdateRenderStates();
        const float black[4] = {};
        GetContext()->ClearRenderTargetView( BackbufferRTV.Get(), black );
        auto outputDitherPS = ShaderManager->GetPShader( PShaderID::PS_PFX_OutputDither );
        if ( !outputDitherPS ) {
            return failPresent();
        }
        outputDitherPS->Apply();
        BlueNoiseTexture->BindToPixelShader( 1 );
        PfxRenderer->CopyTextureToRTV(
            fittedPresentation->GetShaderResView(), BackbufferRTV,
            presentContentSize, true, presentContentOffset );
        ID3D11ShaderResourceView* nullOutputNoise = nullptr;
        GetContext()->PSSetShaderResources( 1, 1, &nullOutputNoise );
        GetContext()->OMSetRenderTargets( 1, BackbufferRTV.GetAddressOf(), nullptr );
    }

    GetContext()->CopyResource(
        DepthStencilBuffer->GetTexture().Get(),
        DepthStencilBufferCopy->GetTexture().Get() );

    if ( Engine::GAPI->GetMainThreadID() != GetCurrentThreadId() ) {
        GetContext()->Flush();
        PresentPending = false;
        return XR_SUCCESS;
    }

    bool vsync = settings.EnableVSync;
    if ( settings.BinkVideoRunning || Engine::GAPI->IsInSavingLoadingState() ) {
        vsync = false;
    }

    UINT presentFlags = 0u;
    bool isOccludedOrMinimized = ( OutputWindow && IsIconic( OutputWindow ) );
    if ( m_flipWithTearing && !vsync && !isOccludedOrMinimized ) {
        presentFlags |= DXGI_PRESENT_ALLOW_TEARING;
    }
    HRESULT hr = SwapChain->Present( vsync ? 1u : 0u, presentFlags );

    if ( hr == DXGI_STATUS_OCCLUDED ) {
        // Window is completely occluded or minimized to taskbar. Yield CPU/GPU time gracefully:
        Sleep( 10 );
        PresentPending = false;
        return XR_SUCCESS;
    }

    if ( hr == DXGI_ERROR_DEVICE_REMOVED ) {
        switch ( GetDevice()->GetDeviceRemovedReason() ) {
        case DXGI_ERROR_DEVICE_HUNG:
            LogErrorBox() << "Device Removed! (DXGI_ERROR_DEVICE_HUNG)";
            exit( 0 );
            break;
        case DXGI_ERROR_DEVICE_REMOVED:
            LogErrorBox() << "Device Removed! (DXGI_ERROR_DEVICE_REMOVED)";
            exit( 0 );
            break;
        case DXGI_ERROR_DEVICE_RESET:
            LogErrorBox() << "Device Removed! (DXGI_ERROR_DEVICE_RESET)";
            exit( 0 );
            break;
        case DXGI_ERROR_DRIVER_INTERNAL_ERROR:
            LogErrorBox() << "Device Removed! (DXGI_ERROR_DRIVER_INTERNAL_ERROR)";
            exit( 0 );
            break;
        case DXGI_ERROR_INVALID_CALL:
            LogErrorBox() << "Device Removed! (DXGI_ERROR_INVALID_CALL)";
            exit( 0 );
            break;
        case S_OK:
            LogInfo() << "Device removed, but we're fine!";
            break;
        default:
            LogWarnBox() << "Device Removed! (Unknown reason)";
        }
    } else if ( hr == DXGI_ERROR_INVALID_CALL ) {
        // Can occur transiently during window mode or minimize transitions with tearing flags:
        LogWarn() << "SwapChain::Present returned DXGI_ERROR_INVALID_CALL (transient window state transition).";
        PresentPending = false;
        return XR_SUCCESS;
    } else if ( FAILED( hr ) ) {
        LogError() << "SwapChain::Present failed! HRESULT: " << std::hex << hr;
        PresentPending = false;
        TracyD3D11Collect( s_tracyD3D11Ctx );
        return XR_FAILED;
    }

    PresentPending = false;
    TracyD3D11Collect( s_tracyD3D11Ctx );
    return XR_SUCCESS;
}

/** Called to set the current viewport */
XRESULT D3D11GraphicsEngine::SetViewport( const ViewportInfo& viewportInfo ) {
    if ( !Context || Engine::IsShuttingDown() ) {
        return XR_FAILED;
    }
    // Set the viewport
    D3D11_VIEWPORT viewport = {};

    viewport.TopLeftX = static_cast<float>(viewportInfo.TopLeftX);
    viewport.TopLeftY = static_cast<float>(viewportInfo.TopLeftY);
    viewport.Width = static_cast<float>(viewportInfo.Width);
    viewport.Height = static_cast<float>(viewportInfo.Height);
    viewport.MinDepth = viewportInfo.MinZ;
    viewport.MaxDepth = viewportInfo.MaxZ;

    GetContext()->RSSetViewports( 1, &viewport );

    return XR_SUCCESS;
}

/** Draws a vertexbuffer, non-indexed */
XRESULT D3D11GraphicsEngine::DrawVertexBuffer( D3D11VertexBuffer* vb, unsigned int numVertices, unsigned int stride ) {
#ifdef RECORD_LAST_DRAWCALL
    g_LastDrawCall.Type = DrawcallInfo::VB;
    g_LastDrawCall.NumElements = numVertices;
    g_LastDrawCall.BaseVertexLocation = 0;
    g_LastDrawCall.BaseIndexLocation = 0;
    if ( !g_LastDrawCall.Check() ) return XR_SUCCESS;
#endif

    UINT offset = 0;
    UINT uStride = stride;
    Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

    // Draw the mesh
    Context->Draw( numVertices, 0 );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        numVertices / 3;

    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawVertexBufferIndexed( D3D11VertexBuffer* vb,
    D3D11VertexBuffer* ib,
    unsigned int numIndices,
    unsigned int indexOffset ) {
#ifdef RECORD_LAST_DRAWCALL
    g_LastDrawCall.Type = DrawcallInfo::VB_IX;
    g_LastDrawCall.NumElements = numIndices;
    g_LastDrawCall.BaseVertexLocation = 0;
    g_LastDrawCall.BaseIndexLocation = indexOffset;
    if ( !g_LastDrawCall.Check() ) return XR_SUCCESS;
#endif

    if ( vb ) {
        UINT offset = 0;
        UINT uStride = sizeof( ExVertexStruct );
        Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );
    }

    if ( numIndices ) {
        // Draw the mesh
        Context->DrawIndexed( numIndices, indexOffset, 0 );

        Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
            numIndices / 3;
    }
    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawVertexBufferIndexedUINT(
    D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices,
    unsigned int indexOffset ) {
#ifdef RECORD_LAST_DRAWCALL
    g_LastDrawCall.Type = DrawcallInfo::VB_IX_UINT;
    g_LastDrawCall.NumElements = numIndices;
    g_LastDrawCall.BaseVertexLocation = 0;
    g_LastDrawCall.BaseIndexLocation = indexOffset;
    if ( !g_LastDrawCall.Check() ) return XR_SUCCESS;
#endif

    if ( vb ) {
        UINT offset = 0;
        UINT uStride = sizeof( ExVertexStruct );
        Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );
    }

    if ( numIndices ) {
        // Draw the mesh
        Context->DrawIndexed( numIndices, indexOffset, 0 );

        Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
            numIndices / 3;
    }

    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawDynamicVertexBufferIndexed(std::vector<ExVertexStruct>& vertices,
    D3D11VertexBuffer* ib, unsigned int numIndices, unsigned int indexOffset)
{
    const size_t requiredSize = std::max(vertices.size(), size_t(200)) * sizeof( ExVertexStruct );
    if ( !DynamicVertexBuffer || DynamicVertexBuffer->GetSizeInBytes() < requiredSize ) {
        DynamicVertexBuffer.reset( new D3D11VertexBuffer );
        DynamicVertexBuffer->Init(nullptr, requiredSize,
                D3D11VertexBuffer::B_VERTEXBUFFER, D3D11VertexBuffer::U_DYNAMIC,
                D3D11VertexBuffer::CA_WRITE );
    }
    DynamicVertexBuffer->UpdateBuffer( vertices.data(), vertices.size() * sizeof( ExVertexStruct ) );

    return DrawVertexBufferIndexed( DynamicVertexBuffer.get(), ib, numIndices, indexOffset );
}

/** Draws a vertexbuffer, instanced */
XRESULT D3D11GraphicsEngine::DrawVertexBufferInstanced(
    D3D11VertexBuffer* vb, unsigned int numVertices,
    unsigned int numInstances, unsigned int stride ) {
#ifdef RECORD_LAST_DRAWCALL
    g_LastDrawCall.Type = DrawcallInfo::VB;
    g_LastDrawCall.NumElements = numVertices;
    g_LastDrawCall.BaseVertexLocation = 0;
    g_LastDrawCall.BaseIndexLocation = 0;
    if ( !g_LastDrawCall.Check() ) return XR_SUCCESS;
#endif

    UINT offset = 0;
    UINT uStride = stride;
    Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

    // Draw the mesh
    Context->DrawInstanced( numVertices, numInstances, 0, 0 );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        numVertices / 3;

    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawVertexBufferInstancedIndexed(
    D3D11VertexBuffer* vb, D3D11VertexBuffer* ib,
    unsigned int numIndices, unsigned int numInstances,
    unsigned int indexOffset ) {
#ifdef RECORD_LAST_DRAWCALL
    g_LastDrawCall.Type = DrawcallInfo::VB_IX;
    g_LastDrawCall.NumElements = numIndices;
    g_LastDrawCall.BaseVertexLocation = 0;
    g_LastDrawCall.BaseIndexLocation = indexOffset;
    if ( !g_LastDrawCall.Check() ) return XR_SUCCESS;
#endif

    if ( vb ) {
        UINT offset = 0;
        UINT uStride = sizeof( ExVertexStruct );
        Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );
    }

    if ( numIndices ) {
        // Draw the mesh
        Context->DrawIndexedInstanced( numIndices, numInstances, indexOffset, 0, 0 );

        Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
            numIndices / 3;
    }
    return XR_SUCCESS;
}

/** Binds viewport information to the given constantbuffer slot */
XRESULT D3D11GraphicsEngine::BindViewportInformation( VShaderID shader,
    int slot ) {
    D3D11_VIEWPORT vp;
    UINT num = 1;
    GetContext()->RSGetViewports( &num, &vp );

    // Update viewport information
    float scale =
        Engine::GAPI->GetRendererState().RendererSettings.GothicUIScale;
    Temp2Float2[0].x = vp.TopLeftX / scale;
    Temp2Float2[0].y = vp.TopLeftY / scale;
    Temp2Float2[1].x = vp.Width / scale;
    Temp2Float2[1].y = vp.Height / scale;

    auto vs = ShaderManager->GetVShader( shader );

    if ( vs ) {
        vs->GetBuffer( "Viewport" ).Update( Temp2Float2 ).Bind();
    }

    return XR_SUCCESS;
}

/** Draws a screen fade effects */
XRESULT D3D11GraphicsEngine::DrawScreenFade( void* c ) {
    zCCamera* camera = reinterpret_cast<zCCamera*>(c);

    bool ResetStates = false;
    if ( camera->HasCinemaScopeEnabled() ) {
        camera->ResetCinemaScopeEnabled();
        ResetStates = true;

        zColor cinemaScopeColor = camera->GetCinemaScopeColor();

        // Default states
        SetDefaultStates();
        Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
        Engine::GAPI->GetRendererState().BlendState.SetDirty();
        Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
        Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
        Engine::GAPI->GetRendererState().DepthState.SetDirty();

        SetActivePixelShader( PShaderID::PS_PFX_CinemaScope );
        ActivePS->Apply();

        SetActiveVertexShader( VShaderID::VS_CinemaScope );
        ActiveVS->Apply();

        ScreenFadeConstantBuffer colorBuffer;
        colorBuffer.GA_Alpha = cinemaScopeColor.bgra.alpha * inv255f;
        colorBuffer.GA_Pad.x = cinemaScopeColor.bgra.r * inv255f;
        colorBuffer.GA_Pad.y = cinemaScopeColor.bgra.g * inv255f;
        colorBuffer.GA_Pad.z = cinemaScopeColor.bgra.b * inv255f;
        ActivePS->GetBuffer( "AlphaBlendInfo" ).Update( &colorBuffer ).Bind();

        UpdateRenderStates();
        D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
        GetContext()->Draw( 12, 0 );
    }

    if ( camera->HasScreenFadeEnabled() ) {
        camera->ResetScreenFadeEnabled();
        ResetStates = true;

        bool haveTexture = true;
        zCMaterial* material = reinterpret_cast<zCMaterial*>(camera->GetPolyMaterial());
        if ( zCTexture* texture = material->GetAniTexture() ) {
            if ( texture->CacheIn( 0.6f ) == zRES_CACHED_IN )
                texture->Bind( 0 );
            else
                goto Continue_ResetState;
        }
        else
            haveTexture = false;

        zColor screenFadeColor = camera->GetScreenFadeColor();

        // Default states
        SetDefaultStates();
        switch ( camera->GetScreenFadeBlendFunc() ) {
            case zRND_ALPHA_FUNC_BLEND:
            case zRND_ALPHA_FUNC_BLEND_TEST:
            case zRND_ALPHA_FUNC_SUB: {
                Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
                Engine::GAPI->GetRendererState().BlendState.SetDirty();
                break;
            }
            case zRND_ALPHA_FUNC_ADD: {
                Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
                Engine::GAPI->GetRendererState().BlendState.SetDirty();
                break;
            }
            case zRND_ALPHA_FUNC_MUL: {
                Engine::GAPI->GetRendererState().BlendState.SetModulateBlending();
                Engine::GAPI->GetRendererState().BlendState.SetDirty();
                break;
            }
            case zRND_ALPHA_FUNC_MUL2: {
                Engine::GAPI->GetRendererState().BlendState.SetModulate2Blending();
                Engine::GAPI->GetRendererState().BlendState.SetDirty();
                break;
            }
        }
        Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
        Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
        Engine::GAPI->GetRendererState().DepthState.SetDirty();

        if ( haveTexture )
            SetActivePixelShader( PShaderID::PS_PFX_Alpha_Blend );
        else
            SetActivePixelShader( PShaderID::PS_PFX_CinemaScope );

        ActivePS->Apply();

        SetActiveVertexShader( VShaderID::VS_PFX );
        ActiveVS->Apply();

        ScreenFadeConstantBuffer colorBuffer;
        colorBuffer.GA_Alpha = screenFadeColor.bgra.alpha * inv255f;
        colorBuffer.GA_Pad.x = screenFadeColor.bgra.r * inv255f;
        colorBuffer.GA_Pad.y = screenFadeColor.bgra.g * inv255f;
        colorBuffer.GA_Pad.z = screenFadeColor.bgra.b * inv255f;
        ActivePS->GetBuffer( "AlphaBlendInfo" ).Update( &colorBuffer ).Bind();

        PfxRenderer->DrawFullScreenQuad();
    }

    Continue_ResetState:
    if ( ResetStates ) {
        // UI sprites use counter-clockwise winding.
        SetDefaultStates();
        Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
        Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
        UpdateRenderStates();
    }
    return XR_SUCCESS;
}

/** Draws a vertexarray, non-indexed (HUD, 2D)*/
XRESULT D3D11GraphicsEngine::DrawVertexArray( ExVertexStruct* vertices,
    unsigned int numVertices,
    unsigned int startVertex,
    unsigned int stride ) {
    UpdateRenderStates();
    auto vShader = ActiveVS;
    // Bind the FF-Info to the first PS slot
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    SetupVS_ExMeshDrawCall();

    const unsigned int neededBytes = stride * numVertices;
    FrameInstancingAllocation uiAlloc = AcquireFrameInstancingAllocation( m_UIVertexPool, neededBytes, "UIVertexRing" );
    if ( !uiAlloc.Buffer ) {
        return XR_FAILED;
    }

    void* mappedData = nullptr;
    UINT mappedSize = 0;
    if ( XR_SUCCESS != uiAlloc.Buffer->Map( D3D11VertexBuffer::M_WRITE_NO_OVERWRITE, &mappedData, &mappedSize ) ) {
        return XR_FAILED;
    }
    memcpy( static_cast<byte*>(mappedData) + uiAlloc.OffsetInBytes, vertices, neededBytes );
    uiAlloc.Buffer->Unmap();

    UINT offset = uiAlloc.OffsetInBytes;
    UINT uStride = stride;
    GetContext()->IASetVertexBuffers( 0, 1, uiAlloc.Buffer->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

    // Draw the mesh
    GetContext()->Draw( numVertices, startVertex );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        numVertices / 3;

    return XR_SUCCESS;
}

/** Draws a vertexarray, indexed */
XRESULT D3D11GraphicsEngine::DrawIndexedVertexArray( ExVertexStruct* vertices,
    unsigned int numVertices,
    D3D11VertexBuffer* ib,
    unsigned int numIndices,
    unsigned int stride ) {

    UpdateRenderStates();
    auto vShader = ActiveVS;

    // Bind the FF-Info to the first PS slot
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    SetupVS_ExMeshDrawCall();

    D3D11_BUFFER_DESC desc;
    TempVertexBuffer->GetVertexBuffer()->GetDesc( &desc );

    EnsureTempVertexBufferSize( TempVertexBuffer, stride * numVertices );
    TempVertexBuffer->UpdateBuffer( vertices, stride * numVertices );

    UINT offset = 0;
    UINT uStride = stride;
    ID3D11Buffer* buffers[2] = {
        TempVertexBuffer->GetVertexBuffer().Get(),
        ib->GetVertexBuffer().Get(),
    };
    GetContext()->IASetVertexBuffers( 0, 2, buffers, &uStride, &offset );

    // Draw the mesh
    GetContext()->DrawIndexed( numIndices, 0, 0 );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        numVertices / 3;

    return XR_SUCCESS;
}

/** Draws a vertexbuffer, non-indexed, binding the FF-Pipe values */
XRESULT D3D11GraphicsEngine::DrawVertexBufferFF( D3D11VertexBuffer* vb,
    unsigned int numVertices,
    unsigned int startVertex,
    unsigned int stride ) {
    SetupVS_ExMeshDrawCall();

    // Bind the FF-Info to the first PS slot
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    UINT offset = 0;
    UINT uStride = stride;
    GetContext()->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

    // Draw the mesh
    GetContext()->Draw( numVertices, startVertex );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        numVertices / 3;

    return XR_SUCCESS;
}

/** Sets up texture with normalmap and fxmap for rendering */
bool D3D11GraphicsEngine::BindTextureNRFX( zCTexture* tex, bool bindShader, bool updateMaterialInfo, float materialClassMarker, const zCVob* sourceVob ) {
    if ( !tex || tex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
        return false;
    }

    MyDirectDrawSurface7* surface = tex->GetSurface();
    D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
    if ( !surface || !engineTex ) {
        return false;
    }

    ID3D11ShaderResourceView* srvs[4] = {
        engineTex->GetShaderResourceView().Get(),
        nullptr,
        nullptr,
        nullptr,
    };

    // Select shader
    if ( bindShader ) {
        BindShaderForTexture( tex );
    }

    MaterialInfo* info = nullptr;
    if ( updateMaterialInfo ) {
        info = Engine::GAPI->GetMaterialInfoFrom( tex );

        if ( info->buffer.SpecularIntensity != 0.05f ) {
            info->buffer.SpecularIntensity = 0.05f;
        }
    }

    // Bind a normalmap only when the material explicitly allows one and a real map exists.
    srvs[1] = GetMaterialNormalmapSRV( surface, info );

    if ( info && GetActivePS() ) {
        auto materialBuffer = GetEffectiveMaterialBuffer( info, surface );
        if ( materialClassMarker != 0.0f ) {
            materialBuffer.Color.w = materialClassMarker;
        }
        if ( materialClassMarker < -1.10f && materialClassMarker > -1.45f ) {
            float actorSnow = 0.0f;
            float actorWet = 0.0f;
            if ( sourceVob ) {
                Engine::GAPI->GetActorWeatherState( sourceVob, actorSnow, actorWet );
            }
            materialBuffer.WetGroundSSRStrength = actorSnow;
            materialBuffer.Padding2 = actorWet;
        }
        BindPerObjectMaterialCB( 2, &materialBuffer, sizeof( materialBuffer ) );
    }

    if ( D3D11Texture* fxmap = surface->GetFxMap() ) {
        srvs[2] = fxmap->GetShaderResourceView().Get();
        fxmap->BindToPixelShader( 2 );
    }
    srvs[3] = GetParallaxDisplacementSRV( surface, info );
    GetContext()->PSSetShaderResources( 0, 3, srvs );
    GetContext()->PSSetShaderResources( 13, 1, &srvs[3] );

    return true;
}

static bool IsUntexturedOrDefaultTexture( zCTexture* tex ) {
    if ( !tex ) {
        return true;
    }
    std::string_view name = tex->GetNameView();
    if ( name.empty() ) {
        return true;
    }
    return (name.size() >= 7 && (
        (name[0] == 'D' || name[0] == 'd') &&
        (name[1] == 'E' || name[1] == 'e') &&
        (name[2] == 'F' || name[2] == 'f') &&
        (name[3] == 'A' || name[3] == 'a') &&
        (name[4] == 'U' || name[4] == 'u') &&
        (name[5] == 'L' || name[5] == 'l') &&
        (name[6] == 'T' || name[6] == 't')
    ));
}

D3D11Texture* D3D11GraphicsEngine::GetSolidColorTexture( uint32_t bgraColor ) {
    static std::unordered_map<uint32_t, std::unique_ptr<D3D11Texture>> s_solidColorTextures;
    auto it = s_solidColorTextures.find( bgraColor );
    if ( it != s_solidColorTextures.end() ) {
        return it->second.get();
    }
    auto tex = std::make_unique<D3D11Texture>();
    char nameBuf[64];
    sprintf_s( nameBuf, "SOLID_COLOR_0x%08X.static-memory", bgraColor );
    if ( tex->Init( { 1, 1 }, D3D11Texture::ETextureFormat::TF_B8G8R8A8, 1, &bgraColor, nameBuf ) != XR_SUCCESS ) {
        return GetWhiteTexture();
    }
    D3D11Texture* raw = tex.get();
    s_solidColorTextures.emplace( bgraColor, std::move( tex ) );
    return raw;
}

bool D3D11GraphicsEngine::BindUntexturedSkeletalMaterial( zCMaterial* mat, SkeletalVobInfo* vi, float materialClassMarker, bool bindShader ) {
    (void)vi;
    const uint32_t bgraColor = mat ? (mat->GetColor() | 0xFF000000) : 0xFF000000;

    D3D11Texture* solidTex = GetSolidColorTexture( bgraColor );
    if ( !solidTex || !solidTex->GetShaderResourceView().Get() ) {
        solidTex = GetWhiteTexture();
    }
    if ( !solidTex || !solidTex->GetShaderResourceView().Get() ) {
        return false;
    }

    if ( bindShader ) {
        const bool linZ = (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches & GSWITCH_LINEAR_DEPTH) != 0;
        SetActivePixelShader( linZ ? PShaderID::PS_LinDepth : PShaderID::PS_Diffuse );
        if ( ActivePS ) {
            ActivePS->Apply();
        }
    }

    MaterialInfo::Buffer materialBuffer = {};
    materialBuffer.SpecularIntensity = 0.08f;
    materialBuffer.SpecularPower = 20.0f;
    materialBuffer.NormalmapStrength = 0.0f;
    materialBuffer.DisplacementFactor = 0.0f;
    materialBuffer.WetGroundSSRStrength = 0.0f;
    materialBuffer.Padding2 = 0.0f;
    materialBuffer.Color = float4( 1.0f, 1.0f, 1.0f, materialClassMarker );
    if ( vi && vi->Vob && materialClassMarker < -1.10f && materialClassMarker > -1.45f ) {
        float actorSnow = 0.0f;
        float actorWet = 0.0f;
        Engine::GAPI->GetActorWeatherState( vi->Vob, actorSnow, actorWet );
        materialBuffer.WetGroundSSRStrength = actorSnow;
        materialBuffer.Padding2 = actorWet;
    }

    if ( GetActivePS() ) {
        BindPerObjectMaterialCB( 2, &materialBuffer, sizeof( materialBuffer ) );
    }

    ID3D11ShaderResourceView* srvs[3] = {
        solidTex->GetShaderResourceView().Get(),
        nullptr, // clear normalmap
        nullptr  // clear fxmap
    };
    GetContext()->PSSetShaderResources( 0, 3, srvs );

    ID3D11ShaderResourceView* nullDisplacement = nullptr;
    GetContext()->PSSetShaderResources( 13, 1, &nullDisplacement );

    return true;
}

XRESULT  D3D11GraphicsEngine::DrawSkeletalVertexNormals( SkeletalVobInfo* vi,
    const XMFLOAT4X4& world,
    const std::span<XMFLOAT4X4> transforms, float4 color, float fatness ) {
    std::shared_ptr<D3D11GShader> gshader = ShaderManager->GetGShader( GShaderID::GS_VertexNormals );
    gshader->Apply();

    SetActiveVertexShader( VShaderID::VS_ExSkeletalVN );
    SetActivePixelShader( PShaderID::PS_Simple );

    InfiniteRangeConstantBuffer->BindToPixelShader( 3 );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    VS_ExConstantBuffer_PerInstanceSkeletal cb2 = {};
    cb2.World = world;
    color.w = (vi && vi->Vob && vi->Vob->IsIndoorVob()) ? 0.05f : 1.0f;
    cb2.PI_ModelColor = color;
    cb2.PI_ModelFatness = fatness;

    auto perInstanceBuf = ActiveVS->GetBuffer( "Matrices_PerInstances" );
    perInstanceBuf.Update( &cb2 ).Bind();
    perInstanceBuf.BindToGeometryShader( 1 );

    if ( !FeatureLevel10Compatibility ) {
        const std::vector<XMFLOAT4X4> packedCurrent( transforms.begin(), transforms.begin() + std::min<size_t>( transforms.size(), NUM_MAX_BONES ) );
        if ( !UploadStructuredMatrixBuffer( SkeletalBoneTransformsBufferTransient, packedCurrent, "SkeletalBoneTransformsBufferTransient" )
            || !SkeletalBoneTransformsBufferTransient
            || !SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get() ) {
            VS_ExConstantBuffer_SkeletalBoneRange range = {};
            ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
            return XR_FAILED;
        }
        ActiveVS->BindResource( "BoneTransforms", SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get() );
        VS_ExConstantBuffer_SkeletalBoneRange range = {};
        range.BoneCount = static_cast<unsigned int>(packedCurrent.size());
        range.UseStructuredBones = 1u;
        ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
    } else {
        // Copy bones using legacy cbuffer path.
        ActiveVS->GetBuffer( "BoneTransforms" ).Update( &transforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( transforms.size(), NUM_MAX_BONES ) ).Bind();
    }

    if ( transforms.size() >= NUM_MAX_BONES ) {
        LogWarn() << "SkeletalMesh has more than "
            << NUM_MAX_BONES << " bones! (" << transforms.size() << ")Up this limit!";
    }

    for ( auto const& itm : dynamic_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo)->SkeletalMeshes ) {
        for ( auto& mesh : itm.second ) {
            WhiteTexture->BindToPixelShader( 0 );

            auto& vb = mesh->MeshVertexBuffer;
            auto& ib = mesh->MeshIndexBuffer;
            unsigned int numIndices = mesh->Indices.size();

            UINT offset = 0;
            UINT uStride = sizeof( ExSkelVertexStruct );
            GetContext()->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

            // Draw the mesh
            GetContext()->DrawIndexed( numIndices, 0, 0 );

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                numIndices / 3;
        }
    }

    GetContext()->GSSetShader( nullptr, nullptr, 0 );
    return XR_SUCCESS;
}

/** Draws a skeletal mesh */
XRESULT D3D11GraphicsEngine::DrawSkeletalMesh( SkeletalVobInfo* vi,
    const std::span<XMFLOAT4X4> transforms, float4 color, const XMFLOAT4X4& world, float fatness ) {
    if ( GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
        SetActiveVertexShader( VShaderID::VS_ExSkeletalCube );
    } else {
        SetActiveVertexShader( VShaderID::VS_ExSkeletal );
    }


    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    VS_ExConstantBuffer_PerInstanceSkeletal cb2 = {};
    cb2.World = world;
    color.w = (vi && vi->Vob && vi->Vob->IsIndoorVob()) ? 0.05f : 1.0f;
    cb2.PI_ModelColor = color;
    cb2.PI_ModelFatness = fatness;
    // Set PrevWorld for motion vectors (use current world if no previous is available)
    cb2.PrevWorld = vi->HasValidPrevTransforms ? vi->PrevWorldMatrix : world;

    ActiveVS->GetBuffer("Matrices_PerInstances").Update( &cb2 ).Bind();

    bool useStructuredBones = !FeatureLevel10Compatibility;
    if ( useStructuredBones ) {
        const size_t boneCount = std::min<size_t>( transforms.size(), NUM_MAX_BONES );
        std::vector<XMFLOAT4X4> packedCurrent( transforms.begin(), transforms.begin() + boneCount );
        std::vector<XMFLOAT4X4> packedPrev;
        packedPrev.reserve( boneCount );

        if ( vi->HasValidPrevTransforms && !vi->PrevBoneTransforms.empty() ) {
            const size_t copyCount = std::min<size_t>( vi->PrevBoneTransforms.size(), boneCount );
            packedPrev.insert( packedPrev.end(), vi->PrevBoneTransforms.begin(), vi->PrevBoneTransforms.begin() + copyCount );
            if ( copyCount < boneCount ) {
                packedPrev.insert( packedPrev.end(), packedCurrent.begin() + static_cast<std::ptrdiff_t>(copyCount), packedCurrent.end() );
            }
        } else {
            packedPrev = packedCurrent;
        }

        if ( !UploadStructuredMatrixBuffer( SkeletalBoneTransformsBufferTransient, packedCurrent, "SkeletalBoneTransformsBufferTransient" )
            || !UploadStructuredMatrixBuffer( SkeletalPrevBoneTransformsBufferTransient, packedPrev, "SkeletalPrevBoneTransformsBufferTransient" )
            || !SkeletalBoneTransformsBufferTransient
            || !SkeletalPrevBoneTransformsBufferTransient
            || !SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get()
            || !SkeletalPrevBoneTransformsBufferTransient->GetShaderResourceView().Get() ) {
            VS_ExConstantBuffer_SkeletalBoneRange range = {};
            ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
            return XR_FAILED;
        } else {
            ActiveVS->BindResource( "BoneTransforms", SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get() );
            ActiveVS->BindResource( "PrevBoneTransforms", SkeletalPrevBoneTransformsBufferTransient->GetShaderResourceView().Get() );

            VS_ExConstantBuffer_SkeletalBoneRange range = {};
            range.BoneCount = static_cast<unsigned int>(boneCount);
            range.UseStructuredBones = 1u;
            ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
        }
    }

    if ( FeatureLevel10Compatibility ) {
        // Copy bones
        ActiveVS->GetBuffer("BoneTransforms").Update( &transforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( transforms.size(), NUM_MAX_BONES ) ).Bind();

        // Copy previous frame bone transforms for motion vectors (only for main scene rendering, not shadow maps)
        if ( GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
            // Don't bind previous, as we don't use them here yet.
        }
        else if ( GetRenderingStage() != DES_SHADOWMAP ) {
            const std::span<const XMFLOAT4X4> prevTransforms = (vi->HasValidPrevTransforms && !vi->PrevBoneTransforms.empty())
                ? std::span(vi->PrevBoneTransforms)
                : transforms;

            ActiveVS->GetBuffer("PrevBoneTransforms").Update( &prevTransforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( prevTransforms.size(), NUM_MAX_BONES ) ).Bind();
        } else {
            ActiveVS->GetBuffer("BoneTransforms").Bind( ActiveVS->GetInputIndex( "PrevBoneTransforms" ) ); // just bind the current bones again
        }
    }

    if ( transforms.size() >= NUM_MAX_BONES ) {
        LogWarn() << "SkeletalMesh has more than "
            << NUM_MAX_BONES << " bones! (" << transforms.size() << ")Up this limit!";
    }

    ActiveVS->Apply();

    if ( RenderingStage != DES_GHOST ) {
        bool linearDepth = (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches & GSWITCH_LINEAR_DEPTH) != 0;
        if ( linearDepth ) {
            ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
            ActivePS->Apply();
        } else if ( RenderingStage == DES_SHADOWMAP ) {
            // Unbind PixelShader in this case
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
            ActivePS = nullptr;
        } else {
            // Select the G-buffer depth shader.
            ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
        }
    }

    for ( auto const& itm : dynamic_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo)->SkeletalMeshes ) {
        if ( zCMaterial* mat = itm.first ) {
            zCTexture* tex = mat->GetAniTexture();
            const bool isUntextured = IsUntexturedOrDefaultTexture( tex );
            if ( ActivePS && !isUntextured ) {
                const float materialClassMarker = (vi && vi->Vob)
                    ? (vi->Vob->GetVobType() == zVOB_TYPE_NSC
                        ? -1.25f : WATER_VOB_MATERIAL_CLASS_MARKER)
                    : 0.0f;
                if ( !BindTextureNRFX( tex, (RenderingStage != DES_GHOST), true, materialClassMarker, vi ? vi->Vob : nullptr ) ) { continue; }
            } else if ( ActivePS && isUntextured ) {
                const float marker = (vi && vi->Vob) ? (vi->Vob->GetVobType() == zVOB_TYPE_NSC ? -1.25f : WATER_VOB_MATERIAL_CLASS_MARKER) : 0.0f;
                if ( !BindUntexturedSkeletalMaterial( mat, vi, marker, (RenderingStage != DES_GHOST) ) ) {
                    continue;
                }
            }
        }
        for ( auto& mesh : itm.second ) {

            auto& vb = mesh->MeshVertexBuffer;
            auto& ib = mesh->MeshIndexBuffer;
            unsigned int numIndices = mesh->Indices.size();

            UINT offset = 0;
            UINT uStride = sizeof( ExSkelVertexStruct );
            Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

            // Draw the mesh
            Context->DrawIndexed( numIndices, 0, 0 );

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                numIndices / 3;
        }
    }

    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawSkeletalMesh_Layered( SkeletalVobInfo* vi,
    const std::span<XMFLOAT4X4> transforms, float4 color, XMFLOAT4X4& world, float fatness ) {
    SetActiveVertexShader( VShaderID::VS_ExSkeletalLayered );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    VS_ExConstantBuffer_PerInstanceSkeletal cb2 = {};
    cb2.World = world;
    cb2.PrevWorld = world;
    color.w = (vi && vi->Vob && vi->Vob->IsIndoorVob()) ? 0.05f : 1.0f;
    cb2.PI_ModelColor = color;
    cb2.PI_ModelFatness = fatness;
    ActiveVS->GetBuffer("Matrices_PerInstances").Update( &cb2 ).Bind();

    if ( !FeatureLevel10Compatibility ) {
        const std::vector<XMFLOAT4X4> packedCurrent( transforms.begin(), transforms.begin() + std::min<size_t>( transforms.size(), NUM_MAX_BONES ) );
        if ( !UploadStructuredMatrixBuffer( SkeletalBoneTransformsBufferTransient, packedCurrent, "SkeletalBoneTransformsBufferTransient" )
            || !SkeletalBoneTransformsBufferTransient
            || !SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get() ) {
            VS_ExConstantBuffer_SkeletalBoneRange range = {};
            ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
            return XR_FAILED;
        }
        ActiveVS->BindResource( "BoneTransforms", SkeletalBoneTransformsBufferTransient->GetShaderResourceView().Get() );
        VS_ExConstantBuffer_SkeletalBoneRange range = {};
        range.BoneCount = static_cast<unsigned int>(packedCurrent.size());
        range.UseStructuredBones = 1u;
        ActiveVS->GetBuffer( "BoneTransformRange" ).Update( &range ).Bind();
    } else {
        // Copy bones
        ActiveVS->GetBuffer("BoneTransforms").Update( &transforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( transforms.size(), NUM_MAX_BONES ) ).Bind();
    }

    // Note: Slot b3 is used for cbPerCubeRender in VS_ExSkeletalLayered, not PrevBoneTransforms
    // Motion vectors are not needed for shadow map rendering

    if ( transforms.size() >= NUM_MAX_BONES ) {
        LogWarn() << "SkeletalMesh has more than "
            << NUM_MAX_BONES << " bones! (" << transforms.size() << ")Up this limit!";
    }

    ActiveVS->Apply();

    if ( RenderingStage != DES_GHOST ) {
        bool linearDepth = (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches & GSWITCH_LINEAR_DEPTH) != 0;
        if ( linearDepth ) {
            ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
            ActivePS->Apply();
        } else if ( RenderingStage == DES_SHADOWMAP ) {
            // Unbind PixelShader in this case
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
            ActivePS = nullptr;
        } else {
            // Select the G-buffer depth shader.
            ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
        }
    }

    void* lastTex = nullptr;

    GetWhiteTexture()->BindToPixelShader( 0 );
    lastTex = GetWhiteTexture()->GetShaderResourceView().Get();

    for ( auto const& itm : dynamic_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo)->SkeletalMeshes ) {
        if ( zCMaterial* mat = itm.first ) {
            zCTexture* tex = mat->GetAniTexture();
            if ( ActivePS && tex != nullptr ) {
                if ( tex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                    continue; // we cant determine if we need to draw this, alpha data is only available after loading a texture.
                }
                const bool needTex =  tex != lastTex
                    && (tex->HasAlphaChannel() || mat->HasAlphaTest());

                if ( needTex ) {
                    MyDirectDrawSurface7* surface = tex->GetSurface();
                    D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                    if ( engineTex ) {
                        engineTex->BindToPixelShader( 0 );
                        lastTex = tex;
                    }
                } else if ( lastTex != GetWhiteTexture()->GetShaderResourceView().Get() ) {
                    GetWhiteTexture()->BindToPixelShader( 0 );
                    lastTex = GetWhiteTexture()->GetShaderResourceView().Get();
                }
            }
        }
        for ( auto& mesh : itm.second ) {

            auto& vb = mesh->MeshVertexBuffer;
            auto& ib = mesh->MeshIndexBuffer;
            unsigned int numIndices = mesh->Indices.size();

            UINT offset = 0;
            UINT uStride = sizeof( ExSkelVertexStruct );
            Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

            // Draw the mesh
            Context->DrawIndexedInstanced( numIndices, 6, 0, 0, 0 );

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                numIndices / 3;
        }
    }

    return XR_SUCCESS;
}

/** Draws a batch of instanced geometry */
XRESULT D3D11GraphicsEngine::DrawInstanced(
    D3D11VertexBuffer* vb, D3D11VertexBuffer* ib, unsigned int numIndices,
    D3D11VertexBuffer* instanceData, unsigned int instanceDataStride,
    unsigned int numInstances, unsigned int vertexStride,
    unsigned int startInstanceNum, unsigned int indexOffset,
    unsigned int instanceBufferOffset ) {
    // Bind shader and pipeline flags
    UINT offset[] = { 0, instanceBufferOffset };
    UINT uStride[] = { vertexStride, instanceDataStride };
    ID3D11Buffer* buffers[2] = {
        vb->GetVertexBuffer().Get(),
        instanceData->GetVertexBuffer().Get()
    };
    GetContext()->IASetVertexBuffers( 0, 2, buffers, uStride, offset );

    D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

    unsigned int max =
        Engine::GAPI->GetRendererState().RendererSettings.MaxNumFaces * 3;
    numIndices = max != 0 ? (numIndices < max ? numIndices : max) : numIndices;

    // Draw the batch
    GetContext()->DrawIndexedInstanced( numIndices, numInstances, indexOffset, 0,
        startInstanceNum );

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
        (numIndices / 3) * numInstances;

    Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnVobs++;

    return XR_SUCCESS;
}

void D3D11GraphicsEngine::DrawSkeletalMeshVobs(
    const std::vector<SkeletalVobInfo*>& vis,
    float distance,
    bool updateState,
    bool drawAttachments,
    bool useLayeredShadowPath ) {
    ZoneScoped;

    struct TempVobDrawInfo {
        SkeletalVobInfo* VobInfo;
        zCModel* Model;
        int BoneIdx;
        int NumBones;
        float4 ModelColor;
        float Fatness;
        XMMATRIX World;
        XMFLOAT4X4 PrevWorld;

        TempVobDrawInfo() = default;

        TempVobDrawInfo(
            SkeletalVobInfo* VobInfo,
            zCModel* Model,
            int BoneIdx,
            int NumBones,
            float4 ModelColor,
            float Fatness,
            XMMATRIX World,
            XMFLOAT4X4 PrevWorld
        ) :
            VobInfo(VobInfo),
            Model( Model),
            BoneIdx( BoneIdx ),
            NumBones( NumBones ),
            ModelColor( ModelColor),
            Fatness( Fatness),
            World( World),
            PrevWorld( PrevWorld )
        { }
    };

    static std::vector<TempVobDrawInfo> tempVobList;
    tempVobList.clear();
    BoneTransformCache.clear();
    BoneTransformCache.reserve( 150 );

    GothicGraphicsState& graphicsState = Engine::GAPI->GetRendererState().GraphicsState;

    const bool isZPrepass = GetRenderingStage() == DES_Z_PRE_PASS;
    const bool isMainStage = GetRenderingStage() == DES_MAIN;
    const bool isMainReuseStage = isZPrepass || isMainStage;
    struct ScopedGraphicsSwitchRestore {
        unsigned int& Value;
        unsigned int Previous;
        ~ScopedGraphicsSwitchRestore() { Value = Previous; }
    } graphicsSwitchRestore { graphicsState.FF_GSwitches, graphicsState.FF_GSwitches };
    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( isMainStage
        && rendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3
        && rendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3 ) {
        graphicsState.FF_GSwitches |= GSWITCH_FSR3_REACTIVE;
        if ( !Engine::GAPI->DialogFinished() ) {
            graphicsState.FF_GSwitches |= GSWITCH_FSR3_DIALOG_REACTIVE;
        }
    }
    bool useStructuredBones = !FeatureLevel10Compatibility;

    std::vector<VS_ExConstantBuffer_SkeletalBoneRange> structuredBoneRanges( vis.size() );

    if ( useStructuredBones ) {
        // Keep one packed bone SRV for the complete frame. Main-view batches,
        // CSM cascades and pointlight cubes all use different subsets, so the
        // old order-based cache could only be reused when the complete vector
        // happened to be identical. Store ranges by vob and append only new
        // entries; this removes repeated GetBoneTransforms() calls and avoids
        // re-uploading a transient buffer for every shadow pass.
        auto& frameCache = m_FrameGeometryCache;
        bool cacheComplete = true;
        bool cacheAdded = false;

        for ( size_t i = 0; i < vis.size(); ++i ) {
            SkeletalVobInfo* vi = vis[i];
            if ( !vi || !vi->Vob )
                continue;

            zCModel* model = static_cast<zCModel*>(vi->Vob->GetVisual());
            if ( !model || !vi->VisualInfo || !vi->Vob->GetShowVisual() )
                continue;

            // Preserve the existing per-call state snapshot. Animation itself
            // is still advanced by the main pass; shadow callers pass false.
            vi->UpdateState();

            auto cacheIt = frameCache.skeletalBoneCache.find( vi );
            if ( cacheIt != frameCache.skeletalBoneCache.end()
                && ( cacheIt->second.Model != model || cacheIt->second.VisualInfo != vi->VisualInfo ) ) {
                // A visual can be replaced while a vob remains alive. Never
                // reuse the old model's bone range for the new vertex layout.
                cacheIt = frameCache.skeletalBoneCache.erase( cacheIt );
            }
            if ( cacheIt == frameCache.skeletalBoneCache.end() ) {
                BoneTransformCache.clear();
                model->GetBoneTransforms( &BoneTransformCache );
                const int numBones = std::min<int>(
                    static_cast<int>( BoneTransformCache.size() ), NUM_MAX_BONES );
                if ( numBones <= 0 ) {
                    cacheComplete = false;
                    continue;
                }

                const auto transforms = std::span( BoneTransformCache.data(), numBones );
                FrameGeometryCache::CachedSkeletalBoneData cached = {};
                cached.Range.BoneOffset = static_cast<unsigned int>( frameCache.skeletalBoneTransforms.size() );
                cached.Range.BoneCount = static_cast<unsigned int>( numBones );
                cached.Range.PrevBoneOffset = static_cast<unsigned int>( frameCache.skeletalPrevBoneTransforms.size() );
                cached.Range.UseStructuredBones = 1u;
                cached.Model = model;
                cached.VisualInfo = vi->VisualInfo;

                frameCache.skeletalBoneTransforms.insert(
                    frameCache.skeletalBoneTransforms.end(), transforms.begin(), transforms.end() );

                if ( vi->HasValidPrevTransforms && !vi->PrevBoneTransforms.empty() ) {
                    const size_t copyCount = std::min<size_t>(
                        vi->PrevBoneTransforms.size(), static_cast<size_t>( numBones ) );
                    frameCache.skeletalPrevBoneTransforms.insert(
                        frameCache.skeletalPrevBoneTransforms.end(),
                        vi->PrevBoneTransforms.begin(), vi->PrevBoneTransforms.begin() + copyCount );
                    if ( copyCount < static_cast<size_t>( numBones ) ) {
                        frameCache.skeletalPrevBoneTransforms.insert(
                            frameCache.skeletalPrevBoneTransforms.end(),
                            transforms.begin() + static_cast<std::ptrdiff_t>( copyCount ), transforms.end() );
                    }
                } else {
                    frameCache.skeletalPrevBoneTransforms.insert(
                        frameCache.skeletalPrevBoneTransforms.end(), transforms.begin(), transforms.end() );
                }

                auto [insertedIt, inserted] = frameCache.skeletalBoneCache.emplace( vi, cached );
                if ( !inserted ) {
                    cacheComplete = false;
                    continue;
                }
                cacheIt = insertedIt;
                cacheAdded = true;
            }

            structuredBoneRanges[i] = cacheIt->second.Range;
        }

        if ( cacheAdded || !frameCache.skeletalBonesUploaded ) {
            const bool uploadedCurrent = UploadStructuredMatrixBuffer(
                SkeletalBoneTransformsBuffer,
                frameCache.skeletalBoneTransforms,
                "SkeletalBoneTransformsBuffer" );
            const bool uploadedPrevious = UploadStructuredMatrixBuffer(
                SkeletalPrevBoneTransformsBuffer,
                frameCache.skeletalPrevBoneTransforms,
                "SkeletalPrevBoneTransformsBuffer" );

            if ( !uploadedCurrent || !uploadedPrevious ) {
                useStructuredBones = false;
            } else {
                frameCache.skeletalBonesUploaded = true;
            }
        }

        if ( !cacheComplete )
            useStructuredBones = false;
    }

    BoneTransformCache.clear();

    // Setup drawing of SkeletalMeshes, attachments are deferred, to reduce api calls.
    // The layered cubemap path uses the six-instance shader variant and must not
    // be mixed with the regular cube shader, even though both use the same stage.
    useLayeredShadowPath = useLayeredShadowPath && GetRenderingStage() == DES_SHADOWMAP_CUBE;

    if ( useLayeredShadowPath ) {
        SetActiveVertexShader( VShaderID::VS_ExSkeletalLayered );
    } else if ( GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
        SetActiveVertexShader( VShaderID::VS_ExSkeletalCube );
    } else {
        SetActiveVertexShader( VShaderID::VS_ExSkeletal );
    }

    ActiveVS->Apply();

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    auto perInstanceCb = ActiveVS->GetBuffer("Matrices_PerInstances").Bind();
    auto boneRangeCb = ActiveVS->GetBuffer( "BoneTransformRange" ).Bind();
    auto boneTransformsCb = GraphicsShaderConstantBuffer();
    auto prevBoneTransformsCb = GraphicsShaderConstantBuffer();

    if ( !FeatureLevel10Compatibility && !useStructuredBones ) {
        VS_ExConstantBuffer_SkeletalBoneRange range = {};
        boneRangeCb.Update( &range ).Bind();
        return;
    }

    if ( useStructuredBones ) {
        // The frame cache is shared by main, CSM and pointlight shadow
        // stages. Do not switch back to the old transient shadow buffers;
        // their ranges are no longer rebuilt for every pass.
        auto& currentBuffer = SkeletalBoneTransformsBuffer;
        auto& prevBuffer = SkeletalPrevBoneTransformsBuffer;

        if ( !currentBuffer || !currentBuffer->GetShaderResourceView().Get()
            || ( !useLayeredShadowPath && ( !prevBuffer || !prevBuffer->GetShaderResourceView().Get() ) ) ) {
            VS_ExConstantBuffer_SkeletalBoneRange range = {};
            boneRangeCb.Update( &range ).Bind();
            return;
        } else {
            ActiveVS->BindResource( "BoneTransforms", currentBuffer->GetShaderResourceView().Get() );
            if ( !useLayeredShadowPath ) {
                ActiveVS->BindResource( "PrevBoneTransforms", prevBuffer->GetShaderResourceView().Get() );
            }
        }
    }

    if ( !useStructuredBones ) {
        // Copy bones using the legacy cbuffer path.
        boneTransformsCb = ActiveVS->GetBuffer("BoneTransforms").Bind();
        if ( !useLayeredShadowPath ) {
            prevBoneTransformsCb = ActiveVS->GetBuffer("PrevBoneTransforms").Bind();
        }

        // Copy previous frame bone transforms for motion vectors (only for main scene rendering, not shadow maps)
        if ( GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
            // Don't bind previous, as we don't use them here yet.
        }
        else if ( GetRenderingStage() != DES_SHADOWMAP ) {
            prevBoneTransformsCb.Bind(); // we actually should have previous bones
        } else {
            // must be shadowmap, bind current bones as previous
            boneTransformsCb.Bind( ActiveVS->GetInputIndex( "PrevBoneTransforms" ) ); // just bind the current bones again
        }
    }

    const auto now = Engine::GAPI->GetTotalTimeDW();

    bool wantShader = true;
    if ( RenderingStage != DES_GHOST ) {
        bool linearDepth = (graphicsState.FF_GSwitches & GSWITCH_LINEAR_DEPTH) != 0;
        if ( linearDepth ) {
            ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
            ActivePS->Apply();
        } else if ( RenderingStage == DES_SHADOWMAP || RenderingStage == DES_SHADOWMAP_CUBE ) {
            if ( ActivePS ) {
                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                ActivePS = nullptr;
            }
            wantShader = false;
        }
    }

    if ( isZPrepass ) {
        // Unbind PS for z-prepass, we need to try to ignore any textures that require alpha(testing)
        // as this otherwise slows down prepass too much.
        D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        ActivePS = nullptr;
        wantShader = true;
    }

    // Ensure we have correct Constantbuffer for eventual Alphatest stuff.
    const PShaderID activeNormalmappedAlphaTest =
        ((Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveNormalmaps()
          && Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveNormalmapStrength() > 0.0001f)
         || Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveDisplacementStrength() > 0.0001f)
        ? PShaderID::PS_DiffuseNormalmappedAlphaTest
        : PShaderID::PS_DiffuseAlphaTest;
    auto cbFFPipelineConstantBuffer = ShaderManager->GetPShader( activeNormalmappedAlphaTest )
        ->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &graphicsState )
        .Bind();

    const bool enableShadows = Engine::GAPI->GetRendererState().RendererSettings.EnableShadows;
    const bool isMainPass = RenderingStage == DES_MAIN;
    zCTexture* lastTex = nullptr;
    float lastMaterialClassMarker = 999.0f;
    const SkeletalVobInfo* lastVobInfo = nullptr;
    auto bindTextureForPass = [&]( zCTexture* tex, float materialClassMarker, zCMaterial* mat = nullptr, SkeletalVobInfo* vobInfo = nullptr ) {
        const bool isUntextured = IsUntexturedOrDefaultTexture( tex );
        if ( isUntextured ) {
            if ( isZPrepass ) {
                if ( lastTex != nullptr ) {
                    Context->PSSetShaderResources( 0, 1, s_nullSRVs );
                    lastTex = nullptr;
                    D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                    ActivePS = nullptr;
                }
                return true;
            } else {
                lastTex = nullptr;
                lastMaterialClassMarker = materialClassMarker;
                lastVobInfo = vobInfo;
                return BindUntexturedSkeletalMaterial( mat, vobInfo, materialClassMarker, isMainPass );
            }
        }
        const bool trackPerActor = (materialClassMarker < -1.10f && materialClassMarker > -1.45f);
        if (tex == lastTex && materialClassMarker == lastMaterialClassMarker && (!trackPerActor || vobInfo == lastVobInfo))
            return true;
        lastMaterialClassMarker = materialClassMarker;
        lastVobInfo = vobInfo;

        if ( isZPrepass ) {
            if ( !tex || tex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                return false;
            }
            if (tex->HasAlphaChannel()) {
                // Use the alpha-tested depth path.
                MyDirectDrawSurface7* surface = tex->GetSurface();
                D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                if ( !engineTex ) {
                    return false;
                }
                engineTex->BindToPixelShader( 0 );
                lastTex = tex;
                if (!ActivePS) {
                    ActivePS = ShaderManager->GetPShader( PShaderID::PS_DiffuseAlphaTestShadows );
                    ActivePS->Apply();
                }
            } else if (lastTex != nullptr) {
                Context->PSSetShaderResources( 0, 1, s_nullSRVs );
                lastTex = nullptr;
                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                ActivePS = nullptr;
            }
            return true;
        } else {
            lastTex = tex;
            return BindTextureNRFX( tex, isMainPass, true, materialClassMarker, vobInfo ? vobInfo->Vob : nullptr );
        }
    };

    {
        auto _scopeBaseMeshes = RecordGraphicsEvent( GE_NAME( "DrawSkeletalMeshVobs::BaseMeshes" ) );
        TracyD3D11ZoneCGX( "DrawSkeletalMeshVobs::BaseMeshes" );
        size_t drawIndex = 0;
        for ( SkeletalVobInfo* vi : vis ) {
            const size_t currentDrawIndex = drawIndex++;
            zCModel* model = static_cast<zCModel*>(vi->Vob->GetVisual());
            if ( !model ) {
                continue;
            }

            model->SetIsVisible( true );
            if ( !vi->VisualInfo )
                continue; // Gothic fortunately sets this to 0 when it throws the model out of the cache
            if ( !vi->Vob->GetShowVisual() )
                continue;

            const float materialClassMarker = vi->Vob->GetVobType() == zVOB_TYPE_NSC
                ? -1.25f : WATER_VOB_MATERIAL_CLASS_MARKER;
            float4 modelColor;
            if ( enableShadows ) {
                // Let shadows do the work
                modelColor = 0xFFFFFFFF;
            } else {
                if ( vi->Vob->IsIndoorVob() ) {
                    // All lightmapped polys have this color, so just use it
                    modelColor = DEFAULT_LIGHTMAP_POLY_COLOR;
                } else {
                    // Get the color from vob position of the ground poly
                    if ( zCPolygon* polygon = vi->Vob->GetGroundPoly() ) {
                        float3 vobPos = vi->Vob->GetPositionWorld();
                        float3 polyLightStat = polygon->GetLightStatAtPos( vobPos );
                        modelColor.x = polyLightStat.z * inv255f;
                        modelColor.y = polyLightStat.y * inv255f;
                        modelColor.z = polyLightStat.x * inv255f;
                        modelColor.w = 1.f;
                    } else {
                        modelColor = 0xFFFFFFFF;
                    }
                }
            }
            modelColor.w = vi->Vob->IsIndoorVob() ? 0.05f : 1.0f;

            if ( updateState ) {
                if ( vi->LastAniUpdateFrame != now ) {
                    vi->LastAniUpdateFrame = now;
                    // Update attachments
                    model->UpdateAttachedVobs();
                }
                model->UpdateMeshLibTexAniState();
            }

            XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );

            XMMATRIX xmWorld = vi->Vob->GetWorldMatrixXM() * scale;
            XMFLOAT4X4 world; XMStoreFloat4x4( &world, xmWorld );
            float fatness = model->GetModelFatness();

            int boneIdx = 0;
            int numBones = 0;
            std::span<const XMFLOAT4X4> transforms;
            if ( useStructuredBones
                && currentDrawIndex < structuredBoneRanges.size()
                && structuredBoneRanges[currentDrawIndex].BoneCount > 0 ) {
                const auto& range = structuredBoneRanges[currentDrawIndex];
                boneIdx = static_cast<int>( range.BoneOffset );
                numBones = static_cast<int>( range.BoneCount );
                transforms = std::span<const XMFLOAT4X4>(
                    m_FrameGeometryCache.skeletalBoneTransforms.data() + range.BoneOffset,
                    range.BoneCount );
            } else {
                // Feature-level 10 and upload failures retain the legacy
                // per-call cbuffer path as a safe fallback.
                const size_t currentBegin = BoneTransformCache.size();
                model->GetBoneTransforms( &BoneTransformCache );
                numBones = static_cast<int>( BoneTransformCache.size() - currentBegin );
                numBones = std::min<int>( numBones, NUM_MAX_BONES );
                BoneTransformCache.resize( currentBegin + static_cast<size_t>( numBones ) );
                boneIdx = static_cast<int>( currentBegin );
                transforms = std::span<const XMFLOAT4X4>(
                    BoneTransformCache.data() + currentBegin, static_cast<size_t>( numBones ) );
            }


            auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);
            if ( !skeletalVisual->Ready.load( std::memory_order_acquire ) ) {
                // Async skeletal extraction is still in progress on a worker thread.
            } else if ( !skeletalVisual->SkeletalMeshes.empty() ) {
#ifdef BUILD_GOTHIC_2_6_fix
                if ( !model->GetDrawHandVisualsOnly() || *reinterpret_cast<BYTE*>(0x57A694) == 0x90 ) {
#else
                if ( !model->GetDrawHandVisualsOnly() ) {
#endif
                    const auto color = modelColor;

                    VS_ExConstantBuffer_PerInstanceSkeletal cb2 = {};
                    cb2.World = world;
                    auto maskedColor = color;
                    maskedColor.w = vi->Vob->IsIndoorVob() ? 0.05f : 1.0f;
                    cb2.PI_ModelColor = maskedColor;
                    cb2.PI_ModelFatness = fatness;
                    // Set PrevWorld for motion vectors (use current world if no previous is available)
                    cb2.PrevWorld = vi->HasValidPrevTransforms ? vi->PrevWorldMatrix : world;

                    perInstanceCb.Update( &cb2 ).Bind();

                    if ( useStructuredBones ) {
                        VS_ExConstantBuffer_SkeletalBoneRange range = {};
                        if ( currentDrawIndex < structuredBoneRanges.size() ) {
                            range = structuredBoneRanges[currentDrawIndex];
                        }

                        if ( range.BoneCount == 0 ) {
                            range.BoneOffset = static_cast<unsigned int>(boneIdx);
                            range.PrevBoneOffset = static_cast<unsigned int>(boneIdx);
                            range.BoneCount = static_cast<unsigned int>(std::min<UINT>( transforms.size(), NUM_MAX_BONES ));
                        }
                        range.UseStructuredBones = 1u;
                        boneRangeCb.Update( &range ).Bind();
                    } else {
                        // Copy bones
                        if ( !transforms.empty() ) {
                            boneTransformsCb.Update( &transforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( transforms.size(), NUM_MAX_BONES ) ).Bind();
                        }

                        // Copy previous frame bone transforms for motion vectors (only for main scene rendering, not shadow maps)
                        if ( GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
                            // Don't bind previous, as we don't use them here yet.
                        } else if ( GetRenderingStage() != DES_SHADOWMAP ) {
                            const std::span<const XMFLOAT4X4> prevTransforms = (vi->HasValidPrevTransforms && !vi->PrevBoneTransforms.empty())
                                ? std::span( vi->PrevBoneTransforms )
                                : transforms;

                            if ( !prevTransforms.empty() ) {
                                prevBoneTransformsCb.Update( &prevTransforms[0], sizeof( XMFLOAT4X4 ) * std::min<UINT>( prevTransforms.size(), NUM_MAX_BONES ) ).Bind();
                            }
                        }
                    }

                    if ( transforms.size() >= NUM_MAX_BONES ) {
                        LogWarn() << "SkeletalMesh has more than "
                            << NUM_MAX_BONES << " bones! (" << transforms.size() << ")Up this limit!";
                    }
                    for ( auto const& itm : dynamic_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo)->SkeletalMeshes ) {
                        if ( zCMaterial* mat = itm.first ) {
                            zCTexture* tex = mat->GetAniTexture();
                            if ( wantShader ) {
                                if ( !bindTextureForPass( tex, materialClassMarker, mat, vi ) ) {
                                    continue;
                                }
                            }
                        }
                        for ( auto& mesh : itm.second ) {

                            auto& vb = mesh->MeshVertexBuffer;
                            auto& ib = mesh->MeshIndexBuffer;
                            unsigned int numIndices = mesh->Indices.size();

                            UINT offset = 0;
                            UINT uStride = sizeof( ExSkelVertexStruct );
                            Context->IASetVertexBuffers( 0, 1, vb->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

                            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

                            // Draw the mesh
                            if ( useLayeredShadowPath ) {
                                Context->DrawIndexedInstanced( numIndices, 6, 0, 0, 0 );
                            } else {
                                Context->DrawIndexed( numIndices, 0, 0 );
                            }

                            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                                numIndices / 3;
                        }
                    }
                }
            } else {
                auto* softSkins = model->GetMeshSoftSkinList();
                if ( softSkins && softSkins->NumInArray > 0
                    && !skeletalVisual->SoftSkinExtracted.load( std::memory_order_acquire )
                    && !AsyncVisualExtractor::IsPending( skeletalVisual ) ) {
                    AsyncVisualExtractor::ExtractSkeletal( model, skeletalVisual );
                }
            }

            if ( drawAttachments ) {
                tempVobList.emplace_back( vi, model, boneIdx, numBones, modelColor, fatness, xmWorld, vi->HasValidPrevTransforms ? vi->PrevWorldMatrix : world );
            }

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnVobs++;
        }
    }

    if ( !drawAttachments || tempVobList.empty() ) {
        return;
    }

    {
        ZoneScopedN( "DrawSkeletalMeshVobs::Attachments" );
        auto _scopeNodeAttachments = RecordGraphicsEvent( GE_NAME( "DrawSkeletalMeshVobs::Attachments" ) );

        // Cube and layered shadow paths use SV_InstanceID for the cubemap faces.
        const bool useCubePath = (GetRenderingStage() == DES_SHADOWMAP_CUBE) && !useLayeredShadowPath;
        const bool isShadowPass = (GetRenderingStage() == DES_SHADOWMAP || GetRenderingStage() == DES_SHADOWMAP_CUBE);
        const bool isMainOrGhost = (GetRenderingStage() == DES_MAIN || GetRenderingStage() == DES_GHOST);
        const bool requiresMorphMeshSameAsMain = (GetRenderingStage() == DES_MAIN || GetRenderingStage() == DES_GHOST || GetRenderingStage() == DES_Z_PRE_PASS);
        const bool reuseNodeAttachments = !useCubePath && !useLayeredShadowPath && isMainReuseStage
            && m_FrameGeometryCache.nodeAttachmentInstancesUploaded
            && m_FrameGeometryCache.nodeAttachmentVisOrder == vis;

        // Collect all non-MorphMesh draws and handle MorphMesh/Cube per-draw

        struct NodeAttachmentDrawItem {
            uint64_t sortKey;
            MeshInfo* mesh;
            zCTexture* texture;    // null for shadow passes
            zCMaterial* material;
            float materialClassMarker;
            NodeAttachmentInstanceData instanceData;
            bool needAlpha;
        };

        static std::vector<NodeAttachmentDrawItem> instancedDrawItems;
        instancedDrawItems.clear();

        // For the cube shadow path and MorphMesh, we need the old per-draw setup

        auto ensurePerDrawShaderSetup = [&]() {
            if ( useLayeredShadowPath )
                SetActiveVertexShader( VShaderID::VS_ExNodeLayered );
            else if ( useCubePath )
                SetActiveVertexShader( VShaderID::VS_ExNodeCube );
            else
                SetActiveVertexShader( VShaderID::VS_ExNode );

            SetupVS_ExMeshDrawCall();
            SetupVS_ExConstantBuffer();
            };

        // For MorphMesh per-draw calls, lazily initialized
        bool perDrawSetupDone = false;
        GraphicsShaderConstantBuffer perDrawMPI;

        auto ensurePerDrawReady = [&]() {
            if ( !perDrawSetupDone ) {
                ensurePerDrawShaderSetup();
                perDrawMPI = GetActiveVS()->GetBuffer( "Matrices_PerInstances" ).Bind();

                if ( isMainOrGhost ) {
                    SetActivePixelShader( PShaderID::PS_DiffuseAlphaTest );
                    BindActivePixelShader();
                }
                perDrawSetupDone = true;
            }
            };

        // Cube and layered paths require per-draw setup for each attachment.
        if ( useCubePath || useLayeredShadowPath ) {
            ensurePerDrawReady();
        }

        for ( auto& data : tempVobList ) {
            auto vi = data.VobInfo;
            const float materialClassMarker = (vi && vi->Vob)
                ? (vi->Vob->GetVobType() == zVOB_TYPE_NSC
                    ? -1.25f : WATER_VOB_MATERIAL_CLASS_MARKER)
                : 0.0f;
            const float attachmentBatchMarker = (vi && vi->Vob)
                ? (vi->Vob->GetVobType() == zVOB_TYPE_NSC
                    ? -1.0f : WATER_VOB_MATERIAL_CLASS_MARKER)
                : 0.0f;
            auto model = data.Model;
            auto modelColor = data.ModelColor;
            modelColor.w = (vi && vi->Vob && vi->Vob->IsIndoorVob()) ? 0.05f : 1.0f;
            const auto& boneStorage = useStructuredBones
                ? m_FrameGeometryCache.skeletalBoneTransforms
                : BoneTransformCache;
            if ( data.BoneIdx < 0
                || static_cast<size_t>( data.BoneIdx ) + static_cast<size_t>( data.NumBones ) > boneStorage.size() ) {
                continue;
            }
            auto transforms = std::span<const XMFLOAT4X4>(
                boneStorage.data() + data.BoneIdx, static_cast<size_t>( data.NumBones ) );
            auto fatness = data.Fatness;
            auto& world = data.World;
            auto& prevWorld = data.PrevWorld;

            auto& nodeAttachments = vi->NodeAttachments;
            for ( unsigned int i = 0; i < transforms.size(); i++ ) {
                // Check for new visual
                zCModel* mvis = static_cast<zCModel*>( vi->Vob->GetVisual() );
                zCModelNodeInst* node = mvis->GetNodeList()->Array[i];

                if ( !node->NodeVisual )
                    continue; // Happens when you pull your sword for example

                // Check if this is loaded
                if ( node->NodeVisual && nodeAttachments.find( i ) == nodeAttachments.end() ) {
                    WorldConverter::ExtractNodeVisual( i, node, nodeAttachments );
                }

                // Check for changed visual
                if ( nodeAttachments[i].size() && node->NodeVisual != nodeAttachments[i][0]->Visual ) {
                    // Check for deleted attachment
                    if ( !node->NodeVisual ) {
                        // Remove attachment
                        delete nodeAttachments[i][0];
                        nodeAttachments[i].clear();

                        LogInfo() << "Removed attachment from model " << vi->VisualInfo->VisualName;

                        continue; // Go to next attachment
                    }
                    WorldConverter::ExtractNodeVisual( i, node, nodeAttachments );
                }

                auto nodeAttachment = nodeAttachments.find( i );
                if ( nodeAttachment == nodeAttachments.end() ) {
                    continue;
                }

                if ( model->GetDrawHandVisualsOnly() ) {
                    std::string NodeName = node->ProtoNode->NodeName.ToChar();
#ifdef BUILD_GOTHIC_2_6_fix
                    if ( NodeName.find( "HAND" ) == std::string::npos && (*reinterpret_cast<BYTE*>(0x57A694) != 0x90 || NodeName.find( "ARM" ) == std::string::npos) ) {
#else
                    if ( NodeName.find( "HAND" ) == std::string::npos ) {
#endif
                        continue;
                    }
                }

                const XMMATRIX curTransform = XMLoadFloat4x4( &transforms[i] );
                XMFLOAT4X4 finalWorld; XMStoreFloat4x4( &finalWorld, world * curTransform );

                XMMATRIX prevTransform = curTransform;
                if ( vi->HasValidPrevTransforms && i < vi->PrevBoneTransforms.size() ) {
                    prevTransform = XMLoadFloat4x4( &vi->PrevBoneTransforms[i] );
                }
                const XMMATRIX prevWorldXm = XMLoadFloat4x4( &prevWorld );
                XMFLOAT4X4 finalPrevWorld; XMStoreFloat4x4( &finalPrevWorld, prevWorldXm * prevTransform );

                for ( MeshVisualInfo* mvi : nodeAttachment->second ) {

                    if ( !mvi->Visual ) {
                        LogWarn() << "Attachment without visual on model: " << model->GetVisualName();
                        continue;
                    }

                    bool isMMS = strcmp( mvi->Visual->GetFileExtension( 0 ), ".MMS" ) == 0;
                    if ( updateState ) {
                        node->TexAniState.UpdateTexList();
                        if ( isMMS ) {
                            zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>(mvi->Visual);
                            mm->GetTexAniState()->UpdateTexList();
                        }
                    }

                    // MorphMesh: always per-draw
                    if ( isMMS && distance < 1000 ) {
                        // Only 0.35f of the fatness wanted by gothic.
                        // They seem to compensate for that with the scaling.

                        ensurePerDrawReady();

                        VS_ExConstantBuffer_PerInstanceNode instanceInfo;
                        instanceInfo.Color = modelColor;
                        instanceInfo.Fatness = std::max<float>( 0.f, fatness * 0.35f );
                        instanceInfo.Scaling = fatness * 0.02f + 1.f;
                        instanceInfo.World = finalWorld;
                        instanceInfo.PrevWorld = finalPrevWorld;
                        perDrawMPI.Update( &instanceInfo ).Bind();

                        if ( distance < 1000 ) {
                            if ( requiresMorphMeshSameAsMain ) {
                                zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>( mvi->Visual );
                                if ( updateState ) {
                                    if ( mvi->LastAniUpdateFrame != now ) {
                                        WorldConverter::UpdateMorphMeshVisual( mm, mvi );
                                        mvi->LastAniUpdateFrame = now;
                                    }
                                }
                                Engine::GAPI->DrawMorphMesh( mm, mvi->Meshes, materialClassMarker, vi ? vi->Vob : nullptr );
                                continue;
                            }
                        }

                        if ( isShadowPass ) {
                            for ( auto const& itm : mvi->Meshes ) {
                                for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                                    Engine::GAPI->DrawMeshInfo( itm.first, itm.second[m] );
                                }
                            }
                        } else {
                            for ( auto const& itm : mvi->Meshes ) {
                                zCTexture* texture;
                                if ( itm.first && (texture = itm.first->GetAniTexture()) != nullptr ) {
                                    if ( !bindTextureForPass( texture, materialClassMarker, itm.first, vi ) )
                                        continue;
                                }
                                for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                                    Engine::GAPI->DrawMeshInfo( itm.first, itm.second[m] );
                                }
                            }
                        }
                        continue;
                    }

                    // Cube/layered shadow paths: per-draw path (SV_InstanceID is used for faces)
                    if ( useCubePath || useLayeredShadowPath ) {
                        VS_ExConstantBuffer_PerInstanceNode instanceInfo;
                        instanceInfo.Color = modelColor;
                        instanceInfo.Fatness = 0.f;
                        instanceInfo.Scaling = 1.f;
                        instanceInfo.World = finalWorld;
                        instanceInfo.PrevWorld = finalPrevWorld;
                        perDrawMPI.Update( &instanceInfo ).Bind();

                        for ( auto const& itm : mvi->Meshes ) {
                            for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                                Engine::GAPI->DrawMeshInfo( itm.first, itm.second[m] );
                            }
                        }
                        continue;
                    }

                    // Non-MMS, non-cube: collect for instanced drawing
                    if ( reuseNodeAttachments ) {
                        continue;
                    }
                    NodeAttachmentInstanceData instData;
                    instData.World = finalWorld;
                    instData.PrevWorld = finalPrevWorld;
                    instData.Color = modelColor;

                    for ( auto const& itm : mvi->Meshes ) {
                        zCTexture* texture = nullptr;
                        FrameGeometryCache::SortKeyBuilder sortKeyBase = { 0 };
                        if ( itm.first ) {
                            texture = itm.first->GetAniTexture();
                            if ( !texture
                                // Skip textures unused by the shadow pass.
                                || (isShadowPass && (strncmp(texture->__GetName().ToChar(), "HUM_TEETH_V0.TGA", std::size("HUM_TEETH_V0.TGA") - 1) == 0))
                                || texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                                // Cache the texture before reading material state.
                                continue;
                            }
                            if ( texture->HasAlphaChannel() ) {
                                sortKeyBase.withAlphaType( 1 );
                            }
                            sortKeyBase.withTexture(reinterpret_cast<size_t>(texture));
                        }

                        for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                            FrameGeometryCache::SortKeyBuilder meshSortKey = sortKeyBase;
                            meshSortKey.withMesh( itm.second[m]->meshId );

                            instancedDrawItems.emplace_back( meshSortKey.sortKey, itm.second[m], texture, itm.first,
                                attachmentBatchMarker, instData,
                                (texture && texture->HasAlphaChannel()) || (itm.first && itm.first->HasAlphaTest())
                            );
                        }
                    }
                }
            }
        }

        D3D11VertexBuffer* nodeAttachmentBuffer = nullptr;
        uint32_t nodeAttachmentBufferOffset = 0;
        static std::vector<FrameGeometryCache::CachedNodeAttachmentBatch> batches;
        const std::vector<FrameGeometryCache::CachedNodeAttachmentBatch>* drawBatches = nullptr;

        if ( reuseNodeAttachments ) {
            if ( m_FrameGeometryCache.nodeAttachmentBatches.empty() )
                return;

            nodeAttachmentBuffer = m_FrameGeometryCache.NodeAttachmentInstancingBuffer;
            nodeAttachmentBufferOffset = m_FrameGeometryCache.NodeAttachmentInstancingBufferOffset;
            drawBatches = &m_FrameGeometryCache.nodeAttachmentBatches;
        } else {
            if ( instancedDrawItems.empty() )
                return;

            std::sort( instancedDrawItems.begin(), instancedDrawItems.end(),
                []( const NodeAttachmentDrawItem& a, const NodeAttachmentDrawItem& b ) {
                        return a.sortKey < b.sortKey;
                } );

            const unsigned int nodeInstStride = NodeAttachmentUploadStride();
            const unsigned int neededBytes = static_cast<unsigned int>(instancedDrawItems.size() * nodeInstStride);
            FrameInstancingBufferPool& nodeAttachmentPool = isShadowPass
                ? m_ShadowNodeAttachmentInstancingPool
                : m_MainNodeAttachmentInstancingPool;
            FrameInstancingAllocation nodeAttachmentAlloc = AcquireFrameInstancingAllocation( nodeAttachmentPool, neededBytes,
                isShadowPass ? "ShadowNodeAttachmentInstancingBuffer" : "MainNodeAttachmentInstancingBuffer" );
            nodeAttachmentBuffer = nodeAttachmentAlloc.Buffer;
            if ( !nodeAttachmentBuffer ) {
                LogError() << "Failed to acquire node attachment instancing buffer!";
                return;
            }
            nodeAttachmentBufferOffset = nodeAttachmentAlloc.OffsetInBytes;

            // Build batch list and upload instance data
            batches.clear();

            void* mappedData;
            UINT mappedSize;
            if ( XR_SUCCESS != nodeAttachmentBuffer->Map( D3D11VertexBuffer::M_WRITE_NO_OVERWRITE,
                &mappedData, &mappedSize ) ) {
                LogError() << "Failed to map instance buffer for node attachments!";
                return;
            }

            auto* destData = static_cast<byte*>(mappedData) + nodeAttachmentBufferOffset;
            unsigned int currentIdx = 0;

            for ( size_t i = 0; i < instancedDrawItems.size(); ) {
                // Find the end of this batch (same mesh + texture)
                size_t batchStart = i;
                auto batchMesh = instancedDrawItems[i].mesh;
                auto meshId = batchMesh->meshId;
                zCTexture* batchTex = instancedDrawItems[i].texture;
                zCMaterial* batchMat = instancedDrawItems[i].material;
                const float batchMaterialClassMarker = instancedDrawItems[i].materialClassMarker;

                bool needAlpha = false;
                while ( i < instancedDrawItems.size()
                        && meshId > 0 // assume meshId 0 means "not batch-able"
                        && instancedDrawItems[i].mesh->meshId == meshId
                        && instancedDrawItems[i].texture == batchTex
                        && instancedDrawItems[i].materialClassMarker == batchMaterialClassMarker ) {
                    needAlpha |= instancedDrawItems[i].needAlpha;
                    memcpy( destData + currentIdx * nodeInstStride, &instancedDrawItems[i].instanceData, nodeInstStride );
                    ++currentIdx;
                    ++i;
                }

                batches.push_back( { batchMesh, batchTex, batchMat, batchMaterialClassMarker,
                    static_cast<unsigned int>(batchStart),
                    static_cast<unsigned int>(i - batchStart),
                    needAlpha } );
            }

            nodeAttachmentBuffer->Unmap();
            drawBatches = &batches;

            if ( isMainReuseStage ) {
                m_FrameGeometryCache.nodeAttachmentInstancesUploaded = true;
                m_FrameGeometryCache.nodeAttachmentVisOrder = vis;
                m_FrameGeometryCache.nodeAttachmentBatches = batches;
                m_FrameGeometryCache.NodeAttachmentInstancingBuffer = nodeAttachmentBuffer;
                m_FrameGeometryCache.NodeAttachmentInstancingBufferOffset = nodeAttachmentBufferOffset;
            }
        }

        if ( !nodeAttachmentBuffer ) {
            LogError() << "Missing node attachment instancing buffer.";
            return;
        }

        // Draw calls

        SetActiveVertexShader( VShaderID::VS_ExNodeInstanced );
        ActiveVS->Apply();
        SetupVS_ExMeshDrawCall();
        SetupVS_ExConstantBuffer();

        if ( isMainOrGhost ) {
            SetActivePixelShader( PShaderID::PS_DiffuseAlphaTest );
            BindActivePixelShader();
        }

        D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

        // Bind instance buffer to slot 1 (persists across batches)
        UINT instOffset = nodeAttachmentBufferOffset;
        UINT instStride = NodeAttachmentUploadStride();
        Context->IASetVertexBuffers( 1, 1, nodeAttachmentBuffer->GetVertexBuffer().GetAddressOf(), &instStride, &instOffset );

        wantShader = true;

        if ( !isMainOrGhost && !isShadowPass ) {
            // ghost or other: keep the pixel shader whatever was set
        } else if ( isShadowPass ) {
            bool linearDepth = (graphicsState.FF_GSwitches & GSWITCH_LINEAR_DEPTH) != 0;
            if ( linearDepth ) {
                ActivePS = ShaderManager->GetPShader( PShaderID::PS_LinDepth );
                ActivePS->Apply();
            } else {
                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                ActivePS = nullptr;
            }
            wantShader = false;
        }

        D3D11VertexBuffer* lastVB = nullptr;
        D3D11VertexBuffer* lastIB = nullptr;

        MaterialInfo* lastMaterialInfo = nullptr;

        void* lastBatchTex = nullptr;
        float lastMaterialClassMarker = 999.0f;
        auto lastSwitches = graphicsState.FF_GSwitches;
        void* lastPs = nullptr;

        // otherwise shadows of streetlamps are not accurate
        const bool needsAlphaTesting = isShadowPass || isZPrepass;

        for ( const auto& batch : *drawBatches ) {
            MeshInfo* mi = batch.mesh;

            MaterialInfo* info = nullptr;
            if ( batch.texture ) {
                info = Engine::GAPI->GetMaterialInfoFrom( batch.texture );
                if ( needsAlphaTesting && info->MaterialType == MaterialInfo::MT_FullAlpha ) {
                    continue;
                }
            }

            // Bind texture for non-shadow passes
            if ( needsAlphaTesting ) {
                if ( batch.needAlpha ) {
                    if ( !batch.texture || batch.texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                        // can't do alpha without a texture
                        continue;
                    }
                    MyDirectDrawSurface7* surface = batch.texture->GetSurface();
                    D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                    if ( !engineTex ) {
                        continue;
                    }
                    if ( lastBatchTex != batch.texture ) {
                        engineTex->BindToPixelShader( 0 );
                        lastBatchTex = batch.texture;
                    }
                    SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                    if ( ActivePS.get() != lastPs ) {
                        ActivePS->Apply();
                        lastPs = ActivePS.get();
                    }
                } else if ( lastPs != nullptr ) {
                    ActivePS = nullptr;
                    lastPs = nullptr;
                    D3D11PipelineStateCache::SetPixelShader( GetContext().Get(), nullptr );
                }
            } else if ( wantShader && batch.texture
                && (batch.texture != lastBatchTex
                    || batch.materialClassMarker != lastMaterialClassMarker) ) {
                const bool materialClassChanged =
                    batch.materialClassMarker != lastMaterialClassMarker;
                if ( !BindTextureNRFX( batch.texture, isMainOrGhost,
                    materialClassChanged || info != lastMaterialInfo,
                    batch.materialClassMarker ) ) {
                    continue;
                }
                lastMaterialInfo = info;
                lastBatchTex = batch.texture;
                lastMaterialClassMarker = batch.materialClassMarker;
            }

            // Set up alpha test state from material
            if ( batch.material ) {
                if ( batch.material->GetAlphaFunc() == zRND_ALPHA_FUNC_TEST )
                    graphicsState.FF_GSwitches |= GSWITCH_ALPHAREF;
                else
                    graphicsState.FF_GSwitches &= ~GSWITCH_ALPHAREF;

                if ( lastSwitches != graphicsState.FF_GSwitches ) {
                    lastSwitches = graphicsState.FF_GSwitches;
                    cbFFPipelineConstantBuffer.Update( &lastSwitches ).Bind();
                    UpdateRenderStates();
                }
            }

            // Bind mesh VB to slot 0 (only when changed)
            if ( mi->MeshVertexBuffer != lastVB ) {
                UINT vbOffset = 0;
                UINT vbStride = sizeof( ExVertexStruct );
                Context->IASetVertexBuffers( 0, 1, mi->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &vbStride, &vbOffset );
                lastVB = mi->MeshVertexBuffer;
            }

            // Bind IB (only when changed)
            if ( mi->MeshIndexBuffer && mi->MeshIndexBuffer != lastIB ) {
                D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), mi->MeshIndexBuffer->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );
                lastIB = mi->MeshIndexBuffer;
            }

            // Draw instanced
            if ( mi->MeshIndexBuffer ) {
                const unsigned int numIndices = static_cast<unsigned int>(mi->Indices.size());
                Context->DrawIndexedInstanced( numIndices, batch.instanceCount, 0, 0, batch.startInstance );

                Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                    (numIndices / 3) * batch.instanceCount;
            } else {
                const unsigned int numVertices = static_cast<unsigned int>(mi->Vertices.size());
                Context->DrawInstanced( numVertices, batch.instanceCount, 0, batch.startInstance );

                Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                    (numVertices / 3) * batch.instanceCount;
            }
        }

        // Unbind instance buffer from slot 1
        ID3D11Buffer* nullBuf = nullptr;
        UINT nullStride = 0;
        UINT nullOffset = 0;
        Context->IASetVertexBuffers( 1, 1, &nullBuf, &nullStride, &nullOffset );

    }
}

/** Binds the active PixelShader */
XRESULT D3D11GraphicsEngine::BindActivePixelShader() {
    if ( ActivePS ) ActivePS->Apply();
    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::BindActiveVertexShader() {
    if ( ActiveVS ) ActiveVS->Apply();
    return XR_SUCCESS;
}

/** Unbinds the texture at the given slot */
XRESULT D3D11GraphicsEngine::UnbindTexture( int slot ) {
    GetContext()->PSSetShaderResources( slot, 1, s_nullSRVs );
    GetContext()->VSSetShaderResources( slot, 1, s_nullSRVs );

    return XR_SUCCESS;
}

/** Recreates the renderstates */
XRESULT D3D11GraphicsEngine::UpdateRenderStates() {

    auto& states = Engine::GAPI->GetRendererState();
    auto& blendState = states.BlendState;
    auto& rasterState = states.RasterizerState;
    auto& depthState = states.DepthState;

    if ( blendState.StateDirty &&
        blendState.Hash != FFBlendStateHash ) {
        D3D11BlendStateInfo* state = static_cast<D3D11BlendStateInfo*>
            (GothicStateCache::s_BlendStateMap[blendState]);

        if ( !state ) {
            // Create new state
            state =
                new D3D11BlendStateInfo( blendState );

            GothicStateCache::s_BlendStateMap[blendState] = state;
        }

        FFBlendState = state->State.Get();
        FFBlendStateHash = blendState.Hash;

        blendState.StateDirty = false;
        GetContext()->OMSetBlendState( FFBlendState.Get(), float4( 0, 0, 0, 0 ).toPtr(),
            0xFFFFFFFF );
    }

    if ( rasterState.StateDirty &&
        rasterState.Hash !=
        FFRasterizerStateHash ) {
        D3D11RasterizerStateInfo* state = static_cast<D3D11RasterizerStateInfo*>
            (GothicStateCache::s_RasterizerStateMap[rasterState]);

        if ( !state ) {
            // Create new state
            state = new D3D11RasterizerStateInfo(
                rasterState );

            GothicStateCache::s_RasterizerStateMap[rasterState] = state;
        }

        FFRasterizerState = state->State.Get();
        FFRasterizerStateHash = rasterState.Hash;

        rasterState.StateDirty = false;
        GetContext()->RSSetState( FFRasterizerState.Get() );
    }

    if ( depthState.StateDirty &&
        depthState.Hash !=
        FFDepthStencilStateHash ) {

        D3D11DepthBufferState* state = static_cast<D3D11DepthBufferState*>
            (GothicStateCache::s_DepthBufferMap[depthState]);

        if ( !state ) {
            // Create new state
            state = new D3D11DepthBufferState(
                depthState );

            GothicStateCache::s_DepthBufferMap[depthState] = state;
#ifdef DEBUG_D3D11
            std::stringstream ss;
            ss << (state->Values.DepthBufferEnabled ? "E1" : "E0") << "|";
            ss << (state->Values.DepthWriteEnabled ? "W1" : "W0") << "|";

            static const char* strs[9]{
                "NONE",
                "NEVER",
                "LESS",
                "EQUAL",
                "LESS_EQUAL",
                "GREATER",
                "NOT_EQUAL",
                "GREATER_EQUAL",
                "ALWAYS",
            };
            ss << strs[state->Values.DepthBufferCompareFunc];

            SetDebugName( state->State.Get(), ss.str() );
#endif
        }

        FFDepthStencilState = state->State.Get();
        FFDepthStencilStateHash = depthState.Hash;

        depthState.StateDirty = false;
        GetContext()->OMSetDepthStencilState( FFDepthStencilState.Get(), 0 );
    }

    return XR_SUCCESS;
}

namespace {
    // Used to notify the zEngine that we changed the viewport
    // used at the start of world rendering and when transitioning to HUD rendering to update the viewport of the zEngine's camera
    void UpdateZEngineViewport() {
        if ( auto game = oCGame::GetGame(); game && game->_zCSession_camera ) {
            ((zCCamera*)game->_zCSession_camera)->UpdateViewport();
        }
    }

    D3D11VertexBuffer* GetShadowAwareIndexBuffer( MeshInfo* mesh, bool isAlpha ) {
        if ( !mesh ) {
            return nullptr;
        }

        if ( isAlpha ) {
            return mesh->MeshIndexBuffer;
        }

        if ( mesh->MeshShadowIndexBuffer && !mesh->ShadowIndices.empty() ) {
            return mesh->MeshShadowIndexBuffer;
        }
        return mesh->MeshIndexBuffer;
    }

    unsigned int GetShadowAwareIndexCount( const MeshInfo* mesh, bool isAlpha ) {
        if ( !mesh ) {
            return 0;
        }

        if ( isAlpha ) {
            return static_cast<unsigned int>( mesh->Indices.size() );
        }
        return static_cast<unsigned int>( mesh->ShadowIndices.empty()
            ? mesh->Indices.size() : mesh->ShadowIndices.size() );
    }

    bool EnsureShadowLodIndexBuffer( MeshInfo* mesh ) {
        if ( !mesh || mesh->ShadowLodBuildAttempted ) {
            return mesh && mesh->MeshShadowLodIndexBuffer
                && !mesh->ShadowLodIndices.empty();
        }

        mesh->ShadowLodBuildAttempted = true;
        // Morph-updated meshes change their vertex positions after loading;
        // a persistent static LOD would become incorrect for those meshes.
        if ( mesh->Vertices.empty() || !mesh->PreviousMorphPositions.empty() ) {
            return false;
        }

        const std::vector<VERTEX_INDEX>& source = mesh->ShadowIndices.empty()
            ? mesh->Indices : mesh->ShadowIndices;
        if ( source.size() < 12 || source.size() % 3 != 0 ) {
            return false;
        }

        const size_t targetIndexCount = std::max<size_t>(
            3, (source.size() * 35u / 100u) / 3u * 3u );
        if ( targetIndexCount >= source.size() ) {
            return false;
        }

        std::vector<unsigned int> sourceIndices( source.size() );
        for ( size_t i = 0; i < source.size(); ++i ) {
            sourceIndices[i] = source[i];
        }
        std::vector<unsigned int> simplified( source.size() );
        const size_t simplifiedCount = meshopt_simplify(
            simplified.data(), sourceIndices.data(), sourceIndices.size(),
            &mesh->Vertices[0].Position.x, mesh->Vertices.size(),
            sizeof( ExVertexStruct ), targetIndexCount, 0.02f );
        if ( simplifiedCount < 3 || simplifiedCount >= source.size()
            || simplifiedCount % 3 != 0 ) {
            return false;
        }

        const unsigned int maxIndex = std::numeric_limits<VERTEX_INDEX>::max();
        mesh->ShadowLodIndices.resize( simplifiedCount );
        for ( size_t i = 0; i < simplifiedCount; ++i ) {
            if ( simplified[i] > maxIndex ) {
                mesh->ShadowLodIndices.clear();
                return false;
            }
            mesh->ShadowLodIndices[i] = static_cast<VERTEX_INDEX>( simplified[i] );
        }

        Engine::GraphicsEngine->CreateVertexBuffer( &mesh->MeshShadowLodIndexBuffer );
        if ( !mesh->MeshShadowLodIndexBuffer
            || mesh->MeshShadowLodIndexBuffer->Init(
                mesh->ShadowLodIndices.data(),
                mesh->ShadowLodIndices.size() * sizeof( VERTEX_INDEX ),
                D3D11VertexBuffer::B_INDEXBUFFER,
                D3D11VertexBuffer::U_IMMUTABLE ) != XR_SUCCESS ) {
            delete mesh->MeshShadowLodIndexBuffer;
            mesh->MeshShadowLodIndexBuffer = nullptr;
            mesh->ShadowLodIndices.clear();
            return false;
        }
        return true;
    }

    D3D11VertexBuffer* GetShadowLodIndexBuffer( MeshInfo* mesh ) {
        return EnsureShadowLodIndexBuffer( mesh )
            ? mesh->MeshShadowLodIndexBuffer : nullptr;
    }

    unsigned int GetShadowLodIndexCount( const MeshInfo* mesh ) {
        return mesh && !mesh->ShadowLodIndices.empty()
            ? static_cast<unsigned int>( mesh->ShadowLodIndices.size() ) : 0u;
    }

    uint64_t HashVegetationCardKey( const XMFLOAT3& center ) {
        // Quantization keeps the order stable when a mesh is loaded through
        // slightly different floating-point paths.  The integer mix spreads
        // retained cards over the whole group instead of keeping the first
        // source-order cards, which are often clustered together.
        const auto quantize = []( float value ) -> uint32_t {
            const int32_t quantized = static_cast<int32_t>( std::lround( value * 4.0f ) );
            return static_cast<uint32_t>( quantized );
        };
        uint64_t hash = 1469598103934665603ull;

        const uint32_t values[] = {
            quantize( center.x ), quantize( center.y ), quantize( center.z )


        };
        for ( uint32_t value : values ) {
            hash ^= value;
            hash *= 1099511628211ull;
        }
        hash ^= hash >> 30;
        hash *= 0xbf58476d1ce4e5b9ull;
        hash ^= hash >> 27;
        hash *= 0x94d049bb133111ebull;
        return hash ^ (hash >> 31);
    }

    void AnalyzeVegetationCards( const std::vector<ExVertexStruct>& vertices,
        const std::vector<VERTEX_INDEX>& indices, VegetationCardCullInfo& info ) {
        if ( info.AnalysisAttempted ) {
            return;
        }
        info.AnalysisAttempted = true;
        info.TriangleCardIds.clear();
        info.Cards.clear();

        if ( vertices.empty() || indices.empty() || indices.size() % 3 != 0 ) {
            return;
        }

        const size_t triangleCount = indices.size() / 3;
        info.TriangleCardIds.assign( triangleCount, -1 );

        struct EdgeUse {
            size_t FirstTriangle = 0;
            size_t SecondTriangle = 0;
            unsigned int Count = 0;
        };

        std::vector<unsigned int> vertexUseCount( vertices.size(), 0 );
        std::unordered_map<uint64_t, EdgeUse> edges;
        edges.reserve( triangleCount * 2 );

        const auto addEdge = [&edges]( uint32_t a, uint32_t b, size_t triangle ) {
            if ( a > b ) {
                std::swap( a, b );
            }
            const uint64_t key = static_cast<uint64_t>( a )
                | (static_cast<uint64_t>( b ) << 32);
            auto& edge = edges[key];
            if ( edge.Count == 0 ) {
                edge.FirstTriangle = triangle;
            } else if ( edge.Count == 1 ) {
                edge.SecondTriangle = triangle;
            }
            ++edge.Count;
        };

        for ( size_t triangle = 0; triangle < triangleCount; ++triangle ) {
            const uint32_t a = static_cast<uint32_t>( indices[triangle * 3 + 0] );
            const uint32_t b = static_cast<uint32_t>( indices[triangle * 3 + 1] );
            const uint32_t c = static_cast<uint32_t>( indices[triangle * 3 + 2] );
            if ( a >= vertices.size() || b >= vertices.size() || c >= vertices.size() ) {
                info.TriangleCardIds.clear();
                return;
            }

            ++vertexUseCount[a];
            ++vertexUseCount[b];
            ++vertexUseCount[c];
            addEdge( a, b, triangle );
            addEdge( b, c, triangle );
            addEdge( c, a, triangle );
        }

        std::vector<std::pair<uint64_t, size_t>> cardOrder;
        cardOrder.reserve( triangleCount / 2 );

        const auto tryAddCard = [&]( size_t first, size_t second, const XMFLOAT3& center ) {
            const int cardId = static_cast<int>( info.Cards.size() );
            info.Cards.push_back( { first, second, 0, center } );
            info.TriangleCardIds[first] = cardId;
            info.TriangleCardIds[second] = cardId;
            cardOrder.emplace_back( HashVegetationCardKey( center ),
                static_cast<size_t>( cardId ) );
        };

        // -------------------------------------------------------------------------
        // PASS 1: Index-based quad detection (continuous UVs / shared index edges)
        // Resolves standard billboard quads where two triangles share vertex indices.
        // -------------------------------------------------------------------------
        for ( const auto& [_, edge] : edges ) {
            if ( edge.Count != 2 || edge.FirstTriangle == edge.SecondTriangle ) {
                continue;
            }

            const size_t first = edge.FirstTriangle;
            const size_t second = edge.SecondTriangle;
            if ( info.TriangleCardIds[first] != -1
                || info.TriangleCardIds[second] != -1 ) {
                continue;
            }

            const uint32_t firstIndices[] = {
                static_cast<uint32_t>( indices[first * 3 + 0] ),
                static_cast<uint32_t>( indices[first * 3 + 1] ),
                static_cast<uint32_t>( indices[first * 3 + 2] )
            };
            const uint32_t secondIndices[] = {
                static_cast<uint32_t>( indices[second * 3 + 0] ),
                static_cast<uint32_t>( indices[second * 3 + 1] ),
                static_cast<uint32_t>( indices[second * 3 + 2] )
            };

            std::array<uint32_t, 6> allVertices = {
                firstIndices[0], firstIndices[1], firstIndices[2],
                secondIndices[0], secondIndices[1], secondIndices[2]
            };
            std::sort( allVertices.begin(), allVertices.end() );
            const auto uniqueEnd = std::unique( allVertices.begin(), allVertices.end() );
            if ( std::distance( allVertices.begin(), uniqueEnd ) != 4 ) {
                continue;
            }

            // Vegetation card isolation check:
            // Standard billboard quads have 4 isolated vertices (sharedVertexCount == 0).
            // Low-poly grass clumps share root/base vertices (sharedVertexCount == 1 or 2).
            unsigned int sharedVertexCount = 0;
            for ( auto vertex = allVertices.begin(); vertex != uniqueEnd; ++vertex ) {
                unsigned int pairUseCount = 0;
                for ( uint32_t index : firstIndices ) pairUseCount += (index == *vertex ? 1u : 0u);
                for ( uint32_t index : secondIndices ) pairUseCount += (index == *vertex ? 1u : 0u);
                if ( vertexUseCount[*vertex] != pairUseCount ) {
                    ++sharedVertexCount;
                }
            }
            if ( sharedVertexCount > 2 ) {
                continue;
            }

            const auto& p0 = vertices[firstIndices[0]].Position;
            const auto& p1 = vertices[firstIndices[1]].Position;
            const auto& p2 = vertices[firstIndices[2]].Position;
            const float ux = p1.x - p0.x;
            const float uy = p1.y - p0.y;
            const float uz = p1.z - p0.z;
            const float vx = p2.x - p0.x;
            const float vy = p2.y - p0.y;
            const float vz = p2.z - p0.z;
            const float nx = uy * vz - uz * vy;
            const float ny = uz * vx - ux * vz;
            const float nz = ux * vy - uy * vx;
            if ( nx * nx + ny * ny + nz * nz < 0.000001f ) {
                continue;
            }

            const auto& q0 = vertices[secondIndices[0]].Position;
            const auto& q1 = vertices[secondIndices[1]].Position;
            const auto& q2 = vertices[secondIndices[2]].Position;
            const float sux = q1.x - q0.x;
            const float suy = q1.y - q0.y;
            const float suz = q1.z - q0.z;
            const float svx = q2.x - q0.x;
            const float svy = q2.y - q0.y;
            const float svz = q2.z - q0.z;
            const float snx = suy * svz - suz * svy;
            const float sny = suz * sux - sux * suz;
            const float snz = sux * svy - suy * svx;
            if ( snx * snx + sny * sny + snz * snz < 0.000001f ) {
                continue;
            }

            XMFLOAT3 center = {};
            for ( auto vertex = allVertices.begin(); vertex != uniqueEnd; ++vertex ) {
                center.x += vertices[*vertex].Position.x;
                center.y += vertices[*vertex].Position.y;
                center.z += vertices[*vertex].Position.z;
            }
            center.x *= 0.25f;
            center.y *= 0.25f;
            center.z *= 0.25f;

            tryAddCard( first, second, center );
        }

        // -------------------------------------------------------------------------
        // PASS 2: Position-based quad detection (separate UVs / per-polygon textures)
        // For unassigned triangles, find pairs that share an edge in 3D space
        // (matching 3D vertex positions) to form a connected 2-polygon quad card.
        // -------------------------------------------------------------------------
        const auto posClose = []( const auto& a, const auto& b ) -> bool {
            return std::fabs( a.x - b.x ) < 0.05f
                && std::fabs( a.y - b.y ) < 0.05f
                && std::fabs( a.z - b.z ) < 0.05f;
        };

        std::vector<size_t> unassigned;
        unassigned.reserve( triangleCount );
        for ( size_t t = 0; t < triangleCount; ++t ) {
            if ( info.TriangleCardIds[t] == -1 ) {
                unassigned.push_back( t );
            }
        }

        for ( size_t i = 0; i < unassigned.size(); ++i ) {
            const size_t first = unassigned[i];
            if ( info.TriangleCardIds[first] != -1 ) {
                continue;
            }

            const auto& p0 = vertices[indices[first * 3 + 0]].Position;
            const auto& p1 = vertices[indices[first * 3 + 1]].Position;
            const auto& p2 = vertices[indices[first * 3 + 2]].Position;
            const auto firstPos = std::array{ p0, p1, p2 };

            const float ux = p1.x - p0.x, uy = p1.y - p0.y, uz = p1.z - p0.z;
            const float vx = p2.x - p0.x, vy = p2.y - p0.y, vz = p2.z - p0.z;
            const float fnx = uy * vz - uz * vy, fny = uz * vx - ux * vz, fnz = ux * vy - uy * vx;
            const float fnLenSq = fnx * fnx + fny * fny + fnz * fnz;
            if ( fnLenSq < 0.000001f ) {
                continue;
            }

            size_t bestMatch = size_t( -1 );
            float bestScore = -2.0f;
            XMFLOAT3 bestCenter = {};

            for ( size_t j = i + 1; j < unassigned.size(); ++j ) {
                const size_t second = unassigned[j];
                if ( info.TriangleCardIds[second] != -1 ) {
                    continue;
                }

                const auto& q0 = vertices[indices[second * 3 + 0]].Position;
                const auto& q1 = vertices[indices[second * 3 + 1]].Position;
                const auto& q2 = vertices[indices[second * 3 + 2]].Position;
                const auto secondPos = std::array{ q0, q1, q2 };

                const float sux = q1.x - q0.x, suy = q1.y - q0.y, suz = q1.z - q0.z;
                const float svx = q2.x - q0.x, svy = q2.y - q0.y, svz = q2.z - q0.z;
                const float snx = suy * svz - suz * svy, sny = suz * sux - sux * suz, snz = sux * svy - suy * svx;
                const float snLenSq = snx * snx + sny * sny + snz * snz;
                if ( snLenSq < 0.000001f ) {
                    continue;
                }

                int sharedVertices = 0;
                int freeFirst = -1;
                for ( int a = 0; a < 3; ++a ) {
                    bool matched = false;
                    for ( int b = 0; b < 3; ++b ) {
                        if ( posClose( firstPos[a], secondPos[b] ) ) {
                            matched = true;
                            break;
                        }
                    }
                    if ( matched ) {
                        ++sharedVertices;
                    } else {
                        freeFirst = a;
                    }
                }
                if ( sharedVertices != 2 || freeFirst == -1 ) {
                    continue;
                }

                int sharedSecond = 0;
                int freeSecond = -1;
                for ( int b = 0; b < 3; ++b ) {
                    bool matched = false;
                    for ( int a = 0; a < 3; ++a ) {
                        if ( posClose( secondPos[b], firstPos[a] ) ) {
                            matched = true;
                            break;
                        }
                    }
                    if ( matched ) {
                        ++sharedSecond;
                    } else {
                        freeSecond = b;
                    }
                }
                if ( sharedSecond != 2 || freeSecond == -1 ) {
                    continue;
                }

                if ( posClose( firstPos[freeFirst], secondPos[freeSecond] ) ) {
                    continue;
                }

                const float dotN = (fnx * snx + fny * sny + fnz * snz) / std::sqrt( fnLenSq * snLenSq );
                if ( dotN > bestScore ) {
                    bestScore = dotN;
                    bestMatch = second;

                    bestCenter.x = (firstPos[0].x + firstPos[1].x + firstPos[2].x + secondPos[freeSecond].x) * 0.25f;
                    bestCenter.y = (firstPos[0].y + firstPos[1].y + firstPos[2].y + secondPos[freeSecond].y) * 0.25f;
                    bestCenter.z = (firstPos[0].z + firstPos[1].z + firstPos[2].z + secondPos[freeSecond].z) * 0.25f;
                }
            }

            if ( bestMatch != size_t( -1 ) ) {
                tryAddCard( first, bestMatch, bestCenter );
            }
        }

        std::sort( cardOrder.begin(), cardOrder.end(),
            [&info]( const auto& a, const auto& b ) {
                if ( a.first != b.first ) return a.first < b.first;
                const auto& cardA = info.Cards[a.second];
                const auto& cardB = info.Cards[b.second];
                return cardA.FirstTriangle < cardB.FirstTriangle;
            } );
        for ( size_t rank = 0; rank < cardOrder.size(); ++rank ) {
            info.Cards[cardOrder[rank].second].SelectionRank = rank;
        }
    }
}

namespace {
    void AnalyzeVisualVegetationCards( MeshVisualInfo* visual ) {
        if ( !visual ) {
            return;
        }

        std::vector<MeshInfo*> submeshes;
        for ( auto const& [_, meshes] : visual->MeshesByTexture ) {
            for ( MeshInfo* mi : meshes ) {
                if ( mi && mi->PreviousMorphPositions.empty()
                    && !mi->Vertices.empty() && !mi->Indices.empty()
                    && mi->Indices.size() % 3 == 0 ) {
                    if ( std::find( submeshes.begin(), submeshes.end(), mi ) == submeshes.end() ) {
                        submeshes.push_back( mi );
                    }
                }
            }
        }
        if ( submeshes.empty() ) {
            return;
        }

        bool anyUnanalyzed = false;
        for ( MeshInfo* mi : submeshes ) {
            if ( !mi->VegetationCardCull.AnalysisAttempted ) {
                anyUnanalyzed = true;
                break;
            }
        }
        if ( !anyUnanalyzed ) {
            return;
        }

        // PASS 1 & 2 per submesh
        for ( MeshInfo* mi : submeshes ) {
            AnalyzeVegetationCards( mi->Vertices, mi->Indices, mi->VegetationCardCull );
        }

        // PASS 3: Cross-mesh position-based quad detection for quads textured per polygon
        // (where polygon 0 is in Mesh A and polygon 1 is in Mesh B)
        const auto posClose = []( const auto& a, const auto& b ) -> bool {
            return std::fabs( a.x - b.x ) < 0.05f
                && std::fabs( a.y - b.y ) < 0.05f
                && std::fabs( a.z - b.z ) < 0.05f;
        };

        struct UnassignedTri {
            MeshInfo* Mesh = nullptr;
            size_t Triangle = 0;
            std::array<XMFLOAT3, 3> Pos;
            float fnx = 0.0f, fny = 0.0f, fnz = 0.0f;
            float fnLenSq = 0.0f;
        };

        std::vector<UnassignedTri> unassigned;
        for ( MeshInfo* mi : submeshes ) {
            const size_t triCount = mi->Indices.size() / 3;
            for ( size_t t = 0; t < triCount; ++t ) {
                if ( mi->VegetationCardCull.TriangleCardIds[t] == -1 ) {
                    const auto& p0 = mi->Vertices[mi->Indices[t * 3 + 0]].Position;
                    const auto& p1 = mi->Vertices[mi->Indices[t * 3 + 1]].Position;
                    const auto& p2 = mi->Vertices[mi->Indices[t * 3 + 2]].Position;
                    const float ux = p1.x - p0.x, uy = p1.y - p0.y, uz = p1.z - p0.z;
                    const float vx = p2.x - p0.x, vy = p2.y - p0.y, vz = p2.z - p0.z;
                    const float fnx = uy * vz - uz * vy, fny = uz * vx - ux * vz, fnz = ux * vy - uy * vx;
                    const float fnLenSq = fnx * fnx + fny * fny + fnz * fnz;
                    if ( fnLenSq >= 0.000001f ) {
                        unassigned.push_back( { mi, t, { XMFLOAT3{ p0.x, p0.y, p0.z }, XMFLOAT3{ p1.x, p1.y, p1.z }, XMFLOAT3{ p2.x, p2.y, p2.z } }, fnx, fny, fnz, fnLenSq } );
                    }
                }
            }
        }

        for ( size_t i = 0; i < unassigned.size(); ++i ) {
            auto& triA = unassigned[i];
            if ( triA.Mesh->VegetationCardCull.TriangleCardIds[triA.Triangle] != -1 ) {
                continue;
            }

            size_t bestMatch = size_t( -1 );
            float bestScore = -2.0f;
            XMFLOAT3 bestCenter = {};

            for ( size_t j = i + 1; j < unassigned.size(); ++j ) {
                auto& triB = unassigned[j];
                if ( triA.Mesh == triB.Mesh ) {
                    continue; // Must be across different submeshes
                }
                if ( triB.Mesh->VegetationCardCull.TriangleCardIds[triB.Triangle] != -1 ) {
                    continue;
                }

                int sharedVertices = 0;
                int freeFirst = -1;
                for ( int a = 0; a < 3; ++a ) {
                    bool matched = false;
                    for ( int b = 0; b < 3; ++b ) {
                        if ( posClose( triA.Pos[a], triB.Pos[b] ) ) {
                            matched = true;
                            break;
                        }
                    }
                    if ( matched ) {
                        ++sharedVertices;
                    } else {
                        freeFirst = a;
                    }
                }
                if ( sharedVertices != 2 || freeFirst == -1 ) {
                    continue;
                }

                int sharedSecond = 0;
                int freeSecond = -1;
                for ( int b = 0; b < 3; ++b ) {
                    bool matched = false;
                    for ( int a = 0; a < 3; ++a ) {
                        if ( posClose( triB.Pos[b], triA.Pos[a] ) ) {
                            matched = true;
                            break;
                        }
                    }
                    if ( matched ) {
                        ++sharedSecond;
                    } else {
                        freeSecond = b;
                    }
                }
                if ( sharedSecond != 2 || freeSecond == -1 ) {
                    continue;
                }

                if ( posClose( triA.Pos[freeFirst], triB.Pos[freeSecond] ) ) {
                    continue;
                }

                const float dotN = (triA.fnx * triB.fnx + triA.fny * triB.fny + triA.fnz * triB.fnz)
                    / std::sqrt( triA.fnLenSq * triB.fnLenSq );
                if ( dotN > bestScore ) {
                    bestScore = dotN;
                    bestMatch = j;
                    bestCenter.x = (triA.Pos[0].x + triA.Pos[1].x + triA.Pos[2].x + triB.Pos[freeSecond].x) * 0.25f;
                    bestCenter.y = (triA.Pos[0].y + triA.Pos[1].y + triA.Pos[2].y + triB.Pos[freeSecond].y) * 0.25f;
                    bestCenter.z = (triA.Pos[0].z + triA.Pos[1].z + triA.Pos[2].z + triB.Pos[freeSecond].z) * 0.25f;
                }
            }

            if ( bestMatch != size_t( -1 ) ) {
                auto& triB = unassigned[bestMatch];
                const int cardIdA = static_cast<int>( triA.Mesh->VegetationCardCull.Cards.size() );
                triA.Mesh->VegetationCardCull.Cards.push_back( { triA.Triangle, triA.Triangle, 0, bestCenter } );
                triA.Mesh->VegetationCardCull.TriangleCardIds[triA.Triangle] = cardIdA;

                const int cardIdB = static_cast<int>( triB.Mesh->VegetationCardCull.Cards.size() );
                triB.Mesh->VegetationCardCull.Cards.push_back( { triB.Triangle, triB.Triangle, 0, bestCenter } );
                triB.Mesh->VegetationCardCull.TriangleCardIds[triB.Triangle] = cardIdB;
            }
        }

        // Global visual card ranking:
        // Group unique 3D cards across all submeshes and assign synchronized SelectionRanks
        struct VisualCardGroup {
            XMFLOAT3 Center;
            uint64_t Hash;
            std::vector<std::pair<MeshInfo*, size_t>> CardRefs;
        };
        std::vector<VisualCardGroup> visualCards;

        for ( MeshInfo* mi : submeshes ) {
            for ( size_t c = 0; c < mi->VegetationCardCull.Cards.size(); ++c ) {
                const auto& card = mi->VegetationCardCull.Cards[c];
                bool merged = false;
                for ( auto& group : visualCards ) {
                    bool meshAlreadyInGroup = false;
                    for ( const auto& ref : group.CardRefs ) {
                        if ( ref.first == mi ) {
                            meshAlreadyInGroup = true;
                            break;
                        }
                    }
                    if ( !meshAlreadyInGroup && posClose( group.Center, card.Center ) ) {
                        group.CardRefs.push_back( { mi, c } );
                        merged = true;
                        break;
                    }
                }
                if ( !merged ) {
                    visualCards.push_back( { card.Center, HashVegetationCardKey( card.Center ), { { mi, c } } } );
                }
            }
        }

        const size_t totalVisualCards = visualCards.size();
        if ( totalVisualCards == 0 ) {
            return;
        }

        std::vector<size_t> sortOrder( totalVisualCards );
        for ( size_t i = 0; i < totalVisualCards; ++i ) {
            sortOrder[i] = i;
        }
        std::sort( sortOrder.begin(), sortOrder.end(), [&visualCards]( size_t a, size_t b ) {
            if ( visualCards[a].Hash != visualCards[b].Hash ) {
                return visualCards[a].Hash < visualCards[b].Hash;
            }
            if ( visualCards[a].Center.x != visualCards[b].Center.x ) {
                return visualCards[a].Center.x < visualCards[b].Center.x;
            }
            if ( visualCards[a].Center.y != visualCards[b].Center.y ) {
                return visualCards[a].Center.y < visualCards[b].Center.y;
            }
            return visualCards[a].Center.z < visualCards[b].Center.z;
        } );

        for ( size_t rank = 0; rank < totalVisualCards; ++rank ) {
            const auto& group = visualCards[sortOrder[rank]];
            for ( const auto& ref : group.CardRefs ) {
                ref.first->VegetationCardCull.Cards[ref.second].SelectionRank = rank;
            }
        }

        for ( MeshInfo* mi : submeshes ) {
            mi->VegetationCardCull.TotalVisualCards = totalVisualCards;
        }
    }
}

bool D3D11GraphicsEngine::GetVegetationCardCullDraw( MeshInfo* mesh,
    bool shadowIndices, D3D11VertexBuffer*& indexBuffer,
    unsigned int& indexCount ) {
    // Callers initialize these outputs with the original index buffer/count.
    // Preserve that fallback for every non-culling path and replace it only
    // after a valid reduced variant has been built.
    if ( !mesh || !Engine::GAPI ) {
        return false;
    }

    auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    if ( !mesh->PreviousMorphPositions.empty() ) {
        return false;
    }

    const int level = std::clamp( settings.GrassDetailsLevel, 0, 4 );
    if ( level >= 4 ) {
        return false;
    }
    const std::vector<VERTEX_INDEX>& source = shadowIndices && !mesh->ShadowIndices.empty()
        ? mesh->ShadowIndices : mesh->Indices;
    VegetationCardCullInfo& info = shadowIndices && !mesh->ShadowIndices.empty()
        ? mesh->VegetationShadowCardCull : mesh->VegetationCardCull;
    if ( source.empty() || source.size() % 3 != 0 ) {
        return false;
    }

    AnalyzeVegetationCards( mesh->Vertices, source, info );
    if ( info.Cards.empty() ) {
        return false;
    }

    if ( info.BuiltLevel != level ) {
        info.ResetVariant();
        info.BuiltLevel = level;
    }

    const size_t totalCards = info.TotalVisualCards > 0 ? info.TotalVisualCards : info.Cards.size();
    const size_t keepCount = std::min( totalCards,
        (totalCards * static_cast<size_t>( level ) + 3u) / 4u );
    if ( keepCount >= totalCards ) {
        return false;
    }

    auto& variant = info.Variant;
    if ( !variant.Built ) {
        std::vector<VERTEX_INDEX> culledIndices;
        culledIndices.reserve( source.size() );
        for ( size_t triangle = 0; triangle < source.size() / 3; ++triangle ) {
            const int cardId = info.TriangleCardIds[triangle];
            if ( cardId >= 0
                && info.Cards[static_cast<size_t>(cardId)].SelectionRank >= keepCount ) {
                continue;
            }
            culledIndices.push_back( source[triangle * 3 + 0] );
            culledIndices.push_back( source[triangle * 3 + 1] );
            culledIndices.push_back( source[triangle * 3 + 2] );
        }

        variant.IndexCount = static_cast<unsigned int>( culledIndices.size() );
        if ( !culledIndices.empty() ) {
            variant.IndexBuffer = std::make_unique<D3D11VertexBuffer>();
            if ( variant.IndexBuffer->Init( culledIndices.data(),
                static_cast<unsigned int>(culledIndices.size() * sizeof( VERTEX_INDEX )),
                D3D11VertexBuffer::B_INDEXBUFFER,
                D3D11VertexBuffer::U_IMMUTABLE ) != XR_SUCCESS ) {
                variant.IndexBuffer.reset();
                variant.IndexCount = 0;
                return false;
            }
        }
        variant.Built = true;
    }

    indexBuffer = variant.IndexBuffer.get();
    indexCount = variant.IndexCount;
    return true;
}

/** Called when we started to render the world */
XRESULT D3D11GraphicsEngine::OnStartWorldRendering() {
    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::OnStartWorldRendering");

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Context || !PfxRenderer
        || !PfxRenderer->GetTexturePool()
        || !HDRBackBuffer || !Backbuffer || !VelocityBuffer || !DepthStencilBuffer
        || !m_SwapchainDepthStencilBuffer || !ShadowMaps
        || !HDRBackBuffer->GetRenderTargetView() || !HDRBackBuffer->GetShaderResView()
        || !Backbuffer->GetRenderTargetView() || !Backbuffer->GetShaderResView()
        || !VelocityBuffer->GetRenderTargetView() || !VelocityBuffer->GetShaderResView()
        || !DepthStencilBuffer->GetDepthStencilView()
        || !m_SwapchainDepthStencilBuffer->GetDepthStencilView()
        || !InfiniteRangeConstantBuffer || !OutdoorSmallVobsConstantBuffer
        || !OutdoorVobsConstantBuffer ) {
        PresentPending = false;
        return XR_FAILED;
    }

    const auto* loadedWorldInfo = Engine::GAPI->GetLoadedWorldInfo();
    if ( !loadedWorldInfo || !loadedWorldInfo->MainWorld || !loadedWorldInfo->BspTree
        || !Engine::GAPI->IsWorldRenderCacheReady() ) {
        PresentPending = false;
        return XR_FAILED;
    }

    if ( OutputWindow && IsIconic( OutputWindow ) ) {
        // Window is minimized on the taskbar. Do not traverse BSP or submit 3D geometry while minimized:
        PresentPending = false;
        return XR_SUCCESS;
    }

    SetDefaultStates();
    m_FrameNeedsJitter = false;

    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );

    if ( rendererState.RendererSettings.DisableRendering )
        return XR_SUCCESS;

    if ( PresentPending ) return XR_SUCCESS;

    RenderGraph graph( GetPfxRenderer()->GetTexturePool() );
    // TODO: Replace global Resources with RenderGraph resource
    RGResourceHandle backBufferHandle = graph.ImportResource( L"BackBuffer", HDRBackBuffer.get() );
    RGResourceHandle velocityBufferHandle = graph.ImportResource( L"VelocityBuffer", VelocityBuffer.get() );

    rendererState.RendererInfo.RenderStage = STAGE_DRAW_WORLD;

    const XMFLOAT4X4 uiProjection = rendererState.TransformState.TransformProjUnjittered;

    SetViewport( ViewportInfo( 0, 0, GetResolution() ) );

    UpdateZEngineViewport();

    GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), nullptr );

    if ( FeatureLevel10Compatibility ) {
        // Disable here what we can't draw in feature level 10 compatibility
        rendererState.RendererSettings.AoMode = AOMode::AO_NONE;
        rendererState.RendererSettings.AntiAliasingMode = GothicRendererSettings::E_AntiAliasingMode::AA_NONE;
        rendererState.RendererSettings.Upscaler = GothicRendererSettings::UPSCALER_DEFAULT;
    }

    D3D11Upscaling u;
    u.UpdateUpscaling( *this );

    bool requireJitter = m_FrameNeedsJitter;

    if ( TemporalState ) {
        if ( requireJitter ) {
            TemporalState->AdvanceJitter();
        } else {
            TemporalState->OnDisabled();
        }
    }

    if ( !Engine::GAPI->IsGamePaused() ) {
        ApplyWindProps( g_windBuffer );
    }

#if BUILD_SPACER_NET
    bool bDrawVobsGlobal = zCVob::GetDrawVobs();

    rendererState.RendererSettings.DrawVOBs = bDrawVobsGlobal;
    rendererState.RendererSettings.DrawMobs = bDrawVobsGlobal;
    rendererState.RendererSettings.DrawParticleEffects = bDrawVobsGlobal;
    rendererState.RendererSettings.DrawSkeletalMeshes = bDrawVobsGlobal;
#endif

    Engine::GAPI->SetFarPlane( rendererState.RendererSettings.SectionDrawRadius * WORLD_SECTION_SIZE );
    // Clear textures from the last frame
    RenderedVobs.clear();
    FrameWaterSurfaces.clear();
    Engine::GAPI->UpdateWaterDisplacement();
    Engine::GAPI->UpdateFootprints();
    UpdateFootprintTrackMap();
    FrameTransparencyMeshes.clear();
    FrameTransparencyMeshesPortal.clear();

    m_FrameGeometryCache.Reset();

    // Reset the per-frame texture-cache counter.
    zCTextureCacheHack::NumNotCachedTexturesInFrame = 0;

    // Re-Bind the default sampler-state in case it was overwritten
    GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
    GetContext()->CSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

    // Update view distances
    static const float4 defaultInfiniteRange = float4( FLT_MAX, 0, 0, 0 );
    InfiniteRangeConstantBuffer->UpdateBuffer( &defaultInfiniteRange );

    const float4 outdoorSmallRange( rendererState.RendererSettings.OutdoorSmallVobDrawRadius, 0, 0, 0 );
    OutdoorSmallVobsConstantBuffer->UpdateBuffer( &outdoorSmallRange );

    const float4 outdoorRange( rendererState.RendererSettings.OutdoorVobDrawRadius, 0, 0, 0 );
    OutdoorVobsConstantBuffer->UpdateBuffer( &outdoorRange );

    rendererState.RasterizerState.FrontCounterClockwise = false;
    rendererState.RasterizerState.SetDirty();

    if ( rendererState.RendererSettings.EnableShadows
        && ShadowMaps->ShouldRenderCSMShadows() ) {
        ShadowMaps->PrepareRender();
    } else if ( GSky* sky = Engine::GAPI->GetSky() ) {
        sky->RenderSky();
    }

    RGResourceHandle colorResource = backBufferHandle;
    graph.AddPass( RG_PASS_NAME("Initialize Buffers"), [&]( RGBuilder& builder, RenderPass& pass ) {
        auto size = GetResolution();
        if ( rendererState.RendererSettings.RendererMode == GothicRendererSettings::E_RendererMode::RM_Deferred ) {
            colorResource = builder.CreateTexture( { static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), DXGI_FORMAT_ENGINE_DEFAULT, L"GBufferAlbedo" } );
        }

        builder.Write( colorResource );
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this, &rendererState, colorResource](const RenderGraph& graph)->void {
            const Microsoft::WRL::ComPtr<ID3D11DeviceContext1>& context = GetContext();
            context->ClearDepthStencilView( DepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );
            context->ClearDepthStencilView( m_SwapchainDepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );

            const float clearColor[4] = { 0.f, 0.f, 0.f, 0.f };
            context->ClearRenderTargetView( HDRBackBuffer->GetRenderTargetView().Get(), clearColor );
            context->ClearRenderTargetView( Backbuffer->GetRenderTargetView().Get(), clearColor );

            float4 fogColor( rendererState.RendererSettings.AtmosphericScattering
                ? rendererState.RendererSettings.FogColorMod
                : rendererState.GraphicsState.FF_FogColor, 0.0f );
            GetContext()->ClearRenderTargetView( graph.GetPhysicalTexture( colorResource )->GetRenderTargetView().Get(), reinterpret_cast<const float*>(&fogColor) );
        };
    });

    RGResourceHandle normalsResource;
    RGResourceHandle specularResource;
    RGResourceHandle npcMaskResource;
    RGResourceHandle reactiveMaskResource;
    RGResourceHandle transparencyAndCompositionMaskResource;
    // Re-evaluate active renderer each frame (allows runtime switching)
    SelectActiveRenderer();
    if ( !ActiveSceneRenderer ) {
        PresentPending = false;
        return XR_FAILED;
    }
    ActiveSceneRenderer->AddGeometryPasses( graph, *this,
        colorResource, velocityBufferHandle, backBufferHandle,
        normalsResource, specularResource, npcMaskResource, reactiveMaskResource,
        transparencyAndCompositionMaskResource );

    graph.AddPass( RG_PASS_NAME("Draw ParticleFX #1"), [&]( RGBuilder& builder, RenderPass& pass ) {
        // Setup / Declare
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&)-> void {
            if ( !Engine::GAPI->GetRendererState().RendererSettings.DrawParticleEffects ) {
                return;
            }
            zCCamera* camera = zCCamera::GetCamera();
            if ( !camera ) {
                return;
            }
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw ParticleFX #1" );
            std::vector<zCVob*> decals;
            camera->Activate();
            // Camera->Activate breaks viewport
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );

            Engine::GAPI->GetVisibleDecalList( decals );

            Engine::GAPI->ResetRenderStates();
            DrawDecalList( decals, true );
            DrawQuadMarks();
        };
    });

    ActiveSceneRenderer->AddLightingPasses( graph, *this,
        colorResource, normalsResource, specularResource,
        transparencyAndCompositionMaskResource, backBufferHandle, m_FrameLights );

    // XeGTAO is composited before transparent alpha meshes so particles, fire and
    // other translucent effects are not darkened by opaque-world AO.
    if ( rendererState.RendererSettings.AoMode == AOMode::AO_XEGTAO ) {
        graph.AddPass( RG_PASS_NAME("XeGTAO"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( normalsResource );
            builder.Read( npcMaskResource );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this, normalsResource, npcMaskResource, backBufferHandle]( const RenderGraph& graph ) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw XeGTAO" );
                auto normalsTexture = graph.GetPhysicalTexture( normalsResource );
                auto npcMaskTexture = graph.GetPhysicalTexture( npcMaskResource );
                auto backBuffer = graph.GetPhysicalTexture( backBufferHandle );
                PfxRenderer->RenderXeGTAO(
                    GetDepthBuffer()->GetShaderResView().Get(),
                    normalsTexture->GetShaderResView().Get(),
                    npcMaskTexture->GetShaderResView().Get(),
                    backBuffer->GetRenderTargetView().Get() );
                GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
            };
        } );
    }

    // Shared state for the PostFX composition pass
    ID3D11ShaderResourceView* compositionGodRaysSRV = nullptr;
    bool isOutdoor = loadedWorldInfo->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR;
    const bool isDragonIsland = NormalizeVisualStemForMarker( loadedWorldInfo->WorldName ) == "DRAGONISLAND";
    GSky* godRaySky = Engine::GAPI->GetSky();
    const float godRayRain = godRaySky
        ? std::clamp( godRaySky->GetAtmosphereCB().AC_RainFXWeight, 0.0f, 1.0f )
        : 0.0f;
    const float godRayCloudOvercast = godRaySky
        ? std::clamp( (godRaySky->GetAtmosphereCB().AC_Pad5.x - 0.36f) / 0.52f, 0.0f, 1.0f )
        : 0.0f;
    const float godRayWeather = std::max( godRayRain, godRayCloudOvercast );
    const float godRayRainTransition = std::clamp( (godRayWeather - 0.05f) / 0.60f, 0.0f, 1.0f );
    const float godRayRainSmoothOcclusion = godRayRainTransition * godRayRainTransition
        * (3.0f - 2.0f * godRayRainTransition);
    const float godRayRainVisibility = 1.0f - godRayRainSmoothOcclusion;
    const float godRaySunFade = godRaySky
        ? std::clamp( godRaySky->GetAtmosphereSettings().LightDirection.y / 0.08f, 0.0f, 1.0f )
        : 0.0f;
    const float godRaySunSmoothFade = godRaySunFade * godRaySunFade * (3.0f - 2.0f * godRaySunFade);
    const bool godRayAtmosphereVisible = godRaySky
        && godRaySunSmoothFade > 0.0001f
        && godRaySky->GetAtmosphereSettings().LightDirection.y > 0.0f
        && rendererState.RendererSettings.GodRayStrength > 0.0f
        && godRayRainVisibility > 0.0f;
    bool compositionGodRays = (rendererState.RendererSettings.AreGodRaysEnabled()
        && isOutdoor && godRayAtmosphereVisible);
    bool compositionHeightFog = (rendererState.RendererSettings.DrawFog && isOutdoor);
    const float dynamicCloudRainWeight = rendererState.RendererSettings.GetEffectiveRain()
        ? Engine::GAPI->GetRainFXWeight()
        : 0.0f;
    const float dynamicCloudSkyOvercast = godRaySky
        ? std::clamp( (godRaySky->GetAtmosphereCB().AC_Pad5.x - 0.30f) / 0.70f, 0.0f, 1.0f )
        : 0.0f;
    const float effectiveLowCloudOvercast = std::max( dynamicCloudRainWeight, dynamicCloudSkyOvercast );
    const float dynamicCloudWorldFog = std::clamp( Engine::GAPI->GetFogOverride(), 0.0f, 1.0f );
    // The shader fades clouds continuously across fog override (0.08..0.55), rain (0.02..0.10),
    // and overcast (0.65..0.92), keeping low clouds off until surface wetness/snow reach 0.
    const bool dynamicCloudsVisibleThroughWorldFog = dynamicCloudWorldFog < 0.55f;
    const bool blockingSnowCover = !rendererState.RendererSettings.GetEffectivePermanentSnowCover()
        && Engine::GAPI->GetSnowAccumulation() > 1e-6f;
    const bool lowCloudsClearOfSurfaceWeather = Engine::GAPI->GetSceneWetness() <= 1e-6f
        && !blockingSnowCover
        && Engine::GAPI->GetDynamicCloudVisibility() > 0.001f;
    bool compositionLowClouds = (!isDragonIsland && rendererState.RendererSettings.GetEffectiveDynamicClouds()
        && rendererState.RendererSettings.DrawFog && isOutdoor
        && effectiveLowCloudOvercast < 0.90f
        && lowCloudsClearOfSurfaceWeather
        && dynamicCloudsVisibleThroughWorldFog);
    const bool fsr3UpscalingActive = !FeatureLevel10Compatibility
        && GetDevice()->GetFeatureLevel() >= D3D_FEATURE_LEVEL_11_0
        && rendererState.RendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3
        && rendererState.RendererSettings.ResolutionScalePercent <= 100
        && rendererState.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3
        && PfxRenderer && PfxRenderer->GetFSR3() && TemporalState;
    bool compositionNeedsDepth = compositionHeightFog || compositionGodRays;
    bool compositionActive = compositionGodRays || compositionNeedsDepth;

    const bool renderTemporalSkyVelocity = rendererState.RendererSettings.DrawSky
        && fsr3UpscalingActive;
    XMFLOAT4X4 skyCurrentInvViewProj;
    const XMFLOAT4X4 skyPreviousViewProj = m_PrevViewProjMatrix;
    XMFLOAT2 skyJitterOffset( 0.0f, 0.0f );
    if ( TemporalState ) {
        const XMFLOAT4X4& currentViewProj = TemporalState->GetUnjitteredViewProj();
        XMStoreFloat4x4( &skyCurrentInvViewProj,
            XMMatrixInverse( nullptr, XMLoadFloat4x4( &currentViewProj ) ) );
        skyJitterOffset = TemporalState->GetJitterOffset();
    } else {
        XMFLOAT4X4 currentProjection = Engine::GAPI->GetProjectionMatrix();
        currentProjection._13 = 0.0f;
        currentProjection._23 = 0.0f;
        const XMMATRIX currentViewProj = XMMatrixMultiply(
            XMLoadFloat4x4( &currentProjection ), Engine::GAPI->GetViewMatrixXM() );
        XMStoreFloat4x4( &skyCurrentInvViewProj, XMMatrixInverse( nullptr, currentViewProj ) );
    }
    if ( rendererState.RendererSettings.DrawSky ) {
        graph.AddPass( RG_PASS_NAME( "Draw Sky" ), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this, backBufferHandle]( const RenderGraph& graph )->void {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Sky" );
                // Draw back of the sky if outdoor
                GetContext()->OMSetRenderTargets( 1, graph.GetPhysicalTexture( backBufferHandle )->GetRenderTargetView().GetAddressOf(), GetDepthBuffer()->GetDepthStencilView().Get() );

                DrawSky();
            };
        } );
    } else if ( isOutdoor ) {
        graph.AddPass( RG_PASS_NAME( "Update Dynamic Sky Cubemap" ), [&]( RGBuilder& builder, RenderPass& pass ) {
            pass.m_executeCallback = [this]( const RenderGraph& )->void {
                if ( auto s = Engine::GAPI ? Engine::GAPI->GetSky() : nullptr ) {
                    s->RenderSky();
                    RenderDynamicSkyCubemap();
                    RenderDynamicWorldCubemap();
                }
            };
        } );
    }

    // Ordinary alpha-blended VOB surfaces are composited after the sky. Window
    // glass is deliberately retained for the final scene-transparency pass so
    // every later scene element remains behind the pane.
    // geometry hides the late sky through depth, which used to mask this
    // ordering bug for ordinary glass. Window pixels looking directly at the
    // clear-depth sky have no such blocker: drawing the sky afterwards replaced
    // both their authored glass alpha and the lower-screen opacity safeguard.
    graph.AddPass( RG_PASS_NAME("Draw Frame AlphaMeshes"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&)-> void {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Frame AlphaMeshes" );
            DrawFrameAlphaMeshes();
        };
    });

    if ( renderTemporalSkyVelocity ) {
        graph.AddPass( RG_PASS_NAME( "Sky Velocity" ), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( velocityBufferHandle );
            builder.Write( velocityBufferHandle );

            pass.m_executeCallback = [this, velocityBufferHandle, skyCurrentInvViewProj,
                                      skyPreviousViewProj, skyJitterOffset]( const RenderGraph& graph ) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Sky Velocity" );
                auto* velocityBuffer = graph.GetPhysicalTexture( velocityBufferHandle );
                if ( !velocityBuffer ) {
                    return;
                }

                SetDefaultStates();
                UpdateRenderStates();
                SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
                GetContext()->OMSetRenderTargets(
                    1, velocityBuffer->GetRenderTargetView().GetAddressOf(), nullptr );

                auto skyVelocityPS = GetShaderManager().GetPShader( PShaderID::PS_PFX_SkyVelocity );
                if ( !skyVelocityPS ) {
                    return;
                }

                SkyVelocityConstantBuffer constants = {};
                constants.InvViewProj = skyCurrentInvViewProj;
                constants.PrevViewProj = skyPreviousViewProj;
                constants.JitterOffset = skyJitterOffset;

                GetShaderManager().GetVShader( VShaderID::VS_PFX )->Apply();
                skyVelocityPS->Apply();
                skyVelocityPS->GetBuffer( "SkyVelocityConstants" ).Update( &constants ).Bind();

                ID3D11ShaderResourceView* depthSRV = GetDepthBuffer()->GetShaderResView().Get();
                GetContext()->PSSetShaderResources( 0, 1, &depthSRV );
                PfxRenderer->DrawFullScreenQuad();

                ID3D11ShaderResourceView* nullSRV = nullptr;
                GetContext()->PSSetShaderResources( 0, 1, &nullSRV );
            };
        } );
    }
    RGResourceHandle lowCloudLayerResource = RG_INVALID_HANDLE;
    RGResourceHandle lowCloudDepthResource = RG_INVALID_HANDLE;
    RGResourceHandle skyCloudLayerResource = RG_INVALID_HANDLE;
    if ( compositionLowClouds ) {
        const INT2 cloudResolution(
            std::max( 1, GetResolution().x / 2 + GetResolution().x % 2 ),
            std::max( 1, GetResolution().y / 2 + GetResolution().y % 2 ) );

        graph.AddPass( RG_PASS_NAME("Generate Low Clouds"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            lowCloudLayerResource = builder.CreateTexture( {
                static_cast<uint32_t>(cloudResolution.x),
                static_cast<uint32_t>(cloudResolution.y),
                DXGI_FORMAT_R16G16B16A16_FLOAT,
                L"LowCloudLayer"
            } );
            lowCloudDepthResource = builder.CreateTexture( {
                static_cast<uint32_t>(cloudResolution.x),
                static_cast<uint32_t>(cloudResolution.y),
                DXGI_FORMAT_R32_FLOAT,
                L"LowCloudDepth"
            } );
            skyCloudLayerResource = builder.CreateTexture( {
                static_cast<uint32_t>(cloudResolution.x),
                static_cast<uint32_t>(cloudResolution.y),
                DXGI_FORMAT_R16G16B16A16_FLOAT,
                L"SkyLowCloudLayer"
            } );

            pass.m_executeCallback = [this, backBufferHandle, lowCloudLayerResource, lowCloudDepthResource, skyCloudLayerResource]( const RenderGraph& graph ) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Generate Low Clouds" );

                auto* backBuffer = graph.GetPhysicalTexture( backBufferHandle );
                auto* lowCloudLayer = graph.GetPhysicalTexture( lowCloudLayerResource );
                auto* lowCloudDepth = graph.GetPhysicalTexture( lowCloudDepthResource );
                auto* skyCloudLayer = graph.GetPhysicalTexture( skyCloudLayerResource );
                auto* depthBuffer = GetDepthBuffer();
                if ( !PfxRenderer
                    || !backBuffer || !backBuffer->GetShaderResView().Get()
                    || !lowCloudLayer || !lowCloudLayer->GetRenderTargetView().Get()
                    || !lowCloudDepth || !lowCloudDepth->GetRenderTargetView().Get()
                    || !skyCloudLayer || !skyCloudLayer->GetRenderTargetView().Get()
                    || !depthBuffer || !depthBuffer->GetShaderResView().Get() ) {
                    return;
                }

                PfxRenderer->RenderLowCloudLayer(
                    lowCloudLayer->GetRenderTargetView().Get(),
                    lowCloudDepth->GetRenderTargetView().Get(),
                    skyCloudLayer->GetRenderTargetView().Get(),
                    backBuffer->GetShaderResView().Get(),
                    depthBuffer->GetShaderResView().Get() );

                GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
            };
        } );
    }
    const bool renderRainExclusionMask = rendererState.RendererSettings.GetEffectiveRain()
        && Engine::GAPI->GetSceneWetness() > 1e-6f && isOutdoor;
    const bool renderWaterMask =
        renderRainExclusionMask
        || rendererState.RendererSettings.EnableDoF;
    // Skip the expensive full-screen WetGroundSSR raymarching and backbuffer copy when both
    // rain puddles and wet surface reflections are disabled (e.g. Simple mode);
    // basic rain sheen remains handled cheaply in the lighting passes.
    const bool renderWetGroundPass = renderRainExclusionMask
        && (rendererState.RendererSettings.GetEffectiveRainPuddles()
            || rendererState.RendererSettings.GetEffectiveWetReflections());
    RGResourceHandle waterMaskResource = RG_INVALID_HANDLE;
    if ( renderWaterMask ) {
        const auto maskSize = GetResolution();
        if ( !RainExclusionMaskBuffer
            || RainExclusionMaskBuffer->GetSizeX() != maskSize.x
            || RainExclusionMaskBuffer->GetSizeY() != maskSize.y ) {
            RainExclusionMaskBuffer = std::make_unique<RenderToTextureBuffer>(
                GetDevice().Get(), maskSize.x, maskSize.y, DXGI_FORMAT_R8_UNORM,
                nullptr, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 1, 1,
                D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE );
            SetDebugName( RainExclusionMaskBuffer->GetTexture().Get(), "Rain Exclusion Mask" );
        }
        waterMaskResource = graph.ImportResource( L"RainExclusionMask", RainExclusionMaskBuffer.get() );
    }
    const auto waterCoverageSize = GetResolution();
    if ( !WaterCoverageBuffer
        || WaterCoverageBuffer->GetSizeX() != waterCoverageSize.x
        || WaterCoverageBuffer->GetSizeY() != waterCoverageSize.y ) {
        WaterCoverageBuffer = std::make_unique<RenderToTextureBuffer>(
            GetDevice().Get(), waterCoverageSize.x, waterCoverageSize.y, DXGI_FORMAT_R8_UNORM,
            nullptr, DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, 1, 1,
            D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE );
        SetDebugName( WaterCoverageBuffer->GetTexture().Get(), "Water Coverage" );
    }
    const RGResourceHandle waterCoverageResource = graph.ImportResource(
        L"WaterCoverage", WaterCoverageBuffer.get() );
    const bool fsr3ActiveForReactiveMask = fsr3UpscalingActive;
    // Keep waterfall particles out of the compressed scene color path for
    // both HDR modes. HDR frames combine the overlay before luminance/bloom;
    // non-HDR frames combine it at the final native output.
    const bool useWaterfallOverlay = rendererState.RendererSettings.CompressBackBuffer
        && GetBackBufferFormat() == DXGI_FORMAT_R11G11B10_FLOAT;

    // Run Water Z-Prepass before GodRays Compute so volumetric light shafts stop at the water
    // surface instead of raymarching through underwater seabed shadows and depth edges.
    graph.AddPass( RG_PASS_NAME("Water ZPrepass"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( waterCoverageResource );
        pass.m_executeCallback = [this, waterCoverageResource](const RenderGraph& graph) {
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
            ID3D11RenderTargetView* waterCoverageRTV = nullptr;
            if ( auto* waterCoverage = graph.GetPhysicalTexture( waterCoverageResource ) ) {
                waterCoverageRTV = waterCoverage->GetRenderTargetView().Get();
                if ( waterCoverageRTV ) {
                    const float clearCoverage[4] = {};
                    GetContext()->ClearRenderTargetView( waterCoverageRTV, clearCoverage );
                }
            }
            PrepareWaterZPrepass( waterCoverageRTV );
        };
    });

    if ( compositionGodRays && compositionActive ) {
        // Compute GodRays before DrawWaterSurfaces::Refraction so TX_Scene pre-composition can
        // include sky light shafts in water reflections while DepthBuffer already holds water depth.
        graph.AddPass( RG_PASS_NAME("GodRays Compute"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Read( waterCoverageResource );

            pass.m_executeCallback = [this, backBufferHandle, &compositionGodRaysSRV](const RenderGraph& graph) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw GodRays (Compute)" );

                Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> srv;
                GetContext()->PSSetShaderResources( 5, 1, srv.GetAddressOf() );

                auto backbufferResource = graph.GetPhysicalTexture(backBufferHandle);
                const auto godRayMode = Engine::GAPI->GetRendererState().RendererSettings.GodRayMode;
                if ( godRayMode == GothicRendererSettings::E_GodRayMode::GODRAYS_HIGH ) {
                    PfxRenderer->RenderCombinedGodRaysToTexture(
                        backbufferResource->GetShaderResView().Get(),
                        GetDepthBuffer()->GetShaderResView().Get(),
                        nullptr,
                        &compositionGodRaysSRV );
                } else if ( godRayMode == GothicRendererSettings::E_GodRayMode::GODRAYS_LOW ) {
                    PfxRenderer->RenderGodRaysToTexture(
                        backbufferResource->GetShaderResView().Get(),
                        GetDepthBuffer()->GetShaderResView().Get(),
                        nullptr,
                        &compositionGodRaysSRV );
                }
                GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
            };
        });
    }

    graph.AddPass( RG_PASS_NAME("DrawWaterSurfaces"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Read( backBufferHandle );
        builder.Read( specularResource );
        builder.Read( waterCoverageResource );
        builder.Write( backBufferHandle );
        if ( renderWaterMask ) {
            builder.Write( waterMaskResource );
        }
        if ( fsr3ActiveForReactiveMask ) {
            builder.Read( reactiveMaskResource );
            builder.Write( reactiveMaskResource );
        }
        if ( compositionLowClouds ) {
            builder.Read( skyCloudLayerResource );
        }

        pass.m_executeCallback = [this, renderWaterMask, waterMaskResource, waterCoverageResource, specularResource, fsr3ActiveForReactiveMask, reactiveMaskResource, compositionLowClouds, skyCloudLayerResource, &compositionGodRaysSRV](const RenderGraph& graph) {
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
            ID3D11RenderTargetView* waterMaskRTV = nullptr;
            if ( renderWaterMask ) {
                auto* waterMask = graph.GetPhysicalTexture( waterMaskResource );
                const float clearMask[4] = {};
                GetContext()->ClearRenderTargetView( waterMask->GetRenderTargetView().Get(), clearMask );
                waterMaskRTV = waterMask->GetRenderTargetView().Get();
            }
            ID3D11RenderTargetView* fsr3ReactiveMaskRTV = nullptr;
            if ( fsr3ActiveForReactiveMask ) {
                auto* fsr3Mask = graph.GetPhysicalTexture( reactiveMaskResource );
                fsr3ReactiveMaskRTV = fsr3Mask ? fsr3Mask->GetRenderTargetView().Get() : nullptr;
            }
            ID3D11ShaderResourceView* lowCloudLayerSRV = nullptr;
            if ( compositionLowClouds ) {
                auto* skyCloudLayer = graph.GetPhysicalTexture( skyCloudLayerResource );
                lowCloudLayerSRV = skyCloudLayer && skyCloudLayer->GetShaderResView().Get() ? skyCloudLayer->GetShaderResView().Get() : nullptr;
            }
            ID3D11RenderTargetView* waterCoverageRTV = nullptr;
            if ( auto* waterCoverage = graph.GetPhysicalTexture( waterCoverageResource ) ) {
                waterCoverageRTV = waterCoverage->GetRenderTargetView().Get();
            }
            auto* materialClassTexture = graph.GetPhysicalTexture( specularResource );
            ID3D11ShaderResourceView* materialClassSRV = materialClassTexture
                ? materialClassTexture->GetShaderResView().Get() : nullptr;
            DrawWaterSurfaces(
                waterMaskRTV,
                fsr3ReactiveMaskRTV,
                lowCloudLayerSRV,
                waterCoverageRTV,
                materialClassSRV,
                compositionGodRaysSRV );
        };
    });

    if ( renderWetGroundPass ) {
      graph.AddPass( RG_PASS_NAME("Wet Ground SSR"), [&]( RGBuilder& builder, RenderPass& pass )
      {
          builder.Read( normalsResource );
          builder.Read( waterMaskResource );
          builder.Read( specularResource );
          builder.Read( backBufferHandle );
          builder.Write( backBufferHandle );
          if ( fsr3ActiveForReactiveMask ) {
              builder.Read( reactiveMaskResource );
              builder.Write( reactiveMaskResource );
          }
          pass.m_executeCallback = [this, backBufferHandle, normalsResource, waterMaskResource, specularResource, fsr3ActiveForReactiveMask, reactiveMaskResource](const RenderGraph& graph)
          {
              TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Wet Ground SSR" );
              auto* backBuffer = graph.GetPhysicalTexture( backBufferHandle );
              auto* normals = graph.GetPhysicalTexture( normalsResource );
              auto* waterMask = graph.GetPhysicalTexture( waterMaskResource );
              auto* specular = graph.GetPhysicalTexture( specularResource );
              auto tempBuffer = PfxRenderer->GetTempBuffer();
              if ( !backBuffer || !normals || !waterMask || !specular || !tempBuffer )
              {
                  return;
              }
              GetContext()->CopyResource( tempBuffer->GetTexture().Get(), backBuffer->GetTexture().Get() );
              ID3D11RenderTargetView* fsr3ReactiveMaskRTV = nullptr;
              if ( fsr3ActiveForReactiveMask ) {
                  auto* fsr3Mask = graph.GetPhysicalTexture( reactiveMaskResource );
                  fsr3ReactiveMaskRTV = fsr3Mask ? fsr3Mask->GetRenderTargetView().Get() : nullptr;
              }
              PfxRenderer->RenderWetGroundSSR(
                  backBuffer->GetRenderTargetView().Get(),
                  tempBuffer->GetShaderResView().Get(),
                  GetDepthBufferCopy()->GetShaderResView().Get(),
                  normals->GetShaderResView().Get(),
                  waterMask->GetShaderResView().Get(),
                  specular->GetShaderResView().Get(),
                  fsr3ReactiveMaskRTV
              );
          };
      });
    }

    graph.AddPass( RG_PASS_NAME("Draw FrameTransparencyMeshes"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Read( backBufferHandle );
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw FrameTransparencyMeshes" );

            SetDefaultStates();
            // Setup renderstates
            Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
            Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
            DrawMeshInfoListAlphablended( FrameTransparencyMeshes );
        };
    });

    if ( rendererState.RendererSettings.DrawG1ForestPortals ) {
        graph.AddPass( RG_PASS_NAME("Draw ForestPortals"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this](const RenderGraph&) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw ForestPortals" );

                SetDefaultStates();
                // Setup renderstates
                Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
                Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
                DrawMeshInfoListAlphablended( FrameTransparencyMeshesPortal );
            };
        });
    }

    graph.AddPass( RG_PASS_NAME("Draw ghosts"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Read( backBufferHandle );
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Ghosts" );

            D3D11ENGINE_RENDER_STAGE oldStage = RenderingStage;
            SetRenderingStage( DES_GHOST );
            Engine::GAPI->DrawTransparencyVobs();
            SetRenderingStage( oldStage );
            Engine::GAPI->DrawSkeletalVN();

            // Post-processing uses the full viewport.
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
        };
    });

    if (rendererState.RendererSettings.DrawFog &&
                Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() ==
                zBSP_MODE_OUTDOOR && !compositionActive) {
        // Use the standalone pass when composition is unavailable.
        graph.AddPass( RG_PASS_NAME("Draw Heightfog"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this](const RenderGraph&) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Heightfog" );
                PfxRenderer->RenderHeightfog();
            };
        });
    }

    const bool renderPrecipitationParticles = rendererState.RendererSettings.GetEffectiveRain()
        && isOutdoor
        && Engine::GAPI->GetRainFXWeight() > 0.005f;
    const bool renderRainAfterUpscaling = fsr3ActiveForReactiveMask
        && renderPrecipitationParticles;

    graph.AddPass( RG_PASS_NAME("Reset RenderTargets"), [&]( RGBuilder& builder, RenderPass& pass )
    {
        builder.Write( backBufferHandle );
        pass.m_executeCallback = [this, backBufferHandle](const RenderGraph& graph) {
            auto backBuffer = graph.GetPhysicalTexture(backBufferHandle);
            GetContext()->OMSetRenderTargets( 1, backBuffer->GetRenderTargetView().GetAddressOf(),
                DepthStencilBuffer->GetDepthStencilView().Get() );

            // Set viewport for gothics rendering
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
        };
    });

    if (rendererState.RendererSettings.DrawParticleEffects) {
        graph.AddPass( RG_PASS_NAME("Draw ParticleFX #2"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );
            if ( fsr3ActiveForReactiveMask ) {
                builder.Read( reactiveMaskResource );
                builder.Write( reactiveMaskResource );
            }

            pass.m_executeCallback = [this, fsr3ActiveForReactiveMask, reactiveMaskResource](const RenderGraph& graph) {
                zCCamera* camera = zCCamera::GetCamera();
                if ( !camera ) {
                    return;
                }
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw ParticleFX #2" );

                // Draw unlit decals
                // TODO: Only get them once!
                std::vector<zCVob*> decals;
                camera->Activate();
                // Camera->Activate breaks viewport
                SetViewport( ViewportInfo( 0, 0, GetResolution() ) );

                Engine::GAPI->GetVisibleDecalList( decals );

                auto reactiveMask = fsr3ActiveForReactiveMask ? graph.GetPhysicalTexture( reactiveMaskResource ) : nullptr;
                ID3D11RenderTargetView* reactiveMaskRTV = (reactiveMask && reactiveMask->GetRenderTargetView())
                    ? reactiveMask->GetRenderTargetView().Get() : nullptr;

                // Draw stuff like candle-flames
                DrawDecalList( decals, false, reactiveMaskRTV );
                DrawMQuadMarks();
            };
        });
    }

    if ( compositionLowClouds ) {
        graph.AddPass( RG_PASS_NAME("PostFX Low Clouds"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Read( lowCloudLayerResource );
            builder.Read( lowCloudDepthResource );
            builder.Read( skyCloudLayerResource );
            builder.Read( waterCoverageResource );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this, backBufferHandle, lowCloudLayerResource, lowCloudDepthResource, skyCloudLayerResource, waterCoverageResource](const RenderGraph& graph) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::PostFX Low Clouds" );

                auto* backBuffer = graph.GetPhysicalTexture(backBufferHandle);
                auto* lowCloudLayer = graph.GetPhysicalTexture(lowCloudLayerResource);
                auto* lowCloudDepth = graph.GetPhysicalTexture(lowCloudDepthResource);
                auto* skyCloudLayer = graph.GetPhysicalTexture(skyCloudLayerResource);
                auto* waterCoverage = graph.GetPhysicalTexture(waterCoverageResource);
                if ( !PfxRenderer ) {
                    return;
                }
                auto tempBuffer = PfxRenderer->GetTempBuffer();
                if ( !backBuffer || !backBuffer->GetTexture().Get() || !backBuffer->GetShaderResView().Get()
                    || !lowCloudLayer || !lowCloudLayer->GetShaderResView().Get()
                    || !lowCloudDepth || !lowCloudDepth->GetShaderResView().Get()
                    || !skyCloudLayer || !skyCloudLayer->GetShaderResView().Get()
                    || !tempBuffer || !tempBuffer->GetTexture().Get() || !tempBuffer->GetRenderTargetView().Get() || !tempBuffer->GetShaderResView().Get() ) {
                    return;
                }

                GetContext()->CopyResource( tempBuffer->GetTexture().Get(), backBuffer->GetTexture().Get() );

                PfxRenderer->CompositeLowClouds(
                    backBuffer->GetRenderTargetView().Get(),
                    tempBuffer->GetShaderResView().Get(),
                    lowCloudLayer->GetShaderResView().Get(),
                    lowCloudDepth->GetShaderResView().Get(),
                    GetDepthBuffer()->GetShaderResView().Get(),
                    skyCloudLayer->GetShaderResView().Get(),
                    waterCoverage ? waterCoverage->GetShaderResView().Get() : nullptr );

                GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
            };
        });
    }

    // PostFX Composition pass merges the enabled atmospheric effects in one full-screen blit.
    if ( compositionActive ) {
        graph.AddPass( RG_PASS_NAME("PostFX Composition"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );
            if ( fsr3UpscalingActive ) {
                builder.Read( transparencyAndCompositionMaskResource );
                builder.Write( transparencyAndCompositionMaskResource );
                builder.Read( reactiveMaskResource );
                builder.Write( reactiveMaskResource );
            }

            pass.m_executeCallback = [this, backBufferHandle, compositionNeedsDepth,
                                      compositionHeightFog, fsr3UpscalingActive,
                                      transparencyAndCompositionMaskResource, reactiveMaskResource,
                                      &compositionGodRaysSRV](const RenderGraph& graph) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::PostFX Composition" );

                auto backBuffer = graph.GetPhysicalTexture(backBufferHandle);

                // Gather SRVs for composition (main pass blends in-place with zero tempBuffer copy)
                ID3D11ShaderResourceView* depthSRV = compositionNeedsDepth ? GetDepthBuffer()->GetShaderResView().Get() : nullptr;
                ID3D11RenderTargetView* transparencyAndCompositionMaskRTV = nullptr;
                ID3D11RenderTargetView* reactiveMaskRTV = nullptr;
                if ( fsr3UpscalingActive ) {
                    auto* transparencyAndCompositionMask = graph.GetPhysicalTexture( transparencyAndCompositionMaskResource );
                    auto* reactiveMask = graph.GetPhysicalTexture( reactiveMaskResource );
                    transparencyAndCompositionMaskRTV = transparencyAndCompositionMask
                        ? transparencyAndCompositionMask->GetRenderTargetView().Get() : nullptr;
                    reactiveMaskRTV = reactiveMask ? reactiveMask->GetRenderTargetView().Get() : nullptr;
                }

                PfxRenderer->RenderPostFXComposition(
                    backBuffer->GetRenderTargetView().Get(),
                    nullptr,
                    compositionGodRaysSRV,
                    depthSRV,
                    compositionHeightFog,
                    transparencyAndCompositionMaskRTV,
                    reactiveMaskRTV );

                GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
            };
        });
    }
    if ( rendererState.RendererSettings.EnableDoF ) {
        graph.AddPass( RG_PASS_NAME("Draw DepthOfField"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Read( waterMaskResource );
            builder.Read( specularResource );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this, backBufferHandle, waterMaskResource, specularResource](const RenderGraph& graph) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw DepthOfField" );
                auto backbufferResource = graph.GetPhysicalTexture( backBufferHandle );
                auto waterMaskTexture = graph.GetPhysicalTexture( waterMaskResource );
                auto specularTexture = graph.GetPhysicalTexture( specularResource );

                if ( !PfxRenderer
                    || !backbufferResource
                    || !backbufferResource->GetShaderResView().Get()
                    || !waterMaskTexture
                    || !waterMaskTexture->GetShaderResView().Get()
                    || !specularTexture
                    || !specularTexture->GetShaderResView().Get() ) {
                    return;
                }

                if ( backbufferResource->GetRenderTargetView() ) {
                    GetContext()->OMSetRenderTargets( 1, backbufferResource->GetRenderTargetView().GetAddressOf(), nullptr );
                }

                PfxRenderer->RenderDepthOfField(
                    backbufferResource->GetShaderResView().Get(),
                    waterMaskTexture->GetShaderResView().Get(),
                    specularTexture->GetShaderResView().Get() );
            };
        } );
    }

    const bool isDialogActive = Engine::GAPI && !Engine::GAPI->DialogFinished();
    if ( rendererState.RendererSettings.GetEffectiveMotionBlur() && !isDialogActive ) {
        graph.AddPass( RG_PASS_NAME("Draw MotionBlur"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this, backBufferHandle](const RenderGraph& graph) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw MotionBlur" );
                auto backbufferResource = graph.GetPhysicalTexture( backBufferHandle );
                auto tempBuffer = PfxRenderer ? PfxRenderer->GetTempBuffer() : nullptr;

                if ( !PfxRenderer
                    || !backbufferResource
                    || !backbufferResource->GetTexture().Get()
                    || !backbufferResource->GetShaderResView().Get()
                    || !backbufferResource->GetRenderTargetView().Get()
                    || !GetDepthBufferCopy()
                    || !GetDepthBufferCopy()->GetShaderResView().Get()
                    || !tempBuffer
                    || !tempBuffer->GetTexture().Get()
                    || !tempBuffer->GetShaderResView().Get() ) {
                    return;
                }

                // Explicitly unbind OM render targets and PS SRVs to prevent CopyResource pipeline hazards
                ID3D11RenderTargetView* nullRTV[1] = { nullptr };
                ID3D11ShaderResourceView* nullSRVs[4] = { nullptr, nullptr, nullptr, nullptr };
                GetContext()->OMSetRenderTargets( 1, nullRTV, nullptr );
                GetContext()->PSSetShaderResources( 0, 4, nullSRVs );

                GetContext()->CopyResource( tempBuffer->GetTexture().Get(), backbufferResource->GetTexture().Get() );

                PfxRenderer->RenderMotionBlur(
                    backbufferResource->GetRenderTargetView().Get(),
                    tempBuffer->GetShaderResView().Get(),
                    GetDepthBufferCopy()->GetShaderResView().Get()
                );

            };
        } );
    } else if ( PfxRenderer ) {
        PfxRenderer->ResetMotionBlurHistory();
    }

    // Unconditionally restore primary backbuffer and depth buffer for downstream scene-space passes
    // (Rain/Snow, ParticlesSimple, PolyStrips, Window Glass) regardless of whether Motion Blur was executed,
    // disabled via settings, skipped during dialog, or aborted due to missing buffers.
    graph.AddPass( RG_PASS_NAME("Restore PostFX RenderTargets"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this, backBufferHandle](const RenderGraph& graph) {
            auto backbufferResource = graph.GetPhysicalTexture( backBufferHandle );
            if ( backbufferResource && backbufferResource->GetRenderTargetView() && DepthStencilBuffer && DepthStencilBuffer->GetDepthStencilView() ) {
                GetContext()->OMSetRenderTargets( 1, backbufferResource->GetRenderTargetView().GetAddressOf(), DepthStencilBuffer->GetDepthStencilView().Get() );
            }
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
        };
    } );

    if ( renderPrecipitationParticles && !renderRainAfterUpscaling ) {
        if ( FeatureLevel10Compatibility || Engine::GAPI->GetRendererState().RendererSettings.DrawRainThroughTransformFeedback ) {
            graph.AddPass( RG_PASS_NAME("Draw Rain"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );
                if ( renderRainExclusionMask ) {
                    builder.Read( waterMaskResource );
                }
                if ( fsr3ActiveForReactiveMask ) {
                    builder.Read( reactiveMaskResource );
                    builder.Write( reactiveMaskResource );
                }

                pass.m_executeCallback = [this, backBufferHandle, fsr3ActiveForReactiveMask, reactiveMaskResource, renderRainExclusionMask, waterMaskResource](const RenderGraph& graph) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Rain" );
                    if ( fsr3ActiveForReactiveMask ) {
                        auto* backBuffer = graph.GetPhysicalTexture( backBufferHandle );
                        auto* fsr3Mask = graph.GetPhysicalTexture( reactiveMaskResource );
                        ID3D11RenderTargetView* rtvs[2] = {
                            backBuffer ? backBuffer->GetRenderTargetView().Get() : nullptr,
                            fsr3Mask ? fsr3Mask->GetRenderTargetView().Get() : nullptr
                        };
                        GetContext()->OMSetRenderTargets( 2, rtvs, DepthStencilBuffer->GetDepthStencilView().Get() );
                    }
                    ID3D11ShaderResourceView* rainExclusionSRV = nullptr;
                    if ( renderRainExclusionMask ) {
                        auto* rainExclusionMask = graph.GetPhysicalTexture( waterMaskResource );
                        rainExclusionSRV = rainExclusionMask ? rainExclusionMask->GetShaderResView().Get() : nullptr;
                        GetContext()->PSSetShaderResources( 2, 1, &rainExclusionSRV );
                    }
                    Effects->DrawRain( false, rainExclusionSRV != nullptr );
                    ID3D11ShaderResourceView* nullRainExclusion = nullptr;
                    GetContext()->PSSetShaderResources( 2, 1, &nullRainExclusion );
                };
            });
        } else {
            graph.AddPass( RG_PASS_NAME("Draw Rain CS"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );
                if ( renderRainExclusionMask ) {
                    builder.Read( waterMaskResource );
                }
                if ( fsr3ActiveForReactiveMask ) {
                    builder.Read( reactiveMaskResource );
                    builder.Write( reactiveMaskResource );
                }

                pass.m_executeCallback = [this, backBufferHandle, fsr3ActiveForReactiveMask, reactiveMaskResource, renderRainExclusionMask, waterMaskResource](const RenderGraph& graph) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Rain (CS)" );
                    if ( fsr3ActiveForReactiveMask ) {
                        auto* backBuffer = graph.GetPhysicalTexture( backBufferHandle );
                        auto* fsr3Mask = graph.GetPhysicalTexture( reactiveMaskResource );
                        ID3D11RenderTargetView* rtvs[2] = {
                            backBuffer ? backBuffer->GetRenderTargetView().Get() : nullptr,
                            fsr3Mask ? fsr3Mask->GetRenderTargetView().Get() : nullptr
                        };
                        GetContext()->OMSetRenderTargets( 2, rtvs, DepthStencilBuffer->GetDepthStencilView().Get() );
                    }
                    ID3D11ShaderResourceView* rainExclusionSRV = nullptr;
                    if ( renderRainExclusionMask ) {
                        auto* rainExclusionMask = graph.GetPhysicalTexture( waterMaskResource );
                        rainExclusionSRV = rainExclusionMask ? rainExclusionMask->GetShaderResView().Get() : nullptr;
                        GetContext()->PSSetShaderResources( 2, 1, &rainExclusionSRV );
                    }
                    Effects->DrawRain_CS( false, rainExclusionSRV != nullptr );
                    ID3D11ShaderResourceView* nullRainExclusion = nullptr;
                    GetContext()->PSSetShaderResources( 2, 1, &nullRainExclusion );
                };
            });
        }
    }

    RGResourceHandle waterfallParticleColorHandle = RG_INVALID_HANDLE;
    graph.AddPass( RG_PASS_NAME("Draw ParticlesSimple"), [&]( RGBuilder& builder, RenderPass& pass ) {
        auto size = GetResolution();

        auto particleColorHandle = builder.CreateTexture( { static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), DXGI_FORMAT_ENGINE_DEFAULT, L"PfxColor" } );
        auto particleDistortionHandle = builder.CreateTexture({ static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), DXGI_FORMAT_R8G8B8A8_SNORM, L"PfxDistortion" });
        if ( useWaterfallOverlay ) {
            waterfallParticleColorHandle = builder.CreateTexture( { static_cast<uint32_t>(size.x), static_cast<uint32_t>(size.y), DXGI_FORMAT_R16G16B16A16_FLOAT, L"PfxWaterfallColor" } );
        }

        builder.Write( particleColorHandle );
        builder.Write( particleDistortionHandle );
        if ( useWaterfallOverlay ) {
            builder.Write( waterfallParticleColorHandle );
        }
        builder.Read( particleColorHandle );
        builder.Read( particleDistortionHandle );
        builder.Write( backBufferHandle );
        if ( fsr3ActiveForReactiveMask ) {
            builder.Read( reactiveMaskResource );
            builder.Write( reactiveMaskResource );
        }

        pass.m_executeCallback = [particleColorHandle, particleDistortionHandle, waterfallParticleColorHandle, fsr3ActiveForReactiveMask, reactiveMaskResource, useWaterfallOverlay](const RenderGraph& graph) {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw ParticlesSimple" );

            Engine::GAPI->ResetRenderStates();
            Engine::GAPI->DrawParticlesSimple(
                graph.GetPhysicalTexture( particleColorHandle ),
                graph.GetPhysicalTexture( particleDistortionHandle ),
                fsr3ActiveForReactiveMask ? graph.GetPhysicalTexture( reactiveMaskResource ) : nullptr,
                useWaterfallOverlay ? graph.GetPhysicalTexture( waterfallParticleColorHandle ) : nullptr );
        };
    });

#if (defined BUILD_GOTHIC_2_6_fix || defined BUILD_GOTHIC_1_08k)

    graph.AddPass( RG_PASS_NAME("Draw PolyStrips"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this, backBufferHandle](const RenderGraph& graph) {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw PolyStrips" );

            auto backbufferResource = graph.GetPhysicalTexture( backBufferHandle );
            if ( backbufferResource && backbufferResource->GetRenderTargetView() && DepthStencilBuffer && DepthStencilBuffer->GetDepthStencilView() ) {
                GetContext()->OMSetRenderTargets( 1, backbufferResource->GetRenderTargetView().GetAddressOf(), DepthStencilBuffer->GetDepthStencilView().Get() );
            }

            // Calc weapon/effect trail mesh data
            Engine::GAPI->CalcPolyStripMeshes();
            // Calc lightning flashes mesh data
            Engine::GAPI->CalcFlashMeshes();
            // Draw those
            // For some reasons the viewport gets messed up, so set it again
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
            DrawPolyStrips();
        };
    } );

#endif

    // Window glass is the final scene-space transparency layer. At this point
    // sky, world/VOB geometry, every decal class, water, rain, ghosts, particles
    // and poly strips are already present, so none of them can bypass the pane's
    // authored alpha. Keep HDR/AA after it so the glass still participates in
    // the normal final image processing.
    graph.AddPass( RG_PASS_NAME("Draw Window Glass"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&)-> void {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Window Glass" );
            DrawWindowAlphaMeshes();
        };
   });

    // Draw debug lines
    graph.AddPass( RG_PASS_NAME("Draw Debug Lines"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw Debug Lines" );
            LineRenderer->Flush();
            LineRenderer->FlushScreenSpace();
        };
    } );

    // Draw debug lines
    graph.AddPass( RG_PASS_NAME("PostFX Viewport"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            // Set viewport for gothics rendering
            SetViewport( ViewportInfo( 0, 0, GetResolution() ) );
        };
    } );

    // Run underwater post-FX when submerged OR inside the tight band around the instantaneous
    // ocean wave height so piers/ship decks/deep water incur zero extra split-view overhead.
    float frameWaterSurfaceY = 0.0f;
    bool runUnderwaterPass = Engine::GAPI->GetWaterSurfaceHeightAtCamera( frameWaterSurfaceY );
    if ( !runUnderwaterPass && !FeatureLevel10Compatibility && Ocean && Ocean->Ready()
        && Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveWaterAnimation() ) {
        if ( const ShoreField* shoreField = Engine::GAPI->GetShoreField() ) {
            const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
            if ( shoreField->SampleSurfaceHeight( camPos.x, camPos.z ) > -1.0e8f
                && camPos.y < frameWaterSurfaceY + kOceanWaterlineBandMargin ) {
                runUnderwaterPass = true;
            }
        }
    }
    if ( runUnderwaterPass ) {
        graph.AddPass( RG_PASS_NAME("Draw UnderwaterFX"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Write( backBufferHandle );

            pass.m_executeCallback = [this](const RenderGraph&) {
                TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Draw UnderwaterFX" );
                DrawUnderwaterEffects();
            };
        } );
    }

    // Composite waterfall particles directly onto the pre-tonemap HDR scene so they participate in
    // upscaling and HDR tonemapping without allocating an extra full-res copy buffer.
    if ( useWaterfallOverlay ) {
        graph.AddPass( RG_PASS_NAME("Composite Waterfall HDR Overlay"), [&]( RGBuilder& builder, RenderPass& pass ) {
            builder.Read( backBufferHandle );
            builder.Write( backBufferHandle );
            builder.Read( waterfallParticleColorHandle );

            pass.m_executeCallback = [this, backBufferHandle, waterfallParticleColorHandle]( const RenderGraph& graph ) {
                if ( !Engine::GAPI->HasFrameWaterfallParticles() ) {
                    return;
                }
                auto* scene = graph.GetPhysicalTexture( backBufferHandle );
                auto* waterfall = graph.GetPhysicalTexture( waterfallParticleColorHandle );
                if ( !scene || !scene->GetRenderTargetView() || !waterfall || !waterfall->GetShaderResView() ) {
                    return;
                }
                PfxRenderer->CompositeWaterfallOverlay(
                    waterfall->GetShaderResView().Get(),
                    scene->GetRenderTargetView().Get(),
                    GetResolution() );
            };
        } );
    }

    graph.AddPass( RG_PASS_NAME("Reset Viewport"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

            PresentPending = true;
        };
    } );

    graph.AddPass( RG_PASS_NAME("Prepare finalize frame"), [&]( RGBuilder& builder, RenderPass& pass ) {
        builder.Write( backBufferHandle );

        pass.m_executeCallback = [this](const RenderGraph&) {
            // Clear here to get a working depthbuffer but no interferences with world
            // geometry for gothic UI-Rendering
            GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), nullptr );

            // Store the current depth state to the copy buffer before clear
            CopyDepthStencil();
        };
    } );

    const bool needsUpscaledHDRBuffer = !FeatureLevel10Compatibility
        && ( rendererState.RendererSettings.ResolutionScalePercent != 100
            || ( rendererState.RendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3
                && rendererState.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3 ) );
    if ( needsUpscaledHDRBuffer ) {
        EnsureUpscaledHDRBuffer();
    }

    // Upscaling writes the native-resolution linear HDR scene into UpscaledHDRBuffer BEFORE tonemapping.
    const bool isUpscaling = UpscaledHDRBuffer && u.AddUpscalingPass( graph,
        *this,
        UpscaledHDRBuffer->GetRenderTargetView().Get(),
        backBufferHandle,
        DepthStencilBufferCopy->GetShaderResView().Get(),
        velocityBufferHandle,
        reactiveMaskResource,
        transparencyAndCompositionMaskResource );

    // Post-upscale display resolution composition: Scale (if non-FSR scaled) -> HDR Tonemap -> Sharpen.
    {
        const bool scaled = rendererState.RendererSettings.ResolutionScalePercent != 100;
        const bool sceneIsUpscaled = ( isUpscaling || scaled ) && UpscaledHDRBuffer;
        auto sceneHDRAt = [this, sceneIsUpscaled]() -> RenderToTextureBuffer* {
            return sceneIsUpscaled ? UpscaledHDRBuffer.get() : HDRBackBuffer.get();
        };

        if ( !isUpscaling && scaled && UpscaledHDRBuffer ) {
            graph.AddPass( RG_PASS_NAME("Scale into HDR buffer"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );

                pass.m_executeCallback = [this, backBufferHandle](const RenderGraph& graph) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Scale into HDR buffer" );
                    auto backbufferTex = graph.GetPhysicalTexture( backBufferHandle );
                    GetContext()->PSSetSamplers( 0, 1, LinearSamplerState.GetAddressOf() );
                    PfxRenderer->CopyTextureToRTV( backbufferTex->GetShaderResView(), UpscaledHDRBuffer->GetRenderTargetView(), GetBackbufferResolution() );
                };
            } );
        }

        bool willSharpen = !isUpscaling
            && rendererState.RendererSettings.SharpeningMode
            && rendererState.RendererSettings.SharpenFactor > 0.0f
            && ( rendererState.RendererSettings.SharpeningMode == GothicRendererSettings::SHARPEN_SIMPLE
                || ( rendererState.RendererSettings.SharpeningMode == GothicRendererSettings::SHARPEN_CAS
                    && !FeatureLevel10Compatibility ) );
        auto sharpenSrc = std::make_shared<TextureHandle>(
            willSharpen ? GetPfxRenderer()->GetBackbufferTempBuffer() : TextureHandle{} );
        if ( willSharpen && !*sharpenSrc ) {
            willSharpen = false;
        }
        RenderToTextureBuffer* ldrTarget = willSharpen ? sharpenSrc->get() : Backbuffer.get();

        if ( rendererState.RendererSettings.EnableHDR ) {
            graph.AddPass( RG_PASS_NAME("Render HDR"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );

                pass.m_executeCallback = [this, sceneHDRAt, ldrTarget, sharpenSrc](const RenderGraph&) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Render HDR" );
                    RenderToTextureBuffer* sceneHDR = sceneHDRAt();
                    if ( !ldrTarget || !ldrTarget->GetRenderTargetView() || !sceneHDR || !sceneHDR->GetShaderResView() ) {
                        return;
                    }
                    PfxRenderer->RenderHDR(
                        ldrTarget->GetRenderTargetView().Get(),
                        sceneHDR->GetShaderResView().Get(),
                        GetBackbufferResolution() );
                };
            } );
        } else {
            graph.AddPass( RG_PASS_NAME("Copy into native-size backbuffer"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );

                pass.m_executeCallback = [this, sceneHDRAt, ldrTarget, sharpenSrc](const RenderGraph&) {
                    SetDefaultStates();
                    RenderToTextureBuffer* sceneHDR = sceneHDRAt();
                    if ( !ldrTarget || !ldrTarget->GetRenderTargetView() || !sceneHDR || !sceneHDR->GetShaderResView() ) {
                        return;
                    }
                    PfxRenderer->CopyTextureToRTV( sceneHDR->GetShaderResView(), ldrTarget->GetRenderTargetView(), GetBackbufferResolution() );
                };
            } );
        }

        if ( !FeatureLevel10Compatibility
            && rendererState.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_SMAA ) {
            // Run SMAA on the post-tonemap LDR target in display resolution before sharpening.
            graph.AddPass( RG_PASS_NAME("Render SMAA"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );

                pass.m_executeCallback = [this, ldrTarget, sharpenSrc](const RenderGraph&) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Render SMAA" );
                    if ( !ldrTarget || !ldrTarget->GetShaderResView() || !ldrTarget->GetRenderTargetView() ) {
                        return;
                    }
                    PfxRenderer->RenderSMAA(
                        ldrTarget->GetShaderResView().Get(),
                        ldrTarget->GetRenderTargetView().Get(),
                        GetDepthBuffer() ? GetDepthBuffer()->GetShaderResView().Get() : nullptr );
                    GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );
                };
            } );
        }

        if ( willSharpen ) {
            graph.AddPass( RG_PASS_NAME("Sharpen"), [&]( RGBuilder& builder, RenderPass& pass ) {
                builder.Read( backBufferHandle );
                builder.Write( backBufferHandle );

                pass.m_executeCallback = [this, &rendererState, ldrTarget, sharpenSrc](const RenderGraph&) {
                    TracyD3D11ZoneCGX( "D3D11GraphicsEngine::Sharpen" );
                    GetContext()->PSSetSamplers( 0, 1, LinearSamplerState.GetAddressOf() );

                    switch ( rendererState.RendererSettings.SharpeningMode ) {
                    case GothicRendererSettings::SHARPEN_SIMPLE:
                        {
                            auto _ = RecordGraphicsEvent( GE_NAME( "ApplySimpleSharpen" ) );
                            PfxRenderer->RenderSimpleSharpen( ldrTarget->GetShaderResView(), GetBackbufferResolution(), Backbuffer.get(), GetBackbufferResolution() );
                        }
                        break;

                    case GothicRendererSettings::SHARPEN_CAS:
                        {
                            auto _ = RecordGraphicsEvent( GE_NAME( "ApplyCAS" ) );
                            PfxRenderer->RenderCAS( ldrTarget->GetShaderResView(), GetBackbufferResolution(), Backbuffer->GetRenderTargetView(), GetBackbufferResolution() );
                        }
                        break;
                    }
                };
            } );
        }
        graph.Compile();
        graph.Execute();

        // Thin rain streaks can disappear before temporal upscaling. Under
        // FSR3, rasterize them once at output resolution after upscaling and
        // reject occluded pixels against the copied internal scene depth.
        if ( renderRainAfterUpscaling ) {
            SetViewport( ViewportInfo( 0, 0, GetBackbufferResolution() ) );
            GetContext()->OMSetRenderTargets( 1, Backbuffer->GetRenderTargetView().GetAddressOf(), nullptr );
            DepthStencilBufferCopy->BindToPixelShader( GetContext().Get(), 1 );
            ID3D11ShaderResourceView* rainExclusionSRV = nullptr;
            if ( renderRainExclusionMask ) {
                auto* rainExclusionMask = graph.GetPhysicalTexture( waterMaskResource );
                rainExclusionSRV = rainExclusionMask ? rainExclusionMask->GetShaderResView().Get() : nullptr;
                GetContext()->PSSetShaderResources( 2, 1, &rainExclusionSRV );
            }
            if ( FeatureLevel10Compatibility || rendererState.RendererSettings.DrawRainThroughTransformFeedback ) {
                Effects->DrawRain( true, rainExclusionSRV != nullptr );
            } else {
                Effects->DrawRain_CS( true, rainExclusionSRV != nullptr );
            }
            ID3D11ShaderResourceView* nullRainInputs[2] = {};
            GetContext()->PSSetShaderResources( 1, 2, nullRainInputs );
        }

        GetContext()->ClearDepthStencilView( DepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );
        GetContext()->ClearDepthStencilView( m_SwapchainDepthStencilBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 0, 0 );
        SetDefaultStates();

        // Temporal AA/FSR3 jitter belongs to world rendering only. Gothic's HUD
        // and 3D inventory are drawn after upscaling at output resolution and
        // must use an unjittered projection to avoid subpixel shimmer.
        // Restore the exact projection supplied by Gothic. Temporal jitter
        // belongs to world rendering only.
        rendererState.TransformState.TransformProj = uiProjection;
        rendererState.TransformState.TransformProjUnjittered = uiProjection;

        // Below this, we assume UI/HUD rendering
        rendererState.RendererInfo.RenderStage = STAGE_DRAW_HUD;

        SetViewport( ViewportInfo( 0, 0, GetBackbufferResolution() ) );
        UpdateZEngineViewport();

        GetContext()->OMSetRenderTargets( 1, Backbuffer->GetRenderTargetView().GetAddressOf(), nullptr );
    }

    // UI sprites use counter-clockwise winding.
    SetDefaultStates();
    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rendererState.RasterizerState.SetDirty();
    UpdateRenderStates();
    GetContext()->PSSetSamplers( 0, 1, ClampSamplerState.GetAddressOf() );

    // Save screenshot if wanted
    if ( SaveScreenshotNextFrame ) {
        SaveScreenshot();
        SaveScreenshotNextFrame = false;
    }

    // Reset Render States for HUD
    Engine::GAPI->ResetRenderStates();
    return XR_SUCCESS;
}

void D3D11GraphicsEngine::SetupVS_ExMeshDrawCall() {
    UpdateRenderStates();

    if ( ActiveVS ) {
        ActiveVS->Apply();
    }
    if ( ActivePS ) {
        ActivePS->Apply();
    }

    D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
}

void D3D11GraphicsEngine::SetupVS_ExConstantBuffer() {
    auto& view = Engine::GAPI->GetRendererState().TransformState.TransformView;
    auto& proj = Engine::GAPI->GetProjectionMatrix();

    VS_ExConstantBuffer_PerFrame cb;
    cb.View = view;
    XMStoreFloat4x4( &cb.InvView, XMMatrixInverse( nullptr, XMLoadFloat4x4( &view ) ) );
    cb.Projection = proj;
    XMStoreFloat4x4( &cb.ViewProj, XMMatrixMultiply( XMLoadFloat4x4( &proj ), XMLoadFloat4x4( &view ) ) );
    cb.PrevViewProj = m_PrevViewProjMatrix;

    if ( TemporalState ) {
        cb.UnjitteredViewProj = TemporalState->GetUnjitteredViewProj();
    } else {
        cb.UnjitteredViewProj = cb.ViewProj;
    }

    ActiveVS->GetBuffer(0).Update(&cb).Bind();
}

void D3D11GraphicsEngine::SetupVS_ExPerInstanceConstantBuffer() {
    auto world = Engine::GAPI->GetRendererState().TransformState.TransformWorld;

    VS_ExConstantBuffer_PerInstance cb = {};
    cb.World = world;
    cb.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );

    ActiveVS->GetBuffer(1).Update(&cb).Bind();
}

bool SectionRenderlistSortCmp( std::pair<float, WorldMeshSectionInfo*>& a,
    std::pair<float, WorldMeshSectionInfo*>& b ) {
    return a.first < b.first;
}

// Sets the color space for the swap chain in order to handle HDR output.
void D3D11GraphicsEngine::UpdateColorSpace_SwapChain()
{
    Microsoft::WRL::ComPtr<IDXGISwapChain3> SwapChain3;
    if ( FAILED( SwapChain.As( &SwapChain3 ) ) ) {
        return;
    }

    bool isDisplayHDR10 = false;
    DXGI_COLOR_SPACE_TYPE colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G22_NONE_P709;
    if ( m_HDR ) {
        Microsoft::WRL::ComPtr<IDXGIOutput> output;
        if ( SUCCEEDED( SwapChain3->GetContainingOutput( output.GetAddressOf() ) ) ) {
            Microsoft::WRL::ComPtr<IDXGIOutput6> output6;
            if ( SUCCEEDED( output.As( &output6 ) ) ) {
                DXGI_OUTPUT_DESC1 desc;
                output6->GetDesc1( &desc );
                if ( desc.ColorSpace == DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 ) {
                    // Display output is HDR10.
                    isDisplayHDR10 = true;
                }
            }
        }
    }

    if ( isDisplayHDR10 ) {
        switch ( GetBackBufferFormat() ) {
        case DXGI_FORMAT_R11G11B10_FLOAT: //origial DXGI_FORMAT_R10G10B10A2_UNORM
            // The application creates the HDR10 signal.
            colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020;
            break;

        case DXGI_FORMAT_R16G16B16A16_FLOAT:
            // The system creates the HDR10 signal; application uses linear values.
            colorSpace = DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
            break;

        default:
            break;
        }
    }

    UINT colorSpaceSupport = 0;
    if ( SUCCEEDED( SwapChain3->CheckColorSpaceSupport( colorSpace, &colorSpaceSupport ) )
        && (colorSpaceSupport & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) ) {
        SwapChain3->SetColorSpace1( colorSpace );
        LogInfo() << "Using HDR Monitor ColorSpace";
    }
}

/** Draws a list of mesh infos */
XRESULT D3D11GraphicsEngine::DrawMeshInfoListAlphablended( const std::vector<std::pair<MeshKey, MeshInfo*>>& list ) {
    if ( list.empty() ) {
        return XR_SUCCESS;
    }

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );
    Engine::GAPI->ResetWorldTransform();

    SetActivePixelShader( PShaderID::PS_Diffuse );
    SetActiveVertexShader( VShaderID::VS_Ex );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    // Set constant buffer
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    GSky* sky = Engine::GAPI->GetSky();
    ActivePS->GetBuffer( "Atmosphere" )
        .Update( &sky->GetAtmosphereCB() )
        .Bind();

    const XMMATRIX identityMatrix = XMMatrixIdentity();
    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, identityMatrix );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &cbInstance, sizeof( cbInstance ) ).Bind();

    InfiniteRangeConstantBuffer->BindToPixelShader( 3 );

    // Bind wrapped mesh vertex buffers
    DrawVertexBufferIndexedUINT(
        Engine::GAPI->GetWrappedWorldMesh()->MeshVertexBuffer,
        Engine::GAPI->GetWrappedWorldMesh()->MeshIndexBuffer, 0, 0 );

    int lastAlphaFunc = 0;

    // Draw the list
    void* lastTex = nullptr;
    void* lastMat = nullptr;
    for ( auto const& [meshKey, meshInfo] : list ) {
            zCTexture* texture = meshKey.Material->GetAniTexture();
            if ( !texture ) {
                texture = meshKey.Material->GetTexture();
            }
        if ( texture ) {
            PsSimpleFFdata ffdata = { };
            ffdata.textureFactor = ComputeTransparencyTextureFactor( meshKey.Material );

            float transparentWorldMeshDaylightFactor = 1.0f;
            float transparentWorldMeshRainFactor = 0.0f;
            if ( Engine::GAPI ) {
                if ( GSky* sky = Engine::GAPI->GetSky() ) {
                    const auto& atmosphere = sky->GetAtmosphereCB();
                    const float sunHeight = atmosphere.AC_LightPos.y;
                    const float linearDaylightFactor = std::clamp( (sunHeight + 0.08f) / 0.20f, 0.0f, 1.0f );
                    transparentWorldMeshDaylightFactor = linearDaylightFactor * linearDaylightFactor * (3.0f - 2.0f * linearDaylightFactor);
                    transparentWorldMeshRainFactor = std::clamp( atmosphere.AC_SceneWettness, 0.0f, 1.0f );
                }
            }

            const float transparentWorldMeshDayBrightnessMax = std::lerp( 1.00f, 0.50f, transparentWorldMeshRainFactor );
                const float transparentWorldMeshBrightness = std::lerp( 0.10f, transparentWorldMeshDayBrightnessMax, transparentWorldMeshDaylightFactor );
                const float transparentWorldMeshAlpha = std::lerp( 0.50f, 1.00f, transparentWorldMeshDaylightFactor );
                ffdata.textureFactor.x *= transparentWorldMeshBrightness;
                ffdata.textureFactor.y *= transparentWorldMeshBrightness;
                ffdata.textureFactor.z *= transparentWorldMeshBrightness;
                ffdata.textureFactor.w *= transparentWorldMeshAlpha;
            if ( !texture || texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                // Draw what? black? :)
                continue;
            }

            MyDirectDrawSurface7* surface = texture->GetSurface();
            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
            if ( !surface || !engineTex ) {
                continue;
            }
            ID3D11ShaderResourceView* srv[4];
            // Get diffuse and normalmap
            srv[0] = engineTex->GetShaderResourceView().Get();
                srv[1] = GetMaterialNormalmapSRV( surface, meshKey.Info );
                srv[2] = surface->GetFxMap() ? surface->GetFxMap()->GetShaderResourceView().Get() : nullptr;
                srv[3] = GetParallaxDisplacementSRV( surface, meshKey.Info );
                int alphaFunc = meshKey.Material->GetAlphaFunc();

            if ( alphaFunc == 0 ) {
                alphaFunc = zColor( meshKey.Material->GetColor() ).bgra.alpha < 255
                    ? zMAT_ALPHA_FUNC_BLEND
                    : zMAT_ALPHA_FUNC_MAT_DEFAULT;
            }

            if (lastTex != texture) {
                GetContext()->PSSetShaderResources( 0, 3, srv );
                GetContext()->PSSetShaderResources( 13, 1, &srv[3] );
                lastTex = texture;
            }

            if (lastMat != meshKey.Material) {
                const MaterialInfo::EMaterialType shaderMaterialType = meshKey.Info->MaterialType;
                BindShaderForTexture( texture, false, alphaFunc, shaderMaterialType, true );
                if ( alphaFunc == zMAT_ALPHA_FUNC_BLEND || alphaFunc == zMAT_ALPHA_FUNC_ADD ) {
                    SetActivePixelShader( PShaderID::PS_Simple_FF );
                    ActivePS->Apply();
                }
                lastMat = meshKey.Material;
            }

            // Check for alphablending on world mesh
            if ( lastAlphaFunc != alphaFunc ) {
                switch ( alphaFunc ) {
                case zMAT_ALPHA_FUNC_BLEND:
                case zMAT_ALPHA_FUNC_BLEND_TEST:
                    Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
                    break;

                case zMAT_ALPHA_FUNC_ADD:
                    Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
                    break;

                case zMAT_ALPHA_FUNC_MUL:
                    Engine::GAPI->GetRendererState().BlendState.SetModulateBlending();
                    break;

                case zMAT_ALPHA_FUNC_MUL2:
                    Engine::GAPI->GetRendererState().BlendState.SetModulate2Blending();
                    break;

                default:
                    auto _wtf = 1;
                    break;
                    // continue;
                }

                Engine::GAPI->GetRendererState().BlendState.SetDirty();

                Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
                Engine::GAPI->GetRendererState().DepthState.SetDirty();

                UpdateRenderStates();
                lastAlphaFunc = alphaFunc;
            }

            ActivePS->GetBuffer( "cbFFData" )
                .Update( &ffdata )
                .Bind();

            // Draw the section-part
            DrawVertexBufferIndexedUINT( nullptr, nullptr, meshInfo->Indices.size(),
                meshInfo->BaseIndexLocation );

        }
    }

    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();
    Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = false;
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    UpdateRenderStates();
    // Draw again, but only to depthbuffer this time to make them work with
    // fogging
    for ( auto const& [meshKey, meshInfo] : list ) {
        if ( meshKey.Material->GetAniTexture() != nullptr && meshKey.Info->MaterialType != MaterialInfo::MT_Portal ) {
            // Draw the section-part
            DrawVertexBufferIndexedUINT( nullptr, nullptr, meshInfo->Indices.size(),
                meshInfo->BaseIndexLocation );
        }
    }
    Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = true;
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    UpdateRenderStates();

    return XR_SUCCESS;
}


XRESULT D3D11GraphicsEngine::DrawWorldMesh( bool noTextures ) {
    if ( !Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh )
        return XR_SUCCESS;

    ZoneScopedN( "DrawWorldMesh" );
    auto _scopeDrawWorldMesh = RecordGraphicsEvent( GE_NAME( "DrawWorldMesh" ) );

    const bool isZPrepass = RenderingStage == DES_Z_PRE_PASS;
    if ( isZPrepass ) {
        noTextures = true;
    }

    // Resolve visible window cutouts before drawing the world.
    SetDefaultStates();
    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );
    Engine::GAPI->ResetWorldTransform();
    const unsigned int windowCutoutCount = UpdateAndBindWindowCutouts();

    SetActivePixelShader( PShaderID::PS_Diffuse );
    SetActiveVertexShader( VShaderID::VS_Ex );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    // Bind reflection-cube to slot 4
    GetContext()->PSSetShaderResources( 4, 1, ReflectionCube.GetAddressOf() );

    // Set constant buffer
    const XMMATRIX identityMatrix = XMMatrixIdentity();
    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, identityMatrix );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" )
        .Update( &cbInstance, sizeof( cbInstance ) )
        .Bind();

    auto updatePSBuffers = [this] {
        ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
            .Update( &Engine::GAPI->GetRendererState().GraphicsState )
            .Bind();

        GSky* sky = Engine::GAPI->GetSky();
        ActivePS->GetBuffer( "Atmosphere" )
            .Update( &sky->GetAtmosphereCB() )
            .Bind();

        ActivePS->BindBuffer( "DIST_Distance", InfiniteRangeConstantBuffer.get() );

        PsSimpleFFdata ffdata = { };
        ffdata.textureFactor = float4( 1.0f, 1.0f, 1.0f, 1.0f );
        ActivePS->GetBuffer( "cbFFData" )
            .Update( &ffdata )
            .Bind();
    };
    updatePSBuffers();
    if ( !m_FrameGeometryCache.worldMeshBuilt ) {
        Frustum mainFrustum = Frustum::AlwaysContainingFrustum();
        if ( oCGame* game = oCGame::GetGame() ) {
            if ( zCCamera* cam = reinterpret_cast<zCCamera*>(game->_zCSession_camera) ) {
                const auto& camView = cam->trafoView;
                const auto& camProj = cam->trafoProjection;
                mainFrustum.BuildPerspective(
                    XMMatrixTranspose( XMLoadFloat4x4( &camView ) ),
                    XMLoadFloat4x4( &camProj ) );
            }
        }

        if ( !Engine::GAPI->CollectVisibleMeshRanges( mainFrustum, true, m_FrameGeometryCache.visibleMeshRanges, true ) ) {
            Engine::GAPI->CollectVisibleSections( m_FrameGeometryCache.visibleSections, nullptr, true );
            for ( WorldMeshSectionInfo* section : m_FrameGeometryCache.visibleSections ) {
                if ( !section ) continue;
                for ( const auto& worldMesh : section->WorldMeshes ) {
                    if ( !worldMesh.second ) continue;
                    MeshDrawRange r;
                    r.Mesh = worldMesh.second;
                    r.Key = worldMesh.first;
                    r.IndexOffset = 0;
                    r.IndexCount = static_cast<uint32_t>(worldMesh.second->Indices.size());
                    m_FrameGeometryCache.visibleMeshRanges.push_back( r );
                }
            }
        }
        m_FrameGeometryCache.worldMeshBuilt = true;
    }
    const auto& visibleMeshRanges = m_FrameGeometryCache.visibleMeshRanges;

    MeshInfo* meshInfo = Engine::GAPI->GetWrappedWorldMesh();
    if ( meshInfo && meshInfo->MeshIndexBuffer ) {
        D3D11PipelineStateCache::SetIndexBuffer( GetContext().Get(), meshInfo->MeshIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );
    }

    struct WorldMeshKey {
        zCTexture* Texture;
        zCMaterial* Material;
        MaterialInfo* Info;
        int AlphaLevel; // 0 = opaque, 1 = alpha test, 2 = alpha texture
        float DistanceSq;
        //zCLightmap* Lightmap;
    };

    struct TransparencyWorldMeshEntry {
        std::pair<MeshKey, MeshInfo*> Mesh;
        float DistanceSq;
    };

    static std::vector<std::pair<WorldMeshKey, MeshDrawRange>> meshList;
    meshList.clear();
    if ( meshList.capacity() == 0 ) meshList.reserve( 4096 );

    std::vector<TransparencyWorldMeshEntry> transparencyMeshes;
    std::vector<TransparencyWorldMeshEntry> portalTransparencyMeshes;

    D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    {
        ZoneScopedN( "DrawWorldMesh::BuildMeshList" );
        auto _scopeBuildMeshList = RecordGraphicsEvent( GE_NAME( "DrawWorldMesh::BuildMeshList" ) );
        const XMVECTOR cameraPosition = Engine::GAPI->GetCameraPositionXM();

        static std::unordered_set<WorldMeshInfo*> handledWholeMeshes;
        handledWholeMeshes.clear();

        for ( const MeshDrawRange& range : visibleMeshRanges ) {
            if ( !range.Key.Material || !range.Mesh ) continue;

            zCTexture* aniTex = range.Key.Material->GetAniTexture();
            if ( !aniTex ) {
                aniTex = range.Key.Material->GetTexture();
            }
            if ( !aniTex ) continue;

            const float distanceSq = ComputeWorldMeshDistanceSqFromCamera( nullptr, range.Mesh, cameraPosition );
            const std::pair<MeshKey, MeshInfo*> transparencyMesh = { range.Key, range.Mesh };

            if ( range.Key.Info->MaterialType == MaterialInfo::MT_Water ) {
                if ( !isZPrepass && handledWholeMeshes.insert( range.Mesh ).second ) {
                    FrameWaterSurfaces[aniTex].push_back( range.Mesh );
                }
                continue;
            }

            if ( aniTex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                continue;
            }

            if ( range.Key.Info->MaterialType == MaterialInfo::MT_Portal ) {
                if ( !isZPrepass && handledWholeMeshes.insert( range.Mesh ).second ) {
                    portalTransparencyMeshes.push_back( { transparencyMesh, distanceSq } );
                }
                continue;
            }
            if ( (range.Key.Material->GetAlphaFunc() > zMAT_ALPHA_FUNC_NONE &&
                range.Key.Material->GetAlphaFunc() != zMAT_ALPHA_FUNC_TEST) ) {
                if ( !isZPrepass && handledWholeMeshes.insert( range.Mesh ).second ) {
                    transparencyMeshes.push_back( { transparencyMesh, distanceSq } );
                }
                continue;
            } else {
                int alphaLevel = 0;
                if ( range.Key.Texture && range.Key.Texture->HasAlphaChannel() ) {
                    alphaLevel = 2;
                } else if ( range.Key.Material && range.Key.Material->HasAlphaTest() ) {
                    alphaLevel = 1;
                }

                WorldMeshKey key = {
                    aniTex,
                    range.Key.Material,
                    range.Key.Info,
                    alphaLevel,
                    distanceSq,
                };

                meshList.emplace_back( key, range );
            }
        }

        auto sortAndAppendTransparencyMeshes = []( std::vector<TransparencyWorldMeshEntry>& source,
            std::vector<std::pair<MeshKey, MeshInfo*>>& destination ) {
            if ( source.empty() ) {
                return;
            }

            std::sort( source.begin(), source.end(),
                []( const TransparencyWorldMeshEntry& a, const TransparencyWorldMeshEntry& b ) {
                    if ( a.DistanceSq > b.DistanceSq )
                        return true;
                    if ( a.DistanceSq < b.DistanceSq )
                        return false;
                    if ( a.Mesh.first.Material != b.Mesh.first.Material )
                        return a.Mesh.first.Material < b.Mesh.first.Material;
                    if ( a.Mesh.first.Texture != b.Mesh.first.Texture )
                        return a.Mesh.first.Texture < b.Mesh.first.Texture;
                    if ( a.Mesh.first.Info != b.Mesh.first.Info )
                        return a.Mesh.first.Info < b.Mesh.first.Info;

                    const unsigned int aBaseIndex = a.Mesh.second ? a.Mesh.second->BaseIndexLocation : 0u;
                    const unsigned int bBaseIndex = b.Mesh.second ? b.Mesh.second->BaseIndexLocation : 0u;
                    return aBaseIndex < bBaseIndex;
                } );

            destination.reserve( destination.size() + source.size() );
            for ( auto& entry : source ) {
                destination.emplace_back( std::move( entry.Mesh ) );
            }
        };

        sortAndAppendTransparencyMeshes( transparencyMeshes, FrameTransparencyMeshes );
        sortAndAppendTransparencyMeshes( portalTransparencyMeshes, FrameTransparencyMeshesPortal );
    }
    constexpr float closeDistanceSq = 10000.0f * 10000.0f;
    auto CompareMesh = [closeDistanceSq]( const std::pair<WorldMeshKey, MeshDrawRange>& a, const std::pair<WorldMeshKey, MeshDrawRange>& b ) -> bool {
        if ( a.first.AlphaLevel != b.first.AlphaLevel )
            return a.first.AlphaLevel < b.first.AlphaLevel;

        const bool aIsClose = a.first.DistanceSq <= closeDistanceSq;
        const bool bIsClose = b.first.DistanceSq <= closeDistanceSq;
        if ( aIsClose != bIsClose )
            return aIsClose;

        if ( aIsClose ) {
            if ( a.first.DistanceSq != b.first.DistanceSq )
                return a.first.DistanceSq < b.first.DistanceSq;
        }

        if ( a.first.Texture != b.first.Texture )
            return a.first.Texture < b.first.Texture;

        if ( a.first.DistanceSq != b.first.DistanceSq )
            return a.first.DistanceSq < b.first.DistanceSq;

        const unsigned int aStart = a.second.Mesh->BaseIndexLocation + a.second.IndexOffset;
        const unsigned int bStart = b.second.Mesh->BaseIndexLocation + b.second.IndexOffset;
        return aStart < bStart;
    };
    std::sort( meshList.begin(), meshList.end(), CompareMesh );

    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool hasWorldDepthPrepass = rendererSettings.GetEffectiveDoZPrepass()
        && rendererSettings.RendererMode == GothicRendererSettings::RM_Deferred;
    const bool runDepthPrepass = hasWorldDepthPrepass || isZPrepass;

    if ( runDepthPrepass ) {
        ZoneScopedN( "DrawWorldMesh::DepthPrepass" );
        auto _scopeDepthPrepass = RecordGraphicsEvent( GE_NAME( "DrawWorldMesh::DepthPrepass" ) );

        auto isAlphaPrepassMesh = []( const std::pair<WorldMeshKey, MeshDrawRange>& mesh ) {
            zCTexture* texture = mesh.first.Texture;
            return (texture && texture->HasAlphaChannel())
                || (mesh.first.Material && mesh.first.Material->HasAlphaTest());
        };
        auto isSkippedPrepassMesh = []( const std::pair<WorldMeshKey, MeshDrawRange>& mesh ) {
            const auto alphaFunc = mesh.first.Material->GetAlphaFunc();
            const auto isBlend = alphaFunc > zRND_ALPHA_FUNC_NONE && alphaFunc != zRND_ALPHA_FUNC_TEST;
            return isBlend || zColor( mesh.first.Material->GetColor() ).bgra.alpha < 255
                || mesh.first.Info->MaterialType == MaterialInfo::MT_Water;
        };

        const bool usePositionStream = (windowCutoutCount == 0) && meshInfo && meshInfo->MeshPositionBuffer != nullptr;
        if ( windowCutoutCount > 0 ) {
            SetActivePixelShader( PShaderID::PS_WindowCutoutDepth );
            ActivePS->Apply();
            updatePSBuffers();
        } else {
            D3D11PipelineStateCache::SetPixelShader( GetContext().Get(), nullptr );
        }

        if ( usePositionStream ) {
            SetActiveVertexShader( VShaderID::VS_ExDepth );
            ActiveVS->Apply();
            UINT vbOffset = 0;
            UINT posStride = sizeof( float3 );
            GetContext()->IASetVertexBuffers( 0, 1, meshInfo->MeshPositionBuffer->GetVertexBuffer().GetAddressOf(), &posStride, &vbOffset );
        } else if ( meshInfo && meshInfo->MeshVertexBuffer ) {
            UINT vbOffset = 0;
            UINT vbStride = sizeof( ExVertexStruct );
            GetContext()->IASetVertexBuffers( 0, 1, meshInfo->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &vbStride, &vbOffset );
        }

        static std::vector<D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS> opaqueDepthArgs;
        opaqueDepthArgs.clear();
        for ( const auto& mesh : meshList ) {
            if ( !mesh.first.Texture || !mesh.second.Mesh || isSkippedPrepassMesh( mesh ) || isAlphaPrepassMesh( mesh ) )
                continue;

            D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS args = {};
            args.IndexCountPerInstance = static_cast<UINT>( mesh.second.IndexCount );
            args.InstanceCount = 1;
            args.StartIndexLocation = mesh.second.Mesh->BaseIndexLocation + mesh.second.IndexOffset;
            if ( args.IndexCountPerInstance > 0 ) {
                opaqueDepthArgs.push_back( args );
                Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles += args.IndexCountPerInstance / 3;
            }
        }

        if ( !opaqueDepthArgs.empty() ) {
            std::sort( opaqueDepthArgs.begin(), opaqueDepthArgs.end(),
                []( const D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS& a, const D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS& b ) {
                    return a.StartIndexLocation < b.StartIndexLocation;
                } );
            size_t writeIdx = 0;
            for ( size_t readIdx = 1; readIdx < opaqueDepthArgs.size(); ++readIdx ) {
                auto& tail = opaqueDepthArgs[writeIdx];
                const auto& cur = opaqueDepthArgs[readIdx];
                if ( tail.StartIndexLocation + tail.IndexCountPerInstance == cur.StartIndexLocation ) {
                    tail.IndexCountPerInstance += cur.IndexCountPerInstance;
                } else {
                    opaqueDepthArgs[++writeIdx] = cur;
                }
            }
            opaqueDepthArgs.resize( writeIdx + 1 );

            const bool useMdi = !FeatureLevel10Compatibility
                && rendererSettings.DebugSettings.FeatureSet.UseMDI
                && DrawMultiIndexedInstancedIndirect != nullptr
                && DrawMultiIndexedInstancedIndirect != Stub_DrawMultiIndexedInstancedIndirect;
            FrameIndirectAllocation depthIndirectAlloc = {};
            if ( useMdi ) {
                depthIndirectAlloc = AcquireFrameIndirectAllocation(
                    m_MainWorldIndirectPool,
                    opaqueDepthArgs.data(),
                    static_cast<unsigned int>( opaqueDepthArgs.size() * sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS ) ),
                    "MainWorldZPrepassIndirect" );
            }
            if ( depthIndirectAlloc.Buffer ) {
                DrawMultiIndexedInstancedIndirect(
                    Context.Get(),
                    static_cast<unsigned int>( opaqueDepthArgs.size() ),
                    depthIndirectAlloc.Buffer->GetIndirectBuffer().Get(),
                    depthIndirectAlloc.OffsetInBytes,
                    sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS ) );
            } else {
                for ( const auto& args : opaqueDepthArgs ) {
                    Context->DrawIndexed( args.IndexCountPerInstance, args.StartIndexLocation, 0 );
                }
            }
        }

        if ( usePositionStream ) {
            SetActiveVertexShader( VShaderID::VS_Ex );
            ActiveVS->Apply();
            UINT vbOffset = 0;
            UINT vbStride = sizeof( ExVertexStruct );
            GetContext()->IASetVertexBuffers( 0, 1, meshInfo->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &vbStride, &vbOffset );
        }

        for ( size_t meshIndex = 0; meshIndex < meshList.size(); ++meshIndex ) {
            const auto& mesh = meshList[meshIndex];
            zCTexture* texture = mesh.first.Texture;
            if ( !texture || isSkippedPrepassMesh( mesh ) || !isAlphaPrepassMesh( mesh ) )
                continue;

            if ( texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                continue;
            }

            MyDirectDrawSurface7* surface = texture->GetSurface();
            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
            if ( !engineTex ) {
                continue;
            }

            engineTex->BindToPixelShader( 0 );

            if ( BindShaderForTexture( mesh.first.Texture, false,
                zMAT_ALPHA_FUNC_MAT_DEFAULT ) ) {
                updatePSBuffers();
            }

            DrawVertexBufferIndexedUINT( nullptr, nullptr,
                mesh.second.IndexCount, mesh.second.Mesh->BaseIndexLocation + mesh.second.IndexOffset );
        }

        if ( isZPrepass ) {
            UnbindWindowCutouts();
            return XR_SUCCESS;
        }
    } else if ( meshInfo && meshInfo->MeshVertexBuffer ) {
        UINT vbOffset = 0;
        UINT vbStride = sizeof( ExVertexStruct );
        GetContext()->IASetVertexBuffers( 0, 1, meshInfo->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &vbStride, &vbOffset );
    }

    SetActivePixelShader( PShaderID::PS_Diffuse );
    ActivePS->Apply();

    MaterialInfo defInfo = {};
    auto materialInfoBuffer = ActivePS->GetBuffer( "MI_MaterialInfo" );
    const bool usePooledMaterialCB = CanUsePooledMaterialCB();
    ConstantBufferAllocation lastMatCbAllocation = {};
    if ( usePooledMaterialCB ) {
        lastMatCbAllocation = PerObjectMaterialInfoPooledBuffer->Allocate( GetContext().Get(), &defInfo.buffer, sizeof( defInfo.buffer ), m_SupportsConstantBufferNoOverwrite );
        PerObjectMaterialInfoPooledBuffer->BindPS( materialInfoBuffer.GetSlot(), lastMatCbAllocation );
    } else {
        BindPerObjectMaterialCB( materialInfoBuffer.GetSlot(), &defInfo.buffer, sizeof( defInfo.buffer ) );
    }

    // Now draw the actual pixels
    zCTexture* bound = nullptr;

    if ( !meshList.empty() ) {
        ZoneScopedN( "DrawWorldMesh::OpaqueSubmission" );
        auto _scopeOpaqueSubmission = RecordGraphicsEvent( GE_NAME( "DrawWorldMesh::OpaqueSubmission" ) );

        const size_t numMeshes = meshList.size();

        MaterialInfo* lastInfo = nullptr;
        bool lastSnowMatGroup = false;

        for ( size_t i = 0; i < numMeshes; i++ ) {
            auto const& mesh = meshList[i];

            if ( mesh.first.Texture != bound &&
                Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh > 1 ) {
                MyDirectDrawSurface7* surface = mesh.first.Texture ? mesh.first.Texture->GetSurface() : nullptr;
                D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                if ( !surface || !engineTex ) {
                    continue;
                }
                ID3D11ShaderResourceView* srv[4];
                MaterialInfo* info = mesh.first.Info;

                // Get diffuse and normalmap
                srv[0] = engineTex->GetShaderResourceView().Get();
                srv[1] = GetMaterialNormalmapSRV( surface, info );
                srv[2] = surface->GetFxMap()
                    ? surface->GetFxMap()->GetShaderResourceView().Get()
                    : nullptr;
                srv[3] = GetParallaxDisplacementSRV( surface, info );

                // Bind diffuse/normal/fx like 026; POM displacement uses t13.
                GetContext()->PSSetShaderResources( 0, 3, srv );
                GetContext()->PSSetShaderResources( 13, 1, &srv[3] );

                // Get the right shader for it.
                if ( BindShaderForTexture( mesh.first.Texture, false,
                    zMAT_ALPHA_FUNC_MAT_DEFAULT, MaterialInfo::MT_None, true ) ) {
                    updatePSBuffers();
                }


                const bool isSnowMatGroup = mesh.first.Material
                    && mesh.first.Material->GetMatGroup() == zMAT_GROUP_SNOW;
                if ( info && (!info->IsSame( lastInfo ) || isSnowMatGroup != lastSnowMatGroup) ) {
                    auto materialBuffer = GetEffectiveMaterialBuffer( info, surface, false, false, isSnowMatGroup );
                    if ( usePooledMaterialCB ) {
                        auto materialInfoBufferAllocation = PerObjectMaterialInfoPooledBuffer->Allocate( GetContext().Get(), &materialBuffer, sizeof( materialBuffer ), m_SupportsConstantBufferNoOverwrite );
                        if ( lastMatCbAllocation != materialInfoBufferAllocation ) {
                            PerObjectMaterialInfoPooledBuffer->BindPS( materialInfoBuffer.GetSlot(), materialInfoBufferAllocation );
                            lastMatCbAllocation = materialInfoBufferAllocation;
                        }
                    } else {
                        BindPerObjectMaterialCB( materialInfoBuffer.GetSlot(), &materialBuffer, sizeof( materialBuffer ) );
                    }
                }
                lastSnowMatGroup = isSnowMatGroup;
                lastInfo = info;
                bound = mesh.first.Texture;
            }

            if ( Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh > 2 ) {
                DrawVertexBufferIndexedUINT( nullptr, nullptr,
                    mesh.second.IndexCount, mesh.second.Mesh->BaseIndexLocation + mesh.second.IndexOffset );
            }
        }
    }

    UnbindWindowCutouts();

    return XR_SUCCESS;
}

/** Draws the given mesh infos as water */
void D3D11GraphicsEngine::DrawWaterSurfaces() {
    DrawWaterSurfaces( nullptr, nullptr, nullptr, nullptr, nullptr, nullptr );
}

void D3D11GraphicsEngine::SetupWaterVertexPipeline() {
    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );  // Update view transform

    ActivePS = nullptr;
    SetActiveVertexShader( VShaderID::VS_ExWater );
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const float totalTime = Engine::GAPI->GetTotalTime();
    WaterAnimationTimeConstantBuffer waterTimes = {};
    // M_TotalTime keeps the existing UV animation alive. Only the vertex-wave
    // clock is gated by the Advanced F11 option.
    waterTimes.M_TotalTime = totalTime;
    waterTimes.M_WaterWaveTime = rendererSettings.GetEffectiveWaterAnimation()
        ? totalTime : 0.0f;
    ActiveVS->GetBuffer( "Matrices_PerInstances" )
        .Update( &waterTimes, sizeof( waterTimes ) )
        .Bind();

    DrawVertexBufferIndexedUINT(
        Engine::GAPI->GetWrappedWorldMesh()->MeshVertexBuffer,
        Engine::GAPI->GetWrappedWorldMesh()->MeshIndexBuffer, 0, 0 );
}

namespace {
    float ComputeOceanStormBoost( GSky* sky ) {
        if ( !sky ) {
            return 0.0f;
        }
        const auto& acb = sky->GetAtmosphereCB();
        const float liquidRain = std::clamp( acb.AC_Pad12, 0.0f, 1.0f );
        const float snow = std::clamp( acb.AC_Pad13, 0.0f, 1.0f );
        const float cloud = std::clamp( (acb.AC_Pad5.x - 0.30f) / 0.60f, 0.0f, 1.0f );
        const float stormCloud = cloud * (1.0f - snow);
        return std::clamp( std::max( liquidRain, stormCloud * 0.45f ), 0.0f, 1.0f );
    }
}

bool D3D11GraphicsEngine::PrepareOceanTessellation( ConstantBufferAllocation& outAlloc, ID3D11ShaderResourceView*& outShoreSrv ) {
    outAlloc = {};
    outShoreSrv = nullptr;

    const bool isOutdoor = Engine::GAPI->GetLoadedWorldInfo()
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR;
    if ( !isOutdoor || FeatureLevel10Compatibility || !Ocean || !Ocean->Ready()
        || !ShaderManager->GetVShader( VShaderID::VS_OceanTess )
        || !ShaderManager->GetHDShader( HDShaderID::HD_OceanTess ) ) {
        return false;
    }

    const XMFLOAT4X4& view = Engine::GAPI->GetRendererState().TransformState.TransformView;
    const XMFLOAT4X4& proj = Engine::GAPI->GetProjectionMatrix();
    struct OceanTessConstants {
        XMFLOAT4X4 OT_View;
        XMFLOAT4X4 OT_ViewProj;
        float4 OT_Camera;
        float4 OT_Tile;
        float4 OT_ShoreMap;
        float4 OT_Params;
        float4 OT_WaveParams;
    } ot = {};
    ot.OT_View = view;
    XMStoreFloat4x4( &ot.OT_ViewProj, XMMatrixMultiply( XMLoadFloat4x4( &proj ), XMLoadFloat4x4( &view ) ) );
    const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
    ot.OT_Camera = float4( camPos.x, camPos.y, camPos.z, Engine::GAPI->GetTimeSeconds() );
    const auto& cascades = Ocean->Cascades();
    ot.OT_Tile = float4( cascades.c[0].length, cascades.c[1].length, cascades.c[2].length, cascades.c[3].length );
    if ( ShoreField* shoreField = Engine::GAPI->GetShoreField() ) {
        ot.OT_ShoreMap = float4( shoreField->GetMapping() );
        outShoreSrv = shoreField->GetTexture()->GetShaderResourceView().Get();
        ot.OT_Params.z = 1.0f;
    }
    ot.OT_Params.x = static_cast<float>( cascades.size );
    ot.OT_Params.y = 100.0f;
    ot.OT_Params.w = OceanFFT::GetSurface().WindDrift();

    const float stormBoost = ComputeOceanStormBoost( Engine::GAPI->GetSky() );
    ot.OT_WaveParams = float4( 1.0f, 1.0f, stormBoost, 0.0f );
    auto* cbPool = GetDynamicConstantBufferPool();
    if ( !cbPool ) {
        return false;
    }
    outAlloc = cbPool->Allocate( &ot, sizeof( ot ) );
    return outAlloc.pBuffer != nullptr;
}

void D3D11GraphicsEngine::BindOceanTessellation( const ConstantBufferAllocation& alloc, ID3D11ShaderResourceView* shoreSrv ) {
    SetActiveVertexShader( VShaderID::VS_OceanTess );
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();
    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const float totalTime = Engine::GAPI->GetTotalTime();
    WaterAnimationTimeConstantBuffer waterTimes = {};
    waterTimes.M_TotalTime = totalTime;
    waterTimes.M_WaterWaveTime = rendererSettings.GetEffectiveWaterAnimation() ? totalTime : 0.0f;
    ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &waterTimes, sizeof( waterTimes ) ).Bind();

    SetActiveHDShader( HDShaderID::HD_OceanTess );
    if ( ActiveHDS ) {
        ActiveHDS->Apply();
        ActiveHDS->BindPooledBuffer( 0, alloc );
    }
    ID3D11ShaderResourceView* dsSrvs[3] = {
        Ocean->DispSRV(),
        Ocean->DerivSRV(),
        shoreSrv
    };
    Context->DSSetShaderResources( 0, 3, dsSrvs );
    ID3D11SamplerState* dsSamplers[2] = {
        DefaultSamplerState.Get(),
        ClampSamplerState.Get()
    };
    Context->DSSetSamplers( 0, 2, dsSamplers );
    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_3_CONTROL_POINT_PATCHLIST );
}

void D3D11GraphicsEngine::UnbindOceanTessellation() {
    D3D11HDShader::Unbind();
    ID3D11ShaderResourceView* nullDsSrvs[3] = { nullptr, nullptr, nullptr };
    Context->DSSetShaderResources( 0, 3, nullDsSrvs );
    SetActiveVertexShader( VShaderID::VS_ExWater );
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();
    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
}

void D3D11GraphicsEngine::PrepareWaterZPrepass( ID3D11RenderTargetView* waterCoverageRTV ) {
    m_WaterZPrepassReady = false;
    m_WaterDrawArgs.clear();
    m_WaterBatches.clear();

    // Always capture the pre-water/seabed depth before writing water surface depth into DepthStencilBuffer.
    CopyDepthStencil();

    if ( FrameWaterSurfaces.empty() ) {
        m_WaterZPrepassReady = true;
        return;
    }

    ZoneScopedN( "DrawWaterSurfaces::ZPrepass" );
    auto _scopeWaterZPrepass = RecordGraphicsEvent( GE_NAME( "DrawWaterSurfaces::ZPrepass" ) );

    SetDefaultStates();
    SetupWaterVertexPipeline();

    {
        ZoneScopedN( "DrawWaterSurfaces::BuildBatches" );
        auto _scopeBuildBatches = RecordGraphicsEvent( GE_NAME( "DrawWaterSurfaces::BuildBatches" ) );
        for ( const auto& [texture, meshes] : FrameWaterSurfaces ) {
            WaterTextureBatch batch;
            batch.texture = texture;
            batch.argsOffset = static_cast<unsigned int>( m_WaterDrawArgs.size() );
            batch.drawCount = 0;

            for ( const auto& mesh : meshes ) {
                D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS args;
                args.IndexCountPerInstance = static_cast<UINT>( mesh->Indices.size() );
                args.InstanceCount = 1;
                args.StartIndexLocation = mesh->BaseIndexLocation;
                args.BaseVertexLocation = 0;
                args.StartInstanceLocation = 0;
                m_WaterDrawArgs.push_back( args );
                batch.drawCount++;
            }

            m_WaterBatches.push_back( batch );
        }
    }

    constexpr unsigned int argStride = sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS );
    unsigned int regularWaterDrawCount = 0;
    for ( const WaterTextureBatch& batch : m_WaterBatches ) {
        regularWaterDrawCount += batch.drawCount;
    }

    if ( !FeatureLevel10Compatibility ) {
        const size_t requiredSize = m_WaterDrawArgs.size() * argStride;
        if ( requiredSize == 0 ) {
            WaterIndirectBuffer.reset();
        } else if ( !WaterIndirectBuffer || WaterIndirectBuffer->GetSizeInBytes() < requiredSize ) {
            WaterIndirectBuffer = std::make_unique<D3D11IndirectBuffer>();
            if ( WaterIndirectBuffer->Init(
                nullptr, static_cast<unsigned int>( requiredSize ),
                D3D11IndirectBuffer::B_INDEXBUFFER, D3D11IndirectBuffer::U_DEFAULT,
                D3D11IndirectBuffer::CA_NONE ) != XR_SUCCESS
                || WaterIndirectBuffer->UpdateBufferSubresource(
                    m_WaterDrawArgs.data(), static_cast<unsigned int>( requiredSize ) ) != XR_SUCCESS ) {
                WaterIndirectBuffer.reset();
            }
        } else {
            WaterIndirectBuffer->UpdateBufferSubresource(
                m_WaterDrawArgs.data(), static_cast<unsigned int>( requiredSize ) );
        }
    }

    const bool writeWaterCoverage = waterCoverageRTV != nullptr;
    Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = writeWaterCoverage;
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();
    UpdateRenderStates();

    if ( writeWaterCoverage ) {
        GetContext()->OMSetRenderTargets( 1, &waterCoverageRTV,
            DepthStencilBuffer->GetDepthStencilView().Get() );
        SetActivePixelShader( PShaderID::PS_Water );
        if ( ActivePS ) {
            ActivePS->Apply();
            WaterMaterialInfoConstantBuffer coverageCB = {};
            // WM_CoveragePass is a runtime-only coverage-pass flag. The
            // pixel shader returns before reading scene resources.
            coverageCB.WM_CoveragePass = 1.0f;
            ActivePS->GetBuffer( "WaterMaterialInfo" ).Update( &coverageCB ).Bind();
        }
    } else {
        GetContext()->OMSetRenderTargets( 0, nullptr,
            DepthStencilBuffer->GetDepthStencilView().Get() );
        ActivePS = nullptr;
        D3D11PipelineStateCache::SetPixelShader( GetContext().Get(), nullptr );
    }

    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool isOutdoor = Engine::GAPI->GetLoadedWorldInfo()
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR;
    bool hasVisibleOcean = false;
    for ( const WaterTextureBatch& batch : m_WaterBatches ) {
        if ( IsOceanWaterTexture( batch.texture ) ) {
            hasVisibleOcean = true;
            break;
        }
    }
    if ( isOutdoor && hasVisibleOcean ) {
        if ( !Ocean ) {
            Ocean = std::make_unique<D3D11Ocean>();
        }
        Ocean->Update( *this, rendererSettings );
    }

    ConstantBufferAllocation oceanTessAlloc = {};
    ID3D11ShaderResourceView* oceanShoreSrv = nullptr;
    const bool oceanTessEnabled = PrepareOceanTessellation( oceanTessAlloc, oceanShoreSrv );

    const bool useWaterMDI = !FeatureLevel10Compatibility
        && rendererSettings.DebugSettings.FeatureSet.UseMDI
        && WaterIndirectBuffer && WaterIndirectBuffer->GetIndirectBuffer();

    if ( regularWaterDrawCount > 0 && useWaterMDI ) {
        bool tessBound = false;
        for ( const WaterTextureBatch& batch : m_WaterBatches ) {
            const bool wantTess = oceanTessEnabled && IsOceanWaterTexture( batch.texture );
            if ( wantTess != tessBound ) {
                if ( wantTess ) BindOceanTessellation( oceanTessAlloc, oceanShoreSrv );
                else UnbindOceanTessellation();
                tessBound = wantTess;
            }
            DrawMultiIndexedInstancedIndirect( Context.Get(),
                batch.drawCount,
                WaterIndirectBuffer->GetIndirectBuffer().Get(),
                batch.argsOffset * argStride, argStride );
        }
        if ( tessBound ) {
            UnbindOceanTessellation();
        }
    } else if ( regularWaterDrawCount > 0 ) {
        // FL10 fallback: direct DrawIndexed per mesh
        for ( unsigned int i = 0; i < regularWaterDrawCount; ++i ) {
            const auto& args = m_WaterDrawArgs[i];
            DrawVertexBufferIndexedUINT( nullptr, nullptr,
                args.IndexCountPerInstance, args.StartIndexLocation );
        }
    }

    Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = true;
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = true;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();
    UpdateRenderStates();

    // Unbind DSV before GodRays Compute reads DepthStencilBuffer as SRV.
    GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), nullptr );
    m_WaterZPrepassReady = true;
}

void D3D11GraphicsEngine::DrawWaterSurfaces(
    ID3D11RenderTargetView* waterMaskRTV,
    ID3D11RenderTargetView* fsr3ReactiveMaskRTV,
    ID3D11ShaderResourceView* lowCloudLayerSRV,
    ID3D11RenderTargetView* waterCoverageRTV,
    ID3D11ShaderResourceView* materialClassSRV,
    ID3D11ShaderResourceView* godRaysSRV ) {
    if ( !m_WaterZPrepassReady ) {
        PrepareWaterZPrepass( waterCoverageRTV );
    }
    m_WaterZPrepassReady = false;

    if ( FrameWaterSurfaces.empty() ) {
        return;
    }

    ZoneScopedN( "DrawWaterSurfaces" );
    auto _scopeDrawWaterSurfaces = RecordGraphicsEvent( GE_NAME( "DrawWaterSurfaces" ) );

    SetDefaultStates();

    auto tempBuffer = PfxRenderer->GetTempBuffer();

    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool isOutdoor = Engine::GAPI->GetLoadedWorldInfo()
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree
        && Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR;

    const bool oceanReady = isOutdoor && Ocean && Ocean->Ready();
    const bool compositionHeightFog = rendererSettings.DrawFog && isOutdoor;

    if ( (compositionHeightFog || godRaysSRV) && PfxRenderer && GetDepthBufferCopy() && GetDepthBufferCopy()->GetShaderResView() ) {
        // Save old rendertargets so OM state is preserved exactly like CopyTextureToRTV
        Microsoft::WRL::ComPtr<ID3D11RenderTargetView> oldRTV;
        Microsoft::WRL::ComPtr<ID3D11DepthStencilView> oldDSV;
        GetContext()->OMGetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.GetAddressOf() );

        // Pre-compose atmospheric heightfog / night veil / rain veil / light shafts directly into tempBuffer (TX_Scene)
        // using the pre-water depth copy so underwater seabed refraction fog stays accurate.
        PfxRenderer->RenderPostFXComposition(
            tempBuffer->GetRenderTargetView().Get(),
            HDRBackBuffer->GetShaderResView().Get(),
            godRaysSRV,
            GetDepthBufferCopy()->GetShaderResView().Get(),
            compositionHeightFog,
            nullptr,
            nullptr,
            true );

        ID3D11ShaderResourceView* nullSRVs[3] = { nullptr, nullptr, nullptr };
        GetContext()->PSSetShaderResources( 0, 3, nullSRVs );

        GetContext()->OMSetRenderTargets( 1, oldRTV.GetAddressOf(), oldDSV.Get() );
        SetDefaultStates();
    } else {
        // Copy backbuffer
        PfxRenderer->CopyTextureToRTV(
            HDRBackBuffer->GetShaderResView(),
            tempBuffer->GetRenderTargetView(),
            GetResolution() );
    }

    SetupWaterVertexPipeline();

    ID3D11RenderTargetView* waterTargets[3] = {
        HDRBackBuffer->GetRenderTargetView().Get(), waterMaskRTV, fsr3ReactiveMaskRTV
    };
    const UINT waterTargetCount = fsr3ReactiveMaskRTV ? 3u : ( waterMaskRTV ? 2u : 1u );
    GetContext()->OMSetRenderTargets( waterTargetCount, waterTargets,
        DepthStencilBuffer->GetDepthStencilView().Get() );

    constexpr unsigned int argStride = sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS );

    // === Refraction Pass ===
    {
        ZoneScopedN( "DrawWaterSurfaces::Refraction" );
        auto _scopeWaterRefraction = RecordGraphicsEvent( GE_NAME( "DrawWaterSurfaces::Refraction" ) );
        // Enable color writes, disable depth writes
        Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = true;
        Engine::GAPI->GetRendererState().BlendState.SetDirty();
        Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
        Engine::GAPI->GetRendererState().DepthState.SetDirty();
        UpdateRenderStates();
        GetContext()->OMSetRenderTargets( waterTargetCount, waterTargets,
            DepthStencilBuffer->GetDepthStencilView().Get() );

        // Bind pixel water shader
        SetActivePixelShader( PShaderID::PS_Water );
        if ( !ActivePS ) {
            return;
        }
        ActivePS->Apply();

        // Bind distortion texture
        DistortionTexture->BindToPixelShader( 4 );

        // Bind copied backbuffer
        GetContext()->PSSetShaderResources(
            5, 1, tempBuffer->GetShaderResView().GetAddressOf() );

        // Bind depth to the shader
        DepthStencilBufferCopy->BindToPixelShader( GetContext().Get(), 2 );
        GetContext()->PSSetShaderResources( 7, 1, &materialClassSRV );
        ID3D11ShaderResourceView* waterCoverageSRV = WaterCoverageBuffer
            ? WaterCoverageBuffer->GetShaderResView().Get() : nullptr;
        GetContext()->PSSetShaderResources( 8, 1, &waterCoverageSRV );

        auto Resolution = GetResolution();

        // Fill refraction info CB and bind it
        RefractionInfoConstantBuffer ricb = {};
        ricb.RI_Projection = Engine::GAPI->GetProjectionMatrix();
        ricb.RI_ViewportSize = float2( Resolution.x, Resolution.y );
        ricb.RI_Time = Engine::GAPI->GetTimeSeconds();
        ricb.RI_CameraPosition = float3( Engine::GAPI->GetCameraPosition() );
        ricb.RI_Pad2 = Engine::GAPI->GetRendererState().RendererSettings.FogHeight;
        UpdateRefractionViewProjection( ricb );

        ActivePS->GetBuffer( "RefractionInfo" ).Update( &ricb ).Bind();
        if ( GSky* waterSky = Engine::GAPI->GetSky() ) {
            ActivePS->GetBuffer( "Atmosphere" ).Update( &waterSky->GetAtmosphereCB() ).Bind();
        }

        WaterDisplacementConstantBuffer wdcb = {};
        FillWaterDisplacementInfo( wdcb );
        ActivePS->GetBuffer( "WaterDisplacementInfo" ).Update( &wdcb ).Bind();

        struct OceanInfoConstantBuffer {
            float4 OI_Tile;
            float OI_Drift;
            float OI_Texels;
            float OI_Ready;
            float OI_Pad;
        };
        OceanInfoConstantBuffer oicb = {};
        if ( oceanReady ) {
            const auto& cascades = Ocean->Cascades();
            oicb.OI_Tile = float4( cascades.c[0].length, cascades.c[1].length, cascades.c[2].length, cascades.c[3].length );
            oicb.OI_Drift = OceanFFT::GetSurface().WindDrift();
            oicb.OI_Texels = static_cast<float>( cascades.size );
            oicb.OI_Ready = 1.0f;
        }
        ActivePS->GetBuffer( "OceanInfo" ).Update( &oicb ).Bind();

        // Bind the simple reflection cube as a safe fallback. The water shader controls
        // its visibility: full strength when Water Effects or dynamic SSR are off,
        // and only in masked/missing SSR areas when dynamic SSR is active.
        ID3D11ShaderResourceView* reflectionCubeSrv = ReflectionCube.Get();
        GetContext()->PSSetShaderResources( 3, 1, &reflectionCubeSrv );
        GetContext()->PSSetShaderResources( 6, 1, &lowCloudLayerSRV );
        Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler1;
        Microsoft::WRL::ComPtr<ID3D11SamplerState> previousSampler2;
        GetContext()->PSGetSamplers( 1, 1, previousSampler1.GetAddressOf() );
        GetContext()->PSGetSamplers( 2, 1, previousSampler2.GetAddressOf() );
        ID3D11SamplerState* waterExtraSamplers[2] = {
            ClampSamplerState.Get(),
            CubeSamplerState.Get()
        };
        GetContext()->PSSetSamplers( 1, 2, waterExtraSamplers );

        if ( ShoreField* shoreField = Engine::GAPI->GetShoreField() ) {
            shoreField->GetTexture()->BindToPixelShader( 9 );
        } else {
            ID3D11ShaderResourceView* nullSRV = nullptr;
            GetContext()->PSSetShaderResources( 9, 1, &nullSRV );
        }

        ID3D11ShaderResourceView* oceanSRVs[2] = {
            oceanReady ? Ocean->DispSRV() : nullptr,
            oceanReady ? Ocean->DerivSRV() : nullptr
        };
        GetContext()->PSSetShaderResources( 10, 2, oceanSRVs );

        const bool useWaterMDI = !FeatureLevel10Compatibility
            && Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseMDI
            && WaterIndirectBuffer && WaterIndirectBuffer->GetIndirectBuffer();

        ConstantBufferAllocation oceanTessAlloc = {};
        ID3D11ShaderResourceView* oceanShoreSrv = nullptr;
        const bool oceanTessEnabled = PrepareOceanTessellation( oceanTessAlloc, oceanShoreSrv );

        if ( useWaterMDI ) {
            // MDI path: one MDI call per texture batch
            bool tessBound = false;
            for ( const auto& batch : m_WaterBatches ) {
                const bool wantTess = oceanTessEnabled && IsOceanWaterTexture( batch.texture );
                if ( wantTess != tessBound ) {
                    if ( wantTess ) BindOceanTessellation( oceanTessAlloc, oceanShoreSrv );
                    else UnbindOceanTessellation();
                    tessBound = wantTess;
                }

                batch.texture->CacheIn( -1 );
                batch.texture->Bind( 0 );

                WaterMaterialInfoConstantBuffer wmcb = {};
                FillWaterMaterialInfo( wmcb, batch.texture );
                ActivePS->GetBuffer( "WaterMaterialInfo" ).Update( &wmcb ).Bind();

                DrawMultiIndexedInstancedIndirect( Context.Get(),
                    batch.drawCount,
                    WaterIndirectBuffer->GetIndirectBuffer().Get(),
                    batch.argsOffset * argStride, argStride );
            }
            if ( tessBound ) {
                UnbindOceanTessellation();
            }
        } else {
            // FL10 fallback: per-texture loop with direct DrawIndexed
            for ( const auto& batch : m_WaterBatches ) {
                batch.texture->CacheIn( -1 );
                batch.texture->Bind( 0 );

                WaterMaterialInfoConstantBuffer wmcb = {};
                FillWaterMaterialInfo( wmcb, batch.texture );
                ActivePS->GetBuffer( "WaterMaterialInfo" ).Update( &wmcb ).Bind();

                for ( unsigned int i = 0; i < batch.drawCount; i++ ) {
                    const auto& args = m_WaterDrawArgs[batch.argsOffset + i];
                    DrawVertexBufferIndexedUINT( nullptr, nullptr,
                        args.IndexCountPerInstance, args.StartIndexLocation );
                }
            }
        }

        ID3D11SamplerState* restoredSamplers[2] = {
            previousSampler1.Get(),
            previousSampler2.Get()
        };
        GetContext()->PSSetSamplers( 1, 2, restoredSamplers );
    }

    GetContext()->PSSetShaderResources( 0, 12, s_nullSRVs );

    GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(),
        DepthStencilBuffer->GetDepthStencilView().Get() );
}

/** Draws everything around the given position */
void XM_CALLCONV D3D11GraphicsEngine::DrawWorldAround(
    FXMVECTOR position, float range, bool cullFront, bool indoor,
    bool noNPCs, std::list<VobInfo*>* renderedVobs,
    std::list<SkeletalVobInfo*>* renderedMobs,
    std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache,
    unsigned int casterMask ) {

    // Setup renderstates
    Engine::GAPI->GetRendererState().RasterizerState.SetDefault();
    Engine::GAPI->GetRendererState().RasterizerState.CullMode =
        cullFront ? GothicRasterizerStateInfo::CM_CULL_FRONT
        : GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.DepthClipEnable = true;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    Engine::GAPI->GetRendererState().DepthState.SetDefault();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::ECompareFunc::CF_COMPARISON_LESS_EQUAL;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    Context->PSSetShaderResources( 0, 6, s_nullSRVs );

    bool linearDepth =
        (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches &
            GSWITCH_LINEAR_DEPTH) != 0;
    if ( linearDepth ) {
        SetActivePixelShader( PShaderID::PS_LinDepth );
    }

    // Set constant buffer
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    GSky* sky = Engine::GAPI->GetSky();
    ActivePS->GetBuffer( "Atmosphere" )
        .Update( &sky->GetAtmosphereCB() )
        .Bind();

    // Init drawcalls
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    const XMMATRIX identityMatrix = XMMatrixIdentity();
    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, identityMatrix );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &cbInstance, sizeof( cbInstance ) ).Bind();

    // Update and bind buffer of PS
    PerObjectState ocb;
    ocb.OS_AmbientColor = float3( 1, 1, 1 );
    ActivePS->GetBuffer( "POS_MaterialInfo" ).Update( &ocb ).Bind();

    WhiteTexture->BindToPixelShader( 0 );
    void* lastTex = WhiteTexture.get();

    ActivePS->BindBuffer( "DIST_Distance", InfiniteRangeConstantBuffer.get() );

    UpdateRenderStates();

    float alphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    bool isOutdoor = (Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR);

    std::vector<WorldMeshSectionInfo*> drawnSections;

    auto rangeSquared = range * range;
    auto vRangeSquared = XMVectorReplicate(rangeSquared);
    auto vsBufMPI = ActiveVS->GetBuffer( "Matrices_PerInstances" );

    const bool drawWorldCasters = (casterMask & SHADOW_CASTER_WORLD) != 0;
    const bool drawVobCasters = (casterMask & SHADOW_CASTER_VOBS) != 0;
    const bool drawMobCasters = (casterMask & SHADOW_CASTER_MOBS) != 0;
    const bool drawAnimatedCasters = (casterMask & SHADOW_CASTER_ANIMATED) != 0;

    if ( drawWorldCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh ) {
        vsBufMPI.Update( &identityMatrix, sizeof( identityMatrix ) ).Bind();

        // Only use cache if we haven't already collected the vobs
        // TODO: Collect vobs in a different way than using the drawn sections!
        //		 The current solution won't use the cache at all when there are
        // no vobs near!
        if ( worldMeshCache && !worldMeshCache->empty() ) {
            for ( auto&& meshInfoByKey = worldMeshCache->begin(); meshInfoByKey != worldMeshCache->end(); ++meshInfoByKey ) {
                bool isAlpha = false;
                // Bind texture
                if ( meshInfoByKey->first.Material && meshInfoByKey->first.Material->GetTexture() ) {
                    // Check surface type

                    if ( meshInfoByKey->first.Info->MaterialType != MaterialInfo::MT_None ) {
                        continue;
                    }

                    if ( meshInfoByKey->first.Material->HasAlphaTest() || meshInfoByKey->first.Material->GetTexture()->HasAlphaChannel() ) {
                        zCTexture* tex = meshInfoByKey->first.Material->GetTexture();
                        MyDirectDrawSurface7* surface = nullptr;
                        D3D11Texture* engineTex = nullptr;
                        if ( alphaRef > 0.0f && tex && tex->CacheIn( 0.6f ) == zRES_CACHED_IN
                            && ( surface = tex->GetSurface() ) != nullptr
                            && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                            if ( lastTex != engineTex ) {
                                engineTex->BindToPixelShader( 0 );
                                lastTex = engineTex;
                            }
                            if ( !linearDepth ) {
                                SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                            }
                            ActivePS->Apply();
                            isAlpha = true;
                        } else
                            continue;  // Don't render if not loaded
                    } else {
                        if ( !linearDepth )  // Only unbind when not rendering linear depth
                        {
                            if ( lastTex != nullptr ) {
                                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                lastTex = nullptr;
                            }
                        } else {
                            if ( lastTex != WhiteTexture.get() ) {
                                WhiteTexture->BindToPixelShader( 0 );
                                lastTex = WhiteTexture.get();
                            }
                        }
                    }
                } else if ( linearDepth ) {
                    if ( lastTex != WhiteTexture.get() ) {
                        WhiteTexture->BindToPixelShader( 0 );
                        lastTex = WhiteTexture.get();
                    }
                }

                // Draw from wrapped mesh
                MeshInfo* mesh = meshInfoByKey->second;
                DrawVertexBufferIndexed( mesh->MeshVertexBuffer,
                    GetShadowAwareIndexBuffer( mesh, isAlpha ),
                    GetShadowAwareIndexCount( mesh, isAlpha ) );
            }
        } else {
            Frustum f;
            f.BuildCubemapFace( position, range, 0 );
            std::vector<WorldMeshSectionInfo*> sections = {};
            Engine::GAPI->CollectVisibleSections( sections, &f, true );
            for ( auto* section : sections ) {
                drawnSections.emplace_back( section );

                if ( Engine::GAPI->GetRendererState().RendererSettings.FastShadows ) {
                    // Draw world mesh
                    if ( section->FullStaticMesh ) {
                        Engine::GAPI->DrawMeshInfo( nullptr, section->FullStaticMesh );
                    }
                } else {
                    for ( auto&& meshInfoByKey = section->WorldMeshes.begin();
                        meshInfoByKey != section->WorldMeshes.end(); ++meshInfoByKey ) {
                        // Check surface type
                        if ( meshInfoByKey->first.Info->MaterialType != MaterialInfo::MT_None ) {
                            continue;
                        }

                        bool isAlpha = false;
                        // Bind texture
                        if ( meshInfoByKey->first.Material && meshInfoByKey->first.Material->GetTexture() ) {
                            if ( meshInfoByKey->first.Material->HasAlphaTest() || meshInfoByKey->first.Material->GetTexture()->HasAlphaChannel() ) {
                                zCTexture* tex = meshInfoByKey->first.Material->GetTexture();
                                MyDirectDrawSurface7* surface = nullptr;
                                D3D11Texture* engineTex = nullptr;
                                if ( alphaRef > 0.0f && tex && tex->CacheIn( 0.6f ) == zRES_CACHED_IN
                                    && ( surface = tex->GetSurface() ) != nullptr
                                    && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                                    if ( lastTex != engineTex ) {
                                        engineTex->BindToPixelShader( 0 );
                                        lastTex = engineTex;
                                    }
                                    if ( !linearDepth ) {
                                        SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                                    }
                                    ActivePS->Apply();
                                    isAlpha = true;
                                } else
                                    continue;  // Don't render if not loaded
                            } else {
                                if ( !linearDepth )  // Only unbind when not rendering linear depth
                                {
                                    if ( lastTex != nullptr ) {
                                        D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                        lastTex = nullptr;
                                    }
                                } else {
                                    if ( lastTex != WhiteTexture.get() ) {
                                        WhiteTexture->BindToPixelShader( 0 );
                                        lastTex = WhiteTexture.get();
                                    }
                                }
                            }
                        } else if ( linearDepth ) {
                            if ( lastTex != WhiteTexture.get() ) {
                                WhiteTexture->BindToPixelShader( 0 );
                                lastTex = WhiteTexture.get();
                            }
                        }

                        // Draw from wrapped mesh
                        MeshInfo* mesh = meshInfoByKey->second;
                        DrawVertexBufferIndexed( mesh->MeshVertexBuffer,
                            GetShadowAwareIndexBuffer( mesh, isAlpha ),
                            GetShadowAwareIndexCount( mesh, isAlpha ) );
                    }
                }
            }
        }
    }

    if ( drawVobCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawVOBs ) {
        // Draw visible vobs here
        std::list<VobInfo*> rndVob;
        // The animated pointlight pass has no static VOB cache. Submit only
        // the small maintained list of ordinary VOBs attached to NPCs.
        const bool drawPointlightAnimatedVobs =
            drawAnimatedCasters && !drawWorldCasters && !renderedVobs;
        if ( drawPointlightAnimatedVobs ) {
            CollectPointlightAnimatedVobCasters(
                position, vRangeSquared, indoor, isOutdoor, rndVob );
        } else if ( !renderedVobs || renderedVobs->empty() ) {
            for ( size_t i = 0; i < drawnSections.size(); i++ ) {
                for ( auto it : drawnSections[i]->Vobs ) {
                    if ( !it->VisualInfo ) {
                        continue;  // Seems to happen in Gothic 1
                    }

                    // Attachments follow an NPC and must only be rendered by
                    // the animated shadow pass, never into the persistent map.
                    if ( IsNpcOrAttachedVob( it->Vob ) ) {
                        continue;
                    }

                    if ( !it->Vob->GetShowVisual() ) {
                        continue;
                    }

                    // Check vob range
                    if ( XMVector3Greater(XMVector3LengthSq( position - XMLoadFloat3( &it->LastRenderPosition ) ), vRangeSquared) ) {
                        continue;
                    }

                    // Check for inside vob. Don't render inside-vobs when the light is
                    // outside and vice-versa.
                    if ( isOutdoor && it->IsIndoorVob != indoor ) {
                        continue;
                    }
                    rndVob.emplace_back( it );
                }
            }

            if ( renderedVobs )*renderedVobs = rndVob;
        }

        // At this point either renderedVobs or rndVob is filled with something
        if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }
        D3D11Texture* lastBoundTexture = nullptr;
        const bool grassDetailsCulling =
            Engine::GAPI->GetRendererState().RendererSettings.GrassDetailsLevel < 4;
        std::list<VobInfo*>& rl = renderedVobs != nullptr ? *renderedVobs : rndVob;
        VS_ExConstantBuffer_PerInstance cb;

        auto buffer = GetActiveVS()->GetBuffer(1).Bind();
        for ( auto const& vobInfo : rl ) {
            // Bind per-instance buffer
            vobInfo->UpdateVobConstantBuffer(cb);
            buffer.Update(&cb, sizeof(cb)).Bind();
            const bool grassDetailsVisual =
                grassDetailsCulling
                && IsGrassDetailsCullVisual( vobInfo->VisualInfo->VisualName );
            if ( grassDetailsVisual ) {
                AnalyzeVisualVegetationCards( reinterpret_cast<MeshVisualInfo*>( vobInfo->VisualInfo ) );
            }

            // Draw the vob
            for ( auto const& materialMesh : vobInfo->VisualInfo->Meshes ) {
                bool isAlpha = false;
                if ( materialMesh.first && materialMesh.first->GetTexture() ) {
                    zCTexture* tex = materialMesh.first->GetTexture();
                    MyDirectDrawSurface7* surface = nullptr;
                    D3D11Texture* engineTex = nullptr;
                    if ( (grassDetailsVisual || tex->HasAlphaChannel())
                        && tex->CacheIn( 0.6f ) == zRES_CACHED_IN && alphaRef > 0.0f
                        && ( surface = tex->GetSurface() ) != nullptr
                        && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                        isAlpha = true;
                        if ( !linearDepth && lastBoundTexture == nullptr ) {
                            ActivePS->Apply();
                        }
                        if ( lastBoundTexture != engineTex ) {
                            lastBoundTexture = engineTex;
                            lastBoundTexture->BindToPixelShader( 0 );
                        }
                    } else {
                        if ( !linearDepth ) {
                            if ( lastBoundTexture != nullptr ) {
                                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                lastBoundTexture = nullptr;
                            }
                        } else if ( lastBoundTexture != WhiteTexture.get() ) {
                            WhiteTexture->BindToPixelShader( 0 );
                            lastBoundTexture = WhiteTexture.get();
                        }
                    }
                } else if ( !linearDepth && lastBoundTexture != nullptr ) {
                    D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                    lastBoundTexture = nullptr;
                }
                for ( auto const& meshInfo : materialMesh.second ) {
                    D3D11VertexBuffer* drawIndexBuffer =
                        grassDetailsVisual ? meshInfo->MeshIndexBuffer : GetShadowAwareIndexBuffer( meshInfo, isAlpha );
                    unsigned int drawIndexCount =
                        grassDetailsVisual ? static_cast<unsigned int>( meshInfo->Indices.size() ) : GetShadowAwareIndexCount( meshInfo, isAlpha );
                    const bool grassDetailsCull = grassDetailsVisual
                        && GetVegetationCardCullDraw(
                            meshInfo, false, drawIndexBuffer, drawIndexCount );
                    if ( grassDetailsCull && drawIndexCount == 0 ) {
                        continue;
                    }
                    DrawVertexBufferIndexed(
                        meshInfo->MeshVertexBuffer,
                        drawIndexBuffer, drawIndexCount );
                }
            }
        }
    }

    bool renderNPCs = !noNPCs && drawAnimatedCasters;
    if ( drawMobCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawMobs ) {
        // Draw visible vobs here
        std::list<SkeletalVobInfo*> rndVob;

        // construct new renderedvob list or fake one
        if ( !renderedMobs || renderedMobs->empty() ) {
            for ( auto it : Engine::GAPI->GetSkeletalMeshVobs() ) {
                if ( !it->VisualInfo ) {
                    continue;  // Seems to happen in Gothic 1
                }

                if ( IsAnimatedSkeletalShadowCaster( it ) ) {
                    continue;
                }

                if ( !it->Vob->GetShowVisual() ) {
                    continue;
                }

                // Check vob range
                if ( XMVector3Greater(XMVector3LengthSq( position - it->Vob->GetPositionWorldXM() ), vRangeSquared) ) {
                    continue;
                }

                // Check for inside vob. Don't render inside-vobs when the light is
                // outside and vice-versa.
                if ( isOutdoor && it->Vob->IsIndoorVob() != indoor ) {
                    continue;
                }

                // Assume everything that doesn't have a skeletal-mesh won't move very
                // much This applies to usable things like chests, chairs, beds, etc
                auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(it->VisualInfo);
                if ( !skeletalVisual->Ready.load( std::memory_order_acquire ) || !skeletalVisual->SkeletalMeshes.empty() ) {
                    continue;
                }

                rndVob.emplace_back( it );
            }

            if ( renderedMobs ) {
                *renderedMobs = rndVob;
            }
        }

        // One of renderedMobs or rndVob is populated.
        std::list<SkeletalVobInfo*>& rl = renderedMobs != nullptr ? *renderedMobs : rndVob;
        for ( auto it : rl ) {
            Engine::GAPI->DrawSkeletalMeshVob( it, FLT_MAX );
        }
    }

    if ( drawAnimatedCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes ) {
        // Draw animated skeletal meshes if wanted
        if ( renderNPCs ) {
            static std::vector<SkeletalVobInfo*> animatedSkeletalMeshVobs;
            animatedSkeletalMeshVobs.clear();
            // Use the maintained pointlight caster list. It contains moving
            // skeletal VOBs plus initially loaded NPCs, but not every skeletal
            // VOB in the world.
            for ( auto const& skeletalMeshVob : Engine::GAPI->GetPointlightAnimatedSkeletalMeshVobs() ) {
                if ( !skeletalMeshVob->VisualInfo ) {
                    // Seems to happen in Gothic 1
                    continue;
                }

                // Ghosts shouldn't have shadows
                if ( skeletalMeshVob->Vob->GetVisualAlpha() && skeletalMeshVob->Vob->GetVobTransparency() < 0.7f ) {
                    continue;
                }

                // Check vob range
                if ( XMVector3Greater(XMVector3LengthSq( position - skeletalMeshVob->Vob->GetPositionWorldXM() ), vRangeSquared) ) {
                    continue;
                }

                // Check for inside vob. Don't render inside-vobs when the light is
                // outside and vice-versa.
                if ( isOutdoor && skeletalMeshVob->Vob->IsIndoorVob() != indoor ) {
                    continue;
                }

                animatedSkeletalMeshVobs.emplace_back( skeletalMeshVob );
            }

            if ( !animatedSkeletalMeshVobs.empty() ) {
                // Draw NPCs through the attachment-aware batch so node visuals
                // share the NPC's bone snapshot.
                DrawSkeletalMeshVobs( animatedSkeletalMeshVobs, FLT_MAX, false, true );
            }
        }
    }
}

void XM_CALLCONV D3D11GraphicsEngine::DrawWorldAround_Layered(
    FXMVECTOR position, float range, bool cullFront, bool indoor,
    bool noNPCs, std::list<VobInfo*>* renderedVobs,
    std::list<SkeletalVobInfo*>* renderedMobs,
    std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache,
    unsigned int casterMask ) {

    // Setup renderstates
    Engine::GAPI->GetRendererState().RasterizerState.SetDefault();
    Engine::GAPI->GetRendererState().RasterizerState.CullMode =
        cullFront ? GothicRasterizerStateInfo::CM_CULL_FRONT
        : GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.DepthClipEnable = true;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    Engine::GAPI->GetRendererState().DepthState.SetDefault();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::ECompareFunc::CF_COMPARISON_LESS_EQUAL;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    Context->PSSetShaderResources( 0, 6, s_nullSRVs );

    bool linearDepth =
        (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches &
            GSWITCH_LINEAR_DEPTH) != 0;
    if ( linearDepth ) {
        SetActivePixelShader( PShaderID::PS_LinDepth );
    }

    // Set constant buffer
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    GSky* sky = Engine::GAPI->GetSky();
    ActivePS->GetBuffer( "Atmosphere" )
        .Update( &sky->GetAtmosphereCB() )
        .Bind();

    // Init drawcalls
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    const XMMATRIX identityMatrix = XMMatrixIdentity();
    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, identityMatrix );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &cbInstance, sizeof( cbInstance ) ).Bind();

    // Update and bind buffer of PS
    PerObjectState ocb;
    ocb.OS_AmbientColor = float3( 1, 1, 1 );
    ActivePS->GetBuffer( "POS_MaterialInfo" ).Update( &ocb ).Bind();

    float3 pos; XMStoreFloat3( pos.toXMFLOAT3(), position );
    INT2 s = WorldConverter::GetSectionOfPos( pos );

    DistortionTexture->BindToPixelShader( 0 );

    ActivePS->BindBuffer( "DIST_Distance", InfiniteRangeConstantBuffer.get() );

    UpdateRenderStates();

    auto enableCulling = Engine::GAPI->GetRendererState().RendererSettings.IsShadowFrustumCullingEnabled();

    bool colorWritesEnabled =
        Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled;
    float alphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    bool isOutdoor = (Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR);

    std::vector<WorldMeshSectionInfo*> drawnSections;

    auto rangeSquared = range * range;
    auto vRangeSquared = XMVectorReplicate(rangeSquared);
    const float sectionRadius = std::max( 2.0f, (range / WORLD_SECTION_SIZE) + 1.5f );

    const bool drawWorldCasters = (casterMask & SHADOW_CASTER_WORLD) != 0;
    const bool drawVobCasters = (casterMask & SHADOW_CASTER_VOBS) != 0;
    const bool drawMobCasters = (casterMask & SHADOW_CASTER_MOBS) != 0;
    const bool drawAnimatedCasters = (casterMask & SHADOW_CASTER_ANIMATED) != 0;

    void* lastTex = nullptr;
    if ( drawWorldCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh ) {
        ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &identityMatrix, sizeof( identityMatrix ) ).Bind();
        auto _ = RecordGraphicsEvent( GE_NAME( "DrawWorldMesh::Layered" ) );
        // Only use cache if we haven't already collected the vobs
        // TODO: Collect vobs in a different way than using the drawn sections!
        //		 The current solution won't use the cache at all when there are
        // no vobs near!
        if ( worldMeshCache && !worldMeshCache->empty() ) {
            for ( auto&& meshInfoByKey = worldMeshCache->begin(); meshInfoByKey != worldMeshCache->end(); ++meshInfoByKey ) {
                // Bind texture
                bool isAlpha = false;
                if ( meshInfoByKey->first.Material && meshInfoByKey->first.Material->GetTexture() ) {
                    // Check surface type

                    if ( meshInfoByKey->first.Info->MaterialType != MaterialInfo::MT_None ) {
                        continue;
                    }

                    if ( meshInfoByKey->first.Material->HasAlphaTest() || (meshInfoByKey->first.Material->GetTexture() && meshInfoByKey->first.Material->GetTexture()->HasAlphaChannel()) ) {
                        zCTexture* tex = meshInfoByKey->first.Material->GetTexture();
                        MyDirectDrawSurface7* surface = nullptr;
                        D3D11Texture* engineTex = nullptr;
                        if ( alphaRef > 0.0f && tex && tex->CacheIn( 0.6f ) == zRES_CACHED_IN
                            && ( surface = tex->GetSurface() ) != nullptr
                            && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                            if ( lastTex != engineTex ) {
                                engineTex->BindToPixelShader( 0 );
                                lastTex = engineTex;
                            }
                            if ( !linearDepth ) {
                                SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                            }
                            ActivePS->Apply();
                            isAlpha = true;
                        } else
                            continue;  // Don't render if not loaded
                    } else {
                        if ( !linearDepth )  // Only unbind when not rendering linear depth
                        {
                            if ( lastTex != nullptr ) {
                                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                lastTex = nullptr;
                            }
                        } else {
                            if ( lastTex != WhiteTexture.get() ) {
                                WhiteTexture->BindToPixelShader( 0 );
                                lastTex = WhiteTexture.get();
                            }
                        }
                    }
                } else if ( linearDepth ) {
                    if ( lastTex != WhiteTexture.get() ) {
                        WhiteTexture->BindToPixelShader( 0 );
                        lastTex = WhiteTexture.get();
                    }
                }

                // Draw from wrapped mesh
                MeshInfo* mesh = meshInfoByKey->second;
                DrawVertexBufferInstancedIndexed( mesh->MeshVertexBuffer,
                    GetShadowAwareIndexBuffer( mesh, isAlpha ),
                    GetShadowAwareIndexCount( mesh, isAlpha ),
                    6 );
            }
        } else {
            Frustum f;
            f.BuildCubemapFace( position, range, 0 );
            std::vector<WorldMeshSectionInfo*> sections={};
            Engine::GAPI->CollectVisibleSections( sections, &f, true );
            for ( auto section : sections ) {
                drawnSections.emplace_back( section );

                if ( Engine::GAPI->GetRendererState().RendererSettings.FastShadows ) {
                    // Draw world mesh
                    if ( section->FullStaticMesh ) {
                        Engine::GAPI->DrawMeshInfo( nullptr, section->FullStaticMesh );
                    }
                } else {
                    for ( auto&& meshInfoByKey = section->WorldMeshes.begin();
                        meshInfoByKey != section->WorldMeshes.end(); ++meshInfoByKey ) {
                        // Check surface type
                        if ( meshInfoByKey->first.Info->MaterialType != MaterialInfo::MT_None ) {
                            continue;
                        }

                        bool isAlpha = false;
                        // Bind texture
                        if ( meshInfoByKey->first.Material && meshInfoByKey->first.Material->GetTexture() ) {
                            if ( meshInfoByKey->first.Material->HasAlphaTest() || meshInfoByKey->first.Material->GetTexture()->HasAlphaChannel() ) {
                                zCTexture* tex = meshInfoByKey->first.Material->GetTexture();
                                MyDirectDrawSurface7* surface = nullptr;
                                D3D11Texture* engineTex = nullptr;
                                if ( alphaRef > 0.0f && tex && tex->CacheIn( 0.6f ) == zRES_CACHED_IN
                                    && ( surface = tex->GetSurface() ) != nullptr
                                    && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                                    if ( lastTex != engineTex ) {
                                        engineTex->BindToPixelShader( 0 );
                                        lastTex = engineTex;
                                    }
                                    if ( !linearDepth ) {
                                        SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                                    }
                                    ActivePS->Apply();
                                    isAlpha = true;
                                } else
                                    continue;  // Don't render if not loaded
                            } else {
                                if ( !linearDepth )  // Only unbind when not rendering linear depth
                                {
                                    if ( lastTex != nullptr ) {
                                        D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                        lastTex = nullptr;
                                    }
                                } else {
                                    if ( lastTex != WhiteTexture.get() ) {
                                        WhiteTexture->BindToPixelShader( 0 );
                                        lastTex = WhiteTexture.get();
                                    }
                                }
                            }
                        } else if ( linearDepth ) {
                            if ( lastTex != WhiteTexture.get() ) {
                                WhiteTexture->BindToPixelShader( 0 );
                                lastTex = WhiteTexture.get();
                            }
                        }

                        // Draw from wrapped mesh
                        MeshInfo* mesh = meshInfoByKey->second;
                        DrawVertexBufferInstancedIndexed( mesh->MeshVertexBuffer,
                            GetShadowAwareIndexBuffer( mesh, isAlpha ),
                            GetShadowAwareIndexCount( mesh, isAlpha ),
                            6 );
                    }
                }
            }
        }
    }

    if ( drawVobCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawVOBs ) {
        // Draw visible vobs here
        std::list<VobInfo*> rndVob;
        // The animated pointlight pass has no static VOB cache. Submit only
        // the small maintained list of ordinary VOBs attached to NPCs.
        const bool drawPointlightAnimatedVobs =
            drawAnimatedCasters && !drawWorldCasters && !renderedVobs;
        if ( drawPointlightAnimatedVobs ) {
            CollectPointlightAnimatedVobCasters(
                position, vRangeSquared, indoor, isOutdoor, rndVob );
        } else if ( !renderedVobs || renderedVobs->empty() ) {
            for ( size_t i = 0; i < drawnSections.size(); i++ ) {
                for ( auto it : drawnSections[i]->Vobs ) {
                    if ( !it->VisualInfo ) {
                        continue;  // Seems to happen in Gothic 1
                    }

                    // Attachments follow an NPC and must only be rendered by
                    // the animated shadow pass, never into the persistent map.
                    if ( IsNpcOrAttachedVob( it->Vob ) ) {
                        continue;
                    }

                    if ( !it->Vob->GetShowVisual() ) {
                        continue;
                    }

                    // Check vob range

                    if ( XMVector3Greater(XMVector3LengthSq( position - XMLoadFloat3( &it->LastRenderPosition ) ), vRangeSquared) ) {
                        continue;
                    }

                    // Check for inside vob. Don't render inside-vobs when the light is
                    // outside and vice-versa.
                    if ( isOutdoor && it->IsIndoorVob != indoor ) {
                        continue;
                    }
                    rndVob.emplace_back( it );
                }
            }

            if ( renderedVobs )*renderedVobs = rndVob;
        }

        // At this point either renderedVobs or rndVob is filled with something
        std::list<VobInfo*>& rl = renderedVobs != nullptr ? *renderedVobs : rndVob;
        auto _ = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Draw vobs (layered)" ) );

        VS_ExConstantBuffer_PerInstance cb;
        auto buffer = GetActiveVS()->GetBuffer(1).Bind();

        if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }
        D3D11Texture* lastBoundTexture = nullptr;
        const bool grassDetailsCulling =
            Engine::GAPI->GetRendererState().RendererSettings.GrassDetailsLevel < 4;
        for ( auto const& vobInfo : rl ) {
            // Bind per-instance buffer
            vobInfo->UpdateVobConstantBuffer(cb);
            buffer.Update(&cb, sizeof(cb)).Bind();
            const bool grassDetailsVisual =
                grassDetailsCulling
                && IsGrassDetailsCullVisual( vobInfo->VisualInfo->VisualName );
            if ( grassDetailsVisual ) {
                AnalyzeVisualVegetationCards( reinterpret_cast<MeshVisualInfo*>( vobInfo->VisualInfo ) );
            }

            // Draw the vob1
            for ( auto const& materialMesh : vobInfo->VisualInfo->Meshes ) {
                bool isAlpha = false;
                if ( materialMesh.first && materialMesh.first->GetTexture() ) {
                    zCTexture* tex = materialMesh.first->GetTexture();
                    MyDirectDrawSurface7* surface = nullptr;
                    D3D11Texture* engineTex = nullptr;
                    if ( (grassDetailsVisual || tex->HasAlphaChannel())
                        && tex->CacheIn( 0.6f ) == zRES_CACHED_IN && alphaRef > 0.0f
                        && ( surface = tex->GetSurface() ) != nullptr
                        && ( engineTex = surface->GetEngineTexture() ) != nullptr ) {
                        isAlpha = true;
                        if ( !linearDepth && lastBoundTexture == nullptr ) {
                            ActivePS->Apply();
                        }
                        if ( lastBoundTexture != engineTex ) {
                            lastBoundTexture = engineTex;
                            lastBoundTexture->BindToPixelShader( 0 );
                        }
                    } else {
                        if ( !linearDepth ) {
                            if ( lastBoundTexture != nullptr ) {
                                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                                lastBoundTexture = nullptr;
                            }
                        } else if ( lastBoundTexture != WhiteTexture.get() ) {
                            WhiteTexture->BindToPixelShader( 0 );
                            lastBoundTexture = WhiteTexture.get();
                        }
                    }
                } else if ( !linearDepth && lastBoundTexture != nullptr ) {
                    D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                    lastBoundTexture = nullptr;
                }
                for ( auto const& meshInfo : materialMesh.second ) {
                    D3D11VertexBuffer* drawIndexBuffer =
                        grassDetailsVisual ? meshInfo->MeshIndexBuffer : GetShadowAwareIndexBuffer( meshInfo, isAlpha );
                    unsigned int drawIndexCount =
                        grassDetailsVisual ? static_cast<unsigned int>( meshInfo->Indices.size() ) : GetShadowAwareIndexCount( meshInfo, isAlpha );
                    const bool grassDetailsCull = grassDetailsVisual
                        && GetVegetationCardCullDraw(
                            meshInfo, false, drawIndexBuffer, drawIndexCount );
                    if ( grassDetailsCull && drawIndexCount == 0 ) {
                        continue;
                    }
                    DrawVertexBufferInstancedIndexed(
                        meshInfo->MeshVertexBuffer,
                        drawIndexBuffer, drawIndexCount, 6 );
                }
            }
        }
    }

    bool renderNPCs = !noNPCs && drawAnimatedCasters;
    if ( drawMobCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawMobs ) {
        // Draw visible vobs here
        std::list<SkeletalVobInfo*> rndVob;

        // construct new renderedvob list or fake one
        if ( !renderedMobs || renderedMobs->empty() ) {
            for ( auto it : Engine::GAPI->GetSkeletalMeshVobs() ) {
                if ( !it->VisualInfo ) {
                    continue;  // Seems to happen in Gothic 1
                }

                if ( IsAnimatedSkeletalShadowCaster( it ) ) {
                    continue;
                }

                if ( !it->Vob->GetShowVisual() ) {
                    continue;
                }

                // Check vob range
                if ( XMVector3Greater(XMVector3LengthSq( position - it->Vob->GetPositionWorldXM() ), vRangeSquared) ) {
                    continue;
                }

                // Check for inside vob. Don't render inside-vobs when the light is
                // outside and vice-versa.
                if ( isOutdoor && it->Vob->IsIndoorVob() != indoor ) {
                    continue;
                }

                // Assume everything that doesn't have a skeletal-mesh won't move very
                // much This applies to usable things like chests, chairs, beds, etc
                auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(it->VisualInfo);
                if ( !skeletalVisual->Ready.load( std::memory_order_acquire ) || !skeletalVisual->SkeletalMeshes.empty() ) {
                    continue;
                }

                rndVob.emplace_back( it );
            }

            if ( renderedMobs ) {
                *renderedMobs = rndVob;
            }
        }

        // One of renderedMobs or rndVob is populated.
        std::list<SkeletalVobInfo*>& rl = renderedMobs != nullptr ? *renderedMobs : rndVob;
        auto _ = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Draw static skeletal meshes (layered)" ) );
        for ( auto it : rl ) {
            Engine::GAPI->DrawSkeletalMeshVob_Layered( it, FLT_MAX );
        }
    }

    if ( drawAnimatedCasters && Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes ) {
        // Draw animated skeletal meshes if wanted
        if ( renderNPCs ) {
            auto _ = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Draw animated skeletal meshes (layered)" ) );
            static std::vector<SkeletalVobInfo*> animatedSkeletalMeshVobs;
            animatedSkeletalMeshVobs.clear();
            // Use the maintained pointlight caster list, including initially
            // loaded NPCs whose attachments still need dynamic shadows.
            for ( auto const& skeletalMeshVob : Engine::GAPI->GetPointlightAnimatedSkeletalMeshVobs() ) {
                if ( !skeletalMeshVob->VisualInfo ) {
                    // Seems to happen in Gothic 1
                    continue;
                }

                // Ghosts shouldn't have shadows
                if ( skeletalMeshVob->Vob->GetVisualAlpha() && skeletalMeshVob->Vob->GetVobTransparency() < 0.7f ) {
                    continue;
                }

                // Check vob range
                if ( XMVector3Greater(XMVector3LengthSq( position - skeletalMeshVob->Vob->GetPositionWorldXM() ), vRangeSquared) ) {
                    continue;
                }
                // Check for inside vob. Don't render inside-vobs when the light is
                // outside and vice-versa.
                if ( isOutdoor && skeletalMeshVob->Vob->IsIndoorVob() != indoor ) {
                    continue;
                }

                animatedSkeletalMeshVobs.emplace_back( skeletalMeshVob );
            }

            if ( !animatedSkeletalMeshVobs.empty() ) {
                // Layered variant of the attachment-aware NPC batch; node
                // visuals share the NPC's bone snapshot.
                DrawSkeletalMeshVobs( animatedSkeletalMeshVobs, FLT_MAX, false, true, true );
            }
        }
    }
}

void D3D11GraphicsEngine::ShadowPass_DrawWorldMesh_Indirect(
    const std::vector<WorldMeshSectionInfo*>& visibleSections,
    const Frustum* cullingFrustum,
    bool includeWater,
    bool allowWindowCutouts )
{
    TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh_Indirect" );
    auto _scopeShadowPassIndirect = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh_Indirect" ) );

    float alphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    bool linearDepth = (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches &
                GSWITCH_LINEAR_DEPTH) != 0;
    const unsigned int daylightCutoutCount = allowWindowCutouts
        ? UpdateAndBindWindowCutouts( true )
        : 0;

    auto drawMultiIndexedInstancedIndirect = Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseMDI
        ? DrawMultiIndexedInstancedIndirect
        : Stub_DrawMultiIndexedInstancedIndirect;

    if ( Engine::GAPI->GetRendererState().RendererSettings.FastShadows && !cullingFrustum ) {
        if ( daylightCutoutCount > 0 ) {
            SetActivePixelShader( PShaderID::PS_WindowCutoutDepth );
            ActivePS->Apply();
        } else if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }

        for ( const WorldMeshSectionInfo* section : visibleSections ) {
            if ( section->FullStaticMesh ) {
                Engine::GAPI->DrawMeshInfo( nullptr, section->FullStaticMesh );
            }
        }
        UnbindWindowCutouts();
        return;
    }

    // Collect all meshes/clusters first, then batch by alpha requirement.
    struct ShadowAlphaRange {
        zCTexture* Texture;
        WorldMeshInfo* Mesh;
        uint32_t IndexOffset;
        uint32_t IndexCount;
    };
    static thread_local std::vector<D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS> opaqueDrawArgs;
    static thread_local std::vector<D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS> waterDrawArgs;
    static thread_local std::vector<ShadowAlphaRange> alphaMeshes;
    static thread_local std::vector<MeshDrawRange> shadowClusterRanges;
    opaqueDrawArgs.clear();
    waterDrawArgs.clear();
    alphaMeshes.clear();
    shadowClusterRanges.clear();
    if ( opaqueDrawArgs.capacity() == 0 ) {
        opaqueDrawArgs.reserve( 4096 );
        waterDrawArgs.reserve( 256 );
        alphaMeshes.reserve( 512 );
    }

    {
        TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh_Indirect::Classify" );
        auto _scopeClassify = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh_Indirect::Classify" ) );
        auto appendCaster = [&]( WorldMeshInfo* mesh, zCTexture* tex, bool alphaTest, bool isWaterCaster,
            uint32_t indexOffset, uint32_t indexCount ) {
            if ( !mesh || indexCount == 0 )
                return;

            if ( isWaterCaster ) {
                D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS args;
                args.IndexCountPerInstance = indexCount;
                args.InstanceCount = 1;
                args.StartIndexLocation = mesh->BaseIndexLocation + indexOffset;
                args.BaseVertexLocation = 0;
                args.StartInstanceLocation = 0;
                waterDrawArgs.push_back( args );
            } else if ( alphaTest ) {
                alphaMeshes.push_back( ShadowAlphaRange{ tex, mesh, indexOffset, indexCount } );
            } else {
                D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS args;
                args.IndexCountPerInstance = indexCount;
                args.InstanceCount = 1;
                args.StartIndexLocation = mesh->BaseShadowIndexLocation + indexOffset;
                args.BaseVertexLocation = 0;
                args.StartInstanceLocation = 0;
                opaqueDrawArgs.push_back( args );
            }
            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles += indexCount / 3;
        };

        auto classifyEntry = [&]( const MeshKey& meshKey, WorldMeshInfo* mesh,
            uint32_t indexOffset, uint32_t indexCount ) {
            if ( !meshKey.Info )
                return;
            const bool isWaterCaster = includeWater
                && (meshKey.Info->MaterialType == MaterialInfo::MT_Water || meshKey.Info->MaterialType == MaterialInfo::MT_Ocean);
            if ( meshKey.Info->MaterialType != MaterialInfo::MT_None && !isWaterCaster )
                return;
            zCMaterial* material = meshKey.Material;
            if ( !material )
                return;
            if ( !isWaterCaster ) {
                const int alphaFunc = material->GetAlphaFunc();
                if ( (alphaFunc > zMAT_ALPHA_FUNC_NONE && alphaFunc != zMAT_ALPHA_FUNC_TEST)
                    || (alphaFunc == zMAT_ALPHA_FUNC_NONE && zColor( material->GetColor() ).bgra.alpha < 255) )
                    return;
            }

            zCTexture* tex = material->GetTexture();
            const bool alphaTest = !isWaterCaster && tex && tex->HasAlphaChannel() && alphaRef > 0.0f;
            if ( alphaTest && tex->CacheIn( 0.6f ) != zRES_CACHED_IN )
                return;
            appendCaster( mesh, tex, alphaTest, isWaterCaster, indexOffset, indexCount );
        };

        if ( cullingFrustum
            && Engine::GAPI->CollectVisibleMeshRanges( *cullingFrustum, false, shadowClusterRanges, true ) ) {
            for ( const MeshDrawRange& range : shadowClusterRanges ) {
                classifyEntry( range.Key, range.Mesh, range.IndexOffset, range.IndexCount );
            }
        } else {
            for ( const WorldMeshSectionInfo* section : visibleSections ) {
                for ( const auto& meshPair : section->WorldMeshes ) {
                    WorldMeshInfo* mesh = meshPair.second;
                    if ( cullingFrustum && !Engine::GAPI->IsWorldMeshVisibleInFrustum( mesh, *cullingFrustum ) )
                        continue;

                    const bool isWaterCaster = includeWater && meshPair.first.Info
                        && (meshPair.first.Info->MaterialType == MaterialInfo::MT_Water || meshPair.first.Info->MaterialType == MaterialInfo::MT_Ocean);
                    zCTexture* tex = meshPair.first.Material ? meshPair.first.Material->GetTexture() : nullptr;
                    const bool alphaTest = !isWaterCaster && tex && tex->HasAlphaChannel() && alphaRef > 0.0f;
                    const uint32_t idxCount = isWaterCaster
                        ? static_cast<uint32_t>( mesh ? mesh->Indices.size() : 0 )
                        : GetShadowAwareIndexCount( mesh, alphaTest );
                    classifyEntry( meshPair.first, mesh, 0u, idxCount );
                }
            }
        }
    }

    MeshInfo* wrappedWorldMesh = Engine::GAPI->GetWrappedWorldMesh();

    if ( opaqueDrawArgs.empty() && alphaMeshes.empty() && waterDrawArgs.empty() ) {
        UnbindWindowCutouts();
        return;
    }

    const bool useShadowPositionStream = (daylightCutoutCount == 0)
        && !linearDepth
        && wrappedWorldMesh->MeshPositionBuffer != nullptr;
    if ( !opaqueDrawArgs.empty() ) {
        TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh_Indirect::OpaqueSubmission" );
        auto _scopeOpaqueSubmission = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh_Indirect::OpaqueSubmission" ) );

        std::sort( opaqueDrawArgs.begin(), opaqueDrawArgs.end(),
            []( const D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS& a, const D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS& b ) {
                return a.StartIndexLocation < b.StartIndexLocation;
            } );
        size_t writeIdx = 0;
        for ( size_t readIdx = 1; readIdx < opaqueDrawArgs.size(); ++readIdx ) {
            auto& tail = opaqueDrawArgs[writeIdx];
            const auto& cur = opaqueDrawArgs[readIdx];
            if ( tail.StartIndexLocation + tail.IndexCountPerInstance == cur.StartIndexLocation ) {
                tail.IndexCountPerInstance += cur.IndexCountPerInstance;
            } else {
                opaqueDrawArgs[++writeIdx] = cur;
            }
        }
        opaqueDrawArgs.resize( writeIdx + 1 );

        if ( useShadowPositionStream ) {
            SetActiveVertexShader( VShaderID::VS_ExDepth );
            ActiveVS->Apply();
            UINT offset = 0;
            UINT posStride = sizeof( float3 );
            Context->IASetVertexBuffers( 0, 1, wrappedWorldMesh->MeshPositionBuffer->GetVertexBuffer().GetAddressOf(), &posStride, &offset );
        } else {
            UINT offset = 0;
            UINT uStride = sizeof( ExVertexStruct );
            Context->IASetVertexBuffers( 0, 1, wrappedWorldMesh->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &uStride, &offset );
        }

        if ( daylightCutoutCount > 0 ) {
            SetActivePixelShader( PShaderID::PS_WindowCutoutDepth );
            ActivePS->Apply();
        } else if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }

        const size_t requiredSize = opaqueDrawArgs.size() * sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS );
        FrameIndirectAllocation shadowIndirectAlloc = AcquireFrameIndirectAllocation( m_ShadowWorldIndirectPool,
            opaqueDrawArgs.data(),
            static_cast<unsigned int>( requiredSize ),
            "ShadowWorldMeshIndirectArgs" );

        if ( shadowIndirectAlloc.Buffer ) {
            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshShadowIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );

            drawMultiIndexedInstancedIndirect( Context.Get(),
                static_cast<unsigned int>( opaqueDrawArgs.size() ),
                shadowIndirectAlloc.Buffer->GetIndirectBuffer().Get(),
                shadowIndirectAlloc.OffsetInBytes,
                sizeof( D3D11_DRAW_INDEXED_INSTANCED_INDIRECT_ARGS ) );
        }

        if ( useShadowPositionStream ) {
            SetActiveVertexShader( VShaderID::VS_Ex );
            ActiveVS->Apply();
        }
    }

    if ( !alphaMeshes.empty() ) {
        TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh_Indirect::AlphaSubmission" );
        auto _scopeAlphaSubmission = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh_Indirect::AlphaSubmission" ) );
        UINT offset = 0;
        UINT uStride = sizeof( ExVertexStruct );
        Context->IASetVertexBuffers( 0, 1, wrappedWorldMesh->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &uStride, &offset );
        std::sort( alphaMeshes.begin(), alphaMeshes.end(),
            []( const ShadowAlphaRange& a, const ShadowAlphaRange& b ) { return a.Texture < b.Texture; } );
        SetActivePixelShader( linearDepth ? PShaderID::PS_LinDepth : PShaderID::PS_DiffuseAlphaTestShadows );
        ActivePS->Apply();
        zCTexture* lastTex = nullptr;
        const bool isRainShadowWorldPass = !linearDepth && (alphaRef > 0.70f);
        bool lastTexPermeable = false;
        Context->PSSetShaderResources( 0, 3, s_nullSRVs );
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );

        for ( const auto& entry : alphaMeshes ) {
            zCTexture* tex = entry.Texture;
            bool textureReady = tex == lastTex;
            if ( tex != lastTex ) {
                textureReady = tex && (tex->GetCacheState() == zRES_CACHED_IN
                    || tex->CacheIn( 0.6f ) == zRES_CACHED_IN);
                MyDirectDrawSurface7* surface = (textureReady && tex) ? tex->GetSurface() : nullptr;
                D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                if ( engineTex ) {
                    lastTex = tex;
                    lastTexPermeable = isRainShadowWorldPass && IsRainPermeableFoliage( nullptr, tex, surface, false );
                    if ( !lastTexPermeable ) {
                        auto t = engineTex->GetShaderResourceView().Get();
                        Context->PSSetShaderResources( 0, 1, &t );
                    }
                } else {
                    textureReady = false;
                }
            }
            if ( !textureReady || lastTexPermeable ) {
                continue;
            }

            DrawVertexBufferIndexedUINT( nullptr, nullptr,
                entry.IndexCount,
                entry.Mesh->BaseIndexLocation + entry.IndexOffset );
        }
    }
    if ( !waterDrawArgs.empty() && wrappedWorldMesh && wrappedWorldMesh->MeshVertexBuffer && wrappedWorldMesh->MeshIndexBuffer ) {
        UINT offset = 0;
        UINT uStride = sizeof( ExVertexStruct );
        Context->IASetVertexBuffers( 0, 1, wrappedWorldMesh->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &uStride, &offset );
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );
        if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }
        for ( const auto& wargs : waterDrawArgs ) {
            DrawVertexBufferIndexedUINT( nullptr, nullptr, wargs.IndexCountPerInstance, wargs.StartIndexLocation );
        }
    }
    UnbindWindowCutouts();
}

void D3D11GraphicsEngine::ShadowPass_DrawWorldMesh(
    const std::vector<WorldMeshSectionInfo*>& visibleSections,
    const Frustum* cullingFrustum,
    bool includeWater,
    bool allowWindowCutouts )
{
    TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh" );
    auto _scopeShadowPass = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh" ) );

    float alphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    bool linearDepth = (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches &
                GSWITCH_LINEAR_DEPTH) != 0;
    const unsigned int daylightCutoutCount = allowWindowCutouts
        ? UpdateAndBindWindowCutouts( true )
        : 0;

    static thread_local std::vector<WorldMeshInfo*> opaqueMeshes;
    static thread_local std::vector<WorldMeshInfo*> waterMeshes;
    static thread_local std::vector<std::pair<zCTexture*, MeshInfo*>> alphaMeshes;
    opaqueMeshes.clear();
    waterMeshes.clear();
    alphaMeshes.clear();

    {
        ZoneScopedN( "ShadowPass_DrawWorldMesh::Classify" );
        auto _scopeClassify = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh::Classify" ) );
        auto appendCaster = [&]( WorldMeshInfo* mesh, zCTexture* tex, bool alphaTest, bool isWaterCaster ) {
            if ( !mesh )
                return;
            if ( isWaterCaster )
                waterMeshes.push_back( mesh );
            else if ( alphaTest )
                alphaMeshes.emplace_back( tex, mesh );
            else
                opaqueMeshes.push_back( mesh );
        };

        for ( const WorldMeshSectionInfo* section : visibleSections ) {
            for ( const auto& meshPair : section->WorldMeshes ) {
                if ( !meshPair.first.Info )
                    continue;
                const bool isWaterCaster = includeWater
                    && (meshPair.first.Info->MaterialType == MaterialInfo::MT_Water || meshPair.first.Info->MaterialType == MaterialInfo::MT_Ocean);
                if ( meshPair.first.Info->MaterialType != MaterialInfo::MT_None && !isWaterCaster )
                    continue;

                if ( cullingFrustum && !Engine::GAPI->IsWorldMeshVisibleInFrustum( meshPair.second, *cullingFrustum ) )
                    continue;

                zCMaterial* material = meshPair.first.Material;
                if ( !material )
                    continue;
                if ( !isWaterCaster ) {
                    const int alphaFunc = material->GetAlphaFunc();
                    if ( (alphaFunc > zMAT_ALPHA_FUNC_NONE && alphaFunc != zMAT_ALPHA_FUNC_TEST)
                        || (alphaFunc == zMAT_ALPHA_FUNC_NONE && zColor( material->GetColor() ).bgra.alpha < 255) )
                        continue;
                }

                zCTexture* tex = material->GetTexture();
                const bool alphaTest = !isWaterCaster && tex && tex->HasAlphaChannel() && alphaRef > 0.0f;
                if ( alphaTest && tex->CacheIn( 0.6f ) != zRES_CACHED_IN )
                    continue;
                appendCaster( meshPair.second, tex, alphaTest, isWaterCaster );
            }
        }
    }

    if ( opaqueMeshes.empty() && alphaMeshes.empty() && waterMeshes.empty() ) {
        UnbindWindowCutouts();
        return;
    }

    MeshInfo* wrappedWorldMesh = Engine::GAPI->GetWrappedWorldMesh();
    UINT offset = 0;
    UINT uStride = sizeof( ExVertexStruct );
    Context->IASetVertexBuffers( 0, 1, wrappedWorldMesh->MeshVertexBuffer->GetVertexBuffer().GetAddressOf(), &uStride, &offset );

    // Draw all opaque meshes without pixel shader (depth only)
    if ( !opaqueMeshes.empty() ) {
        TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh::OpaqueSubmission" );
        auto _scopeOpaqueSubmission = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh::OpaqueSubmission" ) );
        if ( daylightCutoutCount > 0 ) {
            SetActivePixelShader( PShaderID::PS_WindowCutoutDepth );
            ActivePS->Apply();
        } else if ( !linearDepth )  // Only unbind when not rendering linear depth
        {
            // Unbind PS
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshShadowIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );

        static std::vector<std::pair<UINT, UINT>> mergedShadowRanges;
        mergedShadowRanges.clear();
        mergedShadowRanges.reserve( opaqueMeshes.size() );
        for ( auto mesh : opaqueMeshes ) {
            const UINT count = GetShadowAwareIndexCount( mesh, false );
            if ( count > 0 ) {
                mergedShadowRanges.emplace_back( mesh->BaseShadowIndexLocation, count );
            }
        }
        if ( !mergedShadowRanges.empty() ) {
            std::sort( mergedShadowRanges.begin(), mergedShadowRanges.end(),
                []( const std::pair<UINT, UINT>& a, const std::pair<UINT, UINT>& b ) {
                    return a.first < b.first;
                } );
            size_t writeIdx = 0;
            for ( size_t readIdx = 1; readIdx < mergedShadowRanges.size(); ++readIdx ) {
                auto& tail = mergedShadowRanges[writeIdx];
                const auto& cur = mergedShadowRanges[readIdx];
                if ( tail.first + tail.second == cur.first ) {
                    tail.second += cur.second;
                } else {
                    mergedShadowRanges[++writeIdx] = cur;
                }
            }
            mergedShadowRanges.resize( writeIdx + 1 );
            for ( const auto& range : mergedShadowRanges ) {
                DrawVertexBufferIndexedUINT( nullptr, nullptr, range.second, range.first );
            }
        }
    }

    // Draw alpha-tested meshes with texture binding
    if ( !alphaMeshes.empty() ) {
        TracyD3D11ZoneCGX( "ShadowPass_DrawWorldMesh::AlphaSubmission" );
        auto _scopeAlphaSubmission = RecordGraphicsEvent( GE_NAME( "ShadowPass_DrawWorldMesh::AlphaSubmission" ) );
        // Sort by texture to minimize binding changes
        std::sort( alphaMeshes.begin(), alphaMeshes.end(),
            []( const auto& a, const auto& b ) { return a.first < b.first; } );
        SetActivePixelShader( linearDepth ? PShaderID::PS_LinDepth : PShaderID::PS_DiffuseAlphaTestShadows );
        ActivePS->Apply();
        zCTexture* lastTex = nullptr;
        const bool isRainShadowWorldPass = !linearDepth && (alphaRef > 0.70f);
        bool lastTexPermeable = false;

        Context->PSSetShaderResources( 0, 3, s_nullSRVs );
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );

        for ( const auto& [tex, mesh] : alphaMeshes ) {
            bool textureReady = tex == lastTex;
            MyDirectDrawSurface7* surface = nullptr;
            if ( tex != lastTex ) {
                textureReady = tex && (tex->GetCacheState() == zRES_CACHED_IN
                    || tex->CacheIn( 0.6f ) == zRES_CACHED_IN);
                surface = (textureReady && tex) ? tex->GetSurface() : nullptr;
                D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                if ( engineTex ) {
                    lastTex = tex;
                    lastTexPermeable = isRainShadowWorldPass && IsRainPermeableFoliage( nullptr, tex, surface, false );
                    if ( !lastTexPermeable ) {
                        auto t = engineTex->GetShaderResourceView().Get();
                        Context->PSSetShaderResources( 0, 1, &t );
                    }
                } else {
                    textureReady = false;
                }
            }
            if ( !textureReady || lastTexPermeable ) {
                continue;
            }
            DrawVertexBufferIndexed( nullptr, nullptr,
                GetShadowAwareIndexCount( mesh, true ),
                mesh->BaseIndexLocation );
        }
    }
    if ( !waterMeshes.empty() ) {
        if ( !linearDepth ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }
        D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), wrappedWorldMesh->MeshIndexBuffer->GetVertexBuffer().Get(), DXGI_FORMAT_R32_UINT, 0 );
        for ( auto mesh : waterMeshes ) {
            DrawVertexBufferIndexedUINT( nullptr, nullptr,
                static_cast<unsigned int>( mesh->Indices.size() ),
                mesh->BaseIndexLocation );
        }
    }
    UnbindWindowCutouts();
}

/** Draws everything around the given position */
void XM_CALLCONV D3D11GraphicsEngine::DrawWorldAroundForWorldShadow( FXMVECTOR position,
    float sectionRange,
    const RenderShadowmapsParams& params ) {

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Context || !InfiniteRangeConstantBuffer
        || !DistortionTexture ) {
        return;
    }

    // Setup renderstates
    const bool oldDepthClipEnable = Engine::GAPI->GetRendererState().RasterizerState.DepthClipEnable;
    Engine::GAPI->GetRendererState().RasterizerState.SetDefault();
    Engine::GAPI->GetRendererState().RasterizerState.CullMode =
        params.CullFront ? GothicRasterizerStateInfo::CM_CULL_FRONT
        : GothicRasterizerStateInfo::CM_CULL_BACK;
    if ( params.DontCull )
        Engine::GAPI->GetRendererState().RasterizerState.CullMode =
        GothicRasterizerStateInfo::CM_CULL_NONE;

    const bool isRainShadowPass = (params.Target != nullptr && params.CascadeIndex == -1);
    // Disable depth clipping for orthographic CSM cascades and the orthographic RainShadowmap
    // so tall cliffs/roofs behind the near plane depth-clamp ("pancake") onto z = 0 instead of popping out.
    Engine::GAPI->GetRendererState().RasterizerState.DepthClipEnable = (params.CascadeIndex < 0 && !isRainShadowPass);
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    Engine::GAPI->GetRendererState().DepthState.SetDefault();
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::ECompareFunc::CF_COMPARISON_LESS_EQUAL;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();

    Engine::GAPI->ResetWorldTransform();
    Engine::GAPI->SetViewTransformXM( view );

    // Set shader
    SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
    SetActiveVertexShader( VShaderID::VS_Ex );

    bool linearDepth =
        (Engine::GAPI->GetRendererState().GraphicsState.FF_GSwitches &
            GSWITCH_LINEAR_DEPTH) != 0;
    if ( linearDepth ) {
        SetActivePixelShader( PShaderID::PS_LinDepth );
    }
    auto defaultPS = ActivePS;

    // Set constant buffer
    const float prevShadowAlphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    if ( !isRainShadowPass ) {
        Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = 170.0f / 255.0f; // zRnd_D3D uses 0xb0 = 170 as default alpha ref
    }
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();
    if ( !linearDepth ) {
        MaterialInfo defMaterialInfo = {};
        BindPerObjectMaterialCB( 2, &defMaterialInfo.buffer, sizeof( defMaterialInfo.buffer ) );
    }

    GSky* sky = Engine::GAPI->GetSky();
    ActivePS->GetBuffer( "Atmosphere" )
        .Update( &sky->GetAtmosphereCB() )
        .Bind();

    // Init drawcalls
    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    const XMMATRIX identityMatrix = XMMatrixIdentity();
    auto cbMatrices_PerInstances = ActiveVS->GetBuffer( "Matrices_PerInstances" )
        .Update( &identityMatrix, sizeof( identityMatrix ) )
        .Bind();

    float3 fPosition; XMStoreFloat3( fPosition.toXMFLOAT3(), position );
    DistortionTexture->BindToPixelShader( 0 );

    ActivePS->BindBuffer( "DIST_Distance", InfiniteRangeConstantBuffer.get() );

    UpdateRenderStates();

    auto enableCulling = Engine::GAPI->GetRendererState().RendererSettings.IsShadowFrustumCullingEnabled();

    bool colorWritesEnabled =
        Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled;
    float alphaRef = Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef;
    const Frustum* currentFrustum = nullptr;
    Frustum alwaysContainingFrustum;

    if ( params.CascadeIndex != -1 && params.CascadeCameraReplacements ) {
        currentFrustum = &params.CascadeCameraReplacements->at( params.CascadeIndex ).frustum;
    } else if ( Engine::GAPI->GetCameraReplacementPtr() != nullptr ) {
        currentFrustum = &Engine::GAPI->GetCameraReplacementPtr()->frustum;
    }

    if ( !currentFrustum || !currentFrustum->IsValid() ) {
        alwaysContainingFrustum = Frustum::AlwaysContainingFrustum();
        currentFrustum = &alwaysContainingFrustum;
    }

    const Frustum* worldMeshShadowFrustum = currentFrustum;
    const bool allowSunWindowCutouts = (params.CascadeIndex >= 0)
        && RenderingStage == DES_SHADOWMAP
        && IsSunDaylightActive();

    if ( Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh ) {
        TracyD3D11ZoneCGX( "Shadows::DrawWorldMesh" );
        auto _1 = RecordGraphicsEvent( GE_NAME( "Shadows::DrawWorldMesh" ) );
        cbMatrices_PerInstances.Update( &identityMatrix, sizeof( identityMatrix ) ).Bind();

        static thread_local std::vector<WorldMeshSectionInfo*> visibleSections;
        visibleSections.clear();
        Engine::GAPI->CollectVisibleSections( visibleSections, worldMeshShadowFrustum, false );

        if ( Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.FeatureSet.UseMDI ) {
            MeshInfo* wrappedWorldMesh = Engine::GAPI->GetWrappedWorldMesh();
            if ( wrappedWorldMesh
                && wrappedWorldMesh->MeshVertexBuffer
                && wrappedWorldMesh->MeshIndexBuffer
                && wrappedWorldMesh->MeshShadowIndexBuffer
                ) {
                ShadowPass_DrawWorldMesh_Indirect( visibleSections, worldMeshShadowFrustum, params.IncludeWater, allowSunWindowCutouts );
            } else {
                ShadowPass_DrawWorldMesh( visibleSections, worldMeshShadowFrustum, params.IncludeWater, allowSunWindowCutouts );
            }
        } else {
            ShadowPass_DrawWorldMesh( visibleSections, worldMeshShadowFrustum, params.IncludeWater, allowSunWindowCutouts );
        }
    }

    if ( Engine::GAPI->GetRendererState().RendererSettings.DrawVOBs ) {
        ZoneScopedN( "Shadows::DrawVOBs" );

        static std::vector<VobInfo*> potentialCasters;
        std::vector<VobInfo*>& vobs = potentialCasters;
        if (params.CascadeIndex != -1) {
            auto renderQueue = ShadowMaps->GetRenderQueue( params.CascadeIndex );
            renderQueue->ProcessQueue();

            vobs = renderQueue->GetVobs();
        } else {
            static std::vector<VobLightInfo*> _1;
            static std::vector<SkeletalVobInfo*> _2;
            potentialCasters.reserve(1024);
            potentialCasters.clear();

            LegacyRenderQueueProxy q(potentialCasters, _1, _2);
            RndCullContext ctx;
            ctx.queue = &q;
            ctx.cameraPosition = Engine::GAPI->GetCameraPosition();
            ctx.stage = RenderStage::STAGE_DRAW_WORLD;
            ctx.frustum = *currentFrustum;
            const auto& rs = Engine::GAPI->GetRendererState().RendererSettings;
            const bool isFarRainShadowPass = isRainShadowPass && Effects && (params.Target == Effects->GetRainShadowmapFar());
            ctx.drawDistances.OutdoorVobs = isFarRainShadowPass
                ? (std::max)( rs.OutdoorVobDrawRadius, 26000.0f )
                : (isRainShadowPass ? (std::max)( rs.OutdoorVobDrawRadius, 9000.0f ) : rs.OutdoorVobDrawRadius);
            ctx.drawDistances.OutdoorVobsSmall = isRainShadowPass ? (std::max)( rs.OutdoorSmallVobDrawRadius, 9000.0f ) : rs.OutdoorSmallVobDrawRadius;
            ctx.drawDistances.IndoorVobs = rs.IndoorVobDrawRadius;
            ctx.drawDistances.VisualFX = rs.GetEffectiveVisualFXDrawRadius();
            ctx.drawDistancesSq.OutdoorVobs = ctx.drawDistances.OutdoorVobs * ctx.drawDistances.OutdoorVobs;
            ctx.drawDistancesSq.OutdoorVobsSmall = ctx.drawDistances.OutdoorVobsSmall * ctx.drawDistances.OutdoorVobsSmall;
            ctx.drawDistancesSq.IndoorVobs = ctx.drawDistances.IndoorVobs * ctx.drawDistances.IndoorVobs;
            ctx.drawDistancesSq.VisualFX = ctx.drawDistances.VisualFX * ctx.drawDistances.VisualFX;
            ctx.drawFlags.DrawVOBs = rs.DrawVOBs;
            ctx.drawFlags.DrawMobs = !isFarRainShadowPass && rs.DrawMobs;
            ctx.drawFlags.EnableDynamicLighting = rs.EnableDynamicLighting;
            ctx.drawFlags.CullVobs = rs.DebugSettings.Culling.CullVobs;
            ctx.drawFlags.CollectIndoorVobs = true;
            ctx.drawFlags.CollectLargeVobs = true;
            ctx.drawFlags.CollectSmallVobs = !isFarRainShadowPass;
            ctx.drawFlags.CollectMobs = !isFarRainShadowPass;
            ctx.drawFlags.CollectLights = !isFarRainShadowPass;
            Engine::GAPI->CollectVisibleVobs( ctx );
        }

        // clear any residue of main render pass
        for ( auto const& staticMeshVisual : Engine::GAPI->GetStaticMeshVisuals() ) {
            staticMeshVisual.second->StartNewFrame();
        }

        for ( auto& it : vobs) {
            // process any vobs only visible in this cascade
            it->UpdateState();

            VobInstanceInfo vii = {};
            vii.world = it->WorldMatrix;
            vii.prevWorld = it->HasValidPrevMatrix ? it->PrevWorldMatrix : it->WorldMatrix;
            vii.color = it->GroundColor;
            if ( it->IndoorLightMask ) {
                vii.color = (vii.color & 0x00FFFFFFu) | 0x0D000000u;
            }
            vii.windStrenth = 0.0f;
            vii.canBeAffectedByPlayer = 0;

            zTAnimationMode aniMode = it->Vob->GetVisualAniMode();
            if ( aniMode != zVISUAL_ANIMODE_NONE ) {
                vii.canBeAffectedByPlayer = (!it->Vob->GetDynColl() ? 1.0f : 0.0f);
                GothicAPI::ProcessVobAnimation( it->Vob, aniMode, vii );
            }

            auto* meshVisual = reinterpret_cast<MeshVisualInfo*>(it->VisualInfo);
            meshVisual->Instances.push_back( vii );
            meshVisual->InstanceVobs.push_back( it );
        }

        TracyD3D11ZoneNX( "Shadows::DrawVOBs" );
        auto _1 = RecordGraphicsEvent( GE_NAME( "Shadows::DrawVOBs" ) );

        const size_t shadowInstanceCount = vobs.empty() ? 1 : vobs.size();
        const unsigned int vobInstStride = VobInstanceUploadStride();
        const unsigned int shadowInstancingBytes = static_cast<unsigned int>( shadowInstanceCount * vobInstStride );
        FrameInstancingAllocation shadowInstancingAlloc = AcquireFrameInstancingAllocation(
            m_ShadowVobInstancingPool, shadowInstancingBytes, "ShadowVobInstancingBuffer" );
        D3D11VertexBuffer* shadowInstancingBuffer = shadowInstancingAlloc.Buffer;
        unsigned int shadowInstancingOffset = shadowInstancingAlloc.OffsetInBytes;
        if ( !shadowInstancingBuffer ) {
            LogError() << "Failed to acquire shadow vob instancing buffer.";
            shadowInstancingBuffer = DynamicInstancingBuffer.get();
            shadowInstancingOffset = 0;
            if ( shadowInstancingBuffer && shadowInstancingBuffer->GetSizeInBytes() < shadowInstancingBytes ) {
                shadowInstancingBuffer->Init( nullptr, shadowInstancingBytes,
                    D3D11VertexBuffer::B_VERTEXBUFFER,
                    D3D11VertexBuffer::U_DYNAMIC,
                    D3D11VertexBuffer::CA_WRITE,
                    "ShadowVobInstancingBufferFallback" );
            }
        }

        std::vector<MeshVisualInfo*> activeVisuals;
        activeVisuals.reserve(256); // Reserve enough memory to avoid allocations
        for ( auto const& pair : Engine::GAPI->GetStaticMeshVisuals() ) {
            if ( !pair.second->Instances.empty() ) {
                activeVisuals.push_back(pair.second);
            }
        }

        // Apply instancing shader early so metadata indexing can be prepared before instance upload.
        SetActiveVertexShader( VShaderID::VS_ExInstancedObj );
        ActiveVS->Apply();
        const bool useWindMetadata = PrepareAndBindWindMetadata( activeVisuals );

        struct ShadowVobBatch {
            MeshVisualInfo* Visual = nullptr;
            std::vector<VobInstanceInfo> Instances;
            const std::vector<VobInstanceInfo>* SourceInstances = nullptr;
            unsigned int StartInstanceNum = 0;
            bool VegetationCardCull = false;

            const std::vector<VobInstanceInfo>& GetInstances() const {
                return SourceInstances ? *SourceInstances : Instances;
            }
        };
        std::vector<ShadowVobBatch> shadowBatches;
        shadowBatches.reserve( activeVisuals.size() );
        const auto& shadowRenderSettings =
            Engine::GAPI->GetRendererState().RendererSettings;
        const bool shadowVegetationCulling =
            shadowRenderSettings.GrassDetailsLevel < 4;
        for ( MeshVisualInfo* visual : activeVisuals ) {
            bool visualHasShadowCards = false;
            if ( shadowVegetationCulling
                && IsGrassDetailsCullVisual( visual->VisualName ) ) {
                AnalyzeVisualVegetationCards( visual );
                for ( const auto& [_, meshes] : visual->MeshesByTexture ) {
                    for ( MeshInfo* mesh : meshes ) {
                        if ( !mesh || !mesh->PreviousMorphPositions.empty() ) continue;

                        // Analyze both possible shadow sources. Alpha-tested
                        // vegetation draws regular indices; opaque casters can
                        // use ShadowIndices. The old preflight only inspected
                        // ShadowIndices and could therefore suppress culling
                        // for the actual alpha index variant.
                        if ( !mesh->Indices.empty() ) {
                            AnalyzeVegetationCards( mesh->Vertices, mesh->Indices,
                                mesh->VegetationCardCull );
                            visualHasShadowCards = visualHasShadowCards
                                || !mesh->VegetationCardCull.Cards.empty();
                        }
                        if ( !mesh->ShadowIndices.empty() ) {
                            AnalyzeVegetationCards( mesh->Vertices, mesh->ShadowIndices,
                                mesh->VegetationShadowCardCull );
                            visualHasShadowCards = visualHasShadowCards
                                || !mesh->VegetationShadowCardCull.Cards.empty();
                        }
                    }
                }
            }

            ShadowVobBatch batch;
            batch.Visual = visual;
            batch.SourceInstances = &visual->Instances;
            batch.VegetationCardCull = visualHasShadowCards;
            shadowBatches.push_back( std::move( batch ) );
        }

        byte* data = nullptr;
        UINT size = 0;
        bool shadowInstanceUploadSucceeded = false;
        const D3D11VertexBuffer::EMapFlags shadowMapMode = (shadowInstancingBuffer == DynamicInstancingBuffer.get())
            ? D3D11VertexBuffer::M_WRITE_DISCARD
            : D3D11VertexBuffer::M_WRITE_NO_OVERWRITE;
        if ( shadowInstancingBuffer && SUCCEEDED( shadowInstancingBuffer->Map( shadowMapMode,
            reinterpret_cast<void**>(&data), &size ) ) ) {
            UINT loc = 0;
            for ( auto& batch : shadowBatches ) {
                const auto& instances = batch.GetInstances();
                batch.StartInstanceNum = loc;
                CopyVobInstances( data + shadowInstancingOffset + loc * vobInstStride,
                    instances.data(), instances.size(), vobInstStride );
                loc += static_cast<UINT>(instances.size());
            }
            shadowInstancingBuffer->Unmap();
            shadowInstanceUploadSucceeded = true;
        } else {
            LogError() << "Failed to map dynamic instancing buffer for vobs.";
        }

        if ( !linearDepth )  // Only unbind when not rendering linear depth
        {
            // Unbind PS
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }

        GraphicsShaderConstantBuffer windBuffer = {};

        if ( ActiveVS ) {
            windBuffer = ActiveVS->GetBuffer( "WindParams" );
            windBuffer.Bind();
        }

        if ( windBuffer.GetRawBuffer() ) {
            g_windBuffer.windMetadataEnabled = useWindMetadata ? 1.0f : 0.0f;
            if ( useWindMetadata ) g_windBuffer.padding1 = 0.0f;
            UpdateCharacterInteractionPositions( g_windBuffer );
            windBuffer.Update( &g_windBuffer ).Bind();
        }

        UINT dynOffset[] = { shadowInstancingOffset };
        UINT dynuStride[] = { vobInstStride };

        // Draw all vobs the player currently sees
        D3D11PShader* currPs = nullptr;

        size_t numMeshesToDraw = 0;
        for ( auto const& batch : shadowBatches ) {
            if ( batch.GetInstances().empty() || !batch.Visual ) continue;
            for ( auto const& itt : batch.Visual->MeshesByTexture ) {
                const std::vector<MeshInfo*>& mlist = itt.second;
                if ( mlist.empty() ) continue;
                for ( unsigned int i = 0; i < mlist.size(); i++ ) {
                    ++numMeshesToDraw;
                }
            }
        }
        std::vector<std::tuple<ShadowVobBatch*, MeshKey, MeshInfo*, uint64_t>> instancedMeshesToDraw;
        instancedMeshesToDraw.reserve( numMeshesToDraw );

        for ( auto& batch : shadowBatches ) {
            if ( batch.GetInstances().empty() || !batch.Visual ) continue;
            for ( auto const& itt : batch.Visual->MeshesByTexture ) {
                const std::vector<MeshInfo*>& mlist = itt.second;

                uint64_t sortKeyBase = 0;
                if ( itt.first.Material && itt.first.Material->GetAniTexture() ) {
                    if ( itt.first.Material->GetAniTexture()->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                        continue; // cant draw if no texture
                    }
                    sortKeyBase = BuildSortKeyBase( itt.first.Material );
                }

                if ( mlist.empty() ) continue;
                for ( unsigned int i = 0; i < mlist.size(); i++ ) {
                    MeshInfo* mi = mlist[i];

                    instancedMeshesToDraw.emplace_back( &batch, itt.first, mi, sortKeyBase + mi->meshId );
                }
            }
        }

        std::sort( instancedMeshesToDraw.begin(), instancedMeshesToDraw.end(), []( const std::tuple<ShadowVobBatch*, MeshKey, MeshInfo*, uint64_t>& a, const std::tuple<ShadowVobBatch*, MeshKey, MeshInfo*, uint64_t>& b ) {
            return std::get<3>( a ) < std::get<3>( b );
        } );

        // Build 214's CPU-culling path is the baseline for CSM VOBs. The
        // experimental GPU compaction/geometry-arena path is intentionally
        // not used here; the existing shadow LOD selection below remains.
        ID3D11Buffer* shadowDrawInstanceBuffer = shadowInstancingBuffer->GetVertexBuffer().Get();
        ID3D11Buffer* lastShadowInstanceBuffer = nullptr;
        if ( shadowDrawInstanceBuffer ) {
            GetContext()->IASetVertexBuffers( 1, 1, &shadowDrawInstanceBuffer,
                dynuStride, dynOffset );
            lastShadowInstanceBuffer = shadowDrawInstanceBuffer;
        }

        zCTexture* previousTx = nullptr;
        ID3D11ShaderResourceView* previousShadowSrv = nullptr;
        MeshVisualInfo* lastWindVisual = nullptr;

        for ( size_t drawIndex = 0; drawIndex < instancedMeshesToDraw.size(); ++drawIndex ) {
            const auto& drawItem = instancedMeshesToDraw[drawIndex];
            ShadowVobBatch* shadowBatch = std::get<0>( drawItem );
            MeshVisualInfo* staticMeshVisual = shadowBatch ? shadowBatch->Visual : nullptr;
            const MeshKey& meshKey = std::get<1>( drawItem );
            MeshInfo* meshInfo = std::get<2>( drawItem );
            if ( !shadowBatch || !staticMeshVisual || !meshKey.Material || !meshInfo ) {
                continue;
            }
            if ( !useWindMetadata && windBuffer.GetRawBuffer() && lastWindVisual != staticMeshVisual ) {
                lastWindVisual = staticMeshVisual;
                g_windBuffer.minHeight = staticMeshVisual->BBox.Min.y;
                g_windBuffer.maxHeight = staticMeshVisual->BBox.Max.y;
                g_windBuffer.padding1 = IsGrassWindVisual( staticMeshVisual->VisualName ) ? 1.0f : 0.0f;
                windBuffer.Update( &g_windBuffer ).Bind();
            }

            zCTexture* tx = meshKey.Material->GetAniTexture();
            const bool directionalDaylightPass = (params.CascadeIndex >= 0)
                && RenderingStage == DES_SHADOWMAP
                && IsSunDaylightActive();
            const bool windowGlassMaterial = IsCityWindowFeatureReady()
                && IsWindowGlassMaterial( staticMeshVisual, tx );
            const bool indoorWindowGlass = directionalDaylightPass
                && windowGlassMaterial
                && IsIndoorWindowVisual( staticMeshVisual->VisualName );
            const bool outdoorWindowGlass = directionalDaylightPass
                && windowGlassMaterial
                && !IsIndoorWindowVisual( staticMeshVisual->VisualName );
            if ( outdoorWindowGlass ) {
                continue;
            }

            const bool isVegetation = shadowBatch->VegetationCardCull
                || (staticMeshVisual && IsGrassDetailsCullVisual( staticMeshVisual->VisualName ));
            bool bindTexture = tx
                && (isVegetation || indoorWindowGlass || tx->HasAlphaChannel() || colorWritesEnabled || meshKey.Material->HasAlphaTest());
            const bool isAlpha = bindTexture;

            // Bind texture
            if ( bindTexture ) {
                if ( tx->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                    continue;
                }
                MyDirectDrawSurface7* surface = tx->GetSurface();
                if ( isRainShadowPass && !linearDepth
                    && (isVegetation || IsRainPermeableFoliage( staticMeshVisual, tx, surface, windowGlassMaterial )) ) {
                    continue;
                }
                D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                ID3D11ShaderResourceView* shadowSrv = indoorWindowGlass
                    ? GetWindowGlassReplacementSRV()
                    : (engineTex ? engineTex->GetShaderResourceView().Get() : nullptr);
                if ( !shadowSrv && engineTex ) {
                    shadowSrv = engineTex->GetShaderResourceView().Get();
                }
                if ( !shadowSrv ) {
                    continue;
                }
                if ( previousTx != tx || previousShadowSrv != shadowSrv ) {
                    Context->PSSetShaderResources( 0, 1, &shadowSrv );
                    auto nextPs = defaultPS.get();
                    if ( currPs != nextPs ) {
                        currPs = nextPs;
                        currPs->Apply();
                    }
                    previousTx = tx;
                    previousShadowSrv = shadowSrv;
                }

            } else {
                if ( !linearDepth )  // Only unbind when not rendering linear depth
                {
                    // Unbind PS
                    if ( currPs != nullptr ) {
                        D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
                        currPs = nullptr;
                        previousTx = nullptr;
                        previousShadowSrv = nullptr;
                    }
                }
            }

            MeshInfo* mi = meshInfo;
            const bool useShadowLod = params.CascadeIndex >= 2
                && !isAlpha && !isVegetation && GetShadowLodIndexBuffer( mi ) != nullptr;
            ID3D11Buffer* wantedShadowInstanceBuffer =
                shadowInstancingBuffer->GetVertexBuffer().Get();
            if ( wantedShadowInstanceBuffer && wantedShadowInstanceBuffer != lastShadowInstanceBuffer ) {
                GetContext()->IASetVertexBuffers( 1, 1, &wantedShadowInstanceBuffer,
                    dynuStride, dynOffset );
                lastShadowInstanceBuffer = wantedShadowInstanceBuffer;
            }

            const auto vb = mi->MeshVertexBuffer;
            UINT offset[] = { 0 };
            UINT uStride[] = { sizeof( ExVertexStruct ) };
            ID3D11Buffer* buffers[1] = { vb->GetVertexBuffer().Get() };

            // A reduced vegetation index buffer must also be used for the
            // distant cascades. Otherwise the shadow-LOD path would restore
            // the removed grass cards in the shadow map.
            const bool wantsVegetationCardCull =
                shadowBatch->VegetationCardCull;
            D3D11VertexBuffer* ib = nullptr;
            unsigned int numIndices = 0;
            bool vegetationCardCull = false;
            if ( wantsVegetationCardCull ) {
                ib = mi->MeshIndexBuffer;
                numIndices = static_cast<unsigned int>( mi->Indices.size() );
                vegetationCardCull = GetVegetationCardCullDraw(
                    mi, false, ib, numIndices );
            }
            if ( !vegetationCardCull ) {
                ib = (useShadowLod && !isVegetation) ? mi->MeshShadowLodIndexBuffer
                    : GetShadowAwareIndexBuffer( mi, isAlpha );
                numIndices = (useShadowLod && !isVegetation)
                    ? GetShadowLodIndexCount( mi )
                    : GetShadowAwareIndexCount( mi, isAlpha );
            }
            if ( vegetationCardCull && numIndices == 0 ) {
                continue;
            }

            const auto numInstances = shadowBatch->GetInstances().size();
            const auto startInstanceNum = shadowBatch->StartInstanceNum;

            GetContext()->IASetVertexBuffers( 0, 1, buffers, uStride, offset );

            D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), ib->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

            unsigned int max =
                Engine::GAPI->GetRendererState().RendererSettings.MaxNumFaces * 3;
            numIndices = max != 0 ? (numIndices < max ? numIndices : max) : numIndices;
            size_t submittedTriangles = numIndices / 3;
            GetContext()->DrawIndexedInstanced( static_cast<UINT>( numIndices ),
                static_cast<UINT>( numInstances ), 0, 0, static_cast<UINT>( startInstanceNum ) );

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles +=
                submittedTriangles * numInstances;

            Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnVobs += 1;
        }

        if ( useWindMetadata ) {
            UnbindWindMetadata();
        }

        for ( auto [_, sm] : Engine::GAPI->GetStaticMeshVisuals() ) {
            sm->StartNewFrame();
        }
    }

    // Animated characters are sub-texel in the far CSM cascades but still pay
    // the full skinning and draw cost. Keep all characters in cascade 0 and
    // only the hero/near actors in cascade 1; cascades 2+ use static casters.
    const bool skeletalCascadeRelevant = params.CascadeIndex < 0 || params.CascadeIndex <= 1;
    if ( Engine::GAPI->GetRendererState().RendererSettings.DrawSkeletalMeshes
        && skeletalCascadeRelevant ) {
        ZoneScopedN( "Shadows::DrawSkeletalMeshes" );
        auto _1 = RecordGraphicsEvent( GE_NAME( "Shadows::DrawSkeletalMeshes" ) );

        auto skeletalRadiusSq = Engine::GAPI->GetRendererState().RendererSettings.SkeletalMeshDrawRadius
            * Engine::GAPI->GetRendererState().RendererSettings.SkeletalMeshDrawRadius;
        XMVECTOR vSkeletalRadiusSq = XMVectorReplicate(skeletalRadiusSq);

        // Draw skeletal meshes

        static std::vector<SkeletalVobInfo*> animatedSkeletalMeshVobs;
        animatedSkeletalMeshVobs.clear();

        for ( auto const& skeletalMeshVob : Engine::GAPI->GetSkeletalMeshVobs() ) {
            if ( !skeletalMeshVob->VisualInfo ) continue;

            // Ghosts shouldn't have shadows
            if ( skeletalMeshVob->Vob->GetVisualAlpha() && skeletalMeshVob->Vob->GetVobTransparency() < 0.7f ) {
                continue;
            }

            if ( params.CascadeIndex == 1 && skeletalMeshVob->Vob != Engine::GAPI->GetPlayerVob() ) {
                constexpr float secondCascadeActorRadius = 4000.0f;
                const XMVECTOR cameraDelta = skeletalMeshVob->Vob->GetPositionWorldXM()
                    - Engine::GAPI->GetCameraPositionXM();
                if ( XMVectorGetX( XMVector3LengthSq( cameraDelta ) )
                    > secondCascadeActorRadius * secondCascadeActorRadius ) {
                    continue;
                }
            }

            if ( XMVector3Greater(XMVector3LengthSq( skeletalMeshVob->Vob->GetPositionWorldXM() - position ), vSkeletalRadiusSq) ) {
                continue;  // Skip out of range
            }

            if ( enableCulling ) {
                if ( !currentFrustum->Intersects( skeletalMeshVob->Vob->GetBBox()) ) {
                    // Not hitting our frustum and not the active view.
                    continue;
                }
            }

            animatedSkeletalMeshVobs.push_back( skeletalMeshVob );
        }
        bool drawAttachments = true;
        if ( Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveShadowFrustumCullingMode()
            == GothicRendererSettings::E_ShadowFrustumCulling::SHD_FRUSTUM_CULLING_AGGRESSIVE ) {
            drawAttachments = params.CascadeIndex <= 1; // skip attachments on higher cascades, player won't notice, hopefully
        }
        // we should not need to update the skeletal meshes again, as they were updated before drawing the main scene
        DrawSkeletalMeshVobs( animatedSkeletalMeshVobs, FLT_MAX, false, drawAttachments );
    }

    Engine::GAPI->GetRendererState().GraphicsState.FF_AlphaRef = prevShadowAlphaRef;

    Engine::GAPI->GetRendererState().RasterizerState.DepthClipEnable = oldDepthClipEnable;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    Engine::GAPI->GetRendererState().BlendState.ColorWritesEnabled = true;
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
}

/** Update morph mesh visual */
void D3D11GraphicsEngine::UpdateMorphMeshVisual() {
    const auto& staticMeshVisuals = Engine::GAPI->GetStaticMeshVisuals();

    for ( auto const& staticMeshVisual : staticMeshVisuals ) {
        if ( !staticMeshVisual.second->MorphMeshVisual ) continue;
        if ( staticMeshVisual.second->Instances.empty() ) continue;
        WorldConverter::UpdateMorphMeshVisual( staticMeshVisual.second->MorphMeshVisual, staticMeshVisual.second );
    }
}
namespace {
    void UpdateMorphMeshVisuals( std::vector<MeshVisualInfo*>& staticMeshVisuals ) {
        for ( auto const& staticMeshVisual : staticMeshVisuals ) {
            if ( !staticMeshVisual->MorphMeshVisual ) continue;
            if ( staticMeshVisual->Instances.empty() ) continue;
            WorldConverter::UpdateMorphMeshVisual( staticMeshVisual->MorphMeshVisual, staticMeshVisual );
        }
    }
}

bool D3D11GraphicsEngine::PrepareAndBindWindMetadata( const std::vector<MeshVisualInfo*>& activeVisuals ) {
    if ( !ActiveVS || activeVisuals.empty() ) {
        return false;
    }

    if ( ActiveVS->GetInputIndex( "WindMetaData" ) == -1 ) {
        return false;
    }

    m_WindMetadataStaging.clear();
    size_t instanceCount = 0;
    for ( const MeshVisualInfo* visual : activeVisuals ) {
        instanceCount += visual ? visual->Instances.size() : 0;
    }
    m_WindMetadataStaging.reserve( instanceCount );

    auto tryBuildGroundPlane = []( const XMFLOAT3& gp0, const XMFLOAT3& gp1, const XMFLOAT3& gp2, XMFLOAT4& outPlane ) -> bool {
        const XMVECTOR p0 = XMVectorSet( gp0.x, gp0.y, gp0.z, 0.0f );
        const XMVECTOR p1 = XMVectorSet( gp1.x, gp1.y, gp1.z, 0.0f );
        const XMVECTOR p2 = XMVectorSet( gp2.x, gp2.y, gp2.z, 0.0f );
        XMVECTOR normal = XMVector3Cross( XMVectorSubtract( p1, p0 ), XMVectorSubtract( p2, p0 ) );
        const float lengthSq = XMVectorGetX( XMVector3LengthSq( normal ) );
        if ( lengthSq <= 1.0e-8f ) {
            return false;
        }
        normal = XMVector3Normalize( normal );
        if ( XMVectorGetY( normal ) < 0.0f ) {
            normal = XMVectorNegate( normal );
        }
        XMFLOAT3 n;
        XMStoreFloat3( &n, normal );
        // Only terrain-like upward slopes are safe wind & snow ground anchors.
        if ( n.y < 0.45f ) {
            return false;
        }
        outPlane = XMFLOAT4( n.x, n.y, n.z, -XMVectorGetX( XMVector3Dot( normal, p0 ) ) );
        return true;
    };
    size_t remainingGroundTraces = 48;

    for ( MeshVisualInfo* visual : activeVisuals ) {
        if ( !visual ) {
            continue;
        }
        const float grassShear = IsGrassWindVisual( visual->VisualName ) ? 1.0f : 0.0f;

        for ( size_t i = 0; i < visual->Instances.size(); ++i ) {
            VobWindMetadata metadata = {};
            metadata.MinHeight = visual->BBox.Min.y;
            metadata.MaxHeight = visual->BBox.Max.y;
            metadata.HorizontalExtent = float2(
                std::max( (visual->BBox.Max.x - visual->BBox.Min.x) * 0.5f, 0.001f ),
                std::max( (visual->BBox.Max.z - visual->BBox.Min.z) * 0.5f, 0.001f ) );
            metadata.GrassShear = grassShear;

            // Ground polygon vertices are already in world space. Reuse Gothic's
            // placement polygon when valid, and fall back once per VOB to a BVH
            // world-mesh trace when decorative grass has no GroundPoly attached.
            if ( metadata.GrassShear > 0.5f && i < visual->InstanceVobs.size() ) {
                VobInfo* vobInfo = visual->InstanceVobs[i];
                if ( vobInfo && !vobInfo->WindGroundPlaneInitialized ) {
                    zCPolygon* ground = vobInfo->Vob ? vobInfo->Vob->GetGroundPoly() : nullptr;
                    vobInfo->WindGroundPolygon = ground;
                    vobInfo->WindGroundPlane = {};
                    bool resolvedPlane = false;
                    zCVertex** vertices = ground ? ground->getVertices() : nullptr;
                    if ( ground && ground->GetNumPolyVertices() >= 3 && vertices
                        && vertices[0] && vertices[1] && vertices[2] ) {
                        XMFLOAT4 candidatePlane = {};
                        if ( tryBuildGroundPlane(
                            XMFLOAT3( vertices[0]->Position.x, vertices[0]->Position.y, vertices[0]->Position.z ),
                            XMFLOAT3( vertices[1]->Position.x, vertices[1]->Position.y, vertices[1]->Position.z ),
                            XMFLOAT3( vertices[2]->Position.x, vertices[2]->Position.y, vertices[2]->Position.z ),
                            candidatePlane ) && vobInfo->Vob ) {
                            const XMFLOAT3 vobPos = vobInfo->Vob->GetPositionWorld();
                            const float signedDist = candidatePlane.x * vobPos.x
                                + candidatePlane.y * vobPos.y
                                + candidatePlane.z * vobPos.z
                                + candidatePlane.w;
                            if ( std::fabs( signedDist ) <= 200.0f ) {
                                vobInfo->WindGroundPlane = candidatePlane;
                                resolvedPlane = true;
                            }
                        }
                    }

                    if ( !resolvedPlane && Engine::GAPI && vobInfo->Vob ) {
                        if ( remainingGroundTraces > 0 ) {
                            --remainingGroundTraces;
                            const zTBBox3D bbox = vobInfo->Vob->GetBBox();
                            const XMFLOAT3 vobPos = vobInfo->Vob->GetPositionWorld();
                            const float startY = (std::min)(
                                bbox.Max.y + 20.0f,
                                (std::max)( vobPos.y + 75.0f, 0.5f * (bbox.Min.y + bbox.Max.y) + 45.0f ) );
                            const XMFLOAT3 traceOrigin(
                                0.5f * (bbox.Min.x + bbox.Max.x),
                                startY,
                                0.5f * (bbox.Min.z + bbox.Max.z) );
                            XMFLOAT3 worldHit = {};
                            XMFLOAT3 hitTriangle[3] = {};
                            const float maxDrop = (std::max)( 220.0f, (bbox.Max.y - bbox.Min.y) + 120.0f );
                            if ( Engine::GAPI->TraceWorldMesh( traceOrigin, XMFLOAT3( 0.0f, -1.0f, 0.0f ),
                                    worldHit, nullptr, hitTriangle, nullptr, nullptr, nullptr, true )
                                && worldHit.y <= traceOrigin.y
                                && (traceOrigin.y - worldHit.y) <= maxDrop ) {
                                tryBuildGroundPlane( hitTriangle[0], hitTriangle[1], hitTriangle[2], vobInfo->WindGroundPlane );
                            }
                            vobInfo->WindGroundPlaneInitialized = true;
                        }
                    } else {
                        vobInfo->WindGroundPlaneInitialized = true;
                    }
                }
                if ( vobInfo ) metadata.GroundPlane = vobInfo->WindGroundPlane;
            }

            visual->Instances[i].GP_Slot = static_cast<DWORD>(m_WindMetadataStaging.size());
            m_WindMetadataStaging.push_back( metadata );
        }
    }

    if ( m_WindMetadataStaging.empty() ) {
        return false;
    }

    const UINT requiredSize = static_cast<UINT>(m_WindMetadataStaging.size() * sizeof( VobWindMetadata ));

    if ( !WindMetadataBuffer || WindMetadataBuffer->GetSizeInBytes() < requiredSize ) {
        WindMetadataBuffer = std::make_unique<D3D11VertexBuffer>();
        if ( XR_SUCCESS != WindMetadataBuffer->Init(
            nullptr,
            requiredSize,
            D3D11VertexBuffer::B_SHADER_RESOURCE,
            D3D11VertexBuffer::U_DEFAULT,
            D3D11VertexBuffer::CA_NONE,
            "WindMetadataBuffer",
            sizeof( VobWindMetadata ) ) ) {
            WindMetadataBuffer.reset();
            return false;
        }

        SetDebugName( WindMetadataBuffer->GetShaderResourceView().Get(), "WindMetadataBuffer->ShaderResourceView" );
        SetDebugName( WindMetadataBuffer->GetVertexBuffer().Get(), "WindMetadataBuffer->Buffer" );
    }

    if ( XR_SUCCESS != WindMetadataBuffer->UpdateBufferSubresource( m_WindMetadataStaging.data(), requiredSize ) ) {
        return false;
    }

    ActiveVS->BindResource( "WindMetaData", WindMetadataBuffer->GetShaderResourceView().Get() );
    return true;
}

void D3D11GraphicsEngine::UnbindWindMetadata() {
    if ( ActiveVS ) {
        ActiveVS->BindResource( "WindMetaData", nullptr );
    }
}

/** Updates wind direction and set time for shader */
void D3D11GraphicsEngine::ApplyWindProps( VS_ExConstantBuffer_Wind& windBuff ) {
    // Changing wind direction settings
    constexpr float CHANGE_INTERVAL_MIN = 10.0f; // seconds min
    constexpr float CHANGE_INTERVAL_MAX = 35.0f; // seconds max
    constexpr float BLEND_TIME_SEC = 5.0f; // (4 seconds to change direction)

    static XMVECTOR currentDir = XMVectorSet( 0.3f, 0.15f, 0.5f, 0.0f ); // base and current direction

    static XMVECTOR targetDir = currentDir;
    static float timeToNext = CHANGE_INTERVAL_MIN;

    float dt = Engine::GAPI->GetFrameTimeSec();
    timeToNext -= dt;

    // This code randomly creates wind direction in time
    if ( timeToNext <= 0.0f ) {
        XMVECTOR baseDir = XMVector3Normalize( currentDir );
        float baseYaw = atan2f( XMVectorGetZ( baseDir ), XMVectorGetX( baseDir ) );
        float basePitch = asinf( XMVectorGetY( baseDir ) );

        float azimuthOffset = -XM_PIDIV2 + (static_cast<float>(std::rand()) / RAND_MAX) * XM_PI; //random angle -pi/2 to pi/2
        float newYaw = baseYaw + azimuthOffset;

        XMVECTOR horiz = XMVectorSet( cosf( newYaw ), 0.0f, sinf( newYaw ), 0.0f );
        horiz = XMVector3Normalize( horiz );

        float sinPitch = sinf( basePitch );
        XMVECTOR newDir = XMVectorSet( XMVectorGetX( horiz ), sinPitch, XMVectorGetZ( horiz ), 0.0f );
        targetDir = XMVector3Normalize( newDir );
        timeToNext = CHANGE_INTERVAL_MIN + (static_cast<float>(std::rand()) / RAND_MAX) * (CHANGE_INTERVAL_MAX - CHANGE_INTERVAL_MIN);
    }

    float lerpT = dt / BLEND_TIME_SEC;

    // Smoothly turns wind's direction when it is changing
    currentDir = XMVector3Normalize( XMVectorLerp( currentDir, targetDir, lerpT ) );

    // Sets wind dir to const buffer
    XMStoreFloat3( reinterpret_cast<XMFLOAT3*>(&windBuff.windDir), currentDir );

    const auto& settings = Engine::GAPI->GetRendererState().RendererSettings;
    windBuff.windEnabled = settings.AreWindEffectsEnabled() ? 1.0f : 0.0f;
    windBuff.influenceEnabled = settings.HeroAffectsObjects ? 1.0f : 0.0f;
    // Metadata is selected per draw and is reset before each VOB batch.
    windBuff.windMetadataEnabled = 0.0f;
    windBuff.accurateWindVelocity = settings.Upscaler
        == GothicRendererSettings::UPSCALER_FSR_3 ? 1.0f : 0.0f;
    XMStoreFloat4( reinterpret_cast<XMFLOAT4*>(&windBuff.cameraWorldPosition),
        XMVectorSetW( Engine::GAPI->GetCameraPositionXM(), 1.0f ) );
    windBuff.characterInteractionStrength =
        settings.HeroAffectsObjects ? 1.0f : 0.0f;
    windBuff.characterInteractionRange = BUILD_213_CHARACTER_INTERACTION_RANGE;

    static float WindGlobalTime = 0.0f;

    // Full storm gusts apply only to liquid rain; snowfall keeps a calm winter breeze.
    const float liquidRainWeight = std::clamp( Engine::GAPI->GetLiquidRainFXWeight(), 0.0f, 1.0f );
    const float snowWeight = std::clamp( Engine::GAPI->GetSnowFXWeight(), 0.0f, 1.0f );

    constexpr float rainMaxStrengthMultiplier = 2.75f;
    constexpr float rainMaxSpeedMultiplier = 2.15f;
    constexpr float snowMaxStrengthMultiplier = 1.15f;
    constexpr float snowMaxSpeedMultiplier = 1.05f;

    const float precipStrengthMultiplier = 1.0f
        + liquidRainWeight * (rainMaxStrengthMultiplier - 1.0f)
        + snowWeight * (snowMaxStrengthMultiplier - 1.0f);
    const float precipSpeedMultiplier = 1.0f
        + liquidRainWeight * (rainMaxSpeedMultiplier - 1.0f)
        + snowWeight * (snowMaxSpeedMultiplier - 1.0f);

    // UI-normalized wind strength: 1.0 keeps the former effective strength of 2.0.
    vobAnimation_WindStrength = precipStrengthMultiplier
        * settings.WindEffectsStrength
        * 2.0f;

    const float prevWindGlobalTime = WindGlobalTime;
    WindGlobalTime += dt * (1.5f * precipSpeedMultiplier);
    windBuff.globalTime = WindGlobalTime;
    windBuff.prevGlobalTime = prevWindGlobalTime;
}

/** Draws the static vobs instanced */
XRESULT D3D11GraphicsEngine::DrawVOBsInstanced() {
    const auto& renderSettings = Engine::GAPI->GetRendererState().RendererSettings;
    auto& vobs = m_CollectedCameraVobs;
    auto& mobs = m_CollectedCameraMobs;

    {
        TracyD3D11ZoneCGX( "DrawVOBsInstanced" );
        auto _scopeDrawVOBsInstanced = RecordGraphicsEvent( GE_NAME( "DrawVOBsInstanced" ) );
        SetDefaultStates();

        SetActivePixelShader( PShaderID::PS_Diffuse );
        SetActiveVertexShader( VShaderID::VS_ExInstancedObj );

        // Set constant buffer
        ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
            .Update( &Engine::GAPI->GetRendererState().GraphicsState )
            .Bind();

        if ( GSky* sky = Engine::GAPI->GetSky() ) {
            ActivePS->GetBuffer( "Atmosphere" )
                .Update( &sky->GetAtmosphereCB() )
                .Bind();
        }

        // Use default material info for now
        MaterialInfo defInfo = {};
        UINT materialInfoSlot = ActivePS->GetBuffer( "MI_MaterialInfo" ).GetSlot();
        BindPerObjectMaterialCB( materialInfoSlot, &defInfo.buffer, sizeof( defInfo.buffer ) );

        XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
        Engine::GAPI->SetViewTransformXM( view );

        if ( renderSettings.WireframeVobs ) {
            Engine::GAPI->GetRendererState().RasterizerState.Wireframe = true;
        }

        // Init drawcalls
        SetupVS_ExMeshDrawCall();
        SetupVS_ExConstantBuffer();

        GraphicsShaderConstantBuffer windBuffer = {};

        if ( ActiveVS ) {
            windBuffer = ActiveVS->GetBuffer( "WindParams" );
            windBuffer.Bind();
        }

        auto DIST_DistanceSlot = ActivePS->GetInputIndex( "DIST_Distance" );

        bool isZPrepass = RenderingStage == D3D11ENGINE_RENDER_STAGE::DES_Z_PRE_PASS;

        if ( !isZPrepass ) {
            m_AlphaMeshes.clear();
            m_WindowAlphaMeshes.clear();
            m_AlphaMeshes.reserve( 64 );
            m_WindowAlphaMeshes.reserve( 16 );
        }

        if ( isZPrepass ) {
            D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
        }

        if ( renderSettings.DrawVOBs ||
            renderSettings.EnableDynamicLighting ) {
            if ( !m_FrameGeometryCache.vobInstancesUploaded )
                EnsureFrameVobVisibilityCollected();
        }

        if ( renderSettings.DrawVOBs ) {
            auto _1 = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "DrawVOBsInstanced->DrawVOBs" ) );
            TracyD3D11ZoneCGX( "DrawVOBsInstanced->VOBs" );

            auto& cache = m_FrameGeometryCache;
            D3D11VertexBuffer* instancingBuffer = cache.MainVobInstancingBuffer;

            if ( !cache.vobInstancesUploaded ) {
                ZoneScopedN( "DrawVOBsInstanced::BuildInstanceCache" );
                auto _scopeBuildInstanceCache = RecordGraphicsEvent( GE_NAME( "DrawVOBsInstanced::BuildInstanceCache" ) );
                // Build active visuals from Instances populated by CollectVisibleVobs above
                std::vector<MeshVisualInfo*> activeVisuals;
                activeVisuals.reserve( 256 );
                for ( auto const& pair : Engine::GAPI->GetStaticMeshVisuals() ) {
                    if ( !pair.second->Instances.empty() ) {
                        activeVisuals.push_back( pair.second );
                    }
                }

                if ( renderSettings.AnimateStaticVobs ) {
                    UpdateMorphMeshVisuals( activeVisuals );
                }

                cache.vobWindMetadataPrepared = PrepareAndBindWindMetadata( activeVisuals );
                cache.vobWindMetadata.clear();
                if ( cache.vobWindMetadataPrepared ) {
                    cache.vobWindMetadata = m_WindMetadataStaging;
                }

                // Snapshot visuals + instance data into cache so subsequent passes
                // don't rely on MeshVisualInfo::Instances, which may be mutated by shadow passes
                cache.vobVisuals.clear();
                cache.vobVisuals.reserve( activeVisuals.size() + 16 );
                {
                    UINT loc = 0;
                    auto appendCachedVisual = [&cache, &loc](
                        MeshVisualInfo* visual,
                        std::vector<VobInstanceInfo>&& instances,
                        bool windowFallbackOpaque,
                        bool vegetationCardCull = false ) {
                        if ( instances.empty() )
                            return;
                        FrameGeometryCache::CachedVobVisual cv;
                        cv.Visual = visual;
                        cv.Instances = std::move( instances );
                        cv.StartInstanceNum = loc;
                        cv.WindowFallbackOpaque = windowFallbackOpaque;
                        cv.VegetationCardCull = vegetationCardCull;
                        loc += static_cast<UINT>(cv.Instances.size());
                        cache.vobVisuals.push_back( std::move( cv ) );
                    };

                    const bool vegetationCullingEnabled =
                        renderSettings.GrassDetailsLevel < 4;
                    for ( auto smv : activeVisuals ) {
                        bool vegetationVisualHasCards = false;
                        if ( vegetationCullingEnabled
                            && IsGrassDetailsCullVisual( smv->VisualName ) ) {
                            AnalyzeVisualVegetationCards( smv );
                            for ( const auto& [_, meshes] : smv->MeshesByTexture ) {
                                for ( MeshInfo* mesh : meshes ) {
                                    if ( !mesh || !mesh->PreviousMorphPositions.empty()
                                        || mesh->Indices.empty() ) {
                                        continue;
                                    }
                                    AnalyzeVegetationCards( mesh->Vertices, mesh->Indices,
                                        mesh->VegetationCardCull );
                                    vegetationVisualHasCards = vegetationVisualHasCards
                                        || !mesh->VegetationCardCull.Cards.empty();
                                }
                            }
                        }

                        if ( vegetationVisualHasCards ) {
                            appendCachedVisual( smv,
                                std::vector<VobInstanceInfo>( smv->Instances ), false, true );
                            continue;
                        }

                        const bool scopedWindowVisual = IsCityWindowFeatureReady()
                            && IsWindowGlassVisual( smv->VisualName );
                        if ( !scopedWindowVisual
                            || smv->InstanceVobs.size() != smv->Instances.size() ) {
                            appendCachedVisual( smv,
                                std::vector<VobInstanceInfo>( smv->Instances ), false );
                            continue;
                        }

                        std::vector<VobInstanceInfo> transparentInstances;
                        std::vector<VobInstanceInfo> fallbackInstances;
                        transparentInstances.reserve( smv->Instances.size() );
                        fallbackInstances.reserve( smv->Instances.size() );
                        for ( size_t instanceIndex = 0;
                            instanceIndex < smv->Instances.size(); ++instanceIndex ) {
                            const VobInfo* instanceVob = smv->InstanceVobs[instanceIndex];
                            const bool opaqueFallback = instanceVob
                                && instanceVob->CityWindowValidationInitialized
                                && !instanceVob->CityWindowTransparencyValid;
                            (opaqueFallback ? fallbackInstances : transparentInstances)
                                .push_back( smv->Instances[instanceIndex] );
                        }

                        appendCachedVisual( smv, std::move( transparentInstances ), false );
                        appendCachedVisual( smv, std::move( fallbackInstances ), true );
                    }
                }

                unsigned int totalInstances = 0;
                for ( const auto& cv : cache.vobVisuals ) {
                    totalInstances += static_cast<unsigned int>(cv.Instances.size());
                }

                const unsigned int vobInstStride = VobInstanceUploadStride();
                const unsigned int requiredBytes = (totalInstances > 0 ? totalInstances : 1u) * vobInstStride;
                FrameInstancingAllocation mainInstancingAlloc = AcquireFrameInstancingAllocation( m_MainVobInstancingPool,
                    requiredBytes, "MainVobInstancingBuffer" );
                instancingBuffer = mainInstancingAlloc.Buffer;
                if ( !instancingBuffer ) {
                    LogError() << "Failed to acquire main vob instancing buffer.";
                    return XR_FAILED;
                }

                byte* data;
                UINT size;

                if ( SUCCEEDED( instancingBuffer->Map( D3D11VertexBuffer::M_WRITE_NO_OVERWRITE,
                    reinterpret_cast<void**>(&data), &size ) ) ) {
                    for ( auto const& cv : cache.vobVisuals ) {
                        CopyVobInstances( data + mainInstancingAlloc.OffsetInBytes + cv.StartInstanceNum * vobInstStride,
                            cv.Instances.data(), cv.Instances.size(), vobInstStride );
                    }
                    instancingBuffer->Unmap();
                } else {
                    LogError() << "Failed to map dynamic instancing buffer for vobs.";
                }

                cache.MainVobInstancingBuffer = instancingBuffer;
                cache.MainVobInstancingBufferOffset = mainInstancingAlloc.OffsetInBytes;

                size_t numMeshesToDraw = 0;
                for ( auto const& cv : cache.vobVisuals ) {
                    for ( auto const& itt : cv.Visual->MeshesByTexture ) {
                        numMeshesToDraw += itt.second.size();
                    }
                }

                cache.sortedInstancedMeshes.clear();
                cache.sortedInstancedMeshes.reserve( numMeshesToDraw );

                for ( unsigned int visualIndex = 0; visualIndex < cache.vobVisuals.size(); ++visualIndex ) {
                    const auto& cv = cache.vobVisuals[visualIndex];
                    for ( auto const& itt : cv.Visual->MeshesByTexture ) {
                        const std::vector<MeshInfo*>& mlist = itt.second;
                        if ( mlist.empty() ) continue;

                        FrameGeometryCache::SortKeyBuilder sortKeyBase{ 0 };
                        if ( itt.first.Material ) {
                            const auto alphaFunc = itt.first.Material->GetAlphaFunc();
                            if ( alphaFunc > zMAT_ALPHA_FUNC_NONE && alphaFunc != zMAT_ALPHA_FUNC_TEST ) {
                                sortKeyBase.withAlphaType(2);
                            } else if ( alphaFunc == zMAT_ALPHA_FUNC_TEST ) {
                                sortKeyBase.withAlphaType(1);
                            }
                        }
                        if ( itt.first.Texture ) {
                            if ( itt.first.Texture->HasAlphaChannel() && sortKeyBase.GetAlphaType() == 0 ) {
                                sortKeyBase.withAlphaType(1);
                            }
                            sortKeyBase.withTexture(reinterpret_cast<size_t>(itt.first.Texture));
                        }

                        for ( MeshInfo* mi : mlist ) {
                            if ( !mi ) continue;

                            FrameGeometryCache::SortKeyBuilder meshSortKey = sortKeyBase; // copy current base key
                            meshSortKey.withMesh(mi->meshId);

                            FrameGeometryCache::CachedInstancedMeshDraw drawItem;
                            drawItem.VisualIndex = visualIndex;
                            drawItem.Mesh = itt.first;
                            drawItem.MeshEntry = mi;
                            drawItem.sortKey = meshSortKey;

                            cache.sortedInstancedMeshes.push_back( drawItem );
                        }
                    }
                }

                std::sort( cache.sortedInstancedMeshes.begin(), cache.sortedInstancedMeshes.end(),
                    []( const FrameGeometryCache::CachedInstancedMeshDraw& a, const FrameGeometryCache::CachedInstancedMeshDraw& b ) {
                        return a.sortKey < b.sortKey;
                    } );


                if ( !vobs.empty() ) {
                    RenderedVobs.insert( RenderedVobs.end(), vobs.begin(), vobs.end() );
                }

                cache.vobInstancesUploaded = true;
            } else {
                instancingBuffer = cache.MainVobInstancingBuffer;
            }

            if ( !instancingBuffer ) {
                LogError() << "Missing main vob instancing buffer in cache.";
                return XR_FAILED;
            }

            bool useWindMetadata = false;
            if ( cache.vobWindMetadataPrepared
                && ActiveVS
                && ActiveVS->GetInputIndex( "WindMetaData" ) != -1
                && !cache.vobWindMetadata.empty() ) {
                const UINT requiredSize = static_cast<UINT>(cache.vobWindMetadata.size() * sizeof( VobWindMetadata ));

                if ( !WindMetadataBuffer || WindMetadataBuffer->GetSizeInBytes() < requiredSize ) {
                    WindMetadataBuffer = std::make_unique<D3D11VertexBuffer>();
                    if ( XR_SUCCESS != WindMetadataBuffer->Init(
                        nullptr,
                        requiredSize,
                        D3D11VertexBuffer::B_SHADER_RESOURCE,
                        D3D11VertexBuffer::U_DEFAULT,
                        D3D11VertexBuffer::CA_NONE,
                        "WindMetadataBuffer",
                        sizeof( VobWindMetadata ) ) ) {
                        WindMetadataBuffer.reset();
                    } else {
                        SetDebugName( WindMetadataBuffer->GetShaderResourceView().Get(), "WindMetadataBuffer->ShaderResourceView" );
                        SetDebugName( WindMetadataBuffer->GetVertexBuffer().Get(), "WindMetadataBuffer->Buffer" );
                    }
                }

                if ( WindMetadataBuffer
                    && XR_SUCCESS == WindMetadataBuffer->UpdateBufferSubresource( cache.vobWindMetadata.data(), requiredSize )
                    && WindMetadataBuffer->GetShaderResourceView().Get() ) {
                    ActiveVS->BindResource( "WindMetaData", WindMetadataBuffer->GetShaderResourceView().Get() );
                    useWindMetadata = true;
                } else {
                    UnbindWindMetadata();
                }
            } else {
                UnbindWindMetadata();
            }

            if ( windBuffer.GetRawBuffer() ) {
                g_windBuffer.windMetadataEnabled = useWindMetadata ? 1.0f : 0.0f;
                if ( useWindMetadata ) g_windBuffer.padding1 = 0.0f;
                UpdateCharacterInteractionPositions( g_windBuffer );
                windBuffer.Update( &g_windBuffer ).Bind();
            }

            float cachedSmallVobRadius = -1.0f;
            float cachedVobRadius = -1.0f;
            // Ensure we have correct Constantbuffer for eventual Alphatest stuff.
            const PShaderID activeNormalmappedAlphaTest =
                ((Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveNormalmaps()
                  && Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveNormalmapStrength() > 0.0001f)
                 || Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveDisplacementStrength() > 0.0001f)
                ? PShaderID::PS_DiffuseNormalmappedAlphaTest
                : PShaderID::PS_DiffuseAlphaTest;
            ShaderManager->GetPShader( activeNormalmappedAlphaTest )
                ->GetBuffer( "FFPipelineConstantBuffer" )
                .Update( &Engine::GAPI->GetRendererState().GraphicsState )
                .Bind();

            if ( isZPrepass ) {
                // force alpha testing for vobs in prepass.
                SetActivePixelShader( PShaderID::PS_DiffuseAlphaTestShadows );
                D3D11PipelineStateCache::SetPixelShader( Context.Get(), nullptr );
            }

            MaterialInfo* lastMatInfo = nullptr;
            bool lastSnowMatGroup = false;
            float lastMaterialClassMarker = 999.0f;
            bool lastOilLampEmissiveTexture = false;
            bool lastWindowGlassSplit = false;

            zCTexture* lastTex = nullptr;
            ID3D11ShaderResourceView* lastDiffuseTex = nullptr;
            ID3D11ShaderResourceView* lastNrmTex = nullptr;
            ID3D11ShaderResourceView* lastFxTex = nullptr;
            ID3D11ShaderResourceView* lastDispTex = nullptr;
            MeshVisualInfo* lastWindVisual = nullptr;

            if ( !cache.sortedInstancedMeshes.empty() ) {
                TracyD3D11ZoneCGX( "DrawVOBsInstanced::OpaqueSubmission" );
                auto _scopeOpaqueSubmission = RecordGraphicsEvent( GE_NAME( "DrawVOBsInstanced::OpaqueSubmission" ) );
                for ( size_t drawIndex = 0;
                    drawIndex < cache.sortedInstancedMeshes.size(); ++drawIndex ) {
                    const auto& drawItem = cache.sortedInstancedMeshes[drawIndex];
                    if ( drawItem.VisualIndex >= cache.vobVisuals.size() || !drawItem.MeshEntry ) {
                        continue;
                    }

                    const auto* cachedVisual = &cache.vobVisuals[drawItem.VisualIndex];
                    const MeshKey& meshKey = drawItem.Mesh;
                    MeshInfo* meshInfo = drawItem.MeshEntry;
                    const float materialClassMarker = IsTwoSidedBacklitVegetationVisual(
                        cachedVisual->Visual->VisualName ) ? -2.0f : WATER_VOB_MATERIAL_CLASS_MARKER;
                    zCTexture* tx = meshKey.Material ? meshKey.Material->GetAniTexture() : nullptr;
                    const bool isScopedWindowMaterial = IsCityWindowFeatureReady()
                        && IsWindowGlassMaterial( cachedVisual->Visual, tx );
                    const bool isWindowFallbackMaterial = cachedVisual->WindowFallbackOpaque
                        && isScopedWindowMaterial;
                    const bool isWindowGlass = !cachedVisual->WindowFallbackOpaque
                        && isScopedWindowMaterial;
                    const bool isAlphaBlendMesh = meshKey.Material &&
                        (!isWindowFallbackMaterial && (isWindowGlass ||
                         meshKey.Material->GetAlphaFunc() == zMAT_ALPHA_FUNC_BLEND ||
                         meshKey.Material->GetAlphaFunc() == zMAT_ALPHA_FUNC_ADD));

                    if ( isAlphaBlendMesh ) {
                        if ( !isZPrepass ) {
                            AlphaMeshData alphaMesh;
                            alphaMesh.mk = meshKey;
                            alphaMesh.mi = meshInfo;
                            alphaMesh.vi = cachedVisual->Visual;
                            alphaMesh.StartInstanceNum = cachedVisual->StartInstanceNum;
                            alphaMesh.VegetationCardCull = cachedVisual->VegetationCardCull;
                            alphaMesh.instances = cachedVisual->Instances;
                            (isWindowGlass ? m_WindowAlphaMeshes : m_AlphaMeshes)
                                .push_back( std::move( alphaMesh ) );
                        }
                        // This material combines solid lattice/frame texels with
                        // fractional-alpha glass. Keep the solid part in the normal
                        // lit VOB path; only the glass is replayed transparently.
                        if ( !isWindowGlass ) {
                            continue;
                        }
                    }

                    float expectedSmallRadius = renderSettings.OutdoorSmallVobDrawRadius - cachedVisual->Visual->MeshSize;
                    float expectedVobRadius = renderSettings.OutdoorVobDrawRadius - cachedVisual->Visual->MeshSize;

                    if ( DIST_DistanceSlot != -1 ) {
                        if ( cachedVisual->Visual->MeshSize < renderSettings.SmallVobSize ) {
                            // Only update if it changed
                            if ( std::abs( cachedSmallVobRadius - expectedSmallRadius ) > 0.1f ) {
                                OutdoorSmallVobsConstantBuffer->UpdateBuffer( float4( expectedSmallRadius, 0, 0, 0 ).toPtr() );
                                OutdoorSmallVobsConstantBuffer->BindToPixelShader( DIST_DistanceSlot );
                                cachedSmallVobRadius = expectedSmallRadius;
                            }
                        } else {
                            // Only update if it changed
                            if ( std::abs( cachedVobRadius - expectedVobRadius ) > 0.1f ) {
                                OutdoorVobsConstantBuffer->UpdateBuffer( float4( expectedVobRadius, 0, 0, 0 ).toPtr() );
                                OutdoorVobsConstantBuffer->BindToPixelShader( DIST_DistanceSlot );
                                cachedVobRadius = expectedVobRadius;
                            }
                        }
                    }

                    if ( !useWindMetadata && windBuffer.GetRawBuffer() && lastWindVisual != cachedVisual->Visual ) {
                        lastWindVisual = cachedVisual->Visual;
                        g_windBuffer.minHeight = cachedVisual->Visual->BBox.Min.y;
                        g_windBuffer.maxHeight = cachedVisual->Visual->BBox.Max.y;
                        g_windBuffer.padding1 = IsGrassWindVisual( cachedVisual->Visual->VisualName ) ? 1.0f : 0.0f;
                        windBuffer.Update( &g_windBuffer ).Bind();
                    }

                    const bool oilLampEmissiveTexture = IsCityWindowSceneReady()
                        && IsOilLampEmissiveTexture( tx );

                    if ( !tx ) {
#ifndef BUILD_SPACER_NET
#ifndef BUILD_SPACER
                        continue;  // Don't render meshes without texture if not in spacer
#else
                        // This is most likely some spacer helper-vob
                        WhiteTexture->BindToPixelShader( 0 );
                        ShaderManager->GetPShader( PShaderID::PS_Diffuse )->Apply();

                        /*// Apply colors for these meshes
                        MaterialInfo::Buffer b;
                        ZeroMemory(&b, sizeof(b));
                        b.Color = itt->first.Material->GetColor();
                        PS_Diffuse->GetConstantBuffer()[2]->UpdateBuffer(&b);
                        PS_Diffuse->GetConstantBuffer()[2]->BindToPixelShader(2);*/
#endif
#else
                        if ( !renderSettings.RunInSpacerNet ) {
                            continue;
                        }
                        bool showHelpers = *reinterpret_cast<int*>(GothicMemoryLocations::zCVob::s_ShowHelperVisuals) != 0;

                        if ( showHelpers ) {
                            WhiteTexture->BindToPixelShader( 0 );
                            ShaderManager->GetPShader( PShaderID::PS_DiffuseAlphaTest )->Apply();

                            MaterialInfo::Buffer b = {};

                            b.Color = meshKey.Material->GetColor();
                            ShaderManager->GetPShader( PShaderID::PS_DiffuseAlphaTest )->GetBuffer( "MI_MaterialInfo" ).Update( &b ).Bind();

                        } else {
                            continue;
                        }

#endif
                    }
                    else {
                        // Bind texture
                        if ( tx->CacheIn( 0.6f ) == zRES_CACHED_OUT ) {
                            continue;
                        }
                        // Enable alpha testing when required by the material.
                        const bool wantShader = !isZPrepass || isWindowGlass
                            || tx->HasAlphaChannel() || meshKey.Material->HasAlphaTest();

                        MyDirectDrawSurface7* surface = tx->GetSurface();
                        D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                        ID3D11ShaderResourceView* srv[4];
                        MaterialInfo* info = meshKey.Info;

                        // Get diffuse and normalmap
                        srv[0] = isWindowGlass ? GetWindowGlassReplacementSRV() : nullptr;
                        if ( !srv[0] ) {
                            srv[0] = engineTex ? engineTex->GetShaderResourceView().Get() : nullptr;
                        }
                        if ( !srv[0] ) {
                            continue;
                        }
                        srv[1] = GetMaterialNormalmapSRV( surface, info );
                        srv[2] = surface && surface->GetFxMap()
                            ? surface->GetFxMap()->GetShaderResourceView().Get()
                            : nullptr;
                        srv[3] = GetParallaxDisplacementSRV( surface, info );

                        const bool materialMarkerChanged = materialClassMarker != lastMaterialClassMarker;
                        const bool oilLampMarkerChanged = oilLampEmissiveTexture != lastOilLampEmissiveTexture;
                        const bool windowGlassMarkerChanged = isWindowGlass != lastWindowGlassSplit;
                        // Material data decides whether a real normalmap participates; no wet distortion fallback is used.
                        if ( lastTex != tx
                            || lastDiffuseTex != srv[0]
                            || lastNrmTex != srv[1]
                            || lastFxTex != srv[2]
                            || lastDispTex != srv[3]
                            || materialMarkerChanged
                            || oilLampMarkerChanged
                            || windowGlassMarkerChanged ) {

                            lastTex = tx;
                            lastDiffuseTex = srv[0];
                            lastNrmTex = srv[1];
                            lastFxTex = srv[2];
                            lastDispTex = srv[3];
                            lastMaterialClassMarker = materialClassMarker;
                            lastOilLampEmissiveTexture = oilLampEmissiveTexture;
                            lastWindowGlassSplit = isWindowGlass;

                            if ( wantShader ) {
                                GetContext()->PSSetShaderResources( 0, isZPrepass ? 1 : 3, srv );
                                if ( !isZPrepass ) {
                                    GetContext()->PSSetShaderResources( 13, 1, &srv[3] );
                                }

                                // City_Window contains opaque frame texels and fractional-alpha
                                // pane texels in one material.  Keep the frame in the normal
                                // lit pass, but force the alpha-test shader even when the Gothic
                                // material declares BLEND.  Otherwise BindShaderForTexture()
                                // selects PS_ParticleSimple_FF, which has no window-pane discard
                                // and shades the dark 50%-alpha panes as an opaque surface.
                                const int effectiveAlphaFunc = isWindowGlass || isWindowFallbackMaterial
                                    ? zMAT_ALPHA_FUNC_NONE
                                    : meshKey.Material->GetAlphaFunc();
                                if ( BindShaderForTexture( tx,
                                    isWindowGlass || tx->HasAlphaChannel()
                                    || meshKey.Material->HasAlphaTest()
                                    , effectiveAlphaFunc,
                                    meshKey.Info->MaterialType ) ) {

                                    PsSimpleFFdata ffdata = { };
                                    ffdata.textureFactor = float4( 1.0f, 1.0f, 1.0f, 1.0f );
                                    ActivePS->GetBuffer( "cbFFData" )
                                        .Update( &ffdata )
                                        .Bind();
                                }

                                const bool isSnowMatGroup = meshKey.Material
                                    && meshKey.Material->GetMatGroup() == zMAT_GROUP_SNOW;
                                if ( info && (materialMarkerChanged || oilLampMarkerChanged || windowGlassMarkerChanged
                                    || isSnowMatGroup != lastSnowMatGroup
                                    || !info->IsSame( lastMatInfo )) ) {
                                    auto materialBuffer = GetEffectiveMaterialBuffer(
                                        info, tx->GetSurface(), oilLampEmissiveTexture,
                                        isWindowGlass, isSnowMatGroup );
                                    if ( materialClassMarker != 0.0f ) {
                                        materialBuffer.Color.w = materialClassMarker;
                                    }
                                    BindPerObjectMaterialCB( materialInfoSlot, &materialBuffer, sizeof( materialBuffer ) );

                                    lastSnowMatGroup = isSnowMatGroup;
                                    lastMatInfo = info;
                                }
                            }
                        }
                    }

                    D3D11VertexBuffer* drawIndexBuffer = meshInfo->MeshIndexBuffer;
                    unsigned int drawIndexCount = static_cast<unsigned int>(meshInfo->Indices.size());
                    const bool vegetationCardCull = cachedVisual->VegetationCardCull
                        && GetVegetationCardCullDraw( meshInfo, false,
                            drawIndexBuffer, drawIndexCount );
                    if ( vegetationCardCull && drawIndexCount == 0 ) {
                        continue;
                    }

                    DrawInstanced( meshInfo->MeshVertexBuffer, drawIndexBuffer,
                        drawIndexCount, instancingBuffer,
                        VobInstanceUploadStride(), cachedVisual->Instances.size(),
                        sizeof( ExVertexStruct ), cachedVisual->StartInstanceNum,
                        0, cache.MainVobInstancingBufferOffset );
                }
            }
            if ( !isZPrepass ) {
                for ( auto const& cv : cache.vobVisuals ) {
                    bool clear = true;
                    for ( auto& [meshKey, _] : cv.Visual->MeshesByTexture ) {
                        if ( meshKey.Material &&
                            (meshKey.Material->GetAlphaFunc() == zMAT_ALPHA_FUNC_BLEND ||
                                meshKey.Material->GetAlphaFunc() == zMAT_ALPHA_FUNC_ADD) ) {
                            clear = false;
                            break;
                        }
                    }
                    if ( clear ) {
                        cv.Visual->StartNewFrame();
                    }
                }
            }
            if ( useWindMetadata ) {
                UnbindWindMetadata();
            }
        }

        // Draw mobs
        if ( renderSettings.DrawMobs ) {
            TracyD3D11ZoneCGX( "DrawVOBsInstanced->MOBs" );
            auto _1 = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "DrawVOBsInstanced->DrawMobs" ) );

            // Reset Gothic's texture state before drawing mobs.
            Engine::GAPI->ResetRenderStates();

            static std::vector<XMFLOAT4X4> bones = {};

            DrawSkeletalMeshVobs( m_FrameGeometryCache.cachedMobs, FLT_MAX, true, true );
            for ( SkeletalVobInfo* mob : m_FrameGeometryCache.cachedMobs ) {
                zCModel* model = static_cast<zCModel*>(mob->Vob->GetVisual());
                XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );
                XMMATRIX world = mob->Vob->GetWorldMatrixXM() * scale;
                XMStoreFloat4x4( &mob->PrevWorldMatrix, world );

                model->GetBoneTransforms( &bones );
                mob->StorePreviousTransforms( bones );
                bones.clear();
            }
        }

        D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

        if ( renderSettings.WireframeVobs ) {
            Engine::GAPI->GetRendererState().RasterizerState.Wireframe = false;
        }
    }

    if ( !renderSettings.FixViewFrustum ) {
        vobs.clear();
        mobs.clear();
    }
    return XR_SUCCESS;
}

/** Draws the static VOBs */
XRESULT D3D11GraphicsEngine::DrawFrameAlphaMeshes() {
    return DrawAlphaMeshList( m_AlphaMeshes, false );
}

/** Draws window glass after all scene-space effects that may lie behind it. */
XRESULT D3D11GraphicsEngine::DrawWindowAlphaMeshes() {
    const XRESULT result = DrawAlphaMeshList( m_WindowAlphaMeshes, true );

    // DrawAlphaMeshList enables alpha blending for the glass replay. HDR and
    // SMAA both reset that state in their fullscreen passes, but with both
    // disabled the following scene copy used to inherit alpha blending. Since
    // the glass pixels carry alpha below one, that blended the already composed
    // pane a second time while copying it to the native backbuffer. Restore the
    // regular state at the pass boundary so every post-processing combination
    // receives the same, already composited scene image.
    SetDefaultStates();
    return result;
}

XRESULT D3D11GraphicsEngine::DrawAlphaMeshList(
    std::vector<AlphaMeshData>& alphaMeshes, bool windowGlassOnly ) {
    if ( alphaMeshes.empty() ) {
        return XR_SUCCESS;
    }

    TracyD3D11ZoneCGX("DrawFrameAlphaMeshes");
    auto _scopeDrawFrameAlphaMeshes = RecordGraphicsEvent( GE_NAME( "DrawFrameAlphaMeshes" ) );

    // Make sure lighting doesn't mess up our state
    SetDefaultStates();

    SetActivePixelShader( PShaderID::PS_Simple );
    SetActiveVertexShader( VShaderID::VS_ExInstancedObj );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    // This pass already contains only validated, visible City_Window glass.
    // A VOB's origin can be far away from its visible pane, so it must not be
    // used as a second feature gate.
    const bool windowSkyGuardEnabled = windowGlassOnly
        && DepthStencilBuffer && DepthStencilBufferCopy;
    if ( windowSkyGuardEnabled ) {
        // The regular end-of-frame depth copy happens after the final window
        // replay. Refresh it here while the current depth buffer is detached,
        // otherwise the window would classify sky from the previous frame when
        // the camera moved.
        GetContext()->OMSetRenderTargets(
            1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), nullptr );
        CopyDepthStencil();
    }

    GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(),
        DepthStencilBuffer->GetDepthStencilView().Get() );

    bool useWindMetadata = false;
    if ( m_FrameGeometryCache.vobWindMetadataPrepared
        && ActiveVS && ActiveVS->GetInputIndex( "WindMetaData" ) != -1
        && !m_FrameGeometryCache.vobWindMetadata.empty()
        && WindMetadataBuffer && WindMetadataBuffer->GetShaderResourceView().Get() ) {
        // MainVobInstancingBuffer carries GP_Slot indices into the full-frame vobWindMetadata table;
        // keep WindMetadataBuffer aligned to that full table instead of compacting per alpha pass.
        ActiveVS->BindResource( "WindMetaData", WindMetadataBuffer->GetShaderResourceView().Get() );
        useWindMetadata = true;
    } else {
        UnbindWindMetadata();
    }


    D3D11VertexBuffer* instancingBuffer = m_FrameGeometryCache.MainVobInstancingBuffer;
    if ( !instancingBuffer ) {
        LogError() << "Missing main vob instancing buffer for alpha mesh rendering.";
        return XR_FAILED;
    }

    GraphicsShaderConstantBuffer windBuffer = {};
    if ( ActiveVS ) {
        windBuffer = ActiveVS->GetBuffer( "WindParams" );
        windBuffer.Bind();
        g_windBuffer.windMetadataEnabled = useWindMetadata ? 1.0f : 0.0f;
        if ( useWindMetadata ) g_windBuffer.padding1 = 0.0f;
        UpdateCharacterInteractionPositions( g_windBuffer );
        windBuffer.Update( &g_windBuffer ).Bind();
    }

    {
        TracyD3D11ZoneCGX( "DrawFrameAlphaMeshes::Replay" );
        auto _scopeAlphaReplay = RecordGraphicsEvent( GE_NAME( "DrawFrameAlphaMeshes::Replay" ) );
        PShaderID activeAlphaShader = PShaderID::PS_Simple;
        // The two lists are disjoint. Avoid all window resource/state work in
        // the ordinary alpha pass, which is normally the much larger list.
        const WindowGlassEnvironment windowEnv = windowGlassOnly
            ? GetWindowGlassEnvironment()
            : WindowGlassEnvironment{};
        ID3D11ShaderResourceView* windowSceneDepthSRV = windowGlassOnly && DepthStencilBufferCopy
            ? DepthStencilBufferCopy->GetShaderResView().Get()
            : nullptr;
        const bool windowSkyGuardAvailable = windowGlassOnly
            && windowSkyGuardEnabled
            && IsCityWindowFeatureReady() && windowSceneDepthSRV
            && Engine::GAPI->GetRendererState().RendererSettings.DrawWorldMesh;
        auto windowGlassPS = (windowGlassOnly && ShaderManager)
            ? ShaderManager->GetPShader( PShaderID::PS_Simple_Window )
            : nullptr;
        const bool useLitWindowShader = windowGlassPS && windowGlassPS->GetShader() != nullptr;
        if ( ID3D11SamplerState* defaultSampler = DefaultSamplerState.Get() ) {
            GetContext()->PSSetSamplers( 0, 1, &defaultSampler );
        }
        bool windowSkyGuardBound = false;
        bool windowLightingBound = false;
        bool twoSidedWindowGlass = false;
        enum class ReplayBlendMode { None, Alpha, Additive };
        ReplayBlendMode activeBlendMode = ReplayBlendMode::None;
        for ( auto const& alphaMesh : alphaMeshes ) {
            const MeshKey& mk = alphaMesh.mk;
            zCTexture* tx = mk.Material->GetAniTexture();
            if ( !tx ) continue;

            // Check for alphablending on world mesh
            bool blendAdd = mk.Material->GetAlphaFunc() == zMAT_ALPHA_FUNC_ADD;
            const bool isWindowGlass = windowGlassOnly;

            const PShaderID wantedAlphaShader = isWindowGlass
                ? (useLitWindowShader ? PShaderID::PS_Simple_Window : PShaderID::PS_Simple_FF)
                : PShaderID::PS_Simple;
            if ( wantedAlphaShader != activeAlphaShader ) {
                if ( windowSkyGuardBound && !isWindowGlass ) {
                    ID3D11ShaderResourceView* nullSRVs[3] = {};
                    GetContext()->PSSetShaderResources( 14, 3, nullSRVs );
                    windowSkyGuardBound = false;
                }

                SetActivePixelShader( wantedAlphaShader );
                ActivePS->Apply();
                activeAlphaShader = wantedAlphaShader;

            }

            // PS_Simple is already active when this replay begins, so window
            // state must be bound per window draw, not only on a shader change.
            if ( isWindowGlass ) {
                if ( windowSkyGuardAvailable && !windowSkyGuardBound ) {
                    GetContext()->PSSetShaderResources(
                        14, 1, &windowSceneDepthSRV );
                    windowSkyGuardBound = true;
                }

                if ( useLitWindowShader && !windowLightingBound ) {
                    windowLightingBound = true;

                    GSky* sky = Engine::GAPI->GetSky();
                    if ( sky ) {
                        auto atmoBuf = ActivePS->GetBuffer( "Atmosphere" );
                        if ( atmoBuf.GetRawBuffer() ) {
                            atmoBuf.Update( &sky->GetAtmosphereCB() ).Bind();
                        }
                    }

                    D3D11ShadowMap* shadowMaps = GetShadowMaps();
                    DS_ScreenQuadConstantBuffer scb = {};
                    if ( shadowMaps ) {
                        scb = shadowMaps->FillSunCSMConstantBuffer();
                        shadowMaps->BindToPixelShader( GetContext().Get(), 3 );
                        shadowMaps->BindSampler( GetContext().Get(), 2 );
                    } else {
                        XMStoreFloat4x4( &scb.SQ_InvView, XMMatrixInverse( nullptr, Engine::GAPI->GetViewMatrixXM() ) );
                        scb.SQ_ShadowStrength = 0.35f;
                    }
                    auto sqBuf = ActivePS->GetBuffer( "FP_ScreenQuadConstantBuffer" );
                    if ( sqBuf.GetRawBuffer() ) {
                        sqBuf.Update( &scb ).Bind();
                    }

                    auto* tiledDeferred = shadowMaps ? shadowMaps->GetTiledDeferred() : nullptr;
                    const bool windowTiledLightsActive = tiledDeferred
                        && (ActiveSceneRenderer == &ForwardPlusRenderer
                            || Engine::GAPI->GetRendererState().RendererSettings.EnableTiledLighting);
                    auto tileBuf = ActivePS->GetBuffer( "FP_TileConstantBuffer" );
                    if ( tileBuf.GetRawBuffer() ) {
                        ForwardPlusTileConstantBuffer tileCB = {};
                        auto res = GetResolution();
                        tileCB.ViewportSize = float2( static_cast<float>(res.x), static_cast<float>(res.y) );
                        tileCB.NumTilesX = (static_cast<uint32_t>(res.x) + 15) / 16;
                        tileCB.LimitLightIntensity = Engine::GAPI->GetRendererState().RendererSettings.LimitLightIntesity ? 1u : 0u;
                        tileCB.ClusterNearZ = Engine::GAPI->GetNearPlane();
                        tileCB.ClusterFarZ = windowTiledLightsActive
                            ? std::max( CLUSTER_MIN_FAR_Z, Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveVisualFXDrawRadius() )
                            : 0.0f;
                        tileBuf.Update( &tileCB ).Bind();
                    }

                    ID3D11ShaderResourceView* worldCubeSRV = (AreRainPuddlesActive() && DynamicWorldCubemap && DynamicWorldCubemap->GetShaderResView())
                        ? DynamicWorldCubemap->GetShaderResView().Get()
                        : nullptr;
                    ID3D11ShaderResourceView* skyCubeSRV = ReflectionCube.Get();
                    ID3D11ShaderResourceView* blueNoiseSRV = BlueNoiseTexture ? BlueNoiseTexture->GetShaderResourceView().Get() : nullptr;
                    ID3D11ShaderResourceView* rainShadowSRV = (Effects && Effects->GetRainShadowmap())
                        ? Effects->GetRainShadowmap()->GetShaderResView().Get()
                        : nullptr;
                    ID3D11ShaderResourceView* windowEnvSRVs[4] = { worldCubeSRV, skyCubeSRV, blueNoiseSRV, rainShadowSRV };
                    GetContext()->PSSetShaderResources( 4, 4, windowEnvSRVs );

                    if ( windowTiledLightsActive ) {
                        ID3D11ShaderResourceView* lightSRVs[4] = {
                            tiledDeferred->GetLightBufferSRV(),
                            tiledDeferred->GetLightGridSRV(),
                            nullptr,
                            tiledDeferred->IsShadowArrayCreated() ? tiledDeferred->GetShadowCubeArraySRV() : nullptr,
                        };
                        GetContext()->PSSetShaderResources( 8, 4, lightSRVs );
                        ID3D11ShaderResourceView* dynamicShadowArray = tiledDeferred->IsShadowArrayCreated()
                            ? tiledDeferred->GetDynamicShadowCubeArraySRV() : nullptr;
                        GetContext()->PSSetShaderResources( 21, 1, &dynamicShadowArray );
                        ID3D11ShaderResourceView* staticLowShadowArray = tiledDeferred->IsShadowArrayCreated()
                            ? tiledDeferred->GetStaticLowShadowCubeArraySRV() : nullptr;
                        GetContext()->PSSetShaderResources( 20, 1, &staticLowShadowArray );
                    }

                    ID3D11SamplerState* clampSampler = ClampSamplerState.Get();
                    ID3D11SamplerState* cubeSampler = CubeSamplerState.Get();
                    GetContext()->PSSetSamplers( 1, 1, &clampSampler );
                    GetContext()->PSSetSamplers( 3, 1, &cubeSampler );
                }

                PsSimpleFFdata windowGlassData = {};
                windowGlassData.textureFactor = float4(
                    windowEnv.Tint.x,
                    windowEnv.Tint.y,
                    windowEnv.Tint.z,
                    -1.0f );
                windowGlassData.windowSkyParams = float2(
                    static_cast<float>(GetResolution().y) * (2.0f / 3.0f),
                    windowSkyGuardAvailable ? 1.0f : 0.0f );
                windowGlassData.padding = float2(
                    windowEnv.RainFactor,
                    windowEnv.TwilightFactor );
                ActivePS->GetBuffer( "cbFFData" )
                    .Update( &windowGlassData )
                    .Bind();
            }

            // Bind texture
            MeshInfo* mi = alphaMesh.mi;
            MeshVisualInfo* vi = alphaMesh.vi;
            auto& instances = alphaMesh.instances;

            if ( tx->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                continue;
            }

            MyDirectDrawSurface7* surface = tx->GetSurface();
            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
            ID3D11ShaderResourceView* srv[4];

            // Get diffuse and normalmap
            srv[0] = isWindowGlass ? GetWindowGlassReplacementSRV() : nullptr;
            if ( !srv[0] ) {
                srv[0] = engineTex ? engineTex->GetShaderResourceView().Get() : nullptr;
            }
            if ( !srv[0] ) {
                continue;
            }
            srv[1] = GetMaterialNormalmapSRV( surface, mk.Info );
            srv[2] = surface && surface->GetFxMap()
                ? surface->GetFxMap()->GetShaderResourceView().Get()
                : nullptr;
            srv[3] = GetParallaxDisplacementSRV( surface, mk.Info );

            // Bind diffuse/normal/fx like 026; POM displacement uses t13.
            GetContext()->PSSetShaderResources( 0, 3, srv );
            GetContext()->PSSetShaderResources( 13, 1, &srv[3] );

            bool renderStateChanged = false;
            if ( twoSidedWindowGlass != isWindowGlass ) {
                // VOB-level front/back selection already removed an unwanted
                // window instance. Disable triangle backface culling only for
                // the surviving glass replay, because Gothic's IN meshes can
                // use the opposite winding for their glass plane.
                Engine::GAPI->GetRendererState().RasterizerState.CullMode = isWindowGlass
                    ? GothicRasterizerStateInfo::CM_CULL_NONE
                    : GothicRasterizerStateInfo::CM_CULL_BACK;
                Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
                twoSidedWindowGlass = isWindowGlass;
                renderStateChanged = true;
            }

            const ReplayBlendMode wantedBlendMode = blendAdd && !isWindowGlass
                ? ReplayBlendMode::Additive
                : ReplayBlendMode::Alpha;
            if ( activeBlendMode != wantedBlendMode ) {
                if ( wantedBlendMode == ReplayBlendMode::Additive )
                    Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
                else
                    Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
                Engine::GAPI->GetRendererState().BlendState.SetDirty();
                Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
                Engine::GAPI->GetRendererState().DepthState.SetDirty();
                activeBlendMode = wantedBlendMode;
                renderStateChanged = true;
            }

            if ( renderStateChanged )
                UpdateRenderStates();

            // TODO: apply MaterialInfoBuffer.Update(&mk.Info->buffer) ?

            g_windBuffer.minHeight = vi->BBox.Min.y;
            g_windBuffer.maxHeight = vi->BBox.Max.y;

            if ( !useWindMetadata && windBuffer.GetRawBuffer() ) {
                g_windBuffer.padding1 = IsGrassWindVisual( vi->VisualName ) ? 1.0f : 0.0f;
                windBuffer.Update( &g_windBuffer ).Bind();
            }

            // Draw batch
            D3D11VertexBuffer* drawIndexBuffer = mi->MeshIndexBuffer;
            unsigned int drawIndexCount = static_cast<unsigned int>(mi->Indices.size());
            const bool vegetationCardCull = alphaMesh.VegetationCardCull
                && GetVegetationCardCullDraw( mi, false,
                    drawIndexBuffer, drawIndexCount );
            if ( vegetationCardCull && drawIndexCount == 0 ) {
                vi->StartNewFrame();
                continue;
            }

            DrawInstanced( mi->MeshVertexBuffer, drawIndexBuffer, drawIndexCount,
                instancingBuffer, VobInstanceUploadStride(),
                instances.size(), sizeof( ExVertexStruct ),
                alphaMesh.StartInstanceNum, 0,
                m_FrameGeometryCache.MainVobInstancingBufferOffset );

            // Reset visual
            vi->StartNewFrame();
        }

        if ( windowSkyGuardBound ) {
            ID3D11ShaderResourceView* nullSRV = nullptr;
            GetContext()->PSSetShaderResources( 14, 1, &nullSRV );
        }
        if ( windowLightingBound ) {
            ID3D11ShaderResourceView* nullEnvSRVs[9] = {};
            GetContext()->PSSetShaderResources( 3, 9, nullEnvSRVs );
            ID3D11ShaderResourceView* nullShadowSRVs[2] = {};
            GetContext()->PSSetShaderResources( 20, 2, nullShadowSRVs );
        }
    }

    if ( useWindMetadata ) {
        UnbindWindMetadata();
    }

    alphaMeshes.clear();

    return XR_SUCCESS;
}

XRESULT D3D11GraphicsEngine::DrawVOBs( bool noTextures ) {
    return DrawVOBsInstanced();
}

XRESULT D3D11GraphicsEngine::DrawPolyStrips( bool noTextures ) {
    //DrawMeshInfoListAlphablended was mostly used as an example to write everything below
    const std::map<zCTexture*, PolyStripInfo>& polyStripInfos = Engine::GAPI->GetPolyStripInfos();

    // No need to do a bunch of work for nothing!
    if ( polyStripInfos.empty() ) {
        return XR_SUCCESS;
    }

    SetDefaultStates();

    // Setup renderstates
    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );

    SetActiveVertexShader( VShaderID::VS_Ex );
    SetActivePixelShader( PShaderID::PS_Simple_FF );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();
    Context->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

    float lastRgbScale = -1.0f;
    float lastAlphaScale = -1.0f;
    auto cbFFDataBuf = ActivePS->GetBuffer( "cbFFData" );

    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, XMMatrixIdentity() );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" )
        .Update( &cbInstance, sizeof( cbInstance ) )
        .Bind();

    for ( auto it = polyStripInfos.begin(); it != polyStripInfos.end(); it++ ) {
        zCMaterial* mat = it->second.material;
        zCTexture* tx = it->first;

        const std::vector<ExVertexStruct>& vertices = it->second.vertices;

        if ( vertices.empty() || !mat ) continue;

        if ( it->second.rgbScale != lastRgbScale || it->second.alphaScale != lastAlphaScale ) {
            PsSimpleFFdata ffdata = {};
            ffdata.textureFactor = float4( it->second.rgbScale, it->second.rgbScale, it->second.rgbScale, it->second.alphaScale );
            cbFFDataBuf.Update( &ffdata ).Bind();
            lastRgbScale = it->second.rgbScale;
            lastAlphaScale = it->second.alphaScale;
        }

        if ( tx && tx->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
            MyDirectDrawSurface7* surface = tx->GetSurface();
            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
            if ( !surface || !engineTex ) {
                continue;
            }

            ID3D11ShaderResourceView* srv0 = engineTex->GetShaderResourceView().Get();
            Context->PSSetShaderResources( 0, 1, &srv0 );

            int alphaFunc = mat->GetAlphaFunc();
            if ( alphaFunc == zMAT_ALPHA_FUNC_MAT_DEFAULT ) {
                alphaFunc = tx->HasAlphaChannel() ? zMAT_ALPHA_FUNC_BLEND : zMAT_ALPHA_FUNC_NONE;
            }

            auto& state = Engine::GAPI->GetRendererState();
            switch ( alphaFunc ) {
            case zMAT_ALPHA_FUNC_ADD:
                state.BlendState.SetAdditiveBlending();
                state.DepthState.DepthWriteEnabled = false;
                break;
            case zMAT_ALPHA_FUNC_BLEND:
            case zMAT_ALPHA_FUNC_BLEND_TEST:
                state.BlendState.SetAlphaBlending();
                state.DepthState.DepthWriteEnabled = false;
                break;
            case zMAT_ALPHA_FUNC_MUL:
                state.BlendState.SetModulateBlending();
                state.DepthState.DepthWriteEnabled = false;
                break;
            case zMAT_ALPHA_FUNC_MUL2:
                state.BlendState.SetModulate2Blending();
                state.DepthState.DepthWriteEnabled = false;
                break;
            default:
                state.BlendState.SetDefault();
                state.DepthState.DepthWriteEnabled = true;
                break;
            }
            state.BlendState.SetDirty();
            state.DepthState.SetDirty();
            UpdateRenderStates();
        } else {
            //Don't draw if texture is not yet cached (I have no idea how can I preload it in advance)
            continue;
        }

        //Populate TempVertexBuffer and draw it
        EnsureTempVertexBufferSize( TempPolysVertexBuffer, sizeof( ExVertexStruct ) * vertices.size() );
        TempPolysVertexBuffer->UpdateBuffer( const_cast<ExVertexStruct*>(&vertices[0]), sizeof( ExVertexStruct ) * vertices.size() );
        DrawVertexBuffer( TempPolysVertexBuffer.get(), vertices.size(), sizeof( ExVertexStruct ) );
    }

    SetDefaultStates();

    return XR_SUCCESS;
}

/** Sets up the default rendering state */
void D3D11GraphicsEngine::SetDefaultStates( bool force ) {
    Engine::GAPI->GetRendererState().RasterizerState.SetDefault();
    Engine::GAPI->GetRendererState().BlendState.SetDefault();
    Engine::GAPI->GetRendererState().DepthState.SetDefault();

    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    Engine::GAPI->GetRendererState().BlendState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    if ( force ) {
        FFRasterizerStateHash = 0;
        FFBlendStateHash = 0;
        FFDepthStencilStateHash = 0;
        UpdateRenderStates();
    }
}

/** Draws the sky using the GSky-Object */
XRESULT D3D11GraphicsEngine::DrawSky() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Context ) {
        return XR_FAILED;
    }
    WorldInfo* worldInfo = Engine::GAPI->GetLoadedWorldInfo();
    zCWorld* loadedWorld = worldInfo ? worldInfo->MainWorld : nullptr;
    zCSkyController_Outdoor* outdoorSky = loadedWorld ? loadedWorld->GetSkyControllerOutdoor() : nullptr;
    GSky* sky = Engine::GAPI->GetSky();
    if ( !sky || !loadedWorld ) {
        return XR_FAILED;
    }
    sky->RenderSky();

    // Render dynamic 360-degree sky cubemap (water) and dynamic world cubemap (strictly for puddles in rain)
    RenderDynamicSkyCubemap();
    RenderDynamicWorldCubemap();

    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );
    if ( !rendererState.RendererSettings.AtmosphericScattering ) {
        if ( !outdoorSky ) {
            return XR_FAILED;
        }
        // for engine sky to work with z-buffer after Geometry, we need to override Z-buffer usage and set custom TransformXYZRHW to always set max Z
        auto oldStage = rendererState.RendererInfo.RenderStage;
        rendererState.RendererInfo.RenderStage = STAGE_DRAW_SKY;

        rendererState.DepthState.DepthBufferEnabled = true;

        // Disable depth-writes so the sky always stays at max distance in the
        rendererState.DepthState.DepthWriteEnabled = false;
        rendererState.DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_GREATER_EQUAL;
        rendererState.DepthState.SetDirty();


        rendererState.RasterizerState.SetDefault();
        rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
        rendererState.RasterizerState.SetDirty();
        UpdateRenderStates();

#if defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
        // Draw sky first
        reinterpret_cast<void( __fastcall* )(zCSkyController_Outdoor*)>(0x5C0900)(outdoorSky);

        // Draw barrier second
        if ( outdoorSky ) {
            reinterpret_cast<void( __fastcall* )(zCSkyController_Outdoor*)>(0x632140)(outdoorSky);
        }
#else
        outdoorSky->RenderSkyPre();
#endif
        Engine::GAPI->SetFarPlane(
            rendererState.RendererSettings.SectionDrawRadius *
            WORLD_SECTION_SIZE );

        rendererState.RendererInfo.RenderStage = oldStage;
        return XR_SUCCESS;
    }
    // Create a rotaion only view-matrix
    XMMATRIX scale = XMMatrixScaling(
        sky->GetAtmosphereSettings().OuterRadius,
        sky->GetAtmosphereSettings().OuterRadius,
        sky->GetAtmosphereSettings().OuterRadius );  // Upscale it a huge amount. Gothics world is big.

    XMMATRIX world = XMMatrixTranslation(
        Engine::GAPI->GetCameraPosition().x,
        Engine::GAPI->GetCameraPosition().y +
        sky->GetAtmosphereSettings().SphereOffsetY,
        Engine::GAPI->GetCameraPosition().z );

    world = XMMatrixTranspose( scale * world );

    // Apply world matrix
    Engine::GAPI->SetWorldTransformXM( world );
    Engine::GAPI->SetViewTransformXM( Engine::GAPI->GetViewMatrixXM() );

    if ( sky->GetAtmosphereCB().AC_CameraHeight > sky->GetAtmosphereCB().AC_OuterRadius ) {
        SetActivePixelShader( PShaderID::PS_AtmosphereOuter );
    } else {
        SetActivePixelShader( PShaderID::PS_Atmosphere );
    }

    SetActiveVertexShader( VShaderID::VS_ExWS );

    if ( !ActivePS || !ActiveVS ) {
        return XR_FAILED;
    }

    ActivePS->GetBuffer("Atmosphere")
        .Update(&sky->GetAtmosphereCB())
        .Bind();

    VS_ExConstantBuffer_PerInstance cbi = {};
    XMStoreFloat4x4( &cbi.World, world );
    cbi.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer("Matrices_PerInstances")
        .Update(&cbi, sizeof( cbi ))
        .Bind();

    rendererState.BlendState.SetDefault();
    rendererState.BlendState.BlendEnabled = true;

    rendererState.DepthState.SetDefault();

    // Allow z-testing
    rendererState.DepthState.DepthBufferEnabled = true;

    // Disable depth-writes so the sky always stays at max distance in the
    // DepthBuffer
    rendererState.DepthState.DepthWriteEnabled = false;
    rendererState.DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_GREATER_EQUAL;

    rendererState.RasterizerState.SetDefault();
    rendererState.DepthState.SetDirty();
    rendererState.BlendState.SetDirty();

    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
    rendererState.RasterizerState.SetDirty();

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    ID3D11ShaderResourceView* srvs[5]{};
    // Apply sky texture
    D3D11Texture* cloudsTex = Engine::GAPI->GetSky()->GetCloudTexture();
    if ( cloudsTex ) {
        srvs[0] = cloudsTex->GetShaderResourceView().Get();
    }

    D3D11Texture* nightTex = Engine::GAPI->GetSky()->GetNightTexture();
    if ( nightTex ) {
        srvs[1] = nightTex->GetShaderResourceView().Get();
    }

    D3D11Texture* moonTex = sky->GetMoonTexture();
    if ( moonTex ) {
        srvs[2] = moonTex->GetShaderResourceView().Get();
    }

    D3D11Texture* rainCloudTex = sky->GetRainCloudTexture();
    if ( rainCloudTex ) {
        srvs[3] = rainCloudTex->GetShaderResourceView().Get();
    }

    // The compressed R11G11B10 sky path uses this only when
    // AC_AtmosphereDitherEnabled is set by GSky::RenderSky().
    if ( BlueNoiseTexture ) {
        srvs[4] = BlueNoiseTexture->GetShaderResourceView().Get();
    }

    GetContext()->PSSetShaderResources( 0, std::size( srvs ), srvs);

    if ( sky->GetSkyDome() ) sky->GetSkyDome()->DrawMesh();

    #if defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
    {
        SetDefaultStates();
        rendererState.DepthState.DepthWriteEnabled = false;
        rendererState.DepthState.SetDirty();
        UpdateRenderStates();

        // Draw barrier after sky
        if ( outdoorSky ) {
            reinterpret_cast<void( __fastcall* )(zCSkyController_Outdoor*)>(0x632140)(outdoorSky);
        }
        Engine::GAPI->SetFarPlane(
            rendererState.RendererSettings.SectionDrawRadius *
            WORLD_SECTION_SIZE );
    }
    #endif

    return XR_SUCCESS;
}

/** Initializes resources for the real-time dynamic sky cubemap (water & sky reflections, 100% Build 236) */
void D3D11GraphicsEngine::CreateDynamicSkyCubemapResources() {
    HRESULT hr = S_OK;
    const UINT cubeResolution = 128;
    DynamicSkyCubemap = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(),
        cubeResolution,
        cubeResolution,
        DXGI_FORMAT_R11G11B10_FLOAT,
        &hr,
        DXGI_FORMAT_UNKNOWN,
        DXGI_FORMAT_UNKNOWN,
        1,
        6,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE );

    if ( SUCCEEDED( hr ) && DynamicSkyCubemap && DynamicSkyCubemap->GetShaderResView() ) {
        ReflectionCube = DynamicSkyCubemap->GetShaderResView();
        SetDebugName( DynamicSkyCubemap->GetTexture().Get(), "Dynamic Sky Cubemap" );
        LogInfo() << "Dynamic Sky Cubemap initialized (128x128 R11G11B10_FLOAT TextureCube).";

        const float blackColor[4] = { 0.0f, 0.0f, 0.0f, 1.0f };
        for ( int face = 0; face < 6; ++face ) {
            if ( DynamicSkyCubemap->GetRTVCubemapFace( face ) ) {
                GetContext()->ClearRenderTargetView(
                    DynamicSkyCubemap->GetRTVCubemapFace( face ).Get(), blackColor );
            }
        }
    } else {
        LogError() << "Failed to create Dynamic Sky Cubemap resources!";
    }
}

/** Renders all 6 faces of the real-time dynamic sky cubemap (water & sky reflections, 100% Build 236) */
void D3D11GraphicsEngine::RenderDynamicSkyCubemap() {
    if ( Engine::IsShuttingDown() || !DynamicSkyCubemap || !Context )
        return;

    auto sky = Engine::GAPI ? Engine::GAPI->GetSky() : nullptr;
    if ( !sky )
        return;

    auto psSkyCube = GetShaderManager().GetPShader( PShaderID::PS_SkyCubemap );
    auto vsPfx = GetShaderManager().GetVShader( VShaderID::VS_PFX );
    if ( !psSkyCube || !vsPfx )
        return;

    auto _ = RecordGraphicsEvent( GE_NAME("RenderDynamicSkyCubemap") );

    // Save previous OM and RS states
    ID3D11RenderTargetView* oldRTV = nullptr;
    ID3D11DepthStencilView* oldDSV = nullptr;
    Context->OMGetRenderTargets( 1, &oldRTV, &oldDSV );

    D3D11_VIEWPORT oldVP;
    UINT numVPs = 1;
    Context->RSGetViewports( &numVPs, &oldVP );

    // Setup 128x128 cubemap face viewport
    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>( DynamicSkyCubemap->GetSizeX() );
    vp.Height = static_cast<float>( DynamicSkyCubemap->GetSizeY() );
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    Context->RSSetViewports( 1, &vp );

    // Setup pipeline states
    SetDefaultStates();
    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );
    rendererState.DepthState.DepthBufferEnabled = false;
    rendererState.DepthState.DepthWriteEnabled = false;
    rendererState.DepthState.SetDirty();

    rendererState.BlendState.SetDefault();
    rendererState.BlendState.BlendEnabled = false;
    rendererState.BlendState.SetDirty();

    rendererState.RasterizerState.SetDefault();
    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rendererState.RasterizerState.SetDirty();

    UpdateRenderStates();

    // Bind shaders
    vsPfx->Apply();
    psSkyCube->Apply();

    // Update Atmosphere constant buffer
    psSkyCube->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();

    // Set texture samplers
    Context->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

    ID3D11ShaderResourceView* srvs[4]{};
    D3D11Texture* cloudsTex = sky->GetCloudTexture();
    if ( cloudsTex ) srvs[0] = cloudsTex->GetShaderResourceView().Get();

    D3D11Texture* nightTex = sky->GetNightTexture();
    if ( nightTex ) srvs[1] = nightTex->GetShaderResourceView().Get();

    D3D11Texture* moonTex = sky->GetMoonTexture();
    if ( moonTex ) srvs[2] = moonTex->GetShaderResourceView().Get();

    D3D11Texture* rainCloudTex = sky->GetRainCloudTexture();
    if ( rainCloudTex ) srvs[3] = rainCloudTex->GetShaderResourceView().Get();

    Context->PSSetShaderResources( 0, 4, srvs );

    D3D11PipelineStateCache::SetInputLayout( Context.Get(), nullptr );
    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    // Render each of the 6 cubemap faces
    struct SkyCubemapFaceData {
        int FaceIndex;
        float Padding[3];
    };

    for ( int face = 0; face < 6; ++face ) {
        SkyCubemapFaceData faceData = { face, { 0.0f, 0.0f, 0.0f } };
        psSkyCube->GetBuffer( "SkyCubemapFaceBuffer" ).Update( &faceData ).Bind();

        Context->OMSetRenderTargets( 1, DynamicSkyCubemap->GetRTVCubemapFace( face ).GetAddressOf(), nullptr );
        Context->Draw( 3, 0 );
    }

    // Clean up texture bindings to prevent hazards
    ID3D11ShaderResourceView* nullSRVs[4]{};
    Context->PSSetShaderResources( 0, 4, nullSRVs );

    // Restore render target and depth stencil
    Context->OMSetRenderTargets( 1, &oldRTV, oldDSV );
    if ( oldRTV ) oldRTV->Release();
    if ( oldDSV ) oldDSV->Release();

    // Restore viewport
    if ( numVPs > 0 ) {
        Context->RSSetViewports( numVPs, &oldVP );
    }
}

static void ClearDynamicWorldCubemapBuffer( ID3D11DeviceContext* context, RenderToTextureBuffer* cube, bool generateMips = true ) {
    if ( !context || !cube )
        return;

    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    for ( int face = 0; face < 6; ++face ) {
        if ( cube->GetRTVCubemapFace( face ) ) {
            context->ClearRenderTargetView( cube->GetRTVCubemapFace( face ).Get(), clearColor );
        }
    }
    if ( generateMips && cube->GetShaderResView() ) {
        context->GenerateMips( cube->GetShaderResView().Get() );
    }
}

/** Initializes resources for the dynamic 3D world geometry cubemap (used strictly for puddles during rain) */
void D3D11GraphicsEngine::CreateDynamicWorldCubemapResources() {
    HRESULT hr = S_OK;
    const UINT cubeResolution = 128;
    const UINT cubeMipLevels = 5; // 128 -> 64 -> 32 -> 16 -> 8
    DynamicWorldCubemap = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(),
        cubeResolution,
        cubeResolution,
        DXGI_FORMAT_R16G16B16A16_FLOAT,
        &hr,
        DXGI_FORMAT_UNKNOWN,
        DXGI_FORMAT_UNKNOWN,
        cubeMipLevels,
        6,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE );

    if ( SUCCEEDED( hr ) && DynamicWorldCubemap && DynamicWorldCubemap->GetShaderResView() ) {
        SetDebugName( DynamicWorldCubemap->GetTexture().Get(), "Dynamic World Cubemap" );
        LogInfo() << "Dynamic World Cubemap initialized (128x128 R16G16B16A16_FLOAT, 5 mips TextureCube).";
        ClearDynamicWorldCubemapBuffer( GetContext().Get(), DynamicWorldCubemap.get() );
    } else {
        LogError() << "Failed to create Dynamic World Cubemap resources!";
    }

    // Same format, resolution, and mip count as the published cube. Never expose a
    // partially captured cube with a new origin to the puddle shader.
    HRESULT hrPending = S_OK;
    PendingWorldCubemap = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), cubeResolution, cubeResolution,
        DXGI_FORMAT_R16G16B16A16_FLOAT, &hrPending,
        DXGI_FORMAT_UNKNOWN, DXGI_FORMAT_UNKNOWN, cubeMipLevels, 6,
        D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE );
    if ( FAILED( hrPending ) || !PendingWorldCubemap
        || !PendingWorldCubemap->GetShaderResView() ) {
        PendingWorldCubemap.reset();
        LogError() << "Failed to create pending world cubemap.";
    } else {
        SetDebugName( PendingWorldCubemap->GetTexture().Get(), "Pending World Cubemap" );
        ClearDynamicWorldCubemapBuffer( GetContext().Get(), PendingWorldCubemap.get() );
    }
    m_WorldCubemapCapturePending = false;
    m_PendingWorldCubemapFaceCount = 0;
    m_PendingWorldCubemapOrigin = { 0.0f, 0.0f, 0.0f };

    HRESULT hrDepth = S_OK;
    DynamicWorldDepthBuffer = std::make_unique<RenderToDepthStencilBuffer>(
        GetDevice().Get(),
        cubeResolution,
        cubeResolution,
        DXGI_FORMAT_R32_TYPELESS,
        &hrDepth,
        DXGI_FORMAT_D32_FLOAT,
        DXGI_FORMAT_R32_FLOAT,
        1 );

    if ( SUCCEEDED( hrDepth ) && DynamicWorldDepthBuffer && DynamicWorldDepthBuffer->GetDepthStencilView() ) {
        SetDebugName( DynamicWorldDepthBuffer->GetTexture().Get(), "Dynamic World Cubemap Depth" );
        LogInfo() << "Dynamic World Cubemap Depth Buffer initialized (128x128 D32_FLOAT).";
    } else {
        LogError() << "Failed to create Dynamic World Cubemap Depth Buffer!";
    }

    m_WorldCubemapNeedsFullUpdate = true;
    m_WorldCubemapWasActive = false;
    m_WorldCubemapFrameCounter = 0;
    m_LastWorldCubemapCamPos = { 0.0f, 0.0f, 0.0f };
    m_WorldCubemapCaptureOrigin = { 0.0f, 0.0f, 0.0f };
    m_PrevWorldCubemapCaptureOrigin = { 0.0f, 0.0f, 0.0f };
    m_WorldCubemapOriginInitialized = false;
    m_LastPrimaryHorizontalFace = 4;
    m_LastWorldCubemapSunY = -2.0f;
    m_LastWorldCubemapRain = -1.0f;
    m_WorldCubemapBlend = 1.0f;
}

DirectX::XMFLOAT3 D3D11GraphicsEngine::GetDynamicWorldCubemapCaptureOrigin() const {
    if ( m_WorldCubemapOriginInitialized ) {
        const float t = std::clamp( m_WorldCubemapBlend, 0.0f, 1.0f );
        return {
            m_PrevWorldCubemapCaptureOrigin.x + (m_WorldCubemapCaptureOrigin.x - m_PrevWorldCubemapCaptureOrigin.x) * t,
            m_PrevWorldCubemapCaptureOrigin.y + (m_WorldCubemapCaptureOrigin.y - m_PrevWorldCubemapCaptureOrigin.y) * t,
            m_PrevWorldCubemapCaptureOrigin.z + (m_WorldCubemapCaptureOrigin.z - m_PrevWorldCubemapCaptureOrigin.z) * t
        };
    }
    return m_LastWorldCubemapCamPos;
}

static bool TryGetAttachedPlayerCubemapOrigin( XMVECTOR& outOrigin ) {
    if ( !Engine::GAPI || zCCamera::IsFreeLookActive() )
        return false;
    zCVob* player = Engine::GAPI->GetPlayerVob();
    if ( !player )
        return false;
    XMVECTOR camPos = Engine::GAPI->GetCameraPositionXM();
    XMVECTOR playerPos = player->GetPositionWorldXM();
    float distToPlayerSq = XMVectorGetX( XMVector3LengthSq( camPos - playerPos ) );
    // 25 meters (2500 units): maximum 3rd-person zoom is ~12-15m, anything beyond is detached camera
    if ( distToPlayerSq < 2500.0f * 2500.0f ) {
        outOrigin = XMVectorAdd( playerPos, XMVectorSet( 0.0f, 10.0f, 0.0f, 0.0f ) );
        return true;
    }
    return false;
}

bool D3D11GraphicsEngine::IsDetachedWorldCubemapCamera() const {
    XMVECTOR attachedOrigin;
    return !TryGetAttachedPlayerCubemapOrigin( attachedOrigin );
}

/** Calculates projection origin for dynamic world cubemap:
 *  - Player near camera (<25m): Anchored at player position near ground (10cm above player origin, puddle surface level).
 *  - Freecam / detached camera: Vertically anchored onto the ground below camera so panning never moves Origin and parallax matches puddle height.
 */
static XMVECTOR CalculateDynamicWorldCubemapOrigin() {
    XMVECTOR origin;
    if ( TryGetAttachedPlayerCubemapOrigin( origin ) ) {
        return origin;
    }

    XMVECTOR camPos = Engine::GAPI->GetCameraPositionXM();
    XMFLOAT3 camOrigin;
    XMStoreFloat3( &camOrigin, camPos );
    const XMFLOAT3 downDir( 0.0f, -1.0f, 0.0f );
    XMFLOAT3 worldHit;
    if ( Engine::GAPI->TraceWorldMesh( camOrigin, downDir, worldHit, nullptr, nullptr, nullptr, nullptr, nullptr, true ) ) {
        const float heightAboveGround = camOrigin.y - worldHit.y;
        if ( std::isfinite( heightAboveGround ) && heightAboveGround >= -20.0f && heightAboveGround <= 3500.0f ) {
            return XMVectorSet( camOrigin.x, worldHit.y + 95.0f, camOrigin.z, 0.0f );
        }
    }
    return camPos;
}

/** Renders a single geometry-only world cubemap face (alpha = 1 geometry, alpha = 0 transparent sky void) */
bool D3D11GraphicsEngine::RenderDynamicWorldCubemapFace( int face, GSky* sky, const DirectX::XMVECTOR* originOverride ) {
    if ( face < 0 || face >= 6 || !DynamicWorldCubemap || !Context || !sky )
        return false;

    // Face 3 is -Y (ground beneath feet): flat puddles never sample downward into ground
    if ( face == 3 )
        return false;

    RenderToTextureBuffer* captureTarget = m_WorldCubemapCapturePending
        ? PendingWorldCubemap.get() : DynamicWorldCubemap.get();
    if ( !captureTarget || !captureTarget->GetRTVCubemapFace( face )
        || !DynamicWorldDepthBuffer || !DynamicWorldDepthBuffer->GetDepthStencilView() )
        return false;

    auto psWorldCube = GetShaderManager().GetPShader( PShaderID::PS_Simple_WorldCube );
    auto vsEx = GetShaderManager().GetVShader( VShaderID::VS_Ex );
    if ( !psWorldCube || !vsEx )
        return false;

    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );

    D3D11_VIEWPORT vp = {};
    vp.Width = static_cast<float>( captureTarget->GetSizeX() );
    vp.Height = static_cast<float>( captureTarget->GetSizeY() );
    vp.MinDepth = 0.0f;
    vp.MaxDepth = 1.0f;
    Context->RSSetViewports( 1, &vp );

    // Clear color to (0,0,0,0): alpha = 0.0 marks sky void, composited live against TX_SkyCube in PS_PFX_WetGroundSSR.
    const float clearColor[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
    Context->ClearRenderTargetView( captureTarget->GetRTVCubemapFace( face ).Get(), clearColor );
    Context->ClearDepthStencilView( DynamicWorldDepthBuffer->GetDepthStencilView().Get(), D3D11_CLEAR_DEPTH, 1.0f, 0 );

    ID3D11RenderTargetView* faceRTV = captureTarget->GetRTVCubemapFace( face ).Get();
    Context->OMSetRenderTargets( 1, &faceRTV,
        DynamicWorldDepthBuffer->GetDepthStencilView().Get() );

    // DirectX Cubemap face direction conventions:
    static const XMVECTOR c_FaceLookDirs[6] = {
        XMVectorSet(  1.f,  0.f,  0.f, 0.f ), // +X: Right
        XMVectorSet( -1.f,  0.f,  0.f, 0.f ), // -X: Left
        XMVectorSet(  0.f,  1.f,  0.f, 0.f ), // +Y: Up
        XMVectorSet(  0.f, -1.f,  0.f, 0.f ), // -Y: Down
        XMVectorSet(  0.f,  0.f,  1.f, 0.f ), // +Z: Forward
        XMVectorSet(  0.f,  0.f, -1.f, 0.f )  // -Z: Backward
    };
    static const XMVECTOR c_FaceUpDirs[6] = {
        XMVectorSet(  0.f,  1.f,  0.f, 0.f ), // +X: Up
        XMVectorSet(  0.f,  1.f,  0.f, 0.f ), // -X: Up
        XMVectorSet(  0.f,  0.f, -1.f, 0.f ), // +Y: Up = -Z (DirectX standard)
        XMVectorSet(  0.f,  0.f,  1.f, 0.f ), // -Y: Up = +Z (DirectX standard)
        XMVectorSet(  0.f,  1.f,  0.f, 0.f ), // +Z: Up
        XMVectorSet(  0.f,  1.f,  0.f, 0.f )  // -Z: Up
    };

    XMVECTOR p = originOverride
        ? *originOverride
        : ( m_WorldCubemapCapturePending
            ? XMLoadFloat3( &m_PendingWorldCubemapOrigin )
            : ( m_WorldCubemapOriginInitialized
                ? XMLoadFloat3( &m_WorldCubemapCaptureOrigin )
                : CalculateDynamicWorldCubemapOrigin() ) );

    XMVECTOR lookAt = XMVectorAdd( p, c_FaceLookDirs[face] );
    XMMATRIX crView = XMMatrixLookAtLH( p, lookAt, c_FaceUpDirs[face] );
    const float cubemapMaxRange = 25000.0f; // 250 meters: terrain, cliffs, towers, distant skyline
    XMMATRIX crProj = XMMatrixPerspectiveFovLH( XM_PIDIV2, 1.0f, 40.0f, cubemapMaxRange );

    CameraReplacement cr;
    XMStoreFloat4x4( &cr.ViewReplacement, XMMatrixTranspose( crView ) );
    XMStoreFloat4x4( &cr.ProjectionReplacement, XMMatrixTranspose( crProj ) );
    XMStoreFloat3( &cr.PositionReplacement, p );
    XMStoreFloat3( &cr.LookAtReplacement, lookAt );
    cr.frustum.BuildPerspective( crView, crProj );

    if ( !cr.frustum.IsValid() ) {
        ID3D11RenderTargetView* nullRTV = nullptr;
        Context->OMSetRenderTargets( 1, &nullRTV, nullptr );
        return false;
    }

    CameraReplacement* prevCameraReplacement = Engine::GAPI->GetCameraReplacementPtr();
    XMFLOAT4X4 prevTransformView = rendererState.TransformState.TransformView;
    XMFLOAT4X4 prevTransformWorld = rendererState.TransformState.TransformWorld;

    Engine::GAPI->SetCameraReplacementPtr( &cr );
    Engine::GAPI->SetViewTransform( cr.ViewReplacement, false );

    SetDefaultStates();
    rendererState.DepthState.SetDefault();
    rendererState.DepthState.DepthBufferEnabled = true;
    rendererState.DepthState.DepthWriteEnabled = true;
    rendererState.DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::ECompareFunc::CF_COMPARISON_LESS_EQUAL;
    rendererState.DepthState.SetDirty();

    rendererState.RasterizerState.SetDefault();
    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rendererState.RasterizerState.DepthClipEnable = true;
    rendererState.RasterizerState.SetDirty();

    rendererState.BlendState.SetDefault();
    rendererState.BlendState.BlendEnabled = false;
    rendererState.BlendState.ColorWritesEnabled = true;
    rendererState.BlendState.SetDirty();

    UpdateRenderStates();

    SetActivePixelShader( PShaderID::PS_Simple_WorldCube );
    SetActiveVertexShader( VShaderID::VS_Ex );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    const auto& atmo = sky->GetAtmosphereCB();
    const auto& rendererSettings = rendererState.RendererSettings;
    float night = GetAmbientNightTransitionWeight(
        atmo.AC_LightPos.y, atmo.AC_EnableNightAtmosphere );

    float daylight = std::clamp( (atmo.AC_LightPos.y + 0.05f) / 0.35f, 0.0f, 1.0f );
    float sunScale = std::clamp( rendererSettings.SunLightStrength / 1.5f, 0.85f, 1.15f );
    float sunDirectIntensity = std::lerp( 0.92f, 1.05f, daylight ) * sunScale;
    float rain = std::clamp( atmo.AC_RainFXWeight, 0.0f, 1.0f );
    float weatherScale = std::lerp( 1.0f, 0.80f, rain );
    float3 dayLighting(
        1.02f * sunDirectIntensity * weatherScale,
        1.00f * sunDirectIntensity * weatherScale,
        0.98f * sunDirectIntensity * weatherScale );

    const float overcastSuppress = std::clamp( std::max( rain, atmo.AC_Pad5.x ), 0.0f, 1.0f );
    const float twilightFactor = 4.0f * daylight * (1.0f - daylight) * (1.0f - overcastSuppress);
    const float3 sunsetLighting(
        1.12f * sunDirectIntensity * weatherScale,
        0.75f * sunDirectIntensity * weatherScale,
        0.48f * sunDirectIntensity * weatherScale );
    dayLighting = float3(
        std::lerp( dayLighting.x, sunsetLighting.x, twilightFactor ),
        std::lerp( dayLighting.y, sunsetLighting.y, twilightFactor ),
        std::lerp( dayLighting.z, sunsetLighting.z, twilightFactor ) );

    float moonVis = std::clamp( atmo.AC_MoonVisibility, 0.0f, 1.0f );
    float nightBrightness = std::clamp( rendererSettings.NightNearBrightness, 0.2f, 2.0f );
    float nightAmbient = std::lerp( 0.045f, 0.095f, moonVis ) * nightBrightness * std::lerp( 1.0f, 0.60f, rain );
    float3 nightLighting(
        0.35f * nightAmbient,
        0.50f * nightAmbient,
        0.85f * nightAmbient );

    float r = std::lerp( dayLighting.x, nightLighting.x, night );
    float g = std::lerp( dayLighting.y, nightLighting.y, night );
    float b = std::lerp( dayLighting.z, nightLighting.z, night );

    PsSimpleFFdata ffData = {};
    ffData.textureFactor = float4( r, g, b, 1.0f );
    ffData.windowSkyParams = float2( 0.0f, 0.0f );
    ffData.padding = float2( 1.0f, 0.0f ); // padding.x = 1.0f enables geometry occupancy alpha=1; padding.y toggles alpha cutout clip
    ActivePS->GetBuffer( "cbFFData" ).Update( &ffData ).Bind();
    bool currentAlphaTest = false;
    auto setAlphaTest = [&]( bool enable ) {
        if ( enable != currentAlphaTest ) {
            currentAlphaTest = enable;
            ffData.padding.y = enable ? 1.0f : 0.0f;
            ActivePS->GetBuffer( "cbFFData" ).Update( &ffData ).Bind();
        }
    };

    Context->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

    WhiteTexture->BindToPixelShader( 0 );
    D3D11Texture* lastBoundTex = WhiteTexture.get();

    const XMMATRIX identityMatrix = XMMatrixIdentity();
    VS_ExConstantBuffer_PerInstance cbInstance = {};
    XMStoreFloat4x4( &cbInstance.World, identityMatrix );
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    auto vsBufMPI = ActiveVS->GetBuffer( "Matrices_PerInstances" );
    vsBufMPI.Update( &cbInstance, sizeof( cbInstance ) ).Bind();

    std::vector<WorldMeshSectionInfo*> sections;
    Engine::GAPI->CollectVisibleSections( sections, &cr.frustum, false );

    // A: Collect & sort World Mesh Sections (terrain, cliffs, houses, paths up to 140m) by (alphaTest, texture)
    struct WorldCubeDrawItem {
        D3D11Texture* Texture;
        const WorldMeshInfo* Mesh;
        bool AlphaTest;
    };
    std::vector<WorldCubeDrawItem> worldDraws;
    worldDraws.reserve( sections.size() * 8 );

    for ( auto* section : sections ) {
        if ( !section ) continue;

        for ( auto const& [meshKey, mesh] : section->WorldMeshes ) {
            if ( meshKey.Info && meshKey.Info->MaterialType != MaterialInfo::MT_None ) {
                continue; // Skip water, ocean, portals
            }
            if ( !mesh || !mesh->MeshVertexBuffer || !mesh->MeshIndexBuffer || mesh->Indices.empty() ) continue;

            if ( meshKey.Material ) {
                const auto alphaFunc = meshKey.Material->GetAlphaFunc();
                if ( alphaFunc > zMAT_ALPHA_FUNC_NONE && !meshKey.Material->HasAlphaTest() ) {
                    continue; // Skip non-cutout transparent/blended meshes in depth-only opaque pass
                }
            }

            zCTexture* tex = meshKey.Texture ? meshKey.Texture : (meshKey.Material ? meshKey.Material->GetTexture() : nullptr);
            D3D11Texture* engineTex = WhiteTexture.get();
            if ( tex ) {
                if ( tex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                    continue;
                }
                MyDirectDrawSurface7* surface = tex->GetSurface();
                if ( surface && surface->GetEngineTexture() ) {
                    engineTex = surface->GetEngineTexture();
                }
            }

            const bool alphaTest = (tex && tex->HasAlphaChannel()) || (meshKey.Material && meshKey.Material->HasAlphaTest());
            worldDraws.push_back( { engineTex, mesh, alphaTest } );
        }
    }

    std::sort( worldDraws.begin(), worldDraws.end(), []( const WorldCubeDrawItem& a, const WorldCubeDrawItem& b ) {
        if ( a.AlphaTest != b.AlphaTest )
            return a.AlphaTest < b.AlphaTest;
        return a.Texture < b.Texture;
    } );

    for ( const auto& item : worldDraws ) {
        setAlphaTest( item.AlphaTest );
        if ( lastBoundTex != item.Texture ) {
            item.Texture->BindToPixelShader( 0 );
            lastBoundTex = item.Texture;
        }
        DrawVertexBufferIndexed( item.Mesh->MeshVertexBuffer,
            item.Mesh->MeshIndexBuffer,
            static_cast<unsigned int>( item.Mesh->Indices.size() ) );
    }

    // B: Render Static VOBs within sections (houses, huts, towers, walls, trees up to 35m)
    const float cubemapVobRange = 3500.0f; // 35 meters
    const float cubemapRangeSq = cubemapVobRange * cubemapVobRange;

    for ( auto* section : sections ) {
        if ( !section ) continue;

        for ( auto* vobInfo : section->Vobs ) {
            if ( !vobInfo || !vobInfo->Vob || !vobInfo->VisualInfo ) continue;
            if ( !vobInfo->Vob->GetShowVisual() ) continue;

            // Strictly exclude all NPCs, player, attached items, and morph meshes from the world cubemap
            zCVob* vob = vobInfo->Vob;
            if ( vob == Engine::GAPI->GetPlayerVob() ) continue;
            if ( vob->GetVobType() == zVOB_TYPE_NSC || vob->As<oCNPC>() != nullptr ) continue;
            if ( IsNpcOrAttachedVob( vob ) ) continue;
            if ( vob->GetVobType() == zVOB_TYPE_ITEM ) continue;
            if ( dynamic_cast<SkeletalMeshVisualInfo*>( vobInfo->VisualInfo ) != nullptr ) continue;
            auto* meshVisual = dynamic_cast<MeshVisualInfo*>( vobInfo->VisualInfo );
            if ( meshVisual && meshVisual->MorphMeshVisual != nullptr ) continue;

            XMVECTOR vobPos = XMLoadFloat3( &vobInfo->LastRenderPosition );
            float vobDistSq = XMVectorGetX( XMVector3LengthSq( p - vobPos ) );
            if ( vobDistSq > cubemapRangeSq ) {
                continue;
            }

            // Near-field clearance protection: ignore props within 1.3m of the capture origin.
            if ( vobDistSq < 130.0f * 130.0f ) {
                continue;
            }

            // Props < 1.5m are culled beyond 10m.
            float extentX = vobInfo->LastRenderBBox.Max.x - vobInfo->LastRenderBBox.Min.x;
            float extentY = vobInfo->LastRenderBBox.Max.y - vobInfo->LastRenderBBox.Min.y;
            float extentZ = vobInfo->LastRenderBBox.Max.z - vobInfo->LastRenderBBox.Min.z;
            float maxExtent = std::max( extentX, std::max( extentY, extentZ ) );
            if ( maxExtent < 150.0f && vobDistSq > 1000.0f * 1000.0f ) {
                continue;
            }

            bool uploadedVobTransform = false;

            for ( auto const& [mat, meshes] : vobInfo->VisualInfo->Meshes ) {
                if ( mat ) {
                    const auto alphaFunc = mat->GetAlphaFunc();
                    if ( alphaFunc == zMAT_ALPHA_FUNC_ADD
                        || alphaFunc == zMAT_ALPHA_FUNC_SUB
                        || alphaFunc == zMAT_ALPHA_FUNC_MUL
                        || alphaFunc == zMAT_ALPHA_FUNC_MUL2 ) {
                        continue; // Skip glow/additive billboards
                    }
                }

                zCTexture* tex = mat ? mat->GetAniTexture() : nullptr;
                if ( !tex && mat ) {
                    tex = mat->GetTexture();
                }

                D3D11Texture* engineTex = WhiteTexture.get();
                if ( tex ) {
                    if ( tex->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                        continue;
                    }
                    MyDirectDrawSurface7* surface = tex->GetSurface();
                    if ( surface && surface->GetEngineTexture() ) {
                        engineTex = surface->GetEngineTexture();
                    }
                }

                const bool alphaTest = (tex && tex->HasAlphaChannel()) || (mat && mat->HasAlphaTest());
                for ( auto* meshInfo : meshes ) {
                    if ( !meshInfo || !meshInfo->MeshVertexBuffer || !meshInfo->MeshIndexBuffer || meshInfo->Indices.empty() ) continue;
                    if ( !uploadedVobTransform ) {
                        vobInfo->UpdateVobConstantBuffer( cbInstance );
                        vsBufMPI.Update( &cbInstance, sizeof( cbInstance ) ).Bind();
                        uploadedVobTransform = true;
                    }
                    setAlphaTest( alphaTest );
                    if ( lastBoundTex != engineTex ) {
                        engineTex->BindToPixelShader( 0 );
                        lastBoundTex = engineTex;
                    }
                    DrawVertexBufferIndexed( meshInfo->MeshVertexBuffer,
                        meshInfo->MeshIndexBuffer,
                        static_cast<unsigned int>( meshInfo->Indices.size() ) );
                }
            }
        }
    }

    ID3D11ShaderResourceView* nullSRV = nullptr;
    Context->PSSetShaderResources( 0, 1, &nullSRV );

    ID3D11RenderTargetView* nullRTV = nullptr;
    Context->OMSetRenderTargets( 1, &nullRTV, nullptr );

    Engine::GAPI->SetCameraReplacementPtr( prevCameraReplacement );
    Engine::GAPI->SetWorldViewTransform( prevTransformWorld, prevTransformView );
    return true;
}

/** Returns true strictly when procedural rain puddles are formed, enabled, and visible */
bool D3D11GraphicsEngine::AreRainPuddlesActive() const {
    if ( !Engine::GAPI )
        return false;

    const auto& rendererState = Engine::GAPI->GetRendererState();
    const float puddleAccum = Engine::GAPI->GetPuddleAccumulation();
    const float puddleThreshold = (Engine::GAPI->GetSnowAccumulation() > 0.01f) ? 0.06f : 0.18f;
    return ( puddleAccum > puddleThreshold )
        && rendererState.RendererSettings.GetEffectiveRain()
        && rendererState.RendererSettings.GetEffectiveRainPuddles();
}

/** Renders the amortized 1-face/frame dynamic 3D world geometry cubemap (used strictly for puddles during rain) */
void D3D11GraphicsEngine::RenderDynamicWorldCubemap() {
    if ( Engine::IsShuttingDown() || !DynamicWorldCubemap || !PendingWorldCubemap || !Context )
        return;

    auto sky = Engine::GAPI ? Engine::GAPI->GetSky() : nullptr;
    if ( !sky )
        return;

    if ( !AreRainPuddlesActive() ) {
        if ( m_WorldCubemapWasActive ) {
            ID3D11ShaderResourceView* nullSRVs16[16] = {};
            Context->PSSetShaderResources( 0, 16, nullSRVs16 );
            ClearDynamicWorldCubemapBuffer( Context.Get(), DynamicWorldCubemap.get() );
        }
        m_WorldCubemapWasActive = false;
        m_WorldCubemapCapturePending = false;
        m_PendingWorldCubemapFaceCount = 0;
        m_WorldCubemapOriginInitialized = false;
        m_WorldCubemapNeedsFullUpdate = true;
        m_LastWorldCubemapSunY = -2.0f;
        m_LastWorldCubemapRain = -1.0f;
        m_WorldCubemapBlend = 1.0f;
        return;
    }

    const auto& atmo = sky->GetAtmosphereCB();
    const float sunY = atmo.AC_LightPos.y;
    const float rain = std::clamp( atmo.AC_RainFXWeight, 0.0f, 1.0f );

    m_WorldCubemapFrameCounter++;
    const float dt = Engine::GAPI->IsGamePaused() ? 0.0f : std::clamp( Engine::GAPI->GetDeltaTime(), 0.0f, 0.25f );
    if ( m_WorldCubemapBlend < 1.0f ) {
        m_WorldCubemapBlend = std::min( 1.0f, m_WorldCubemapBlend + dt / 0.95f );
    }

    XMVECTOR rawOrigin = CalculateDynamicWorldCubemapOrigin();
    XMVECTOR captureOriginXm = XMLoadFloat3( &m_WorldCubemapCaptureOrigin );
    float distFromCaptureSq = XMVectorGetX( XMVector3LengthSq( rawOrigin - captureOriginXm ) );
    const XMVECTOR restartOrigin = m_WorldCubemapCapturePending
        ? XMLoadFloat3( &m_PendingWorldCubemapOrigin ) : captureOriginXm;
    const bool largeJump = m_WorldCubemapOriginInitialized
        && ( XMVectorGetX( XMVector3LengthSq( rawOrigin - restartOrigin ) ) > 2500.0f * 2500.0f );

    // On >25 m teleport, immediately capture all 5 active faces directly into DynamicWorldCubemap.
    // On normal weather transitions, start amortized 1-face/frame capture so there is no 1-frame hitch.
    bool immediateCapture = false;
    if ( largeJump ) {
        m_WorldCubemapWasActive = true;
        m_WorldCubemapCapturePending = false;
        m_PendingWorldCubemapFaceCount = 0;
        m_WorldCubemapNeedsFullUpdate = false;
        m_WorldCubemapOriginInitialized = false;
        m_WorldCubemapBlend = 1.0f;
        immediateCapture = true;
    } else if ( !m_WorldCubemapWasActive || ( !m_WorldCubemapOriginInitialized && !m_WorldCubemapCapturePending ) ) {
        m_WorldCubemapWasActive = true;
        m_WorldCubemapCapturePending = false;
        m_PendingWorldCubemapFaceCount = 0;
        m_WorldCubemapNeedsFullUpdate = true;
        m_WorldCubemapBlend = 1.0f;
    }

    const bool lightingChanged = !m_WorldCubemapOriginInitialized
        || std::fabs( sunY - m_LastWorldCubemapSunY ) > 0.03f
        || std::fabs( rain - m_LastWorldCubemapRain ) > 0.08f;

    // Trigger 5-face amortized geometry capture (strictly 1 face/frame) at 7 m travel or lighting shift.
    // Wait until any active crossfade finishes before overwriting PendingWorldCubemap.
    if ( !immediateCapture
        && m_WorldCubemapBlend >= 1.0f
        && ( m_WorldCubemapNeedsFullUpdate
            || ( !m_WorldCubemapCapturePending && ( distFromCaptureSq > 700.0f * 700.0f || lightingChanged ) ) ) ) {
        XMStoreFloat3( &m_PendingWorldCubemapOrigin, rawOrigin );
        m_WorldCubemapCapturePending = true;
        m_PendingWorldCubemapFaceCount = 0;
        m_WorldCubemapNeedsFullUpdate = false;
    }
    XMStoreFloat3( &m_LastWorldCubemapCamPos, rawOrigin );

    if ( !immediateCapture && !m_WorldCubemapCapturePending )
        return;

    auto _ = RecordGraphicsEvent( GE_NAME("RenderDynamicWorldCubemap") );

    // Save previous OM and RS states
    ID3D11RenderTargetView* oldRTVs[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT] = {};
    ID3D11DepthStencilView* oldDSV = nullptr;
    Context->OMGetRenderTargets( D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTVs, &oldDSV );

    D3D11_VIEWPORT oldVP;
    UINT numVPs = 1;
    Context->RSGetViewports( &numVPs, &oldVP );

    // Prevent D3D11 pipeline hazard: ensure cubemap SRVs are unbound before RTV writes / GenerateMips
    ID3D11ShaderResourceView* nullSRVs16[16] = {};
    Context->PSSetShaderResources( 0, 16, nullSRVs16 );

    static const int captureFaces[5] = { 0, 1, 2, 4, 5 };

    if ( immediateCapture ) {
        bool allFacesRendered = true;
        for ( int f = 0; f < 5; ++f ) {
            if ( !RenderDynamicWorldCubemapFace( captureFaces[f], sky, &rawOrigin ) ) {
                allFacesRendered = false;
                break;
            }
        }
        Context->PSSetShaderResources( 0, 16, nullSRVs16 );
        if ( allFacesRendered ) {
            if ( DynamicWorldCubemap && DynamicWorldCubemap->GetShaderResView() ) {
                Context->GenerateMips( DynamicWorldCubemap->GetShaderResView().Get() );
            }
            XMStoreFloat3( &m_WorldCubemapCaptureOrigin, rawOrigin );
            m_PrevWorldCubemapCaptureOrigin = m_WorldCubemapCaptureOrigin;
            m_WorldCubemapOriginInitialized = true;
            m_LastWorldCubemapSunY = sunY;
            m_LastWorldCubemapRain = rain;
        } else {
            m_WorldCubemapNeedsFullUpdate = true;
        }
    } else if ( m_WorldCubemapCapturePending ) {
        const unsigned int faceIdx = std::clamp( m_PendingWorldCubemapFaceCount, 0u, 4u );
        if ( !RenderDynamicWorldCubemapFace( captureFaces[faceIdx], sky ) ) {
            m_WorldCubemapNeedsFullUpdate = true;
            m_WorldCubemapCapturePending = false;
            m_PendingWorldCubemapFaceCount = 0;
        } else {
            ++m_PendingWorldCubemapFaceCount;
        }

        // Clean up texture bindings to prevent hazards before swap / GenerateMips
        Context->PSSetShaderResources( 0, 16, nullSRVs16 );

        if ( m_WorldCubemapCapturePending && m_PendingWorldCubemapFaceCount >= 5 ) {
            DynamicWorldCubemap.swap( PendingWorldCubemap );
            if ( DynamicWorldCubemap && DynamicWorldCubemap->GetShaderResView() ) {
                Context->GenerateMips( DynamicWorldCubemap->GetShaderResView().Get() );
            }
            m_WorldCubemapBlend = m_WorldCubemapOriginInitialized ? 0.0f : 1.0f;
            m_PrevWorldCubemapCaptureOrigin = m_WorldCubemapCaptureOrigin;
            m_WorldCubemapCaptureOrigin = m_PendingWorldCubemapOrigin;
            m_WorldCubemapOriginInitialized = true;
            m_WorldCubemapCapturePending = false;
            m_PendingWorldCubemapFaceCount = 0;
            m_LastWorldCubemapSunY = sunY;
            m_LastWorldCubemapRain = rain;
        }
    }

    // Restore render target(s) and depth stencil
    Context->OMSetRenderTargets( D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT, oldRTVs, oldDSV );
    for ( UINT i = 0; i < D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT; ++i ) {
        if ( oldRTVs[i] ) oldRTVs[i]->Release();
    }
    if ( oldDSV ) oldDSV->Release();

    // Restore viewport
    if ( numVPs > 0 ) {
        Context->RSSetViewports( numVPs, &oldVP );
    }

    SetDefaultStates();
    UpdateRenderStates();
}

/** Called when a key got pressed */
XRESULT D3D11GraphicsEngine::OnKeyDown( unsigned int key ) {
    if ( !Engine::GAPI || Engine::IsShuttingDown() ) {
        return XR_FAILED;
    }
    switch ( key ) {
    case VK_NUMPAD7:
        if ( Engine::GAPI->GetRendererState().RendererSettings.AllowNumpadKeys ) {
            SaveScreenshotNextFrame = true;
        }
        break;

    default:
        break;
    }

    return XR_SUCCESS;
}

/** Reloads shaders */
XRESULT D3D11GraphicsEngine::ReloadShaders( ShaderCategory categories ) {
    XRESULT xr = ShaderManager->ReloadShaders( categories );

    return xr;
}

/** Returns the line renderer object */
BaseLineRenderer* D3D11GraphicsEngine::GetLineRenderer() {
    return LineRenderer.get();
}

/** Renders the shadowmaps for a pointlight */
void XM_CALLCONV D3D11GraphicsEngine::RenderShadowCube(
    FXMVECTOR position, float range,
    const RenderToDepthStencilBuffer& targetCube, Microsoft::WRL::ComPtr<ID3D11DepthStencilView> face,
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> debugRTV, bool cullFront, bool indoor, bool noNPCs,
    std::list<VobInfo*>* renderedVobs,
    std::list<SkeletalVobInfo*>* renderedMobs,
    std::vector<std::pair<MeshKey, MeshInfo*>>* worldMeshCache,
    bool clearDepth,
    unsigned int casterMask ) {

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !ShadowMaps ) {
        return;
    }
    ShadowMaps->RenderShadowCube( position, range, targetCube, face, debugRTV,
        cullFront, indoor, noNPCs, renderedVobs, renderedMobs, worldMeshCache, clearDepth, casterMask );
}

/** Renders the shadowmaps for the sun */
void XM_CALLCONV D3D11GraphicsEngine::RenderShadowmaps( FXMVECTOR cameraPosition,
    RenderToDepthStencilBuffer* target,
    bool cullFront, bool dontCull,
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> dsvOverwrite,
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> debugRTV,
    bool includeWater ) {

    if ( Engine::IsShuttingDown() || !Engine::GAPI || !ShadowMaps ) {
        return;
    }

    RenderShadowmapsParams renderParams = {};
    XMStoreFloat3( &renderParams.CameraPosition, cameraPosition );
    renderParams.Target = target;
    renderParams.CullFront = cullFront;
    renderParams.DontCull = dontCull;
    renderParams.DSVOverwrite = dsvOverwrite;
    renderParams.DebugRTV = debugRTV;
    renderParams.CascadeIndex = -1;
    renderParams.CascadeSplits = std::vector<float>();
    renderParams.CascadeCameraReplacements = nullptr;
    renderParams.IncludeWater = includeWater;

    ShadowMaps->RenderShadowmaps( renderParams );
}

/** Draws a fullscreenquad, copying the given texture to the viewport */
void D3D11GraphicsEngine::DrawQuad( INT2 position, INT2 size ) {
    if ( Engine::IsShuttingDown() || !Context || !PfxRenderer ) {
        return;
    }
    wrl::ComPtr<ID3D11ShaderResourceView> srv;
    Context->PSGetShaderResources( 0, 1, srv.GetAddressOf() );

    wrl::ComPtr<ID3D11RenderTargetView> rtv;
    Context->OMGetRenderTargets( 1, rtv.GetAddressOf(), nullptr );

    if ( srv.Get() ) {
        if ( rtv.Get() ) {
            PfxRenderer->CopyTextureToRTV( srv, rtv, size, false, position );
        }
    }
}

/** Sets the current rendering stage */
void D3D11GraphicsEngine::SetRenderingStage( D3D11ENGINE_RENDER_STAGE stage ) {
    RenderingStage = stage;
}

/** Returns the current rendering stage */
D3D11ENGINE_RENDER_STAGE D3D11GraphicsEngine::GetRenderingStage() {
    return RenderingStage;
}

/** Draws a VOB (used for inventory) */
void D3D11GraphicsEngine::DrawVobSingle( VobInfo* vob, zCCamera& camera ) {
    Engine::GAPI->SetViewTransformXM( XMLoadFloat4x4( &camera.GetTransformDX( zCCamera::ETransformType::TT_VIEW ) ) );

    // Important: We NEED a swapchain-sized depth stencil buffer here, otherwise Advanced Inventory VOBs will be rendered without depth testing and thus look very bad.
    GetContext()->OMSetRenderTargets( 1, Backbuffer->GetRenderTargetView().GetAddressOf(), m_SwapchainDepthStencilBuffer->GetDepthStencilView().Get() );

    // Set backface culling
    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_BACK;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    GetContext()->PSSetSamplers( 0, 1, DefaultSamplerState.GetAddressOf() );

    SetActivePixelShader( PShaderID::PS_Preview_Textured );
    SetActiveVertexShader( VShaderID::VS_Ex );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    VS_ExConstantBuffer_PerInstance cbInstance = {};
    cbInstance.World = *vob->Vob->GetWorldMatrixPtr();
    cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
    ActiveVS->GetBuffer( "Matrices_PerInstances" ).Update( &cbInstance, sizeof( cbInstance ) ).Bind();

    for ( auto const& itm : vob->VisualInfo->Meshes ) {
        // Cache & bind texture
        zCTexture* texture;
        if ( itm.first && ( texture = itm.first->GetTexture() ) != nullptr ) {
            if ( texture->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
                texture->Bind( 0 );
            } else {
                continue;
            }
        } else {
            continue;
        }
        for ( auto const& itm2nd : itm.second ) {
            // Draw instances
            DrawVertexBufferIndexed(
                itm2nd->MeshVertexBuffer, itm2nd->MeshIndexBuffer,
                itm2nd->Indices.size() );
        }
    }

    GetContext()->OMSetRenderTargets( 1, Backbuffer->GetRenderTargetView().GetAddressOf(), nullptr );

    // Disable culling again
    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    GetContext()->PSSetSamplers( 0, 1, ClampSamplerState.GetAddressOf() );
}

/** Update focus window state */
void D3D11GraphicsEngine::UpdateFocus( HWND hWnd, bool focus_state )
{
    if ( !hWnd || ( OutputWindow && hWnd != OutputWindow ) ) {
        return;
    }

    bool effectiveFocus = false;
    if ( focus_state && !IsIconic( hWnd ) ) {
        HWND fg = GetForegroundWindow();
        HWND root = GetAncestor( hWnd, GA_ROOT );
        // Window is active if it or its root ancestor is the foreground window,
        // or if foreground is temporarily transitioning (nullptr), or if it holds keyboard focus:
        if ( fg == hWnd || ( root && fg == root ) || fg == nullptr || GetFocus() == hWnd ) {
            effectiveFocus = true;
        } else {
            // When activated via Alt+Tab or mouse click, Windows may deliver the activation
            // message slightly before GetForegroundWindow() has updated its internal state.
            // If the window is visible and not minimized, honor the explicit focus_state:
            effectiveFocus = ( IsWindowVisible( hWnd ) != FALSE );
        }
    }

    if ( m_isWindowActive == effectiveFocus ) {
        return;
    }

    m_isWindowActive = effectiveFocus;
    UpdateClipCursor( hWnd );
}

/** Update clipping cursor onto window */
void D3D11GraphicsEngine::UpdateClipCursor( HWND hWnd )
{
#ifndef BUILD_SPACER_NET
    if ( !hWnd ) {
        ClipCursor( nullptr );
        return;
    }

    RECT rect = {};
    static RECT last_clipped_rect = {};

    // People use open settings window to navigate to other screens
    if ( m_isWindowActive && !HasSettingsWindow() ) {
        if ( !IsWindow( hWnd ) || !GetClientRect( hWnd, &rect )
            || !ClientToScreen( hWnd, reinterpret_cast<LPPOINT>(&rect) )
            || !ClientToScreen( hWnd, reinterpret_cast<LPPOINT>(&rect) + 1 ) ) {
            ClipCursor( nullptr );
            return;
        }
        if ( ClipCursor( &rect ) ) {
            last_clipped_rect = rect;
        }
    } else {
        if ( GetClipCursor( &rect ) && memcmp( &rect, &last_clipped_rect, sizeof( RECT ) ) == 0 ) {
            ClipCursor( nullptr );
            ZeroMemory( &last_clipped_rect, sizeof( RECT ) );
        }
    }
#endif
}

/** Message-Callback for the main window */
LRESULT D3D11GraphicsEngine::OnWindowMessage( HWND hWnd, UINT msg, WPARAM wParam,
    LPARAM lParam ) {
    if ( Engine::IsShuttingDown() ) {
        return 0;
    }
    switch ( msg ) {
        case WM_ACTIVATEAPP: UpdateFocus( hWnd, wParam != FALSE ); break;
        case WM_NCACTIVATE: UpdateFocus( hWnd, !!wParam ); break;
        case WM_ACTIVATE: UpdateFocus( hWnd, LOWORD( wParam ) != WA_INACTIVE ); break;
        case WM_SETFOCUS: UpdateFocus( hWnd, true ); break;
        case WM_KILLFOCUS: UpdateFocus( hWnd, false ); break;
        case WM_WINDOWPOSCHANGED:
            UpdateFocus( hWnd, !IsIconic( hWnd ) && ( GetForegroundWindow() == hWnd || GetFocus() == hWnd ) );
            UpdateClipCursor( hWnd );
            break;
    }
    return 0;
}

void D3D11GraphicsEngine::UpdateShouldBlockGameInput( ) {
    if ( auto hImgui = Engine::ImGuiHandle; hImgui && Engine::GAPI ) {
        auto oldIsActive = hImgui->IsActive;
        hImgui->IsActive = hImgui->SettingsVisible || hImgui->LibShowBlockingThisFrame;
        hImgui->UpdateBlockGameInput();

        if ( oldIsActive != hImgui->IsActive ) {
            Engine::GAPI->SetEnableGothicInput( !hImgui->IsActive );
        }
    }
}

/** Handles an UI-Event */
void D3D11GraphicsEngine::OnUIEvent( EUIEvent uiEvent ) {

    if ( !Engine::GAPI || Engine::IsShuttingDown() || !OutputWindow ) {
        return;
    }

    if ( uiEvent == UI_OpenSettings || uiEvent == UI_OpenSettingsFromGothicVideoSettings ) {
        if ( auto hImgui = Engine::ImGuiHandle ) {
            const bool openSettings = !hImgui->SettingsVisible;
            hImgui->SettingsVisible = openSettings;
            if ( openSettings ) {
                hImgui->OnSettingsOpened();
            }
            UpdateShouldBlockGameInput();

        }
        UpdateClipCursor( OutputWindow );
    } else if ( uiEvent == UI_ClosedSettings ) {
        // Settings can be closed in multiple ways
        if ( auto hImgui = Engine::ImGuiHandle; hImgui && hImgui->GetIsActive() ) {
            hImgui->SettingsVisible = false;
        }
        UpdateShouldBlockGameInput();

        UpdateClipCursor( OutputWindow );
    }
}

/** Returns the data of the backbuffer */
void D3D11GraphicsEngine::GetBackbufferData( bool thumbnail, byte** data, INT2& buffersize, int& pixelsize ) {
    if ( data ) {
        *data = nullptr;
    }
    pixelsize = 0;
    if ( !data || Engine::IsShuttingDown() || !Engine::GAPI || !Device || !Context
        || !PfxRenderer || !ShaderManager || !HDRBackBuffer
        || !HDRBackBuffer->GetShaderResView() || !HDRBackBuffer->GetRenderTargetView() ) {
        buffersize = INT2( 0, 0 );
        return;
    }

    if ( thumbnail ) {
        buffersize = INT2( 256, 256 );
    } else {
        buffersize = Resolution;
    }
    if ( buffersize.x <= 0 || buffersize.y <= 0 ) {
        buffersize = INT2( 0, 0 );
        return;
    }

    // Copy HDR scene to backbuffer
    SetDefaultStates();

    SetActivePixelShader( PShaderID::PS_PFX_GammaCorrectInv );
    if ( !ActivePS ) {
        buffersize = INT2( 0, 0 );
        return;
    }
    ActivePS->Apply();

    GammaCorrectConstantBuffer gcb = {};
    gcb.G_Gamma = Engine::GAPI->GetGammaValue();
    gcb.G_Brightness = Engine::GAPI->GetBrightnessValue();
    gcb.G_Pad = Engine::GAPI->GetSaturationValue();

    ActivePS->GetBuffer( "GammaCorrectConstantBuffer" ).Update( &gcb ).Bind();

    HRESULT hr;
    auto rt = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), buffersize.x, buffersize.y, DXGI_FORMAT_ENGINE_SWAPCHAIN  );
    if ( !rt || !rt->GetTexture() || !rt->GetRenderTargetView() ) {
        buffersize = INT2( 0, 0 );
        return;
    }
    PfxRenderer->CopyTextureToRTV( HDRBackBuffer->GetShaderResView(), rt->GetRenderTargetView(), buffersize, true );
    GetContext()->Flush();

    auto outputData = std::make_unique<byte[]>(
        static_cast<size_t>( buffersize.x ) * static_cast<size_t>( buffersize.y ) * 4u );

    D3D11_TEXTURE2D_DESC texDesc;
    texDesc.ArraySize = 1;
    texDesc.BindFlags = 0;
    texDesc.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    texDesc.Format = DXGI_FORMAT_ENGINE_SWAPCHAIN ;
    texDesc.Width = buffersize.x;
    texDesc.Height = buffersize.y;
    texDesc.MipLevels = 1;
    texDesc.MiscFlags = 0;
    texDesc.SampleDesc.Count = 1;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Usage = D3D11_USAGE_STAGING;

    wrl::ComPtr<ID3D11Texture2D> texture;
    LE( GetDevice()->CreateTexture2D( &texDesc, 0, texture.GetAddressOf() ) );
    if ( !texture.Get() ) {
        if ( thumbnail ) {
            LogInfo() << "Thumbnail failed. Texture could not be created";
        } else {
            LogInfo() << "GetBackbufferData failed. Texture could not be created";
        }
        return;
    }
    GetContext()->CopyResource( texture.Get(), rt->GetTexture().Get() );
    GetContext()->Flush();

    // Get data
    D3D11_MAPPED_SUBRESOURCE res;
    if ( SUCCEEDED( GetContext()->Map( texture.Get(), 0, D3D11_MAP_READ, 0, &res ) ) ) {
        unsigned char* dstData = reinterpret_cast<unsigned char*>(res.pData);
        unsigned char* srcData = reinterpret_cast<unsigned char*>(outputData.get());
        UINT length = buffersize.x * 4;
        if ( length == res.RowPitch ) {
            memcpy( srcData, dstData, length * buffersize.y );
        } else {
            if ( length > res.RowPitch ) {
                length = res.RowPitch;
            }

            for ( int row = 0; row < buffersize.y; ++row ) {
                memcpy( srcData, dstData, length );
                srcData += length;
                dstData += res.RowPitch;
            }
        }
        GetContext()->Unmap( texture.Get(), 0 );
    } else {
        if ( thumbnail ) {
            LogInfo() << "Thumbnail failed";
        } else {
            LogInfo() << "GetBackbufferData failed";
        }
        buffersize = INT2( 0, 0 );
        return;
    }

    pixelsize = 4;
    *data = outputData.release();
}

/* Binds the right shader for the given texture */
bool D3D11GraphicsEngine::BindShaderForTexture( zCTexture* texture,
    bool forceAlphaTest,
    int zMatAlphaFunc,
    MaterialInfo::EMaterialType materialInfo,
    bool allowWetNormalFallback ) {
    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    const bool useNormalmappedShaders =
        (rendererSettings.GetEffectiveNormalmaps() && rendererSettings.GetEffectiveNormalmapStrength() > 0.0001f)
        || rendererSettings.GetEffectiveDisplacementStrength() > 0.0001f;
    const PShaderID normalmapped = useNormalmappedShaders
        ? PShaderID::PS_DiffuseNormalmapped : PShaderID::PS_Diffuse;
    const PShaderID normalmappedFxMap = useNormalmappedShaders
        ? PShaderID::PS_DiffuseNormalmappedFxMap : PShaderID::PS_Diffuse;
    const PShaderID normalmappedAlphaTest = useNormalmappedShaders
        ? PShaderID::PS_DiffuseNormalmappedAlphaTest : PShaderID::PS_DiffuseAlphaTest;
    const PShaderID normalmappedAlphaTestFxMap = useNormalmappedShaders
        ? PShaderID::PS_DiffuseNormalmappedAlphaTestFxMap : PShaderID::PS_DiffuseAlphaTest;
    return ActiveSceneRenderer->BindShaderForTexture( GetShaderManager(), ActivePS,
        texture, forceAlphaTest, zMatAlphaFunc, materialInfo,
        normalmapped,
        normalmappedFxMap,
        normalmappedAlphaTest,
        normalmappedAlphaTestFxMap,
        allowWetNormalFallback );
}

/** Draws the given list of decals */
ID3D11BlendState* D3D11GraphicsEngine::GetDecalReactiveBlendState( int alphaFunc ) {
    auto it = m_DecalReactiveBlendStates.find( alphaFunc );
    if ( it != m_DecalReactiveBlendStates.end() ) {
        return it->second.Get();
    }

    D3D11_BLEND_DESC desc = {};
    desc.IndependentBlendEnable = (GetDevice()->GetFeatureLevel() >= D3D_FEATURE_LEVEL_10_1) ? TRUE : FALSE;

    // RenderTarget[0]: Scene HDRBackBuffer (matches Gothic alphaFunc blending)
    auto& rt0 = desc.RenderTarget[0];
    rt0.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;

    switch ( alphaFunc ) {
    case zMAT_ALPHA_FUNC_BLEND:
    case zMAT_ALPHA_FUNC_BLEND_TEST:
        rt0.BlendEnable = TRUE;
        rt0.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt0.DestBlend = D3D11_BLEND_INV_SRC_ALPHA;
        rt0.BlendOp = D3D11_BLEND_OP_ADD;
        rt0.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt0.DestBlendAlpha = D3D11_BLEND_INV_SRC_ALPHA;
        rt0.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        break;

    case zMAT_ALPHA_FUNC_ADD:
        rt0.BlendEnable = TRUE;
        rt0.SrcBlend = D3D11_BLEND_SRC_ALPHA;
        rt0.DestBlend = D3D11_BLEND_ONE;
        rt0.BlendOp = D3D11_BLEND_OP_ADD;
        rt0.SrcBlendAlpha = D3D11_BLEND_ONE;
        rt0.DestBlendAlpha = D3D11_BLEND_ZERO;
        rt0.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        break;

    case zMAT_ALPHA_FUNC_MUL:
        rt0.BlendEnable = TRUE;
        rt0.SrcBlend = D3D11_BLEND_DEST_COLOR;
        rt0.DestBlend = D3D11_BLEND_ZERO;
        rt0.BlendOp = D3D11_BLEND_OP_ADD;
        rt0.SrcBlendAlpha = D3D11_BLEND_DEST_ALPHA;
        rt0.DestBlendAlpha = D3D11_BLEND_ZERO;
        rt0.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        break;

    case zMAT_ALPHA_FUNC_MUL2:
        rt0.BlendEnable = TRUE;
        rt0.SrcBlend = D3D11_BLEND_DEST_COLOR;
        rt0.DestBlend = D3D11_BLEND_SRC_COLOR;
        rt0.BlendOp = D3D11_BLEND_OP_ADD;
        rt0.SrcBlendAlpha = D3D11_BLEND_DEST_ALPHA;
        rt0.DestBlendAlpha = D3D11_BLEND_SRC_ALPHA;
        rt0.BlendOpAlpha = D3D11_BLEND_OP_ADD;
        break;

    default:
        rt0.BlendEnable = FALSE;
        break;
    }

    // RenderTarget[1]: FSR3 Reactive Mask (always MAX blend so overlapping decals never reduce reactivity)
    auto& rt1 = desc.RenderTarget[1];
    rt1.BlendEnable = TRUE;
    rt1.SrcBlend = D3D11_BLEND_ONE;
    rt1.DestBlend = D3D11_BLEND_ONE;
    rt1.BlendOp = D3D11_BLEND_OP_MAX;
    rt1.SrcBlendAlpha = D3D11_BLEND_ONE;
    rt1.DestBlendAlpha = D3D11_BLEND_ONE;
    rt1.BlendOpAlpha = D3D11_BLEND_OP_MAX;
    rt1.RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_RED;

    Microsoft::WRL::ComPtr<ID3D11BlendState> blendState;
    if ( SUCCEEDED( GetDevice()->CreateBlendState( &desc, blendState.GetAddressOf() ) ) ) {
        m_DecalReactiveBlendStates[alphaFunc] = blendState;
        return blendState.Get();
    }
    return nullptr;
}

/** Draws the given list of decals */
void D3D11GraphicsEngine::DrawDecalList( const std::vector<zCVob*>& decals, bool lighting, ID3D11RenderTargetView* reactiveMaskRTV ) {

    SetDefaultStates();
    TracyD3D11ZoneCGX( "DrawDecalList" );
    auto _ = RecordGraphicsEvent( GE_NAME( "DrawDecalList" ) );

    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );  // Update view transform

    struct ScopedDecalReactiveRestore {
        D3D11GraphicsEngine* Engine = nullptr;
        bool Active = false;
        Microsoft::WRL::ComPtr<ID3D11BlendState> PrevBlendState;
        FLOAT PrevBlendFactor[4] = {};
        UINT PrevSampleMask = 0xFFFFFFFF;

        ~ScopedDecalReactiveRestore() {
            if ( Active && Engine ) {
                ID3D11RenderTargetView* rtvs[1] = { Engine->HDRBackBuffer->GetRenderTargetView().Get() };
                Engine->GetContext()->OMSetRenderTargets( 1, rtvs, Engine->DepthStencilBuffer->GetDepthStencilView().Get() );
                if ( PrevBlendState ) {
                    Engine->GetContext()->OMSetBlendState( PrevBlendState.Get(), PrevBlendFactor, PrevSampleMask );
                }
                Engine->FFBlendStateHash = 0;
                ::Engine::GAPI->GetRendererState().BlendState.SetDefault();
                ::Engine::GAPI->GetRendererState().BlendState.SetDirty();
                Engine->UpdateRenderStates();
            }
        }
    } reactiveRestore;

    // Set up alpha and render targets
    if ( !lighting ) {
        SetActivePixelShader( PShaderID::PS_Transparency );
        Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
        Engine::GAPI->GetRendererState().DepthState.SetDirty();
        if ( reactiveMaskRTV ) {
            reactiveRestore.Engine = this;
            reactiveRestore.Active = true;
            GetContext()->OMGetBlendState( reactiveRestore.PrevBlendState.GetAddressOf(), reactiveRestore.PrevBlendFactor, &reactiveRestore.PrevSampleMask );

            ID3D11RenderTargetView* rtvs[2] = {
                HDRBackBuffer->GetRenderTargetView().Get(),
                reactiveMaskRTV
            };
            GetContext()->OMSetRenderTargets( 2, rtvs, DepthStencilBuffer->GetDepthStencilView().Get() );
        }
    } else {
        SetActivePixelShader( PShaderID::PS_World_NoMV );
    }

    SetActiveVertexShader( VShaderID::VS_DecalInstanced );
    GetActivePS()->Apply();
    GetActiveVS()->Apply();

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();
    XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();

    struct DecalInstance {
        zCMaterial* material;
        zCTexture* texture;
        int alphaFunc;
        XMFLOAT4X4 worldView;
        bool ignoreDayLight;
        float reactiveFactor;
    };
    static std::vector<DecalInstance> instances;
    instances.clear();
    instances.reserve( decals.size() );

    for ( unsigned int i = 0; i < decals.size(); i++ ) {
        zCDecal* d = static_cast<zCDecal*>(decals[i]->GetVisual());
        if ( !d ) {
            continue;
        }

        zCMaterial* material = d->GetDecalSettings()->DecalMaterial;
        if ( !material ) {
            continue;
        }

        zCTexture* texture = material->GetTexture();
        if ( !texture ) {
            continue;
        }
        int alphaFunc = material->GetAlphaFunc();
        if ( alphaFunc == zMAT_ALPHA_FUNC_MAT_DEFAULT ) {
            alphaFunc = zMAT_ALPHA_FUNC_BLEND;
            if ( !texture->HasAlphaChannel() ) {
                alphaFunc = zMAT_ALPHA_FUNC_NONE;
            }
        } else if ( alphaFunc == zMAT_ALPHA_FUNC_NONE && texture->HasAlphaChannel() ) {
            // Legacy spacer worlds sometimes leave transparent decals on NONE, which
            // pushes them into the G-buffer lighting pass and makes them appear overly dark.
            alphaFunc = zMAT_ALPHA_FUNC_BLEND;
        }

        if ( lighting && !(alphaFunc == zMAT_ALPHA_FUNC_NONE || alphaFunc == zMAT_ALPHA_FUNC_TEST) )
            continue;  // Only allow no alpha or alpha test

        if ( !lighting ) {
            const auto alphaPart = (material->GetColor() >> 24);
            if ( alphaPart == 0 ) {
                continue;  // Don't render fully transparent decals
            }

            // Only keep decals with a supported blend mode (matches the draw-time switch below)
            switch ( alphaFunc ) {
            case zMAT_ALPHA_FUNC_BLEND:
            case zMAT_ALPHA_FUNC_BLEND_TEST:
            case zMAT_ALPHA_FUNC_ADD:
            case zMAT_ALPHA_FUNC_MUL:
            case zMAT_ALPHA_FUNC_MUL2:
                break;
            default:
                continue;
            }
        }

        int alignment = decals[i]->GetAlignment();
        XMMATRIX world = decals[i]->GetWorldMatrixXM();
        XMMATRIX offset =
            XMMatrixTranslation( d->GetDecalSettings()->DecalOffset.x, -d->GetDecalSettings()->DecalOffset.y, 0 );
        XMMATRIX scale =
            XMMatrixTranspose( XMMatrixScaling( d->GetDecalSettings()->DecalSize.x * 2,
                -d->GetDecalSettings()->DecalSize.y * 2, 1 ) );

        if ( alignment == zVISUAL_CAM_ALIGN_YAW ) {
            XMFLOAT3 decalPos = decals[i]->GetPositionWorld();
            XMVECTOR at = XMVectorSet( decalPos.x - camPos.x, 0.0f, decalPos.z - camPos.z, 0.0f );
            XMFLOAT4 atLengthSq = {};
            XMStoreFloat4( &atLengthSq, XMVector3LengthSq( at ) );

            // Match original Gothic cam-align yaw: SetAt/SetUp/MakeOrthonormal on object transform.
            if ( atLengthSq.x > 1e-6f ) {
                XMMATRIX worldObj = XMMatrixTranspose( world );
                XMVECTOR translation = worldObj.r[3];

                at = XMVector3Normalize( at );
                XMVECTOR up = XMVectorSet( 0.0f, 1.0f, 0.0f, 0.0f );
                XMVECTOR right = XMVector3Normalize( XMVector3Cross( up, at ) );
                up = XMVector3Normalize( XMVector3Cross( at, right ) );

                XMFLOAT3 right3 = {};
                XMFLOAT3 up3 = {};
                XMFLOAT3 at3 = {};
                XMFLOAT3 translation3 = {};
                XMStoreFloat3( &right3, right );
                XMStoreFloat3( &up3, up );
                XMStoreFloat3( &at3, at );
                XMStoreFloat3( &translation3, translation );

                worldObj.r[0] = XMVectorSet( right3.x, right3.y, right3.z, 0.0f );
                worldObj.r[1] = XMVectorSet( up3.x, up3.y, up3.z, 0.0f );
                worldObj.r[2] = XMVectorSet( at3.x, at3.y, at3.z, 0.0f );
                worldObj.r[3] = XMVectorSet( translation3.x, translation3.y, translation3.z, 1.0f );

                world = XMMatrixTranspose( worldObj );
            }
        } else if ( alignment == zVISUAL_CAM_ALIGN_FULL ) {
            XMFLOAT3 decalPos = decals[i]->GetPositionWorld();
            XMVECTOR at = XMVectorSet( decalPos.x - camPos.x, decalPos.y - camPos.y, decalPos.z - camPos.z, 0.0f );
            XMFLOAT4 atLengthSq = {};
            XMStoreFloat4( &atLengthSq, XMVector3LengthSq( at ) );

            if ( atLengthSq.x > 1e-6f ) {
                at = XMVector3Normalize( at );

                XMVECTOR upRef = XMVectorSet( 0.0f, 1.0f, 0.0f, 0.0f );
                XMFLOAT4 upDot = {};
                XMStoreFloat4( &upDot, XMVector3Dot( at, upRef ) );

                if ( fabsf( upDot.x ) > 0.999f ) {
                    upRef = XMVectorSet( 0.0f, 0.0f, 1.0f, 0.0f );
                }

                XMVECTOR right = XMVector3Normalize( XMVector3Cross( upRef, at ) );
                XMVECTOR up = XMVector3Normalize( XMVector3Cross( at, right ) );

                XMFLOAT3 right3 = {};
                XMFLOAT3 up3 = {};
                XMFLOAT3 at3 = {};
                XMStoreFloat3( &right3, right );
                XMStoreFloat3( &up3, up );
                XMStoreFloat3( &at3, at );

                XMMATRIX worldObj;
                worldObj.r[0] = XMVectorSet( right3.x, right3.y, right3.z, 0.0f );
                worldObj.r[1] = XMVectorSet( up3.x, up3.y, up3.z, 0.0f );
                worldObj.r[2] = XMVectorSet( at3.x, at3.y, at3.z, 0.0f );
                worldObj.r[3] = XMVectorSet( decalPos.x, decalPos.y, decalPos.z, 1.0f );

                world = XMMatrixTranspose( worldObj );
            } else {
                world = XMMatrixTranspose( XMMatrixTranslation( decalPos.x, decalPos.y, decalPos.z ) );
            }
        }

        float reactiveFactor = 0.0f;
        if ( !lighting && reactiveMaskRTV ) {
            DWORD texFlags = *reinterpret_cast<const DWORD*>(
                reinterpret_cast<DWORD>(texture) + GothicMemoryLocations::zCTexture::Offset_Flags );
            const bool isAnimated = (texFlags & GothicMemoryLocations::zCTexture::Mask_FlagIsAnimated) != 0;

            if ( isAnimated ) {
                reactiveFactor = 0.85f;
            } else {
                std::string_view texName = texture->GetNameWithoutExtView();
                auto startsWithNoCase = []( std::string_view str, std::string_view prefix ) {
                    if ( str.size() < prefix.size() ) return false;
                    for ( size_t k = 0; k < prefix.size(); ++k ) {
                        if ( ::tolower( static_cast<unsigned char>(str[k]) ) !=
                             ::tolower( static_cast<unsigned char>(prefix[k]) ) )
                            return false;
                    }
                    return true;
                };
                if ( startsWithNoCase( texName, "fire_" )
                    || startsWithNoCase( texName, "candle" )
                    || startsWithNoCase( texName, "flam" )
                    || startsWithNoCase( texName, "humanburn" ) ) {
                    reactiveFactor = 0.85f;
                }
            }
        }
        DecalInstance inst;
        inst.material = material;
        inst.texture = texture;
        inst.alphaFunc = alphaFunc;
        inst.ignoreDayLight = d->GetDecalSettings()->IgnoreDayLight != FALSE;
        inst.reactiveFactor = reactiveFactor;
        XMStoreFloat4x4( &inst.worldView, view * world * offset * scale );
        instances.push_back( inst );
    }

    if ( instances.empty() ) {
        return;
    }

    // Group instances by render state, reactivity and active frame texture so that all decals
    // on the same frame can be rendered together in optimal instanced batches.
    std::stable_sort( instances.begin(), instances.end(), []( const DecalInstance& a, const DecalInstance& b ) {
        if ( a.alphaFunc != b.alphaFunc )
            return a.alphaFunc < b.alphaFunc;
        if ( a.ignoreDayLight != b.ignoreDayLight )
            return a.ignoreDayLight < b.ignoreDayLight;
        if ( a.reactiveFactor != b.reactiveFactor )
            return a.reactiveFactor < b.reactiveFactor;
        if ( a.texture != b.texture )
            return a.texture < b.texture;

        const auto& nameA = a.material->__GetName();
        const auto& nameB = b.material->__GetName();
        std::string_view svA( nameA.ToChar(), nameA.Length() );
        std::string_view svB( nameB.ToChar(), nameB.Length() );
        if ( svA != svB )
            return svA < svB;

        DWORD colA = a.material->GetColor();
        DWORD colB = b.material->GetColor();
        if ( colA != colB )
            return colA < colB;

        if ( a.material->GetFlags() != b.material->GetFlags() )
            return a.material->GetFlags() < b.material->GetFlags();

        return false;
    } );

    // upload instance data into 3-frame fenced ring
    const unsigned int neededBytes = static_cast<unsigned int>(instances.size() * sizeof( XMFLOAT4X4 ));
    FrameInstancingAllocation decalAlloc = AcquireFrameInstancingAllocation( m_DecalInstancingPool, neededBytes, "DecalInstancingRing" );
    if ( !decalAlloc.Buffer ) {
        LogError() << "Failed to acquire decal instance buffer!";
        return;
    }

    void* mappedData;
    UINT mappedSize;
    if ( XR_SUCCESS != decalAlloc.Buffer->Map( D3D11VertexBuffer::M_WRITE_NO_OVERWRITE, &mappedData, &mappedSize ) ) {
        LogError() << "Failed to map decal instance buffer!";
        return;
    }
    auto* destData = static_cast<XMFLOAT4X4*>( static_cast<void*>( static_cast<byte*>(mappedData) + decalAlloc.OffsetInBytes ) );
    for ( size_t i = 0; i < instances.size(); ++i ) {
        destData[i] = instances[i].worldView;
    }
    decalAlloc.Buffer->Unmap();

    // draw per consecutive same-material
    UINT strides[2] = { sizeof( ExVertexStruct ), sizeof( XMFLOAT4X4 ) };
    UINT offsets[2] = { 0, decalAlloc.OffsetInBytes };
    ID3D11Buffer* vbs[2] = {
        QuadVertexBuffer->GetVertexBuffer().Get(),
        decalAlloc.Buffer->GetVertexBuffer().Get()
    };
    Context->IASetVertexBuffers( 0, 2, vbs, strides, offsets );
    D3D11PipelineStateCache::SetIndexBuffer( Context.Get(), QuadIndexBuffer->GetVertexBuffer().Get(), VERTEX_INDEX_DXGI_FORMAT, 0 );

    GhostAlphaConstantBuffer gacb = {};
    gacb.GA_ViewportSize = float2( Engine::GraphicsEngine->GetResolution().x, Engine::GraphicsEngine->GetResolution().y );
    gacb.GA_Alpha = 1.0f;
    gacb.GA_LightingScale = 1.0f;
    gacb.GA_LightingTint = float3( 1.0f, 1.0f, 1.0f );
    gacb.GA_ReactiveFactor = 0.0f;
    if ( !lighting ) {
        auto saturateDecal = []( float v ) { return v < 0.0f ? 0.0f : ( v > 1.0f ? 1.0f : v ); };
        if ( auto sky = Engine::GAPI->GetSky() ) {
            const auto& atmo = sky->GetAtmosphereCB();
            float night = GetAmbientNightTransitionWeight(
                atmo.AC_LightPos.y, atmo.AC_EnableNightAtmosphere );
            float rain = std::max( saturateDecal( atmo.AC_RainFXWeight ), saturateDecal( atmo.AC_SceneWettness ) );
            gacb.GA_LightingScale = ( 1.0f + ( 0.34f - 1.0f ) * night ) * ( 1.0f + ( 0.78f - 1.0f ) * rain );
            gacb.GA_LightingTint = float3(
                1.0f + ( 0.50f - 1.0f ) * night * 0.80f,
                1.0f + ( 0.65f - 1.0f ) * night * 0.80f,
                1.0f );
        }
    }
    const float ambientDecalLightingScale = gacb.GA_LightingScale;
    const float3 ambientDecalLightingTint = gacb.GA_LightingTint;

    int lastAlphaFunc = -1;
    zCTexture* lastTex = nullptr;
    float lastGhostAlpha = gacb.GA_Alpha;
    float lastLightingScale = gacb.GA_LightingScale;
    float lastReactiveFactor = gacb.GA_ReactiveFactor;
    auto psBufGAI = GetActivePS()->GetBuffer( "GhostAlphaInfo" )
        .Update( &gacb )
        .Bind();

    for ( size_t i = 0; i < instances.size(); ) {
        auto material = instances[i].material;
        auto texture = instances[i].texture;
        int alphaFunc = instances[i].alphaFunc;
        bool ignoreDayLight = instances[i].ignoreDayLight;
        float reactiveFactor = instances[i].reactiveFactor;

        const auto& firstMatName = material->__GetName();
        std::string_view firstMaterialName = { firstMatName.ToChar(), firstMatName.Length() };
        const size_t start = i;
        while ( i < instances.size() ) {
            const auto& matName = instances[i].material->__GetName();
            std::string_view materialName = { matName.ToChar(), matName.Length() };
            if ( materialName != firstMaterialName ) {
                break;
            }
            if ( instances[i].texture != texture
                || instances[i].alphaFunc != alphaFunc
                || instances[i].ignoreDayLight != ignoreDayLight
                || instances[i].reactiveFactor != reactiveFactor
                || material->GetColor() != instances[i].material->GetColor()
                || material->GetFlags() != instances[i].material->GetFlags() ) {
                break;
            }
            ++i;
        }
        const unsigned int count = static_cast<unsigned int>(i - start);

        if ( !lighting ) {
            const float lightingScale = ignoreDayLight ? 1.0f : ambientDecalLightingScale;
            bool needsGacbUpdate = false;
            if ( lastLightingScale != lightingScale ) {
                gacb.GA_LightingScale = lightingScale;
                gacb.GA_LightingTint = ignoreDayLight
                    ? float3( 1.0f, 1.0f, 1.0f )
                    : ambientDecalLightingTint;
                lastLightingScale = lightingScale;
                needsGacbUpdate = true;
            }
            if ( lastReactiveFactor != reactiveFactor ) {
                gacb.GA_ReactiveFactor = reactiveFactor;
                lastReactiveFactor = reactiveFactor;
                needsGacbUpdate = true;
            }
            if ( needsGacbUpdate ) {
                psBufGAI.Update( &gacb ).Bind();
            }

            if ( reactiveMaskRTV ) {
                if ( lastAlphaFunc != alphaFunc ) {
                    ID3D11BlendState* bs = GetDecalReactiveBlendState( alphaFunc );
                    if ( bs ) {
                        GetContext()->OMSetBlendState( bs, nullptr, 0xFFFFFFFF );
                    }
                    lastAlphaFunc = alphaFunc;
                }
            } else {
                switch ( alphaFunc ) {
                case zMAT_ALPHA_FUNC_BLEND:
                case zMAT_ALPHA_FUNC_BLEND_TEST:
                    Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
                    break;

                case zMAT_ALPHA_FUNC_ADD:
                    Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
                    break;

                case zMAT_ALPHA_FUNC_MUL:
                    Engine::GAPI->GetRendererState().BlendState.SetModulateBlending();
                    break;

                case zMAT_ALPHA_FUNC_MUL2:
                    Engine::GAPI->GetRendererState().BlendState.SetModulate2Blending();
                    break;

                default:
                    continue;
                }

                if ( lastAlphaFunc != alphaFunc ) {
                    Engine::GAPI->GetRendererState().BlendState.SetDirty();
                    UpdateRenderStates();
                    lastAlphaFunc = alphaFunc;
                }
            }
        }

        if ( texture != lastTex ) {
            if ( !texture || texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                continue;  // Don't render not cached surfaces
            }
            MyDirectDrawSurface7* surface = texture->GetSurface();
            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
            if ( !engineTex ) {
                continue;
            }
            auto t = engineTex->GetShaderResourceView().Get();
            Context->PSSetShaderResources( 0, 1, &t );
            lastTex = texture;
        }

        if ( !lighting ) {
            const auto ghostAlpha = (material->GetColor() >> 24) * inv255f;
            if ( lastGhostAlpha != ghostAlpha ) {
                gacb.GA_Alpha = ghostAlpha;
                psBufGAI.Update( &gacb ).Bind();
                lastGhostAlpha = gacb.GA_Alpha;
            }
        }

        GetContext()->DrawIndexedInstanced( 6, count, 0, 0, static_cast<unsigned int>(start) );
        Engine::GAPI->GetRendererState().RendererInfo.FrameDrawnTriangles += 2 * count;
    }

    // Unbind the instance buffer from slot 1 again
    ID3D11Buffer* nullBuf = nullptr;
    UINT nullStride = 0;
    UINT nullOffset = 0;
    Context->IASetVertexBuffers( 1, 1, &nullBuf, &nullStride, &nullOffset );
    if ( !lighting ) {
        Context->PSSetShaderResources( 3, 1, s_nullSRVs );
    }
}

/** Draws quadmarks in a simple way */
void D3D11GraphicsEngine::DrawQuadMarks() {
    const auto& quadMarks = Engine::GAPI->GetQuadMarks();
    if ( quadMarks.empty() ) return;

    SetActiveVertexShader( VShaderID::VS_Ex );
    SetActivePixelShader( PShaderID::PS_World );

    SetDefaultStates();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );  // Update view transform

    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();

    ActivePS->GetBuffer( "FFPipelineConstantBuffer" )
        .Update( &Engine::GAPI->GetRendererState().GraphicsState )
        .Bind();

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    int alphaFunc = zMAT_ALPHA_FUNC_NONE;

    auto vfxRadiusSq = Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveVisualFXDrawRadius() * Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveVisualFXDrawRadius();
    auto vVfxRadiusSq = XMVectorReplicate(vfxRadiusSq);
    const auto camPos = Engine::GAPI->GetCameraPositionXM();
    for ( auto const& it : quadMarks ) {
        if ( !it.first->GetConnectedVob() ) continue;

        if ( XMVector3Greater(XMVector3LengthSq( camPos - XMLoadFloat3( it.second.Position.toXMFLOAT3() ) ), vVfxRadiusSq) ) {
            continue;
        }

        zCMesh* mesh = it.first->GetQuadMesh();
        int numPolys = mesh->GetNumPolygons();
        zCPolygon** polys = mesh->GetPolygons();
        zCMaterial* mat = (numPolys > 0 ? polys[0]->GetMaterial() : it.first->GetMaterial());
        if ( !mat ) {
            continue;
        }
        mat->BindTexture( 0 );

        if ( alphaFunc != mat->GetAlphaFunc() ) {
            // Change alpha-func
            switch ( mat->GetAlphaFunc() ) {
            case zMAT_ALPHA_FUNC_ADD:
                Engine::GAPI->GetRendererState().BlendState.SetAdditiveBlending();
                break;

            case zMAT_ALPHA_FUNC_BLEND:
                Engine::GAPI->GetRendererState().BlendState.SetAlphaBlending();
                break;

            case zMAT_ALPHA_FUNC_NONE:
            case zMAT_ALPHA_FUNC_TEST:
                Engine::GAPI->GetRendererState().BlendState.SetDefault();
                break;

            case zMAT_ALPHA_FUNC_MUL:
            case zMAT_ALPHA_FUNC_MUL2:
                MulQuadMarks.emplace_back( it.first, &it.second );
                continue;

            default:
                continue;
            }

            alphaFunc = mat->GetAlphaFunc();

            Engine::GAPI->GetRendererState().BlendState.SetDirty();
            UpdateRenderStates();
        }

        Engine::GAPI->SetWorldTransformXM( it.first->GetConnectedVob()->GetWorldMatrixXM() );
        SetupVS_ExPerInstanceConstantBuffer();

        DrawVertexBuffer( it.second.Mesh.get(), it.second.NumVertices );
    }
}

void D3D11GraphicsEngine::DrawMQuadMarks() {
    if ( MulQuadMarks.empty() ) return;

    auto _ = RecordGraphicsEvent( GE_NAME( "DrawMQuadMarks" ) );
    TracyD3D11ZoneCGX( "DrawMQuadMarks" );

    SetActiveVertexShader( VShaderID::VS_Ex );
    SetActivePixelShader( PShaderID::PS_Simple );

    SetDefaultStates();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );  // Update view transform

    Engine::GAPI->GetRendererState().RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    Engine::GAPI->GetRendererState().RasterizerState.SetDirty();
    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    int alphaFunc = 0;
    for ( auto const& it : MulQuadMarks ) {
        zCMesh* mesh = it.first->GetQuadMesh();
        int numPolys = mesh->GetNumPolygons();
        zCPolygon** polys = mesh->GetPolygons();
        zCMaterial* mat = (numPolys > 0 ? polys[0]->GetMaterial() : it.first->GetMaterial());
        if ( !mat ) {
            continue;
        }
        mat->BindTexture( 0 );

        if ( alphaFunc != mat->GetAlphaFunc() ) {
            // Change alpha-func
            switch ( mat->GetAlphaFunc() ) {
            case zMAT_ALPHA_FUNC_MUL:
                Engine::GAPI->GetRendererState().BlendState.SetModulateBlending();
                break;

            case zMAT_ALPHA_FUNC_MUL2:
                Engine::GAPI->GetRendererState().BlendState.SetModulate2Blending();
                break;

            default:
                continue;
            }

            alphaFunc = mat->GetAlphaFunc();

            Engine::GAPI->GetRendererState().BlendState.SetDirty();
            UpdateRenderStates();
        }

        Engine::GAPI->SetWorldTransformXM( it.first->GetConnectedVob()->GetWorldMatrixXM() );
        SetupVS_ExPerInstanceConstantBuffer();

        DrawVertexBuffer( it.second->Mesh.get(), it.second->NumVertices );
    }
    MulQuadMarks.clear();
}

/** Copies the depth stencil buffer to DepthStencilBufferCopy */
void D3D11GraphicsEngine::CopyDepthStencil() {
    if ( Engine::IsShuttingDown() || !Context || !DepthStencilBuffer || !DepthStencilBufferCopy
        || !DepthStencilBuffer->GetTexture() || !DepthStencilBufferCopy->GetTexture() ) {
        return;
    }
    GetContext()->CopyResource( DepthStencilBufferCopy->GetTexture().Get(), DepthStencilBuffer->GetTexture().Get() );
}

/** Draws underwater effects */
void D3D11GraphicsEngine::DrawUnderwaterBubbles() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Context || !HDRBackBuffer || !GetDepthBuffer() ) {
        return;
    }
    const auto& bubbles = Engine::GAPI->GetUnderwaterBubbles();
    if ( bubbles.empty() ) {
        return;
    }
    auto vs = ShaderManager ? ShaderManager->GetVShader( VShaderID::VS_UnderwaterBubbles ) : nullptr;
    auto ps = ShaderManager ? ShaderManager->GetPShader( PShaderID::PS_UnderwaterBubbles ) : nullptr;
    auto* cbPool = GetDynamicConstantBufferPool();
    if ( !vs || !ps || !cbPool ) {
        return;
    }

    struct UnderwaterBubbleCB {
        XMFLOAT4X4 UB_ViewProj;
        XMFLOAT3 UB_CamRight;
        float UB_Time;
        XMFLOAT3 UB_CamUp;
        float UB_DayLight;
        XMFLOAT4 UB_BubblesPosRadius[384];
        XMFLOAT4 UB_BubblesParams[384];
    };

    UnderwaterBubbleCB cb = {};
    const XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    const XMMATRIX proj = XMLoadFloat4x4( &Engine::GAPI->GetProjectionMatrix() );
    XMStoreFloat4x4( &cb.UB_ViewProj, XMMatrixMultiply( proj, view ) );
    XMFLOAT4X4 vMat = {};
    XMStoreFloat4x4( &vMat, view );
    cb.UB_CamRight = XMFLOAT3( vMat._11, vMat._12, vMat._13 );
    cb.UB_CamUp = XMFLOAT3( vMat._21, vMat._22, vMat._23 );
    cb.UB_Time = Engine::GAPI->GetTimeSeconds();
    if ( GSky* sky = Engine::GAPI->GetSky() ) {
        const auto& acb = sky->GetAtmosphereCB();
        cb.UB_DayLight = std::clamp( acb.AC_LightPos.y * 2.4f + 0.15f, 0.0f, 1.0f ) * acb.AC_SunVisibility;
    } else {
        cb.UB_DayLight = 1.0f;
    }

    const UINT drawCount = static_cast<UINT>((std::min)( bubbles.size(), size_t( 384 ) ));
    for ( UINT i = 0; i < drawCount; ++i ) {
        const auto& b = bubbles[bubbles.size() - drawCount + i];
        const float lifeNorm = std::clamp( b.Age / (std::max)( b.MaxAge, 0.01f ), 0.0f, 1.0f );
        const float fadeIn = std::clamp( b.Age / 0.12f, 0.0f, 1.0f );
        const float fadeOut = 1.0f - std::clamp( (lifeNorm - 0.72f) / 0.28f, 0.0f, 1.0f );
        cb.UB_BubblesPosRadius[i] = XMFLOAT4( b.Position.x, b.Position.y, b.Position.z, b.Radius );
        cb.UB_BubblesParams[i] = XMFLOAT4( fadeIn * fadeOut, b.Phase, 0.0f, 0.0f );
    }

    const ConstantBufferAllocation alloc = cbPool->Allocate( &cb, sizeof( cb ) );
    if ( !alloc.pBuffer ) {
        return;
    }

    auto& rs = Engine::GAPI->GetRendererState();
    rs.BlendState.SetAlphaBlending();
    rs.BlendState.SetDirty();
    rs.DepthState.DepthBufferEnabled = true;
    rs.DepthState.DepthWriteEnabled = false;
    rs.DepthState.SetDirty();
    rs.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rs.RasterizerState.SetDirty();
    UpdateRenderStates();

    Context->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), GetDepthBuffer()->GetDepthStencilView().Get() );
    Context->IASetInputLayout( nullptr );
    Context->IASetPrimitiveTopology( D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    SetActiveVertexShader( VShaderID::VS_UnderwaterBubbles );
    SetActivePixelShader( PShaderID::PS_UnderwaterBubbles );
    vs->Apply();
    ps->Apply();
    cbPool->BindVS( 0, alloc );
    cbPool->BindPS( 0, alloc );

    Context->Draw( drawCount * 6, 0 );
}

void D3D11GraphicsEngine::DrawUnderwaterEffects() {
    if ( Engine::IsShuttingDown() || !Engine::GAPI || !Context || !PfxRenderer
        || !HDRBackBuffer || !DistortionTexture || !GetDepthBuffer() ) {
        return;
    }
    auto tempBuffer = PfxRenderer->GetTempBuffer();
    if ( !tempBuffer ) {
        return;
    }

    const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
    float waterSurfaceY = camPos.y + 400.0f;
    const bool isUnderWater = Engine::GAPI->GetWaterSurfaceHeightAtCamera( waterSurfaceY );

    if ( isUnderWater ) {
        DrawUnderwaterBubbles();
    }

    SetDefaultStates();
    UpdateRenderStates();

    // Copy sharp full-res HDRBackBuffer to tempBuffer before running the underwater post-pass back into HDRBackBuffer.
    PfxRenderer->CopyTextureToRTV( HDRBackBuffer->GetShaderResView(), tempBuffer->GetRenderTargetView(), INT2( 0, 0 ), false );

    auto Resolution = GetResolution();
    const WorldInfo* world = Engine::GAPI->GetLoadedWorldInfo();
    const bool addonWorldOcean = world
        && NormalizeVisualStemForMarker( world->WorldName ) == "ADDONWORLD";

    const ShoreField* shoreField = Engine::GAPI->GetShoreField();
    const float oceanBaseWaterY = shoreField ? shoreField->SampleSurfaceHeight( camPos.x, camPos.z ) : -1.0e9f;
    const bool inOceanWater = oceanBaseWaterY > -1.0e8f;
    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;

    ID3D11ShaderResourceView* oceanDispSRV = ( Ocean && Ocean->Ready() ) ? Ocean->DispSRV() : nullptr;
    ID3D11ShaderResourceView* shoreFieldSRV = ( shoreField && shoreField->GetTexture() )
        ? shoreField->GetTexture()->GetShaderResourceView().Get() : nullptr;
    const bool oceanSplitBandActive = !FeatureLevel10Compatibility
        && oceanDispSRV != nullptr
        && shoreFieldSRV != nullptr
        && inOceanWater
        && rendererSettings.GetEffectiveWaterAnimation()
        && std::abs( camPos.y - waterSurfaceY ) <= kOceanWaterlineBandMargin;

    RefractionInfoConstantBuffer ricb = {};
    ricb.RI_Projection = Engine::GAPI->GetProjectionMatrix();
    ricb.RI_ViewportSize = float2( static_cast<float>(Resolution.x), static_cast<float>(Resolution.y) );
    ricb.RI_Time = Engine::GAPI->GetTimeSeconds();
    ricb.RI_Far = inOceanWater ? (addonWorldOcean ? 1.0f : 0.0f) : -1.0f;
    ricb.RI_CameraPosition = camPos;
    ricb.RI_Pad2 = rendererSettings.AreGodRaysEnabled() ? std::max( 0.0f, rendererSettings.GodRayStrength ) : 0.0f;
    UpdateRefractionViewProjection( ricb );
    ricb.RI_WaterSurfaceY = oceanSplitBandActive ? oceanBaseWaterY : waterSurfaceY;

    struct OceanWaterlineCB {
        float4 UWO_Camera;
        float4 UWO_Tile;
        float4 UWO_ShoreMap;
        float4 UWO_Params;
        float4 UWO_WaveParams;
    };
    static_assert( sizeof( OceanWaterlineCB ) == 80 );
    OceanWaterlineCB uwo = {};
    if ( oceanSplitBandActive ) {
        const auto& cascades = Ocean->Cascades();
        uwo.UWO_Camera = float4( camPos.x, camPos.y, camPos.z, ricb.RI_Time );
        uwo.UWO_Tile = float4( cascades.c[0].length, cascades.c[1].length, cascades.c[2].length, cascades.c[3].length );
        uwo.UWO_ShoreMap = float4( shoreField->GetMapping() );
        uwo.UWO_Params = float4( 1.0f, static_cast<float>( cascades.size ), 100.0f, OceanFFT::GetSurface().WindDrift() );
        uwo.UWO_WaveParams = float4( 1.0f, 1.0f, ComputeOceanStormBoost( Engine::GAPI->GetSky() ), oceanBaseWaterY );
    }

    if ( auto* cbPool = GetDynamicConstantBufferPool() ) {
        const ConstantBufferAllocation refrAlloc = cbPool->Allocate( &ricb, sizeof( ricb ) );
        if ( refrAlloc.pBuffer ) {
            cbPool->BindPS( 3, refrAlloc );
        }
        const ConstantBufferAllocation oceanAlloc = cbPool->Allocate( &uwo, sizeof( uwo ) );
        if ( oceanAlloc.pBuffer ) {
            cbPool->BindPS( 4, oceanAlloc );
        }
        if ( GSky* sky = Engine::GAPI->GetSky() ) {
            const AtmosphereConstantBuffer& acb = sky->GetAtmosphereCB();
            const ConstantBufferAllocation atmoAlloc = cbPool->Allocate( &acb, sizeof( acb ) );
            if ( atmoAlloc.pBuffer ) {
                cbPool->BindPS( 1, atmoAlloc );
            }
        }
        D3D11ShadowMap* shadowMaps = GetShadowMaps();
        const bool bindUnderwaterSunShadow = shadowMaps
            && rendererSettings.EnableShadows
            && shadowMaps->ShouldRenderCSMShadows();
        DS_ScreenQuadConstantBuffer scb = bindUnderwaterSunShadow
            ? shadowMaps->FillSunCSMConstantBuffer()
            : DS_ScreenQuadConstantBuffer{};
        const ConstantBufferAllocation sqAlloc = cbPool->Allocate( &scb, sizeof( scb ) );
        if ( sqAlloc.pBuffer ) {
            cbPool->BindPS( 2, sqAlloc );
        }
        if ( bindUnderwaterSunShadow ) {
            shadowMaps->BindToPixelShader( Context.Get(), 4 );
            shadowMaps->BindSampler( Context.Get(), 2 );
        }
    }

    auto ps = ShaderManager ? ShaderManager->GetPShader( PShaderID::PS_PFX_UnderwaterFinal ) : nullptr;
    if ( !ps ) {
        return;
    }
    SetActivePixelShader( PShaderID::PS_PFX_UnderwaterFinal );
    ps->Apply();

    DistortionTexture->BindToPixelShader( 2 );
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> savedRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> savedDSV;
    Context->OMGetRenderTargets( 1, savedRTV.GetAddressOf(), savedDSV.GetAddressOf() );
    Context->OMSetRenderTargets( 0, nullptr, nullptr );
    ID3D11ShaderResourceView* depthSRV = GetDepthBuffer()->GetShaderResView().Get();
    Context->PSSetShaderResources( 3, 1, &depthSRV );

    Microsoft::WRL::ComPtr<ID3D11SamplerState> prevSamplers[2];
    Context->PSGetSamplers( 3, 2, &prevSamplers[0] );
    ID3D11ShaderResourceView* oceanWaterlineSrvs[2] = {
        oceanSplitBandActive ? oceanDispSRV : nullptr,
        oceanSplitBandActive ? shoreFieldSRV : nullptr
    };
    Context->PSSetShaderResources( 5, 2, oceanWaterlineSrvs );
    ID3D11SamplerState* oceanWaterlineSamplers[2] = {
        CubeSamplerState.Get(),
        ClampSamplerState.Get()
    };
    Context->PSSetSamplers( 3, 2, oceanWaterlineSamplers );

    PfxRenderer->CopyTextureToRTV( tempBuffer->GetShaderResView(), HDRBackBuffer->GetRenderTargetView(), INT2( 0, 0 ), true );

    ID3D11ShaderResourceView* nullSrvs[5] = { nullptr, nullptr, nullptr, nullptr, nullptr };
    Context->PSSetShaderResources( 2, 5, nullSrvs );
    ID3D11SamplerState* restoreSamplers[2] = { prevSamplers[0].Get(), prevSamplers[1].Get() };
    Context->PSSetSamplers( 3, 2, restoreSamplers );
    Context->OMSetRenderTargets( 1, savedRTV.GetAddressOf(), savedDSV.Get() );
}

/** Returns the settings window availability */
bool D3D11GraphicsEngine::HasSettingsWindow()
{
    return ( Engine::ImGuiHandle && Engine::ImGuiHandle->GetIsActive() );
}

void D3D11GraphicsEngine::EnsureTempVertexBufferSize( std::unique_ptr<D3D11VertexBuffer>& buffer, UINT size ) {
    D3D11_BUFFER_DESC desc;
    buffer->GetVertexBuffer()->GetDesc( &desc );
    if ( desc.ByteWidth < size ) {
        if ( Engine::GAPI->GetRendererState().RendererSettings.EnableDebugLog )
            LogInfo() << "(EnsureTempVertexBufferSize) TempVertexBuffer too small (" << desc.ByteWidth << "), need " << size << " bytes. Recreating buffer.";

        // Buffer too small, recreate it
        buffer.reset( new D3D11VertexBuffer() );
        // Reinit with a bit of a margin, so it will not be reinit each time new vertex is added
        buffer->Init( NULL, size * 2, D3D11VertexBuffer::B_VERTEXBUFFER, D3D11VertexBuffer::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );
        SetDebugName( buffer->GetShaderResourceView().Get(), "TempVertexBuffer->ShaderResourceView" );
        SetDebugName( buffer->GetVertexBuffer().Get(), "TempVertexBuffer->VertexBuffer" );
    }
}

/** Draws particle meshes */
void D3D11GraphicsEngine::DrawFrameParticleMeshes( std::unordered_map<zCVob*, MeshVisualInfo*>& progMeshes ) {
    if ( progMeshes.empty() ) return;

    SetDefaultStates();

    SetActivePixelShader( PShaderID::PS_Simple );
    SetActiveVertexShader( VShaderID::VS_Ex );

    GothicRendererState& state = Engine::GAPI->GetRendererState();
    state.DepthState.DepthWriteEnabled = false;
    state.DepthState.SetDirty();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );

    SetupVS_ExMeshDrawCall();
    SetupVS_ExConstantBuffer();

    FXMVECTOR camPos = Engine::GAPI->GetCameraPositionXM();
    int lastBlend = zRND_ALPHA_FUNC_NONE;
    auto vfxRadiusSq = state.RendererSettings.GetEffectiveVisualFXDrawRadius() * state.RendererSettings.GetEffectiveVisualFXDrawRadius();
    auto vVfxRadiusSq = XMVectorReplicate(vfxRadiusSq);
    auto vsBufMPI = ActiveVS->GetBuffer( "Matrices_PerInstances" );
    vsBufMPI.Bind();

    for ( auto const& it : progMeshes ) {
        if ( XMVector3Greater(XMVector3LengthSq( it.first->GetPositionWorldXM() - camPos ), vVfxRadiusSq) ) {
            continue;
        }

        if ( zCParticleFX* particle = reinterpret_cast<zCParticleFX*>(it.first->GetVisual()) ) {
            if ( zCParticleEmitter* emitter = particle->GetEmitter() ) {
                int renderType = emitter->GetVisShpRender();
                if ( !renderType || emitter->GetVisShpType() != 5 )
                    continue;

                int currentBlend = zRND_ALPHA_FUNC_NONE;
                if ( renderType == 2 ) {
                    currentBlend = zRND_ALPHA_FUNC_ADD;
                } else if ( renderType == 3 ) {
                    currentBlend = zRND_ALPHA_FUNC_MUL;
                } else if ( renderType == 4 ) {
                    currentBlend = zRND_ALPHA_FUNC_BLEND;
                }

                if ( lastBlend != currentBlend ) {
                    switch ( currentBlend ) {
                        case zRND_ALPHA_FUNC_ADD: {
                            state.BlendState.SetAdditiveBlending();
                            state.BlendState.SetDirty();
                        } break;
                        case zRND_ALPHA_FUNC_MUL: {
                            state.BlendState.SetModulateBlending();
                            state.BlendState.SetDirty();
                        } break;
                        case zRND_ALPHA_FUNC_BLEND: {
                            state.BlendState.SetAlphaBlending();
                            state.BlendState.SetDirty();
                        } break;
                        default: {
                            state.BlendState.SetDefault();
                            state.BlendState.SetDirty();
                        } break;
                    }

                    lastBlend = currentBlend;
                    UpdateRenderStates();
                }
            } else {
                continue;
            }
        } else {
            continue;
        }

        VS_ExConstantBuffer_PerInstance cbInstance = {};
        cbInstance.World = *it.first->GetWorldMatrixPtr();
        cbInstance.Color = float4( 1.0f, 1.0f, 1.0f, 1.0f );
        vsBufMPI.Update( &cbInstance, sizeof( cbInstance ) ).Bind();

        void* lastMeshBuffer = nullptr;
        void* lastIndexBuffer = nullptr;
        for ( auto const& itm : it.second->Meshes ) {
            // Cache & bind texture
            zCTexture* texture;
            if ( itm.first && (texture = itm.first->GetTexture()) != nullptr ) {
                if ( texture->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
                    texture->Bind( 0 );
                } else {
                    continue;
                }
            } else {
                continue;
            }
            for ( auto const& itm2nd : itm.second ) {
                if (itm2nd->MeshVertexBuffer != lastMeshBuffer
                    || itm2nd->MeshIndexBuffer != lastIndexBuffer) {
                    // Bind them
                    DrawVertexBufferIndexed(
                        itm2nd->MeshVertexBuffer, itm2nd->MeshIndexBuffer,
                        0 );
                    lastMeshBuffer = itm2nd->MeshVertexBuffer;
                    lastIndexBuffer = itm2nd->MeshIndexBuffer;
                }

                // Draw instances
                DrawVertexBufferIndexed(
                    nullptr, nullptr,
                    itm2nd->Indices.size() );
            }
        }
    }
}

/** Draws particle effects */
void D3D11GraphicsEngine::DrawFrameParticles(
    std::map<ParticleBatchKey, std::vector<ParticleInstanceInfo>>& particles,
    std::map<ParticleBatchKey, ParticleRenderInfo>& info,
    RenderToTextureBuffer* bufferParticleColor,
    RenderToTextureBuffer* bufferParticleDistortion,
    RenderToTextureBuffer* bufferParticleReactiveMask,
    RenderToTextureBuffer* bufferWaterfallColor ) {
    const bool hasWaterfallParticles = bufferWaterfallColor
        && Engine::GAPI->HasFrameWaterfallParticles();
    if ( particles.empty() ) {
        if ( hasWaterfallParticles ) {
            const float clearColor[4] = { 0.f, 0.f, 0.f, 0.f };
            Context->ClearRenderTargetView( bufferWaterfallColor->GetRenderTargetView().Get(), clearColor );
        }
        return;
    }
    SetDefaultStates();

    auto Resolution = GetResolution();

    XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
    Engine::GAPI->SetViewTransformXM( view );  // Update view transform

    // TODO: Maybe make particles draw at a lower res and bilinear upsample the result.

    // Clear GBuffer0 to hold the refraction vectors since it's not needed anymore
    const float clearColor[4] = { 0.f, 0.f, 0.f, 0.f };
    Context->ClearRenderTargetView( bufferParticleColor->GetRenderTargetView().Get(), clearColor );
    Context->ClearRenderTargetView( bufferParticleDistortion->GetRenderTargetView().Get(), clearColor );
    if ( hasWaterfallParticles )
        Context->ClearRenderTargetView( bufferWaterfallColor->GetRenderTargetView().Get(), clearColor );

    SetActivePixelShader( PShaderID::PS_ParticleDistortion );
    ActivePS->Apply();

    struct ParticleWeatherShadowCB {
        XMFLOAT4X4 PW_RainViewProj;
        float PW_HasRainShadowmap;
        XMFLOAT3 PW_Pad;
    } particleWeatherCB = {};
    const bool hasRainShadowmap = Effects && Effects->GetRainShadowmap()
        && Engine::GAPI && Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveRainEffects();
    if ( hasRainShadowmap ) {
        const auto& camRepl = Effects->GetRainShadowmapCameraRepl();
        XMStoreFloat4x4( &particleWeatherCB.PW_RainViewProj,
            XMLoadFloat4x4( &camRepl.ProjectionReplacement ) * XMLoadFloat4x4( &camRepl.ViewReplacement ) );
        particleWeatherCB.PW_HasRainShadowmap = 1.0f;
        Effects->GetRainShadowmap()->BindToPixelShader( Context.Get(), 4 );
        if ( ShadowMaps ) {
            ShadowMaps->BindSampler( Context.Get(), 2 );
        }
    }
    auto bindParticleWeatherCB = [&]() {
        if ( ActivePS ) {
            auto buf = ActivePS->GetBuffer( "ParticleWeatherShadow" );
            if ( buf.GetRawBuffer() ) {
                buf.Update( &particleWeatherCB ).Bind();
            }
        }
    };

    if ( auto sky = Engine::GAPI->GetSky() ) {
        AtmosphereConstantBuffer atmosphere = sky->GetAtmosphereCB();
        if ( hasWaterfallParticles )
            atmosphere.AC_Pad3 += 4.0f;
        ActivePS->GetBuffer( "Atmosphere" ).Update( &atmosphere ).Bind();
    }
    bindParticleWeatherCB();

    GothicRendererState& state = Engine::GAPI->GetRendererState();

    state.BlendState.SetAdditiveBlending();
    state.BlendState.SetDirty();

    state.DepthState.DepthWriteEnabled = false;
    state.DepthState.SetDirty();

    state.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    state.RasterizerState.SetDirty();

    std::vector<std::tuple<zCTexture*, ParticleRenderInfo*, std::vector<ParticleInstanceInfo>*>> pvecAdd;
    std::vector<std::tuple<zCTexture*, ParticleRenderInfo*, std::vector<ParticleInstanceInfo>*>> pvecRest;
    std::vector<std::tuple<zCTexture*, ParticleRenderInfo*, std::vector<ParticleInstanceInfo>*>> pvecWaterfallAdd;
    std::vector<std::tuple<zCTexture*, ParticleRenderInfo*, std::vector<ParticleInstanceInfo>*>> pvecWaterfallRest;
    for ( auto&& textureParticle : particles ) {
        if ( textureParticle.second.empty() ) continue;

        ParticleRenderInfo* ri = &info[textureParticle.first];
        zCTexture* texture = textureParticle.first.Texture;
        const auto batch = std::make_tuple( texture, ri, &textureParticle.second );
        if ( ri->BlendMode == zRND_ALPHA_FUNC_ADD ) {
            pvecAdd.push_back( batch );
            if ( hasWaterfallParticles && ri->IsWaterfall )
                pvecWaterfallAdd.push_back( batch );
        } else {
            pvecRest.push_back( batch );
            if ( hasWaterfallParticles && ri->IsWaterfall )
                pvecWaterfallRest.push_back( batch );
        }
    }

    ID3D11RenderTargetView* rtv[] = {
        bufferParticleColor->GetRenderTargetView().Get(),
        bufferParticleDistortion->GetRenderTargetView().Get() };
    Context->OMSetRenderTargets( 2, rtv, DepthStencilBuffer->GetDepthStencilView().Get() );

    // Bind view/proj
    SetupVS_ExConstantBuffer();

    // Setup GS
    SetActiveVertexShader( VShaderID::VS_ParticlePoint );
    ActiveVS->Apply();

    ParticleGSInfoConstantBuffer gcb = {};
    gcb.CameraPosition = Engine::GAPI->GetCameraPosition();
    ActiveVS->GetBuffer( "ParticleGSInfo" ).Update( &gcb ).Bind();

    // Rendering points only
    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );
    UpdateRenderStates();

    const auto bindParticleTexture = []( zCTexture* texture, const ParticleRenderInfo& renderInfo ) {
        // Use a replacement only when it is fully available; otherwise the
        // original particle texture remains the safe fallback.
        if ( renderInfo.TextureOverrideRequired && !renderInfo.TextureOverride )
            return false;
        zCTexture* textureToBind = renderInfo.TextureOverride
            ? renderInfo.TextureOverride
            : texture;
        if ( textureToBind && textureToBind->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
            textureToBind->Bind( 0 );
            return true;
        }
        return false;
    };

    for ( auto const& textureParticleRenderInfo : pvecAdd ) {
        zCTexture* tx = std::get<0>( textureParticleRenderInfo );
        ParticleRenderInfo& partInfo = *std::get<1>( textureParticleRenderInfo );
        std::vector<ParticleInstanceInfo>& instances = *std::get<2>( textureParticleRenderInfo );

        if ( instances.empty() ) continue;
        if ( hasWaterfallParticles && partInfo.IsWaterfall ) continue;

        if ( !bindParticleTexture( tx, partInfo ) )
            continue;

        // Push data for the particles to the GPU
        EnsureTempVertexBufferSize( TempParticlesVertexBuffer, sizeof( ParticleInstanceInfo ) * instances.size() );
        TempParticlesVertexBuffer->UpdateBuffer( &instances[0], sizeof( ParticleInstanceInfo ) * instances.size() );
        DrawVertexBufferInstanced( TempParticlesVertexBuffer.get(), 4, instances.size(), sizeof( ParticleInstanceInfo ) );
    }

    // Keep waterfall particles out of the compressed scene target. They are
    // rendered into a full-precision overlay and composited at the correct
    // stage for the active HDR mode.
    if ( hasWaterfallParticles && (!pvecWaterfallAdd.empty() || !pvecWaterfallRest.empty()) ) {
        SetActivePixelShader( PShaderID::PS_ParticleSimple );
        ActivePS->Apply();
        if ( auto sky = Engine::GAPI->GetSky() ) {
            ActivePS->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();
        }
        bindParticleWeatherCB();

        Context->OMSetRenderTargets( 1, bufferWaterfallColor->GetRenderTargetView().GetAddressOf(),
            DepthStencilBuffer->GetDepthStencilView().Get() );

        auto drawWaterfallBatch = [&]( const auto& textureParticleRenderInfo, bool additive ) {
            zCTexture* tx = std::get<0>( textureParticleRenderInfo );
            ParticleRenderInfo& partInfo = *std::get<1>( textureParticleRenderInfo );
            std::vector<ParticleInstanceInfo>& instances = *std::get<2>( textureParticleRenderInfo );
            if ( instances.empty() || !bindParticleTexture( tx, partInfo ) )
                return;

            if ( additive ) {
                state.BlendState.SetAdditiveBlending();
                state.BlendState.SrcBlendAlpha = GothicBlendStateInfo::BF_ZERO;
                state.BlendState.DestBlendAlpha = GothicBlendStateInfo::BF_ONE;
            } else {
                state.BlendState = partInfo.BlendState;
                state.BlendState.SrcBlendAlpha = GothicBlendStateInfo::BF_ONE;
                state.BlendState.DestBlendAlpha = GothicBlendStateInfo::BF_INV_SRC_ALPHA;
            }
            state.BlendState.SetDirty();
            UpdateRenderStates();

            EnsureTempVertexBufferSize( TempParticlesVertexBuffer, sizeof( ParticleInstanceInfo ) * instances.size() );
            TempParticlesVertexBuffer->UpdateBuffer( &instances[0], sizeof( ParticleInstanceInfo ) * instances.size() );
            DrawVertexBufferInstanced( TempParticlesVertexBuffer.get(), 4, instances.size(), sizeof( ParticleInstanceInfo ) );
        };

        for ( auto const& textureParticleRenderInfo : pvecWaterfallAdd )
            drawWaterfallBatch( textureParticleRenderInfo, true );
        for ( auto const& textureParticleRenderInfo : pvecWaterfallRest )
            drawWaterfallBatch( textureParticleRenderInfo, false );
    }

    // Set usual rendering for everything else. Alphablending mostly.
    SetActivePixelShader( PShaderID::PS_ParticleSimple );
    ActivePS->Apply();
    if ( auto sky = Engine::GAPI->GetSky() ) {
        ActivePS->GetBuffer( "Atmosphere" ).Update( &sky->GetAtmosphereCB() ).Bind();
    }
    bindParticleWeatherCB();

    Context->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(),
        DepthStencilBuffer->GetDepthStencilView().Get() );

    int lastBlendMode = -1;
    for ( auto const& textureParticleRenderInfo : pvecRest ) {
        zCTexture* tx = std::get<0>( textureParticleRenderInfo );
        ParticleRenderInfo& partInfo = *std::get<1>( textureParticleRenderInfo );
        std::vector<ParticleInstanceInfo>& instances = *std::get<2>( textureParticleRenderInfo );

        if ( instances.empty() ) continue;
        if ( hasWaterfallParticles && partInfo.IsWaterfall ) continue;

        if ( !bindParticleTexture( tx, partInfo ) )
            continue;

        GothicBlendStateInfo& blendState = partInfo.BlendState;

        // This only happens once or twice, since the input list is sorted
        if ( partInfo.BlendMode != lastBlendMode ) {
            // Setup blend state
            state.BlendState = blendState;
            state.BlendState.SetDirty();

            lastBlendMode = partInfo.BlendMode;
            UpdateRenderStates();
        }

        // Push data for the particles to the GPU
        EnsureTempVertexBufferSize( TempParticlesVertexBuffer, sizeof( ParticleInstanceInfo ) * instances.size() );
        TempParticlesVertexBuffer->UpdateBuffer( &instances[0], sizeof( ParticleInstanceInfo ) * instances.size() );
        DrawVertexBufferInstanced( TempParticlesVertexBuffer.get(), 4, instances.size(), sizeof( ParticleInstanceInfo ) );
    }

    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    state.BlendState.SetDefault();
    state.BlendState.SetDirty();

    bufferParticleColor->BindToPixelShader( Context.Get(), 1 );
    bufferParticleDistortion->BindToPixelShader( Context.Get(), 2 );

    // Copy scene behind the particle systems
    auto tempBuffer = PfxRenderer->GetTempBuffer();
    PfxRenderer->CopyTextureToRTV(
        HDRBackBuffer->GetShaderResView(),
        tempBuffer->GetRenderTargetView(),
        GetResolution() );

    SetActivePixelShader( PShaderID::PS_PFX_ApplyParticleDistortion );
    ActivePS->Apply();

    // Copy it back, putting distortion behind it
    PfxRenderer->CopyTextureToRTV(
        tempBuffer->GetShaderResView(),
        HDRBackBuffer->GetRenderTargetView(),
        GetResolution(), true, INT2( 0, 0 ),
        bufferParticleReactiveMask ? bufferParticleReactiveMask->GetRenderTargetView().Get() : nullptr );

    GetContext()->PSSetShaderResources( 1, 2, s_nullSRVs );
    if ( HDRBackBuffer && DepthStencilBuffer ) {
        GetContext()->OMSetRenderTargets( 1, HDRBackBuffer->GetRenderTargetView().GetAddressOf(), DepthStencilBuffer->GetDepthStencilView().Get() );
    }
}

/** Called when a vob was removed from the world */
XRESULT D3D11GraphicsEngine::OnVobRemovedFromWorld( zCVob* vob ) {
    // Remove every deferred occurrence. The queue is non-owning and duplicate
    // entries must not survive after their world light has been destroyed.
    FrameShadowUpdateLights.remove_if( [vob]( const VobLightInfo* light ) {
        return !light || light->Vob == vob;
    } );

    DebugPointlight = nullptr;

    if ( Effects ) {
        Effects->InvalidateActorExposure( vob );
    }

    return XR_SUCCESS;
}

void D3D11GraphicsEngine::OnWorldReset() {
    if ( Effects ) {
        Effects->InvalidateActorExposure( nullptr );
    }
    m_FootprintFadeAccumSeconds = 0.0f;
}

/** Saves a screenshot */
void D3D11GraphicsEngine::SaveScreenshot() {
    HRESULT hr;

    // Create new folder if needed
    if ( !Toolbox::FolderExists( "system\\Screenshots" ) ) {
        if ( !Toolbox::CreateDirectoryRecursive( "system\\Screenshots" ) )
            return;
    }
    auto Resolution = GetResolution();
    // Buffer for scaling down the image
    auto rt = std::make_unique<RenderToTextureBuffer>(
        GetDevice().Get(), Resolution.x, Resolution.y, DXGI_FORMAT_ENGINE_DEFAULT  );

    // Downscale to 256x256
    PfxRenderer->CopyTextureToRTV( HDRBackBuffer->GetShaderResView(), rt->GetRenderTargetView() );

    D3D11_TEXTURE2D_DESC texDesc;
    texDesc.ArraySize = 1;
    texDesc.BindFlags = 0;
    texDesc.CPUAccessFlags = 0;
    texDesc.Format = DXGI_FORMAT_ENGINE_DEFAULT;
    texDesc.Width = Resolution.x;   // must be same as backbuffer
    texDesc.Height = Resolution.y;  // must be same as backbuffer
    texDesc.MipLevels = 1;
    texDesc.MiscFlags = 0;
    texDesc.SampleDesc.Count = 1;
    texDesc.SampleDesc.Quality = 0;
    texDesc.Usage = D3D11_USAGE_DEFAULT;

    wrl::ComPtr<ID3D11Texture2D> texture;
    LE( GetDevice()->CreateTexture2D( &texDesc, 0, texture.GetAddressOf() ) );
    if ( !texture.Get() ) {
        LogError() << "Could not create texture for screenshot!";
        return;
    }
    GetContext()->CopyResource( texture.Get(), rt->GetTexture().Get() );

    char date[50];
    char time[50];

    // Format the filename
    GetDateFormat( LOCALE_SYSTEM_DEFAULT, 0, nullptr, "yyyy-MM-dd", date, 50 );
    GetTimeFormat( LOCALE_SYSTEM_DEFAULT, 0, nullptr, "hh-mm-ss", time, 50 );

    std::string name = "system\\screenshots\\Remaster_" + std::string( date ) +
        "__" + std::string( time ) + ".jpg";

    LogInfo() << "Saving screenshot to: " << name;

    // Save the Texture as jpeg using Windows Imaging Component (WIC) with 95% quality.

    LE( SaveWICTextureToFile( GetContext().Get(), texture.Get(), GUID_ContainerFormatJpeg, Toolbox::ToWideChar( name ).c_str(), nullptr, []( IPropertyBag2* props ) {
        PROPBAG2 options[1] = { 0 };
        options[0].pstrName = const_cast<wchar_t*>(L"ImageQuality");

        VARIANT varValues[1];
        varValues[0].vt = VT_R4;
        varValues[0].fltVal = 0.95f;

        props->Write( 1, options, varValues );
        }, false ) );

    // Inform the user that a screenshot has been taken
    Engine::GAPI->PrintMessageTimed( INT2( 30, 30 ), "Screenshot taken: " + name );
}

namespace UI::zFont {
    void AppendGlyphs(
        std::vector<ExVertexStruct>& vertices,
        const std::string& str, size_t strLen,
        float x, float y,
        const ::zFont* font,
        zColor fontColor, float scale = 1.0f, zCCamera* camera = nullptr ) {

        const float SpaceBetweenChars = 1.0f * scale;

        float xpos = x, ypos = y;

        float farZ;
        if ( camera ) farZ = camera->GetNearPlane() + 1.0f;
        else                       farZ = 1.0f;

        vertices.clear();
        vertices.reserve( strLen * 6 );
        for ( size_t i = 0; i < strLen; ++i ) {
            const unsigned char& c = str[i];

            const float widthPx = static_cast<float>( font->width[c] ) * scale;
            const float heightf = static_cast<float>( font->height ) * scale;
            const float minx = xpos;
            const float miny = ypos;

            // prepare for next glyph
            if ( c == '\n' ) { ypos += heightf; xpos = x; continue; }
            if ( c == ' ' ) { xpos += widthPx; continue; }
            xpos += widthPx + SpaceBetweenChars;

            auto topLeft = font->fontuv1[c];
            auto botRight = font->fontuv2[c];

            const size_t baseIdx = vertices.size();
            vertices.resize( baseIdx + 6 );
            ExVertexStruct* vertex = &vertices[baseIdx];

            const float maxx = (minx + widthPx);
            const float maxy = (miny + heightf);

            const float minu = topLeft.pos.x;
            const float maxu = botRight.pos.x;
            const float minv = topLeft.pos.y;
            const float maxv = botRight.pos.y;

            for ( size_t j = 0; j < 6; j++ ) {
                vertex[j].Normal = { 1, 0, 0 };
                vertex[j].TexCoord2 = { 0, 1 };
                vertex[j].Position.z = farZ;
                vertex[j].Color = fontColor.dword;
            }

            vertex[0].Position.x = minx;
            vertex[0].Position.y = miny;
            vertex[0].TexCoord.x = minu;
            vertex[0].TexCoord.y = minv;

            vertex[1].Position.x = maxx;
            vertex[1].Position.y = miny;
            vertex[1].TexCoord.x = maxu;
            vertex[1].TexCoord.y = minv;

            vertex[2].Position.x = maxx;
            vertex[2].Position.y = maxy;
            vertex[2].TexCoord.x = maxu;
            vertex[2].TexCoord.y = maxv;

            vertex[3].Position.x = maxx;
            vertex[3].Position.y = maxy;
            vertex[3].TexCoord.x = maxu;
            vertex[3].TexCoord.y = maxv;

            vertex[4].Position.x = minx;
            vertex[4].Position.y = maxy;
            vertex[4].TexCoord.x = minu;
            vertex[4].TexCoord.y = maxv;

            vertex[5].Position.x = minx;
            vertex[5].Position.y = miny;
            vertex[5].TexCoord.x = minu;
            vertex[5].TexCoord.y = minv;
        }
    }
}


float  D3D11GraphicsEngine::UpdateCustomFontMultiplierFontRendering( float multiplier ) {
    float res = unionCurrentCustomFontMultiplier;
    unionCurrentCustomFontMultiplier = multiplier;
    return res;
}

void D3D11GraphicsEngine::DrawString( const std::string& str, float x, float y, const zFont* font, zColor& fontColor ) {
    if ( !font ) return;
    if ( !font->tex ) return;

    //
    // Glyphen anordnen und in den vertices Vector packen
    // Ggf. Sonderzeichen am Ende entfernen.
    //
    size_t maxLen = str.size();
    while ( maxLen > 0 && str[maxLen - 1] == '/' ) {
        --maxLen;
    }
    if ( !maxLen ) return;

    float UIScale = 1.0f;
    static int savedBarSize = -1;
    if ( oCGame* game = oCGame::GetGame(); game && game->swimBar ) {
        if ( savedBarSize == -1 ) {
            savedBarSize = game->swimBar->psizex;
        }
        UIScale = static_cast<float>(savedBarSize) / 180.f;
    }

    constexpr float FONT_CACHE_PRIO = -1;
    zCTexture* tx = font->tex;

    if ( tx->CacheIn( FONT_CACHE_PRIO ) != zRES_CACHED_IN ) {
        return;
    }

    UIScale *= unionCurrentCustomFontMultiplier;

    //
    // Set alpha blending
    //
#ifndef BUILD_SPACER
    DWORD zrenderer = *reinterpret_cast<DWORD*>(GothicMemoryLocations::GlobalObjects::zRenderer);
    reinterpret_cast<void( __thiscall* )(DWORD, int, int)>(GothicMemoryLocations::zCRndD3D::XD3D_SetRenderState)(zrenderer, 27, 1);
    reinterpret_cast<void( __thiscall* )(DWORD, int, int)>(GothicMemoryLocations::zCRndD3D::XD3D_SetRenderState)(zrenderer, 15, 0);
    reinterpret_cast<void( __thiscall* )(DWORD, int, int)>(GothicMemoryLocations::zCRndD3D::XD3D_SetRenderState)(zrenderer, 19, 5);
    reinterpret_cast<void( __thiscall* )(DWORD, int, int)>(GothicMemoryLocations::zCRndD3D::XD3D_SetRenderState)(zrenderer, 20, 6);
#endif

    //
    // Backup old renderstates, BlendState can be ignored here.
    //
    auto oldDepthState = Engine::GAPI->GetRendererState().DepthState.Clone();

    Engine::GAPI->GetRendererState().DepthState.DepthWriteEnabled = false;
    Engine::GAPI->GetRendererState().DepthState.DepthBufferCompareFunc = GothicDepthBufferStateInfo::CF_COMPARISON_ALWAYS;
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    UpdateRenderStates();

    //
    // Setup Shaders
    //

    SetActiveVertexShader( VShaderID::VS_TransformedEx );
    SetActivePixelShader( PShaderID::PS_FixedFunctionPipe );

    GothicGraphicsState& graphicState = Engine::GAPI->GetRendererState().GraphicsState;
    FixedFunctionStage::EColorOp copyColorOp = graphicState.FF_Stages[0].ColorOp;
    FixedFunctionStage::EColorOp copyColorOp2 = graphicState.FF_Stages[1].ColorOp;
    FixedFunctionStage::ETextureArg copyColorArg1 = graphicState.FF_Stages[0].ColorArg1;
    FixedFunctionStage::ETextureArg copyColorArg2 = graphicState.FF_Stages[0].ColorArg2;
    graphicState.FF_Stages[0].ColorOp = FixedFunctionStage::EColorOp::CO_MODULATE;
    graphicState.FF_Stages[1].ColorOp = FixedFunctionStage::EColorOp::CO_DISABLE;
    graphicState.FF_Stages[0].ColorArg1 = FixedFunctionStage::ETextureArg::TA_TEXTURE;
    graphicState.FF_Stages[0].ColorArg2 = FixedFunctionStage::ETextureArg::TA_DIFFUSE;

    // Bind the FF-Info to the first PS slot
    ActivePS->GetBuffer( "FFPipelineConstantBuffer" ).Update( &graphicState ).Bind();

    BindActiveVertexShader();
    BindActivePixelShader();

    // Set vertex type
    D3D11PipelineStateCache::SetPrimitiveTopology( GetContext().Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

    BindViewportInformation( VShaderID::VS_TransformedEx, 0 );

    //
    // Convert the characters to verticies which mask the Font-Texture alias
    //

    static std::vector<ExVertexStruct> vertices;
    vertices.clear();

    UI::zFont::AppendGlyphs( vertices, str, maxLen, x, y, font, fontColor, UIScale, zCCamera::GetCamera() );

    if ( !vertices.empty() ) {
        // Bind the texture.
        tx->Bind( 0 );

        //
        // Populate TempVertexBuffer
        //
        EnsureTempVertexBufferSize( TempVertexBuffer, sizeof( ExVertexStruct ) * vertices.size() );
        TempVertexBuffer->UpdateBuffer( &vertices[0], sizeof( ExVertexStruct ) * vertices.size() );

        //
        // Draw the verticies
        //
        DrawVertexBuffer( TempVertexBuffer.get(), vertices.size(), sizeof( ExVertexStruct ) );
    }

    oldDepthState.ApplyTo( Engine::GAPI->GetRendererState().DepthState );
    Engine::GAPI->GetRendererState().DepthState.SetDirty();

    UpdateRenderStates();

    graphicState.FF_Stages[0].ColorOp = copyColorOp;
    graphicState.FF_Stages[1].ColorOp = copyColorOp2;
    graphicState.FF_Stages[0].ColorArg1 = copyColorArg1;
    graphicState.FF_Stages[0].ColorArg2 = copyColorArg2;
}

void D3D11GraphicsEngine::StorePrevViewProjMatrix() {
    if ( TemporalState ) {
        m_PrevViewProjMatrix = TemporalState->GetUnjitteredViewProj();
    } else {
        XMMATRIX view = Engine::GAPI->GetViewMatrixXM();
        auto projF = Engine::GAPI->GetProjectionMatrix();
        projF._13 = 0;
        projF._23 = 0;
        XMMATRIX viewProj = XMMatrixMultiply( XMLoadFloat4x4( &projF ), view );
        XMStoreFloat4x4( &m_PrevViewProjMatrix, viewProj );
    }
}

void D3D11GraphicsEngine::StoreVobPreviousTransforms() {
    if ( !zCCamera::GetCamera() ) {
        return; // only do this if we actually are in-game
    }

    // Store transforms for static vobs
    for ( VobInfo* vob : RenderedVobs ) {
        vob->StorePreviousTransform();
    }

    // Store transforms for skeletal meshes
    static std::vector<XMFLOAT4X4> transforms;
    for ( SkeletalVobInfo* skelVob : Engine::GAPI->GetAnimatedSkeletalMeshVobs() ) {
        zCModel* model = static_cast<zCModel*>(skelVob->Vob->GetVisual());
        if ( model ) {
            // Store world matrix with scale (same as in DrawSkeletalMeshVob)
            XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );
            XMMATRIX world = skelVob->Vob->GetWorldMatrixXM() * scale;
            XMStoreFloat4x4( &skelVob->PrevWorldMatrix, world );

            transforms.clear();
            model->GetBoneTransforms( &transforms );
            skelVob->StorePreviousTransforms( transforms );
        }
    }

    for (auto dynVob : Engine::GAPI->GetDynamicallyAddedVobs()) {
        dynVob->StorePreviousTransform();
    }

    // Store view-projection matrix
    StorePrevViewProjMatrix();
}

void D3D11GraphicsEngine::GetFootprintTrackParams( float3& outOriginAndSize, float& outEnabled ) const {
    constexpr float kFootprintTrackWorldSize = 4096.0f;
    outOriginAndSize = float3( m_FootprintTrackOrigin.x, m_FootprintTrackOrigin.y, kFootprintTrackWorldSize );
    outEnabled = (m_FootprintTrackInitialized && m_FootprintTrackHasContent && GetFootprintTrackSRV() != nullptr)
        ? 1.0f : 0.0f;
}

ID3D11ShaderResourceView* D3D11GraphicsEngine::GetFootprintTrackSRV() const {
    if ( !m_FootprintTrackInitialized || !m_FootprintTrackHasContent || !m_FootprintTrackMaps[m_FootprintTrackIndex] ) {
        return nullptr;
    }
    return m_FootprintTrackMaps[m_FootprintTrackIndex]->GetShaderResView().Get();
}

void D3D11GraphicsEngine::UpdateFootprintTrackMap() {
    if ( !Device || !Context || !ShaderManager || !Engine::GAPI ) {
        return;
    }

    constexpr UINT kTrackRes = 2048;
    constexpr float kTrackWorldSize = 4096.0f;
    constexpr float kTexelWorldSize = kTrackWorldSize / static_cast<float>(kTrackRes);

    bool resetTrackMap = false;
    std::vector<FootprintStamp> pendingStamps = Engine::GAPI->ConsumePendingFootprints( resetTrackMap );
    const bool footstepsEnabled = Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveFootsteps();
    if ( !footstepsEnabled ) {
        resetTrackMap = m_FootprintTrackHasContent || m_FootprintTrackActiveSeconds > 0.0f;
        pendingStamps.clear();
        m_FootprintTrackActiveSeconds = 0.0f;
    }
    const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
    const float targetOriginX = std::floor( (camPos.x - kTrackWorldSize * 0.5f) / kTexelWorldSize ) * kTexelWorldSize;
    const float targetOriginZ = std::floor( (camPos.z - kTrackWorldSize * 0.5f) / kTexelWorldSize ) * kTexelWorldSize;

    if ( resetTrackMap ) {
        constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
        for ( int i = 0; i < 2; ++i ) {
            if ( m_FootprintTrackMaps[i] && m_FootprintTrackMaps[i]->GetRenderTargetView() ) {
                Context->ClearRenderTargetView( m_FootprintTrackMaps[i]->GetRenderTargetView().Get(), clearZero );
            }
        }
        m_FootprintTrackHasContent = false;
        m_FootprintTrackActiveSeconds = 0.0f;
        m_FootprintFadeAccumSeconds = 0.0f;
        m_FootprintTrackOrigin = XMFLOAT2( targetOriginX, targetOriginZ );
    }

    auto syncAtmosphereFootprintCB = [&]() {
        if ( GSky* sky = Engine::GAPI->GetSky() ) {
            float3 originAndSize( 0.0f, 0.0f, 1.0f );
            float trackEnabled = 0.0f;
            GetFootprintTrackParams( originAndSize, trackEnabled );
            auto& acb = sky->GetAtmosphereCB();
            acb.AC_Pad7 = XMFLOAT3( originAndSize.x, originAndSize.y, originAndSize.z );
            acb.AC_Pad8 = trackEnabled;
        }
    };

    // Defer GPU resource creation & passes until footsteps are enabled and a footprint is active.
    if ( !footstepsEnabled || (pendingStamps.empty() && !m_FootprintTrackHasContent) ) {
        m_FootprintTrackOrigin = XMFLOAT2( targetOriginX, targetOriginZ );
        syncAtmosphereFootprintCB();
        return;
    }

    // While paused (e.g. in-game ESC menu), skip GPU scroll/stamp passes and D3D11 state changes
    // when no new stamps or reset are pending; keep AtmosphereCB synchronized.
    if ( Engine::GAPI->IsGamePaused() && pendingStamps.empty() ) {
        syncAtmosphereFootprintCB();
        return;
    }

    if ( !m_FootprintTrackMaps[0] || !m_FootprintTrackMaps[1] ) {
        for ( int i = 0; i < 2; ++i ) {
            m_FootprintTrackMaps[i] = std::make_unique<RenderToTextureBuffer>(
                Device.Get(), kTrackRes, kTrackRes, DXGI_FORMAT_R16G16B16A16_FLOAT );
            if ( m_FootprintTrackMaps[i] && m_FootprintTrackMaps[i]->GetRenderTargetView() ) {
                constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
                Context->ClearRenderTargetView( m_FootprintTrackMaps[i]->GetRenderTargetView().Get(), clearZero );
            }
        }
        m_FootprintTrackIndex = 0;
        m_FootprintTrackOrigin = XMFLOAT2( targetOriginX, targetOriginZ );
        m_FootprintTrackInitialized = true;
    }

    if ( !m_FootprintTrackMaps[0] || !m_FootprintTrackMaps[1]
        || !m_FootprintTrackMaps[0]->GetRenderTargetView() || !m_FootprintTrackMaps[1]->GetRenderTargetView() ) {
        return;
    }

    auto vsScroll = ShaderManager->GetVShader( VShaderID::VS_FootprintScroll );
    auto psScroll = ShaderManager->GetPShader( PShaderID::PS_FootprintScroll );
    auto vsStamp = ShaderManager->GetVShader( VShaderID::VS_FootprintStamp );
    auto psStamp = ShaderManager->GetPShader( PShaderID::PS_FootprintStamp );
    if ( !vsScroll || !vsScroll->GetShader()
        || !psScroll || !psScroll->GetShader()
        || !vsStamp || !vsStamp->GetShader()
        || !psStamp || !psStamp->GetShader() ) {
        syncAtmosphereFootprintCB();
        return;
    }

    if ( !m_FootprintMaxBlendState ) {
        D3D11_BLEND_DESC bd = {};
        bd.RenderTarget[0].BlendEnable = TRUE;
        bd.RenderTarget[0].SrcBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlend = D3D11_BLEND_ONE;
        bd.RenderTarget[0].BlendOp = D3D11_BLEND_OP_MAX;
        bd.RenderTarget[0].SrcBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].DestBlendAlpha = D3D11_BLEND_ONE;
        bd.RenderTarget[0].BlendOpAlpha = D3D11_BLEND_OP_MAX;
        bd.RenderTarget[0].RenderTargetWriteMask = D3D11_COLOR_WRITE_ENABLE_ALL;
        Device->CreateBlendState( &bd, m_FootprintMaxBlendState.GetAddressOf() );
    }

    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> prevRTV;
    Microsoft::WRL::ComPtr<ID3D11DepthStencilView> prevDSV;
    Context->OMGetRenderTargets( 1, prevRTV.GetAddressOf(), prevDSV.GetAddressOf() );
    UINT numVPs = 1;
    D3D11_VIEWPORT prevVP = {};
    Context->RSGetViewports( &numVPs, &prevVP );

    D3D11_VIEWPORT trackVP = {};
    trackVP.Width = static_cast<float>(kTrackRes);
    trackVP.Height = static_cast<float>(kTrackRes);
    trackVP.MaxDepth = 1.0f;
    Context->RSSetViewports( 1, &trackVP );

    auto& rendererState = Engine::GAPI->GetRendererState();
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_NORMALMAP_OPENGL,
        rendererState.RendererSettings.GetEffectiveNormalmapConvention() == GothicRendererSettings::NORMALMAP_OPENGL );
    rendererState.GraphicsState.SetGraphicsSwitch(
        GSWITCH_INVERT_DISPLACEMENT,
        rendererState.RendererSettings.GetEffectiveDisplacementPolarity() == GothicRendererSettings::DISPLACEMENT_INVERTED );
    rendererState.DepthState.DepthBufferEnabled = false;
    rendererState.DepthState.DepthWriteEnabled = false;
    rendererState.DepthState.SetDirty();
    rendererState.RasterizerState.CullMode = GothicRasterizerStateInfo::CM_CULL_NONE;
    rendererState.RasterizerState.SetDirty();
    UpdateRenderStates();

    D3D11PipelineStateCache::SetInputLayout( Context.Get(), nullptr );
    ID3D11SamplerState* ptSampler = PointSamplerState ? PointSamplerState.Get() : ClampSamplerState.Get();
    Context->PSSetSamplers( 0, 1, &ptSampler );

    const float shiftX = targetOriginX - m_FootprintTrackOrigin.x;
    const float shiftZ = targetOriginZ - m_FootprintTrackOrigin.y;
    const bool largeTeleport = std::abs( shiftX ) >= kTrackWorldSize * 0.5f || std::abs( shiftZ ) >= kTrackWorldSize * 0.5f;

    const float dt = Engine::GAPI->IsGamePaused() ? 0.0f : std::clamp( Engine::GAPI->GetDeltaTime(), 0.0f, 0.25f );
    const float snowFall = Engine::GAPI->GetSnowFXWeight();
    // Footprints fill in faster during active snowfall and fade slowly otherwise.
    const float fadeHalfLife = snowFall > 0.02f
        ? std::lerp( 90.0f, 28.0f, snowFall )
        : 180.0f;
    const float maxTrackIdleLifetime = fadeHalfLife * 5.2f;
    if ( !pendingStamps.empty() ) {
        m_FootprintTrackActiveSeconds = maxTrackIdleLifetime;
    } else if ( dt > 0.0f ) {
        m_FootprintTrackActiveSeconds = std::clamp( m_FootprintTrackActiveSeconds - dt, 0.0f, maxTrackIdleLifetime );
    }
    const bool expiredIdle = (m_FootprintTrackActiveSeconds <= 0.0f) && pendingStamps.empty();
    if ( dt > 0.0f ) {
        m_FootprintFadeAccumSeconds += dt;
    }
    const bool scrolled = std::abs( shiftX ) >= kTexelWorldSize || std::abs( shiftZ ) >= kTexelWorldSize;
    // Accumulate delta until (1 - fadeFactor) clearly exceeds fp16 ULP (~0.0005 near 1.0) so stationary tracks never stall at high FPS.
    const float accumFadeFactor = m_FootprintFadeAccumSeconds > 0.0f
        ? std::exp( -m_FootprintFadeAccumSeconds / fadeHalfLife )
        : 1.0f;
    const bool fadeStepDue = (1.0f - accumFadeFactor) >= 0.002f;

    if ( m_FootprintTrackHasContent && (expiredIdle || largeTeleport || scrolled || fadeStepDue) ) {
        if ( expiredIdle || largeTeleport ) {
            constexpr float clearZero[4] = { 0.0f, 0.0f, 0.0f, 0.0f };
            for ( int i = 0; i < 2; ++i ) {
                if ( m_FootprintTrackMaps[i] && m_FootprintTrackMaps[i]->GetRenderTargetView() ) {
                    Context->ClearRenderTargetView( m_FootprintTrackMaps[i]->GetRenderTargetView().Get(), clearZero );
                }
            }
            m_FootprintTrackHasContent = false;
            m_FootprintTrackActiveSeconds = 0.0f;
            m_FootprintFadeAccumSeconds = 0.0f;
        } else {
            const float appliedFade = fadeStepDue ? accumFadeFactor : 1.0f;
            if ( fadeStepDue ) {
                m_FootprintFadeAccumSeconds = 0.0f;
            }
            const int nextIndex = 1 - m_FootprintTrackIndex;
            ID3D11RenderTargetView* targetRTV = m_FootprintTrackMaps[nextIndex]->GetRenderTargetView().Get();
            ID3D11ShaderResourceView* prevSRV = m_FootprintTrackMaps[m_FootprintTrackIndex]->GetShaderResView().Get();

            Context->OMSetRenderTargets( 1, &targetRTV, nullptr );
            Context->OMSetBlendState( nullptr, nullptr, 0xffffffff );
            D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );

            vsScroll->Apply();
            psScroll->Apply();

            struct FootprintScrollCB {
                XMFLOAT2 ScrollOffsetUV;
                float FadeFactor;
                float ClearAll;
            } scrollCB = {
                XMFLOAT2( shiftX / kTrackWorldSize, shiftZ / kTrackWorldSize ),
                appliedFade,
                0.0f
            };
            auto scrollBuf = psScroll->GetBuffer( "FootprintScrollCB" );
            if ( scrollBuf.GetRawBuffer() ) {
                scrollBuf.Update( &scrollCB ).Bind();
            }

            Context->PSSetShaderResources( 0, 1, &prevSRV );
            Context->Draw( 3, 0 );

            ID3D11ShaderResourceView* nullSRV = nullptr;
            Context->PSSetShaderResources( 0, 1, &nullSRV );
            m_FootprintTrackIndex = nextIndex;
        }
    }
    m_FootprintTrackOrigin = XMFLOAT2( targetOriginX, targetOriginZ );

    if ( !pendingStamps.empty() && m_FootprintMaxBlendState ) {
        ID3D11RenderTargetView* targetRTV = m_FootprintTrackMaps[m_FootprintTrackIndex]->GetRenderTargetView().Get();
        Context->OMSetRenderTargets( 1, &targetRTV, nullptr );
        const FLOAT blendFactor[4] = {};
        Context->OMSetBlendState( m_FootprintMaxBlendState.Get(), blendFactor, 0xffffffff );
        D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLESTRIP );

        vsStamp->Apply();
        psStamp->Apply();

        struct FootprintStampsCB {
            XMFLOAT4 TrackOriginAndInvSize;
            XMFLOAT4 StampsPosHeading[32];
            XMFLOAT4 StampsParams[32];
        } stampsCB = {};

        for ( size_t offset = 0; offset < pendingStamps.size(); offset += 32 ) {
            const UINT batchCount = static_cast<UINT>((std::min)( pendingStamps.size() - offset, size_t( 32 ) ));
            stampsCB.TrackOriginAndInvSize = XMFLOAT4(
                m_FootprintTrackOrigin.x, m_FootprintTrackOrigin.y,
                1.0f / kTrackWorldSize, static_cast<float>(batchCount) );

            for ( UINT i = 0; i < batchCount; ++i ) {
                const auto& st = pendingStamps[offset + i];
                const int profileInt = std::clamp( static_cast<int>(std::lround( st.ProfileType )), 0, 9 );
                const float packedFlags = ((st.IsRightFoot > 0.5f) ? 1.0f : 0.0f) + static_cast<float>(profileInt * 2);
                stampsCB.StampsPosHeading[i] = XMFLOAT4( st.Position.x, st.Position.y, st.Position.z, st.HeadingRadians );
                stampsCB.StampsParams[i] = XMFLOAT4( st.Scale, st.Strength, packedFlags, st.SurfaceY * 0.01f );
            }

            auto stampBuf = vsStamp->GetBuffer( "FootprintStampsCB" );
            if ( stampBuf.GetRawBuffer() ) {
                stampBuf.Update( &stampsCB ).Bind();
            }
            Context->DrawInstanced( 4, batchCount, 0, 0 );
        }
        m_FootprintTrackHasContent = true;
    }

    D3D11PipelineStateCache::SetPrimitiveTopology( Context.Get(), D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST );
    Context->OMSetRenderTargets( 1, prevRTV.GetAddressOf(), prevDSV.Get() );
    if ( numVPs > 0 ) {
        Context->RSSetViewports( 1, &prevVP );
    }
    SetDefaultStates( true );

    // Keep AtmosphereCB footprint track params synchronized before deferred/forward lighting
    // passes read TX_FootprintTrackMap (DrawSky/RenderSky may run later in the frame).
    syncAtmosphereFootprintCB();
}
