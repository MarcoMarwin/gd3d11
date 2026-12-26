#include <Windows.h>
#include <algorithm>
#include <cctype>
#include <initializer_list>
#include <string>
#include <sstream>
#include "pch.h"
#include "GothicAPI.h"
#include "ShoreField.h"
#include "OceanSpectrum.h"
#include "Engine.h"
#include "BaseGraphicsEngine.h"
#include "zCPolygon.h"
#include "WorldConverter.h"
#include "MeshOptimizeCache.h"
#include "AsyncVisualExtractor.h"
#include "HookedFunctions.h"
#include "zCMaterial.h"
#include "zCTexture.h"
#include "zCVisual.h"
#include "zCDecal.h"
#include "zCVob.h"
#include "zCClassDef.h"
#include "zCProgMeshProto.h"
#include "zCCamera.h"
#include "oCGame.h"
#include "zCModel.h"
#include "zCMorphMesh.h"
#include "zCParticleFX.h"
#include "GSky.h"
#include "GInventory.h"

#define DIRECTINPUT_VERSION 0x0700
#include <charconv>
#include <cstdint>
#include <numeric>
#include <cmath>
#include <vector>
#include <dinput.h>
#include "ImGuiShim.h"
#include "zCInput.h"
#include "zCBspTree.h"
#include "BaseLineRenderer.h"
#include "D3D11PShader.h"
#include "D3D11PipelineStateCache.h"
#include "D3D11VShader.h"
#include "D3D11TemporalState.h"
#include "D3D7\MyDirect3DDevice7.h"
#include "oCNPC.h"
#include "oCVisFX.h"
#include "zCMeshSoftSkin.h"
#include "zCVobLight.h"
#include "zCQuadMark.h"
#include "zCFlash.h"
#include "zCOption.h"
#include "zCRndD3D.h"
#include "win32ClipboardWrapper.h"
#include "zCSoundSystem.h"
#include "zCView.h"

#include "D3D11GraphicsEngine.h"
#include "RenderToTextureBuffer.h"
#include "D3D11PointLight.h"
#include "D3D11PfxRenderer.h"
#include "MeshManager.h"
#include "ThreadPool.h"
#include "zFILE.h"
#include "zFILE_VDFS.h"
#include "include/contrib/rapidjson/include/rapidjson/document.h"
#include "include/contrib/rapidjson/include/rapidjson/error/en.h"

#ifndef PUBLIC_RELEASE
#define OPT_DBG_NOINLINE __declspec(noinline)
#else
#define OPT_DBG_NOINLINE
#endif

struct file_deleter {
    void operator()( std::FILE* fp ) { std::fclose( fp ); }
};

// Puddles and snow cover share the same post-weather timing: remain 1 ingame hour
// after precipitation ends, then clear evenly over 1 ingame hour. Low clouds recover
// gradually over 0.5 ingame hour once both surface wetness and snow have cleared.
constexpr float PUDDLE_BUILD_DAYS = 0.5f / 24.0f;
constexpr float WEATHER_EFFECT_HOLD_DAYS = 1.0f / 24.0f;
constexpr float WEATHER_EFFECT_FADE_DAYS = 1.0f / 24.0f;
constexpr float LOW_CLOUD_RECOVERY_DAYS = 0.5f / 24.0f;
constexpr float PUDDLE_ACTIVE_RAIN_THRESHOLD = 0.10f;

// Winter precipitation crossfade and snow cover timing.
constexpr float SNOW_CROSSFADE_SECONDS = 5.0f;
constexpr float SNOW_PRECIP_RISE_SECONDS = 1.5f;
constexpr float SNOW_PRECIP_FALL_SECONDS = 3.0f;
constexpr float SNOW_ACTIVE_THRESHOLD = 0.02f;
constexpr float SNOW_BUILD_DAYS = 0.68f / 24.0f;
constexpr float ACTOR_SNOW_BUILD_SECONDS = 55.0f;
constexpr float ACTOR_SNOW_MELT_RAIN_SECONDS = 16.0f;
constexpr float ACTOR_SNOW_MELT_INDOOR_SECONDS = 40.0f;
constexpr float ACTOR_SNOW_MELT_OUTDOOR_SECONDS = 60.0f;

// Draw ghost from back to front of our camera
auto CompareGhostDistance = []( const TransparencyVobInfo& a, const TransparencyVobInfo& b ) -> bool { return a.distance < b.distance; };

extern float vobAnimation_WindStrength;

namespace {

bool IsLegacyWaterRingTexture( zCTexture* texture ) {
    if ( !texture ) {
        return false;
    }

    std::string name = texture->GetNameWithoutExt();
    const size_t slash = name.find_last_of( "\\/" );
    if ( slash != std::string::npos ) {
        name.erase( 0, slash + 1 );
    }

    for ( char& c : name ) {
        if ( c >= 'a' && c <= 'z' ) {
            c = static_cast<char>( c - 'a' + 'A' );
        }
    }

    if ( name == "WATERRING" ) {
        return true;
    }

    // Gothic's animated variants are named WaterRing_A0 ... WaterRing_A7.
    if ( name.rfind( "WATERRING_A", 0 ) != 0 || name.size() <= 11 ) {
        return false;
    }
    return std::all_of( name.begin() + 11, name.end(), []( char c ) {
        return c >= '0' && c <= '9';
    } );
}

    struct ParticleTextureReplacement {
        const char* darkName;
        const char* brightName;
    };

    constexpr std::array<ParticleTextureReplacement, 4> PARTICLE_TEXTURE_REPLACEMENTS = {{
        { "FIRESMOKE_DARK", "FIRESMOKE" },
        { "WAVEEFFECT_TOP_DARK", "WAVEEFFECT_TOP_BRIGHT" },
        { "WATERWALL_DARK", "WATERWALL_BRIGHT" },
        { "WATERFIST_EXPL_DARK", "WATERFIST_EXPL_BRIGHT" }
    }};

    bool s_puddleClockInitialized = false;
    bool s_puddleWetnessReleasing = false;
    float s_puddleLastMasterTime = 0.0f;
    float s_puddleReleaseElapsedDays = 0.0f;
    float s_puddleReleaseStartWetness = 0.0f;
    float s_puddleReleaseStartAccumulation = 0.0f;
    bool s_hasLastRainWindow = false;
    float s_lastRainStart = 0.0f;
    float s_lastRainStop = 0.0f;

    struct WeatherClockStep {
        float DeltaDays = 0.0f;
        float PrevMasterTime = 0.0f;
        float CurrMasterTime = 0.0f;
        bool InitializedNow = false;
        bool TimeJumped = false;
        bool JumpedBackward = false;
    };

    WeatherClockStep AdvanceWeatherClock( zCSkyController_Outdoor* skyController ) {
        WeatherClockStep step;
        if ( !skyController ) {
            s_puddleClockInitialized = false;
            return step;
        }

        const float masterTime = skyController->GetMasterTime();
        if ( !std::isfinite( masterTime ) || masterTime < 0.0f || masterTime > 1.0f ) {
            s_puddleClockInitialized = false;
            return step;
        }

        step.CurrMasterTime = masterTime;
        if ( !s_puddleClockInitialized ) {
            s_puddleClockInitialized = true;
            s_puddleLastMasterTime = masterTime;
            step.PrevMasterTime = masterTime;
            step.InitializedNow = true;
            return step;
        }

        const float prevMasterTime = s_puddleLastMasterTime;
        step.PrevMasterTime = prevMasterTime;
        s_puddleLastMasterTime = masterTime;

        constexpr float NormalFrameMaxDeltaDays = 0.00065f; // ~56 in-game seconds in one frame
        const float rawDelta = masterTime - prevMasterTime;
        if ( rawDelta >= 0.0f && rawDelta <= NormalFrameMaxDeltaDays ) {
            step.DeltaDays = rawDelta;
            return step;
        }

        if ( prevMasterTime > 0.98f && masterTime < 0.02f ) {
            const float wrappedDelta = rawDelta + 1.0f;
            if ( wrappedDelta >= 0.0f && wrappedDelta <= NormalFrameMaxDeltaDays ) {
                step.DeltaDays = wrappedDelta;
                return step;
            }
        }

        if ( std::abs( rawDelta ) <= 1.0e-6f ) {
            return step;
        }

        step.TimeJumped = true;
        if ( rawDelta > 0.0f ) {
            step.DeltaDays = rawDelta;
        } else if ( prevMasterTime > 0.80f && masterTime < 0.25f ) {
            step.DeltaDays = rawDelta + 1.0f;
        } else {
            step.JumpedBackward = true;
            step.DeltaDays = 0.0f;
        }
        return step;
    }

    bool ComputeWrappedRainWindowProgress( float masterTime, float startRain, float stopRain, float& outPos, float& outLen ) {
        if ( !std::isfinite( masterTime ) || !std::isfinite( startRain ) || !std::isfinite( stopRain ) ) {
            return false;
        }
        float len = stopRain - startRain;
        if ( len <= 0.0f ) {
            if ( stopRain < startRain && (startRain - stopRain) < 0.5f ) {
                // Handle noon wrap (e.g. 11:45 -> 12:30)
                len = (stopRain + 1.0f) - startRain;
            } else {
                return false;
            }
        }
        if ( len <= 1.0e-6f ) {
            return false;
        }
        float normStart = fmodf( startRain, 1.0f );
        if ( normStart < 0.0f ) {
            normStart += 1.0f;
        }
        float pos = fmodf( masterTime - normStart, 1.0f );
        if ( pos < 0.0f ) {
            pos += 1.0f;
        }
        outPos = pos;
        outLen = len;
        return pos <= len;
    }

    float EvaluateScheduledPrecipitationWeight( float masterTime, float startRain, float stopRain ) {
        float pos = 0.0f;
        float len = 0.0f;
        if ( !ComputeWrappedRainWindowProgress( masterTime, startRain, stopRain, pos, len ) ) {
            return 0.0f;
        }
        const float phase = pos / len;
        const float tri = 1.0f - std::abs( 2.0f * phase - 1.0f );
        return std::clamp( tri / 0.35f, 0.0f, 1.0f );
    }

    constexpr const char* MATERIALS_JSON_PATH = "system\\Remaster\\Materials.json";
    constexpr const char* MATERIALS_JSON_VDFS_PATH = R"(\system\Remaster\Materials.json)";
    constexpr const char* FOOTSTEPS_JSON_PATH = "system\\Remaster\\Footsteps.json";
    constexpr const char* FOOTSTEPS_JSON_VDFS_PATH = R"(\system\Remaster\Footsteps.json)";

    std::string ToLowerMaterialName( std::string name ) {
        for ( char& c : name ) {
            c = static_cast<char>(::tolower( static_cast<unsigned char>(c) ));
        }
        return name;
    }
        bool IsGroundFogName( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        return name.find( "groundfog" ) != std::string::npos
            || name.find( "ground_fog" ) != std::string::npos;
    }

    bool IsGroundFogParticleTexture( zCTexture* texture ) {
        return texture && IsGroundFogName( texture->GetNameWithoutExt() );
    }

    bool IsNonGroundFogFiresmokeName( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        return name.find( "fire_smoke" ) != std::string::npos
            || name.find( "humansmoke" ) != std::string::npos
            || name.find( "human_smoke" ) != std::string::npos;
    }

    bool IsGroundFogFiresmokeFallbackTexture( zCTexture* texture, int blendMode, const std::string& contextName ) {
        if ( !texture || blendMode != zRND_ALPHA_FUNC_BLEND )
            return false;

        if ( IsNonGroundFogFiresmokeName( contextName ) )
            return false;

        const std::string name = ToLowerMaterialName( texture->GetNameWithoutExt() );
        return name.find( "firesmoke" ) != std::string::npos;
    }

    bool IsSmokeName( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        return name.find( "smoke" ) != std::string::npos
            || name.find( "smk" ) != std::string::npos
            || name.find( "rauch" ) != std::string::npos
            || name.find( "steam" ) != std::string::npos
            || name.find( "dampf" ) != std::string::npos
            || name.find( "watervapour" ) != std::string::npos;
    }

    bool IsSmokeParticleTexture( zCTexture* texture ) {
        return texture && IsSmokeName( texture->GetNameWithoutExt() );
    }

    bool IsSmokeParticleVob( zCVob* source ) {
        if ( !source )
            return false;

        std::string name = source->GetName();
        if ( zCVisual* visual = source->GetVisual() ) {
            name += " ";
            if ( const char* objectName = visual->GetObjectName() ) {
                name += objectName;
            }
        }
        return IsSmokeName( std::move( name ) );
    }

    bool IsGroundFogParticleVob( zCVob* source ) {
        if ( !source )
            return false;

        std::string name = source->GetName();
        if ( zCVisual* visual = source->GetVisual() ) {
            name += " ";
            if ( const char* objectName = visual->GetObjectName() ) {
                name += objectName;
            }
            if ( IsGroundFogName( name ) ) {
                return true;
            }
            if ( zCParticleFX* particle = reinterpret_cast<zCParticleFX*>(visual) ) {
                if ( zCParticleEmitter* emitter = particle->GetEmitter() ) {
                    const int blendMode = static_cast<int>(emitter->GetVisAlphaFunc());
                    if ( zCTexture* texture = emitter->GetBaseVisTexture() ) {
                        if ( IsGroundFogParticleTexture( texture )
                            || IsGroundFogFiresmokeFallbackTexture( texture, blendMode, name ) ) {
                            return true;
                        }
                    }
                    if ( zTParticle* firstParticle = particle->GetFirstParticle() ) {
                        if ( zCTexture* texture = emitter->GetVisTexture( firstParticle ) ) {
                            if ( IsGroundFogParticleTexture( texture )
                                || IsGroundFogFiresmokeFallbackTexture( texture, blendMode, name ) ) {
                                return true;
                            }
                        }
                    }
                }
            }
        }
        return IsGroundFogName( std::move( name ) );
    }
    bool IsLargeAreaParticleName( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        return name.find( "snow" ) != std::string::npos
            || name.find( "leaf" ) != std::string::npos
            || name.find( "leaves" ) != std::string::npos
            || name.find( "laub" ) != std::string::npos;
    }
    bool IsLargeAreaParticleVob( zCVob* source, bool includeBBoxHeuristic = true ) {
    if ( !source ) return false;

    if ( includeBBoxHeuristic ) {
        const zTBBox3D bbox = source->GetBBox();
        const float dimX = std::abs( bbox.Max.x - bbox.Min.x );
        const float dimY = std::abs( bbox.Max.y - bbox.Min.y );
        const float dimZ = std::abs( bbox.Max.z - bbox.Min.z );
        if ( dimX >= 1500.0f || dimY >= 1500.0f || dimZ >= 1500.0f ) {
            return true;
        }
    }

    std::string name = source->GetName();
    zCVisual* visual = source->GetVisual();
    if ( visual ) {
        name += " ";
        if ( const char* objectName = visual->GetObjectName() ) {
            name += objectName;
        }

        zCParticleFX* particleFx = reinterpret_cast<zCParticleFX*>( visual );
        if ( zCParticleEmitter* emitter = particleFx->GetEmitter() ) {
            if ( zCTexture* baseTexture = emitter->GetBaseVisTexture() ) {
                name += " ";
                name += baseTexture->GetNameWithoutExt();
            }

            if ( zTParticle* firstParticle = particleFx->GetFirstParticle() ) {
                if ( zCTexture* currentTexture = emitter->GetVisTexture( firstParticle ) ) {
                    name += " ";
                    name += currentTexture->GetNameWithoutExt();
                }
            }
        }
    }

    return IsLargeAreaParticleName( std::move( name ) );
}
    bool IsWaterfallParticleTexture( zCTexture* texture ) {
        if ( !texture ) return false;
        const std::string name = ToLowerMaterialName( texture->GetNameWithoutExt() );
        return name.find( "waterwall" ) != std::string::npos
            || name.find( "waterfist_expl" ) != std::string::npos
            || name.find( "waterfall" ) != std::string::npos
            || name.find( "wfall" ) != std::string::npos
            || name.find( "watf" ) != std::string::npos
            || name.find( "watersplash" ) != std::string::npos
            || name.find( "waveeffect_top" ) != std::string::npos
            || name.find( "water_dripping" ) != std::string::npos;
    }

    bool IsWaterfallParticleVob( zCVob* source ) {
        if ( !source )
            return false;

        std::string name = source->GetName();
        if ( zCVisual* visual = source->GetVisual() ) {
            name += " ";
            if ( const char* objectName = visual->GetObjectName() ) {
                name += objectName;
            }
        }
        name = ToLowerMaterialName( std::move( name ) );
        return name.find( "watf" ) != std::string::npos
            || name.find( "waterfall" ) != std::string::npos
            || name.find( "wfall" ) != std::string::npos;
    }

    bool IsEmissiveParticleTexture( zCTexture* texture, int blendMode ) {
        if ( !texture || blendMode != zRND_ALPHA_FUNC_ADD )
            return false;

        const std::string name = ToLowerMaterialName( texture->GetNameWithoutExt() );
        // Explicit groundfog-named textures stay non-emissive. FIRESMOKE is handled
        // by blend mode: FIRESMOKE+BLEND can be ground fog, FIRESMOKE+ADD stays additive.
        if ( IsGroundFogName( name ) )
            return false;

        return true;
    }

    // PFX definition names are not reliable at runtime. Classify flames from
    // the texture bound to the emitter instead.
    bool HasTextureNamePrefix( zCTexture* texture, const char* prefix ) {
        if ( !texture || !prefix )
            return false;

        std::string name = ToLowerMaterialName( texture->GetNameWithoutExt() );
        const size_t slash = name.find_last_of( "\\/" );
        if ( slash != std::string::npos )
            name.erase( 0, slash + 1 );

        return name.rfind( prefix, 0 ) == 0;
    }

    bool IsPfxFlameTexture( zCTexture* texture ) {
        if ( !texture || IsSmokeParticleTexture( texture ) )
            return false;

        return HasTextureNamePrefix( texture, "humanburn" )
            || HasTextureNamePrefix( texture, "flam" )
            || HasTextureNamePrefix( texture, "fire_" )
            || HasTextureNamePrefix( texture, "candle" );
    }

    bool IsTgaFlameTexture( zCTexture* texture ) {
        return HasTextureNamePrefix( texture, "fire_" );
    }

    bool IsPfxFlameVisual( zCParticleFX* particle, zCParticleEmitter* emitter ) {
        if ( !particle || !emitter )
            return false;

        if ( IsPfxFlameTexture( emitter->GetBaseVisTexture() ) )
            return true;

        if ( zTParticle* firstParticle = particle->GetFirstParticle() ) {
            return IsPfxFlameTexture( emitter->GetVisTexture( firstParticle ) );
        }

        return false;
    }

    bool IsOilLampShadowAnchorName( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        auto hasNameToken = [&name]( const char* token ) {
            const std::string needle = token;
            size_t pos = name.find( needle );
            while ( pos != std::string::npos ) {
                const size_t end = pos + needle.size();
                const bool startBoundary = pos == 0 || !::isalnum( static_cast<unsigned char>(name[pos - 1]) );
                const bool endBoundary = end == name.size() || !::isalnum( static_cast<unsigned char>(name[end]) );
                if ( startBoundary && endBoundary )
                    return true;
                pos = name.find( needle, pos + 1 );
            }
            return false;
        };
        return hasNameToken( "nw_city_oillamp_01.3ds" )
            || hasNameToken( "nw_city_oillamp_01" );
    }

    bool IsSupportedCityWindowVisual( std::string visualName ) {
        visualName = ToLowerMaterialName( std::move( visualName ) );
        const size_t slash = visualName.find_last_of( "\\/" );
        if ( slash != std::string::npos )
            visualName.erase( 0, slash + 1 );
        const size_t extension = visualName.find_last_of( '.' );
        if ( extension != std::string::npos )
            visualName.erase( extension );

        return visualName == "nw_city_window_wood_in_01"
            || visualName == "nw_city_window_wood_in_02"
            || visualName == "nw_city_window_stone_out_01"
            || visualName == "nw_city_window_wood_out_01";
    }

    bool GetCityWindowGlassLocalGeometry(
        MeshVisualInfo* visual,
        XMVECTOR& localMin,
        XMVECTOR& localMax,
        XMVECTOR& localFrontNormal ) {
        if ( !visual )
            return false;

        if ( visual->WindowGlassBoundsInitialized
            && visual->HasWindowGlassBounds
            && visual->HasWindowGlassFrontNormal ) {
            localMin = XMLoadFloat3( &visual->WindowGlassBounds.Min );
            localMax = XMLoadFloat3( &visual->WindowGlassBounds.Max );
            localFrontNormal = XMLoadFloat3( &visual->WindowGlassFrontNormal );
            return true;
        }

        XMFLOAT3 minValues( FLT_MAX, FLT_MAX, FLT_MAX );
        XMFLOAT3 maxValues( -FLT_MAX, -FLT_MAX, -FLT_MAX );
        XMVECTOR axisNormals[3] = {
            XMVectorZero(), XMVectorZero(), XMVectorZero()
        };
        float strongestAxisComponents[3] = {};
        bool foundVertex = false;
        for ( const auto& [material, meshes] : visual->Meshes ) {
            zCTexture* texture = material ? material->GetTextureSingle() : nullptr;
            if ( !texture || _stricmp( texture->GetNameWithoutExt().c_str(),
                "OBJ_CITY_WINDOWSTONE_01" ) != 0 ) {
                continue;
            }

            for ( const MeshInfo* mesh : meshes ) {
                if ( !mesh )
                    continue;
                for ( const ExVertexStruct& vertex : mesh->Vertices ) {
                    minValues.x = std::min( minValues.x, vertex.Position.x );
                    minValues.y = std::min( minValues.y, vertex.Position.y );
                    minValues.z = std::min( minValues.z, vertex.Position.z );
                    maxValues.x = std::max( maxValues.x, vertex.Position.x );
                    maxValues.y = std::max( maxValues.y, vertex.Position.y );
                    maxValues.z = std::max( maxValues.z, vertex.Position.z );
                    XMVECTOR normal = XMLoadFloat3( vertex.Normal.toXMFLOAT3() );
                    if ( XMVectorGetX( XMVector3LengthSq( normal ) ) > 0.000001f ) {
                        normal = XMVector3Normalize( normal );
                        for ( size_t axis = 0; axis < 3; ++axis ) {
                            const float component = std::abs(
                                XMVectorGetByIndex( normal, axis ) );
                            if ( component > strongestAxisComponents[axis] ) {
                                strongestAxisComponents[axis] = component;
                                axisNormals[axis] = normal;
                            }
                        }
                    }
                    foundVertex = true;
                }
            }
        }
        if ( !foundVertex )
            return false;

        localMin = XMLoadFloat3( &minValues );
        localMax = XMLoadFloat3( &maxValues );
        const XMVECTOR extents = localMax - localMin;
        size_t thinAxis = 0;
        if ( XMVectorGetY( extents ) < XMVectorGetByIndex( extents, thinAxis ) )
            thinAxis = 1;
        if ( XMVectorGetZ( extents ) < XMVectorGetByIndex( extents, thinAxis ) )
            thinAxis = 2;
        const bool foundFrontNormal = strongestAxisComponents[thinAxis] > 0.5f;
        localFrontNormal = foundFrontNormal ? axisNormals[thinAxis] : XMVectorZero();

        visual->WindowGlassBoundsInitialized = true;
        visual->HasWindowGlassBounds = true;
        visual->HasWindowGlassFrontNormal = foundFrontNormal;
        visual->WindowGlassBounds.Min = minValues;
        visual->WindowGlassBounds.Max = maxValues;
        XMStoreFloat3( &visual->WindowGlassFrontNormal, localFrontNormal );
        return true;
    }

    struct CityWindowVolume {
        VobInfo* Info = nullptr;
        XMFLOAT3 Center = {};
        XMFLOAT3 Axes[3] = {};
        XMFLOAT3 FrontNormal = {};
        float Extents[3] = {};
        int ThinAxis = 0;
        bool HasReliableFrontNormal = false;
    };

    bool BuildCityWindowVolume( VobInfo* info, CityWindowVolume& volume ) {
        auto* visual = info ? dynamic_cast<MeshVisualInfo*>( info->VisualInfo ) : nullptr;
        if ( !visual || !info->Vob )
            return false;

        if ( !IsSupportedCityWindowVisual( visual->VisualName ) )
            return false;

        XMVECTOR localMin;
        XMVECTOR localMax;
        XMVECTOR localFrontNormal;
        if ( !GetCityWindowGlassLocalGeometry( visual, localMin, localMax, localFrontNormal ) )
            return false;
        const XMVECTOR localCenter = (localMin + localMax) * 0.5f;
        const XMVECTOR localExtents = (localMax - localMin) * 0.5f;
        const XMMATRIX world = XMMatrixTranspose( info->Vob->GetWorldMatrixXM() );

        volume.Info = info;
        XMStoreFloat3( &volume.Center, XMVector3TransformCoord( localCenter, world ) );

        const XMVECTOR localAxes[3] = {
            XMVectorSet( 1.0f, 0.0f, 0.0f, 0.0f ),
            XMVectorSet( 0.0f, 1.0f, 0.0f, 0.0f ),
            XMVectorSet( 0.0f, 0.0f, 1.0f, 0.0f )
        };
        const float localExtentValues[3] = {
            XMVectorGetX( localExtents ),
            XMVectorGetY( localExtents ),
            XMVectorGetZ( localExtents )
        };

        for ( int axis = 0; axis < 3; ++axis ) {
            const XMVECTOR scaledAxis = XMVector3TransformNormal( localAxes[axis], world );
            const float scale = XMVectorGetX( XMVector3Length( scaledAxis ) );
            if ( !std::isfinite( scale ) || scale <= 0.0001f )
                return false;
            XMStoreFloat3( &volume.Axes[axis], scaledAxis / scale );
            volume.Extents[axis] = localExtentValues[axis] * scale;
        }

        volume.ThinAxis = 0;
        if ( volume.Extents[1] < volume.Extents[volume.ThinAxis] )
            volume.ThinAxis = 1;
        if ( volume.Extents[2] < volume.Extents[volume.ThinAxis] )
            volume.ThinAxis = 2;

        XMVECTOR worldFrontNormal = XMVector3TransformNormal( localFrontNormal, world );
        volume.HasReliableFrontNormal =
            XMVectorGetX( XMVector3LengthSq( worldFrontNormal ) ) > 0.000001f;
        if ( !volume.HasReliableFrontNormal )
            worldFrontNormal = XMLoadFloat3( &volume.Axes[volume.ThinAxis] );
        XMStoreFloat3( &volume.FrontNormal, XMVector3Normalize( worldFrontNormal ) );
        return true;
    }

    struct CityWindowTraceHit {
        XMFLOAT3 Position = {};
        bool Indoor = false;
    };

    bool TraceCityWindowWorld(
        GothicAPI* api,
        FXMVECTOR origin,
        FXMVECTOR direction,
        float maxDistance,
        CityWindowTraceHit& result ) {
        XMFLOAT3 originValues;
        XMFLOAT3 directionValues;
        XMStoreFloat3( &originValues, origin );
        XMStoreFloat3( &directionValues, XMVector3Normalize( direction ) );
        if ( !api->TraceWorldMesh( originValues, directionValues, result.Position,
            nullptr, nullptr, nullptr, nullptr, &result.Indoor, true ) ) {
            return false;
        }

        const float distance = XMVectorGetX( XMVector3Length(
            XMLoadFloat3( &result.Position ) - origin ) );
        return std::isfinite( distance ) && distance <= maxDistance;
    }

    XMVECTOR GetCityWindowSamplePoint(
        const CityWindowVolume& window,
        float horizontal,
        float vertical ) {
        int surfaceAxes[2] = {};
        int surfaceAxisCount = 0;
        for ( int axis = 0; axis < 3; ++axis ) {
            if ( axis != window.ThinAxis )
                surfaceAxes[surfaceAxisCount++] = axis;
        }

        return XMLoadFloat3( &window.Center )
            + XMLoadFloat3( &window.Axes[surfaceAxes[0]] )
                * (window.Extents[surfaceAxes[0]] * horizontal)
            + XMLoadFloat3( &window.Axes[surfaceAxes[1]] )
                * (window.Extents[surfaceAxes[1]] * vertical);
    }

    bool ValidateCityWindowTransparency(
        GothicAPI* api,
        const CityWindowVolume& window ) {
        struct SampleOffset {
            float Horizontal;
            float Vertical;
        };
        static constexpr SampleOffset SampleOffsets[5] = {
            {  0.00f,  0.00f },
            { -0.65f, -0.65f },
            {  0.65f, -0.65f },
            { -0.65f,  0.65f },
            {  0.65f,  0.65f },
        };
        static constexpr float ProbeSides[2] = { -1.0f, 1.0f };
        constexpr float RoomProbeDepths[2] = { 25.0f, 100.0f };
        constexpr float RoomFloorProbeDistance = 600.0f;
        constexpr int RequiredRoomSamples = 5;
        int roomSamples = 0;
        const XMVECTOR frontNormal = XMLoadFloat3( &window.FrontNormal );
        const XMVECTOR down = XMVectorSet( 0.0f, -1.0f, 0.0f, 0.0f );

        for ( const SampleOffset& offset : SampleOffsets ) {
            const XMVECTOR sample = GetCityWindowSamplePoint(
                window, offset.Horizontal, offset.Vertical );
            bool hasNearbyRoom = false;
            for ( float side : ProbeSides ) {
                for ( float depth : RoomProbeDepths ) {
                    const XMVECTOR probe = sample + frontNormal * side
                        * (window.Extents[window.ThinAxis] + depth);
                    CityWindowTraceHit floorHit;
                    if ( TraceCityWindowWorld( api, probe, down,
                        RoomFloorProbeDistance, floorHit ) && floorHit.Indoor ) {
                        hasNearbyRoom = true;
                        break;
                    }
                }
                if ( hasNearbyRoom )
                    break;
            }
            if ( hasNearbyRoom )
                ++roomSamples;
        }

        // Transparency is enabled only when every representative aperture
        // point reaches an indoor floor from no farther than 100 units on either side
        // of the glass. This rejects sky/void and partially misplaced windows
        // as one stable per-world decision instead of changing with the camera.
        return roomSamples >= RequiredRoomSamples;
    }

    DWORD QuantizeOilLampEmissionColor( DWORD gothicColor ) {
        const float red = static_cast<float>((gothicColor >> 16) & 0xFFu);
        const float green = static_cast<float>((gothicColor >> 8) & 0xFFu);
        const float blue = static_cast<float>(gothicColor & 0xFFu);
        const float maxChannel = std::max( red, std::max( green, blue ) );
        const float minChannel = std::min( red, std::min( green, blue ) );

        if ( maxChannel <= 0.0f )
            return 0u;

        // Keep the authored warm lamp white dominant. Required chroma follows
        // perceptual distance from an oil flame instead of using one global
        // HSV threshold: red/orange needs overwhelming evidence, while cool
        // hues are already unmistakable at substantially lower saturation.
        float paletteRed = 237.0f;
        float paletteGreen = 211.0f;
        float paletteBlue = 165.0f;
        DWORD paletteIndex = 1u;
        const float saturation = (maxChannel - minChannel) / maxChannel;
        if ( maxChannel > minChannel ) {
            float hue;
            const float chroma = maxChannel - minChannel;
            if ( maxChannel == red ) {
                hue = 60.0f * ((green - blue) / chroma);
                if ( hue < 0.0f )
                    hue += 360.0f;
            } else if ( maxChannel == green ) {
                hue = 60.0f * (2.0f + (blue - red) / chroma);
            } else {
                hue = 60.0f * (4.0f + (red - green) / chroma);
            }

            const int hueSector = static_cast<int>(std::floor((hue + 30.0f) / 60.0f)) % 6;

            // Center thresholds: red 90%, green 55%, cyan 45%, blue 40%,
            // violet 50%. Additional boundary anchors form a continuous warm
            // corridor around yellow/orange and prevent an abrupt red special
            // case. Yellow remains the natural warm-white fallback regardless.
            static constexpr float hueAnchors[] = {
                0.0f, 30.0f, 90.0f, 120.0f, 180.0f,
                240.0f, 300.0f, 330.0f, 360.0f
            };
            static constexpr float saturationAnchors[] = {
                0.90f, 1.01f, 0.70f, 0.55f, 0.45f,
                0.40f, 0.50f, 0.85f, 0.90f
            };
            float requiredSaturation = saturationAnchors[0];
            for ( size_t anchor = 1; anchor < std::size( hueAnchors ); ++anchor ) {
                if ( hue <= hueAnchors[anchor] ) {
                    const float interval = hueAnchors[anchor] - hueAnchors[anchor - 1];
                    const float blend = (hue - hueAnchors[anchor - 1]) / interval;
                    requiredSaturation = std::lerp(
                        saturationAnchors[anchor - 1],
                        saturationAnchors[anchor], blend );
                    break;
                }
            }

            if ( hueSector != 1 && saturation >= requiredSaturation ) {
                static constexpr float palette[6][3] = {
                    { 255.0f,  96.0f,  32.0f }, // slightly orange red
                    { 237.0f, 211.0f, 165.0f }, // warm-white fallback
                    {  64.0f, 255.0f,  80.0f }, // green
                    {  48.0f, 220.0f, 255.0f }, // cyan
                    {  64.0f, 105.0f, 255.0f }, // blue
                    { 190.0f,  64.0f, 255.0f }  // violet
                };
                paletteRed = palette[hueSector][0];
                paletteGreen = palette[hueSector][1];
                paletteBlue = palette[hueSector][2];
                paletteIndex = static_cast<DWORD>(hueSector) + 2u;
            }
        }

        auto toByte = []( float channel ) -> DWORD {
            return static_cast<DWORD>(std::lround(channel));
        };
        const DWORD outRed = toByte( paletteRed );
        const DWORD outGreen = toByte( paletteGreen );
        const DWORD outBlue = toByte( paletteBlue );
        // INSTANCE_EMISSIVE_COLOR is R8G8B8A8 in memory. RGB carries the exact
        // prescribed color; alpha carries a stable palette ID in 32-byte steps.
        const DWORD paletteCode = paletteIndex * 32u;
        return (paletteCode << 24) | (outBlue << 16) | (outGreen << 8) | outRed;
    }

    DWORD MixOilLampEmissionColors( DWORD first, DWORD second ) {
        auto averageChannel = []( DWORD left, DWORD right ) -> DWORD {
            return (left + right + 1u) / 2u;
        };
        const DWORD red = averageChannel(
            (first >> 16) & 0xFFu, (second >> 16) & 0xFFu );
        const DWORD green = averageChannel(
            (first >> 8) & 0xFFu, (second >> 8) & 0xFFu );
        const DWORD blue = averageChannel(
            first & 0xFFu, second & 0xFFu );
        return (red << 16) | (green << 8) | blue;
    }

    float ClampMaterialScalar( float value, float fallback, float minValue, float maxValue ) {
        if ( !std::isfinite( value ) ) {
            return fallback;
        }
        if ( value < minValue ) {
            return minValue;
        }
        if ( value > maxValue ) {
            return maxValue;
        }
        return value;
    }

    void ApplyMaterialCompatibility( MaterialInfo::Buffer& buffer ) {
        MaterialInfo defaults;
        buffer.SpecularIntensity = ClampMaterialScalar( buffer.SpecularIntensity, defaults.buffer.SpecularIntensity, 0.0f, 1.0f );
        buffer.SpecularPower = ClampMaterialScalar( buffer.SpecularPower, defaults.buffer.SpecularPower, 1.0f, 256.0f );
        buffer.NormalmapStrength = ClampMaterialScalar( buffer.NormalmapStrength, defaults.buffer.NormalmapStrength, 0.0f, 3.0f );
        buffer.DisplacementFactor = ClampMaterialScalar( buffer.DisplacementFactor, defaults.buffer.DisplacementFactor, 0.0f, 1.0f );
        buffer.WetGroundSSRStrength = ClampMaterialScalar( buffer.WetGroundSSRStrength, defaults.buffer.WetGroundSSRStrength, 0.0f, 1.0f );
        buffer.Padding0 = 0.0f;
        buffer.Padding1 = 0.0f;
        buffer.Padding2 = (!std::isfinite( buffer.Padding2 ) || buffer.Padding2 <= 0.0f)
            ? 0.0f
            : std::clamp( buffer.Padding2, 0.0f, 2.0f );
        buffer.Color = float4( 1, 1, 1, 1 );
    }

    bool ReadVdfsBytes( const char* filePath, std::vector<char>& out ) {
        auto vdfsFile = zFILE_VDFS::Create( filePath );
        if ( !vdfsFile->Exists() || vdfsFile->Open( false ) != zERROR_NONE ) {
            return false;
        }

        const long size = vdfsFile->Size();
        if ( size <= 0 || size > 16 * 1024 * 1024 ) {
            vdfsFile->Close();
            return false;
        }

        out.resize( static_cast<size_t>(size) );
        const auto bytesRead = vdfsFile->Read( out.data(), size );
        vdfsFile->Close();
        if ( bytesRead < size ) {
            out.clear();
            return false;
        }
        return true;
    }


    bool LoadTextFile( const char* filePath, std::string& out ) {
        FILE* f = fopen( filePath, "rb" );
        if ( !f ) {
            return false;
        }

        fseek( f, 0, SEEK_END );
        const long size = ftell( f );
        fseek( f, 0, SEEK_SET );
        if ( size <= 0 || size > 16 * 1024 * 1024 ) {
            fclose( f );
            return false;
        }

        out.resize( static_cast<size_t>(size) );
        const size_t read = fread( out.data(), 1, static_cast<size_t>(size), f );
        fclose( f );
        if ( read != static_cast<size_t>(size) ) {
            out.clear();
            return false;
        }
        return true;
    }

    bool LoadVdfsTextFile( const char* filePath, std::string& out ) {
        std::vector<char> bytes;
        if ( !ReadVdfsBytes( filePath, bytes ) ) {
            return false;
        }
        out.assign( bytes.begin(), bytes.end() );
        return true;
    }

    bool ReadJsonFloat( const rapidjson::Value& value, const char* lowerName, const char* upperName, float& out ) {
        if ( value.HasMember( lowerName ) && value[lowerName].IsNumber() ) {
            out = value[lowerName].GetFloat();
            return true;
        }
        if ( value.HasMember( upperName ) && value[upperName].IsNumber() ) {
            out = value[upperName].GetFloat();
            return true;
        }
        return false;
    }

    bool ReadJsonMaterial( const rapidjson::Value& value, MaterialInfo::Buffer& out, float* outSmoothNormals = nullptr ) {
        if ( !value.IsObject() ) {
            return false;
        }

        MaterialInfo defaults;
        MaterialInfo::Buffer buffer = defaults.buffer;
        ReadJsonFloat( value, "specularIntensity", "SpecularIntensity", buffer.SpecularIntensity );
        ReadJsonFloat( value, "specularPower", "SpecularPower", buffer.SpecularPower );
        ReadJsonFloat( value, "normalmapStrength", "NormalmapStrength", buffer.NormalmapStrength );
        ReadJsonFloat( value, "displacementFactor", "DisplacementFactor", buffer.DisplacementFactor );
        ReadJsonFloat( value, "wetGroundSSRStrength", "WetGroundSSRStrength", buffer.WetGroundSSRStrength );

        auto readFootprintMember = [&]( const char* keyName ) {
            if ( !value.HasMember( keyName ) ) {
                return false;
            }
            const auto& member = value[keyName];
            if ( member.IsNumber() ) {
                const float v = member.GetFloat();
                buffer.Padding2 = (v <= 0.0f) ? 0.0f : std::clamp( v, 0.05f, 1.0f );
                return true;
            }
            if ( member.IsString() ) {
                const std::string s = ToLowerMaterialName( std::string( member.GetString(), member.GetStringLength() ) );
                if ( s == "snow" || s == "schnee" || s == "deep" || s == "mud" || s == "swamp" ) {
                    buffer.Padding2 = 1.0f;
                } else if ( s == "medium" || s == "sand" ) {
                    buffer.Padding2 = 0.70f;
                } else if ( s == "light" || s == "soil" || s == "earth" || s == "grass" ) {
                    buffer.Padding2 = 0.35f;
                } else if ( s == "none" || s == "hard" || s == "off" ) {
                    buffer.Padding2 = 0.0f;
                }
                return true;
            }
            return false;
        };
        if ( !readFootprintMember( "footprintDepth" )
            && !readFootprintMember( "FootprintDepth" )
            && !readFootprintMember( "footprintSurface" ) ) {
            readFootprintMember( "FootprintSurface" );
        }
        if ( outSmoothNormals ) {
            float smooth = 0.0f;
            if ( ReadJsonFloat( value, "smoothNormals", "SmoothNormals", smooth ) ) {
                *outSmoothNormals = std::clamp( smooth, 0.0f, 1.0f );
            }
        }

        const rapidjson::Value* colorValue = nullptr;
        if ( value.HasMember( "color" ) ) {
            colorValue = &value["color"];
        } else if ( value.HasMember( "Color" ) ) {
            colorValue = &value["Color"];
        }
        if ( colorValue && colorValue->IsArray() && colorValue->Size() >= 4 ) {
            if ( (*colorValue)[0].IsNumber() && (*colorValue)[1].IsNumber() && (*colorValue)[2].IsNumber() && (*colorValue)[3].IsNumber() ) {
                buffer.Color = float4( (*colorValue)[0].GetFloat(), (*colorValue)[1].GetFloat(), (*colorValue)[2].GetFloat(), (*colorValue)[3].GetFloat() );
            }
        }

        ApplyMaterialCompatibility( buffer );
        out = buffer;
        return true;
    }

    bool ParseMaterialsJson(
        const std::string& jsonText,
        gtl::flat_hash_map<std::string, MaterialInfo::Buffer>& database,
        gtl::flat_hash_map<std::string, float>* smoothNormalsDatabase = nullptr ) {
        rapidjson::Document doc;
        doc.Parse( jsonText.c_str(), jsonText.size() );
        if ( doc.HasParseError() || !doc.IsObject() ) {
            LogWarn() << "Failed to parse materials.json: " << rapidjson::GetParseError_En( doc.GetParseError() );
            return false;
        }

        if ( !doc.HasMember( "materials" ) || !doc["materials"].IsObject() ) {
            LogWarn() << "materials.json does not contain a materials object";
            return false;
        }

        const rapidjson::Value& materials = doc["materials"];
        uint32_t loaded = 0;
        for ( auto it = materials.MemberBegin(); it != materials.MemberEnd(); ++it ) {
            if ( !it->name.IsString() ) {
                continue;
            }
            MaterialInfo::Buffer buffer;
            float smoothNormals = 0.0f;
            if ( !ReadJsonMaterial( it->value, buffer, &smoothNormals ) ) {
                continue;
            }
            const std::string keyName = ToLowerMaterialName( std::string( it->name.GetString(), it->name.GetStringLength() ) );
            database[keyName] = buffer;
            if ( smoothNormalsDatabase && smoothNormals > 0.0f ) {
                (*smoothNormalsDatabase)[keyName] = smoothNormals;
            }
            ++loaded;
        }

        if ( loaded > 0 ) {
            LogInfo() << "Loaded " << loaded << " materials from materials.json";
        }
        return loaded > 0;
    }

    bool LoadMaterialsJsonDatabase(
        gtl::flat_hash_map<std::string, MaterialInfo::Buffer>& database,
        gtl::flat_hash_map<std::string, float>* smoothNormalsDatabase = nullptr ) {
        std::string jsonText;
        if ( LoadTextFile( MATERIALS_JSON_PATH, jsonText ) || LoadVdfsTextFile( MATERIALS_JSON_VDFS_PATH, jsonText ) ) {
            return ParseMaterialsJson( jsonText, database, smoothNormalsDatabase );
        }
        return false;
    }

    std::string ToUpperAscii( std::string text ) {
        for ( char& c : text ) {
            c = static_cast<char>(::toupper( static_cast<unsigned char>(c) ));
        }
        return text;
    }

    float ParseFootprintProfile( const rapidjson::Value& val ) {
        if ( val.IsNumber() ) {
            const int id = std::clamp( val.GetInt(), 0, 5 );
            return static_cast<float>(id);
        }
        if ( val.IsString() ) {
            const std::string p = ToLowerMaterialName( std::string( val.GetString(), val.GetStringLength() ) );
            if ( p == "boot" || p == "0" ) return 0.0f;
            if ( p == "heavy" || p == "giant" || p == "golem" || p == "1" ) return 1.0f;
            if ( p == "paw" || p == "2" ) return 2.0f;
            if ( p == "claw2" || p == "3" ) return 3.0f;
            if ( p == "claw3" || p == "4" ) return 4.0f;
            if ( p == "insect" || p == "arthropod" || p == "spider" || p == "5" ) return 5.0f;
            if ( p == "barefoot" || p == "bare" || p == "6" ) return 6.0f;
            if ( p == "hoof" || p == "cloven" || p == "7" ) return 7.0f;
            if ( p == "round" || p == "stomp" || p == "8" ) return 8.0f;
            if ( p == "bones" || p == "skeleton" || p == "9" ) return 9.0f;
        }
        return 0.0f;
    }

    void ReadFootprintRuleFields( const rapidjson::Value& obj, GothicAPI::FootprintCreatureRule& rule ) {
        if ( !obj.IsObject() ) {
            return;
        }
        if ( obj.HasMember( "enabled" ) && obj["enabled"].IsBool() ) {
            rule.PrintsEnabled = obj["enabled"].GetBool();
        }
        if ( obj.HasMember( "profile" ) ) {
            rule.Profile = ParseFootprintProfile( obj["profile"] );
        }
        auto readFloat = [&]( const char* key, float& out ) {
            if ( obj.HasMember( key ) && obj[key].IsNumber() ) {
                out = obj[key].GetFloat();
            }
        };
        readFloat( "scale", rule.Scale );
        readFloat( "lateralSpread", rule.Spread );
        readFloat( "strideSneak", rule.StepSneak );
        readFloat( "strideWalk", rule.StepWalk );
        readFloat( "strideSprint", rule.StepSprint );
        readFloat( "strengthScale", rule.StrengthScale );
        if ( obj.HasMember( "outwardAngleDeg" ) && obj["outwardAngleDeg"].IsNumber() ) {
            rule.OutwardAngle = obj["outwardAngleDeg"].GetFloat() * (XM_PI / 180.0f);
        }
        if ( obj.HasMember( "frontOutwardAngleDeg" ) && obj["frontOutwardAngleDeg"].IsNumber() ) {
            rule.FrontOutwardAngle = obj["frontOutwardAngleDeg"].GetFloat() * (XM_PI / 180.0f);
        }
        if ( obj.HasMember( "trackFrontLegs" ) && obj["trackFrontLegs"].IsBool() ) {
            rule.TrackFrontLegs = obj["trackFrontLegs"].GetBool();
        }
    }

    bool ParseFootstepsJson( const std::string& jsonText,
                             std::vector<GothicAPI::FootprintCreatureRule>& outRules,
                             std::vector<std::string>& outDisabled ) {
        rapidjson::Document doc;
        doc.Parse( jsonText.c_str(), jsonText.size() );
        if ( doc.HasParseError() || !doc.IsObject() ) {
            LogWarn() << "Failed to parse Footsteps.json: " << rapidjson::GetParseError_En( doc.GetParseError() );
            return false;
        }

        if ( doc.HasMember( "disabledKeywords" ) && doc["disabledKeywords"].IsArray() ) {
            for ( const auto& kw : doc["disabledKeywords"].GetArray() ) {
                if ( kw.IsString() && kw.GetStringLength() > 0 ) {
                    outDisabled.push_back( ToUpperAscii( std::string( kw.GetString(), kw.GetStringLength() ) ) );
                }
            }
        }

        if ( doc.HasMember( "creatures" ) && doc["creatures"].IsArray() ) {
            for ( const auto& entry : doc["creatures"].GetArray() ) {
                if ( !entry.IsObject() || !entry.HasMember( "keywords" ) || !entry["keywords"].IsArray() ) {
                    continue;
                }
                GothicAPI::FootprintCreatureRule rule;
                for ( const auto& kw : entry["keywords"].GetArray() ) {
                    if ( kw.IsString() && kw.GetStringLength() > 0 ) {
                        rule.Keywords.push_back( ToUpperAscii( std::string( kw.GetString(), kw.GetStringLength() ) ) );
                    }
                }
                if ( rule.Keywords.empty() ) {
                    continue;
                }
                ReadFootprintRuleFields( entry, rule );
                outRules.push_back( std::move( rule ) );
            }
        }

        if ( !outRules.empty() ) {
            LogInfo() << "Loaded " << outRules.size() << " creature rules from Footsteps.json";
            return true;
        }
        return false;
    }

    bool LoadFootstepsJsonDatabase( std::vector<GothicAPI::FootprintCreatureRule>& outRules,
                                    std::vector<std::string>& outDisabled ) {
        std::string jsonText;
        if ( LoadTextFile( FOOTSTEPS_JSON_PATH, jsonText ) || LoadVdfsTextFile( FOOTSTEPS_JSON_VDFS_PATH, jsonText ) ) {
            return ParseFootstepsJson( jsonText, outRules, outDisabled );
        }
        return false;
    }

}

/** Material editing is centralized in materials.json. Legacy per-texture material writes are ignored. */
void MaterialInfo::WriteToFile( const std::string& name ) {
    LogInfo() << "SaveMaterialInfo ignored for '" << name << "': edit system\\Remaster\\Materials.json instead.";
}
/** Loads this info from materials.json only. */
void MaterialInfo::LoadFromFile( const std::string_view name ) {
    if ( Engine::GAPI && !Engine::GAPI->MaterialDatabaseLoaded ) {
        Engine::GAPI->LoadMaterialDatabase();
    }
    if ( Engine::GAPI ) {
        const std::string keyName = ToLowerMaterialName( std::string( name ) );
        auto smoothIt = Engine::GAPI->MaterialSmoothNormalsDatabase.find( keyName );
        SmoothNormals = (smoothIt != Engine::GAPI->MaterialSmoothNormalsDatabase.end()) ? smoothIt->second : 0.0f;
        auto it = Engine::GAPI->MaterialDatabase.find( keyName );
        if ( it != Engine::GAPI->MaterialDatabase.end() ) {
            buffer = it->second;
            return;
        }
    }
    buffer.Padding2 = 0.0f;
}

void GothicAPI::LoadMaterialDatabase() {
    if ( MaterialDatabaseLoaded ) {
        return;
    }

    MaterialDatabaseLoaded = true;
    MaterialDatabase.clear();
    MaterialSmoothNormalsDatabase.clear();

    LoadMaterialsJsonDatabase( MaterialDatabase, &MaterialSmoothNormalsDatabase );
}

void GothicAPI::SaveMaterialDatabase() {
    LogInfo() << "SaveMaterialDatabase ignored: edit system\\Remaster\\Materials.json directly.";
}

void GothicAPI::LoadFootprintDatabase() {
    if ( FootprintDatabaseLoaded ) {
        return;
    }

    FootprintDatabaseLoaded = true;
    FootprintCreatureRules.clear();
    FootprintDisabledKeywords.clear();

    if ( !LoadFootstepsJsonDatabase( FootprintCreatureRules, FootprintDisabledKeywords ) ) {
        FootprintCreatureRules.clear();
        FootprintDisabledKeywords.clear();
    }
}
GothicAPI::GothicAPI() {
    OriginalGothicWndProc = 0;

    TextureTestBindMode = false;

    ZeroMemory( BoundTextures, sizeof( BoundTextures ) );

    CameraReplacementPtr = nullptr;
    WrappedWorldMesh = nullptr;
    CurrentCamera = nullptr;

    MainThreadID = GetCurrentThreadId();

    _canRain = false;
    _canClearVobsByVisual = false;

    SkeletalMeshVobs.reserve(300);
    AnimatedSkeletalVobs.reserve(300);
    PointlightAnimatedSkeletalVobs.reserve(300);
    PointlightAnimatedVobCasters.reserve(100);
    DynamicallyAddedVobs.reserve(100);
    WaterDisplacementWakes.reserve( 96 );
    WaterDisplacementActors.reserve( 64 );

}

GothicAPI::~GothicAPI() {
    AsyncVisualExtractor::CancelAndWaitAll();
    SAFE_DELETE( WrappedWorldMesh );
}

namespace
{
    constexpr uint32_t WORLD_SECTION_BVH_LEAF_SIZE = 8;

    struct WorldSectionBVHBuildPrimitive {
        WorldMeshSectionInfo* Section = nullptr;
        DirectX::BoundingBox Bounds = {};
        XMFLOAT3 Center = {};
    };

    bool IsValidSectionBounds( const zTBBox3D& box ) {
        return box.Min.x <= box.Max.x
            && box.Min.y <= box.Max.y
            && box.Min.z <= box.Max.z;
    }

    float GetAxisValue( const XMFLOAT3& value, int axis ) {
        switch ( axis ) {
        default:
        case 0: return value.x;
        case 1: return value.y;
        case 2: return value.z;
        }
    }

    DirectX::BoundingBox MergeBoundingBoxes( const DirectX::BoundingBox& a, const DirectX::BoundingBox& b ) {
        DirectX::BoundingBox merged;
        DirectX::BoundingBox::CreateMerged( merged, a, b );
        return merged;
    }

    OPT_DBG_NOINLINE float GetPrivateProfileFloatA(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName,
        const float nDefault,
        const std::string& lpFileName
    ) {
        const int float_str_max = 30;
        TCHAR nFloat[float_str_max];
        if ( auto count = ::GetPrivateProfileStringA( lpAppName, lpKeyName, nullptr, nFloat, float_str_max, lpFileName.c_str() ) ) {
            try {
                const std::string text( nFloat, count );
                size_t parsedCharacters = 0;
                const float value = std::stof( text, &parsedCharacters );
                // std::stof accepts a valid numeric prefix such as "1.0foo".
                // Only whitespace may follow the number in an INI value.
                if ( text.find_first_not_of( " \t\n\r\f\v", parsedCharacters ) != std::string::npos ) {
                    return nDefault;
                }
                // std::stof accepts textual NaN/Infinity. Treat those as
                // invalid INI values so later clamps cannot propagate a
                // non-finite value into renderer state.
                return std::isfinite( value ) ? value : nDefault;
            } catch ( const std::exception& ) {
                return nDefault;
            }
        }
        return nDefault;
    }

    // Helper function to trim leading/trailing whitespace
    std::string_view trim(std::string_view sv) {
        auto first = sv.find_first_not_of(" \t\n\r\f\v");
        if (std::string_view::npos == first) {
            return sv.substr(0, 0); // Return an empty view if all characters are whitespace
        }
        auto last = sv.find_last_not_of(" \t\n\r\f\v");
        return sv.substr(first, (last - first + 1));
    }

    template <typename T>
    OPT_DBG_NOINLINE bool parse_segment_from_chars( std::string_view sv, T* out ) {
        sv = trim( sv ); // Trim whitespace

        // Check if the type is supported by std::from_chars
        if constexpr ( !std::is_integral_v<T> && !std::is_floating_point_v<T> ) {
            // This static_assert will fire at compile time if you try to use
            // a type that from_chars doesn't support.
            static_assert(std::is_integral_v<T> || std::is_floating_point_v<T>,
                          "parse_segment_from_chars: Unsupported type T. Only integral and floating point types are supported.");
            // Need a runtime throw for compilers that might not hard-error on static_assert(false) in unreachable code
            throw std::runtime_error( "Internal error: Unsupported type T reached runtime parse logic." ); // Should not happen
        }

        if ( sv.empty() ) {
            // from_chars cannot parse empty strings
            return false;
        }

        T value;
        auto result = std::from_chars( sv.data(), sv.data() + sv.size(), value );
        if ( result.ec == std::errc()
            && result.ptr == sv.data() + sv.size()
            && out ) {
            *out = value;
            return true;
        }
        return false;
    }

    OPT_DBG_NOINLINE int GetPrivateProfileIntStrictA(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName,
        const int nDefault,
        const std::string& lpFileName ) {
        constexpr int bufferSize = 64;
        char buffer[bufferSize];
        const auto count = ::GetPrivateProfileStringA(
            lpAppName, lpKeyName, nullptr, buffer, bufferSize, lpFileName.c_str() );
        if ( count == 0 ) return nDefault;

        int value = 0;
        return parse_segment_from_chars( std::string_view( buffer, count ), &value )
            ? value
            : nDefault;
    }

    int TextureQualityOrDefault( int quality, int defaultQuality = 16384 ) {
        switch ( quality ) {
        case 128:
        case 256:
        case 512:
        case 1024:
        case 2048:
        case 16384:
            return quality;
        default:
            return defaultQuality;
        }
    }

    template <typename T>
    OPT_DBG_NOINLINE size_t parse_delimited_list_to_array( std::string_view input, T* output_array, size_t max_size, char delimiter = ',' ) {
        if ( !output_array || max_size == 0 ) {
            return 0; // Nothing to do
        }

        size_t count = 0;
        size_t start = 0;

        while ( start < input.size() ) {
            // Check if we have space BEFORE parsing
            if ( count >= max_size ) {
                // We found more segments than the array can hold
                return max_size + 1;
            }

            size_t end = input.find( delimiter, start );
            std::string_view segment;

            if ( end == std::string_view::npos ) {
                segment = input.substr( start );
                start = input.size(); // Process the rest and exit loop
            } else {
                segment = input.substr( start, end - start );
                start = end + 1;
            }

            std::string_view trimmed_segment = trim( segment );

            // Skip empty segments after trimming
            if ( trimmed_segment.empty() ) {
                continue;
            }

            if ( T value; parse_segment_from_chars( trimmed_segment, &value ) ) {
                output_array[count++] = value; // Store and increment count
            }
        }

        return count; // Return the number of elements successfully parsed and stored
    }

    template<typename T>
    OPT_DBG_NOINLINE void GetPrivateProfileArray(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName,
        T* values,
        const size_t count,
        const T* defaults,
        const std::string& lpFileName
    ) {
        const int buf_max = 512;
        TCHAR buffer[buf_max];
        const std::vector<T> defaultValues( defaults, defaults + count );

        // Get the full string value
        if ( auto len = ::GetPrivateProfileStringA( lpAppName, lpKeyName, nullptr, buffer, buf_max, lpFileName.c_str() ) ) {
            std::string_view str( buffer, len );

            // An array is one logical setting. Partial or malformed values
            // must not leave a mixture of user data and defaults behind.
            if ( parse_delimited_list_to_array( str, values, count ) != count ) {
                std::copy( defaultValues.begin(), defaultValues.end(), values );
            }
        } else {
            std::copy( defaultValues.begin(), defaultValues.end(), values );
        }
    }

    template<typename T>
    OPT_DBG_NOINLINE void GetPrivateProfileRGB(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName,
        T& values,
        const std::string& lpFileName
    ) {
        const int defaults[3] = {
            static_cast<int>(values.x * 255.0f),
            static_cast<int>(values.y * 255.0f),
            static_cast<int>(values.z * 255.0f),
        };
        int color[3] = {
            static_cast<int>(values.x * 255.0f),
            static_cast<int>(values.y * 255.0f),
            static_cast<int>(values.z * 255.0f),
        };
        GetPrivateProfileArray(lpAppName, lpKeyName, color, 3, defaults, lpFileName);
        if ( std::any_of( color, color + 3, []( int channel ) {
                return channel < 0 || channel > 255;
            } ) ) {
            std::copy( defaults, defaults + 3, color );
        }
        values.x = static_cast<float>(color[0]) / 255.0f;
        values.y = static_cast<float>(color[1]) / 255.0f;
        values.z = static_cast<float>(color[2]) / 255.0f;
    }

    template<typename T>
    OPT_DBG_NOINLINE void WritePrivateProfileArray(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName, 
        T* values,
        const size_t count,
        const std::string& lpFileName
    ) {
        std::stringstream ss;

        for (size_t i = 0; i < count; i++)
        {
            ss << values[i];
            if (i < count - 1) {
                ss << ",";
            }
        }
        WritePrivateProfileStringA(lpAppName, lpKeyName, ss.str().c_str(), lpFileName.c_str());
    }

    OPT_DBG_NOINLINE void WritePrivateProfileRGB(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName, 
        float3 values,
        const std::string& lpFileName
    ) {
        int color[3] = {
            static_cast<int>(values.x * 255.0f),
            static_cast<int>(values.y * 255.0f),
            static_cast<int>(values.z * 255.0f),
        };
        WritePrivateProfileArray(lpAppName, lpKeyName, color, 3, lpFileName.c_str());
    }

    OPT_DBG_NOINLINE bool GetPrivateProfileBoolA(
        const LPCSTR lpAppName,
        const LPCSTR lpKeyName,
        const bool nDefault,
        const std::string& lpFileName ) {
        const int value = GetPrivateProfileIntStrictA(
            lpAppName, lpKeyName, nDefault ? 1 : 0, lpFileName );
        if ( value == 0 ) return false;
        if ( value == 1 ) return true;
        return nDefault;
    }
    
    static std::string float_to_string(const float val, int precision = 6)
    {
        std::stringstream ss;
        ss << std::fixed << std::setprecision(precision) << val;
        return ss.str();
    }
}

void GothicAPI::ProcessVobAnimation( zCVob* vob, zTAnimationMode aniMode, VobInstanceInfo& vobInstance ) {
    if ( Engine::GAPI->GetRendererState().RendererSettings.AreWindEffectsEnabled() ) {
        vobInstance.windStrenth = std::max<float>( 0.1f, vob->GetVisualAniModeStrength() ) * vobAnimation_WindStrength;
    }
}

/** Called when the game starts */
void GothicAPI::OnGameStart() {
    // Get threadid of main thread here because DllMain can be called from different thread
    MainThreadID = GetCurrentThreadId();

    LoadMenuSettings( MENU_SETTINGS_FILE );

    LogInfo() << "Running with Commandline: " << zCOption::GetOptions()->GetCommandline();

    // Get forced resolution from commandline
    std::string res = zCOption::GetOptions()->ParameterValue( "ZRES" );
    if ( !res.empty() ) {
        std::string x = res.substr( 0, res.find_first_of( ',' ) );
        std::string y = res.substr( res.find_first_of( ',' ) + 1 );
        RendererState.RendererSettings.LoadedResolution.x = std::stoi( x );
        RendererState.RendererSettings.LoadedResolution.y = std::stoi( y );

        LogInfo() << "Forcing resolution via zRes-Commandline to: " << RendererState.RendererSettings.LoadedResolution.toString();
    }

#ifdef PUBLIC_RELEASE
#ifndef BUILD_GOTHIC_1_08k
    // See if the user correctly installed the normalmaps
    CheckNormalmapFilesOld();
#endif
#endif

    LoadedWorldInfo = std::make_unique<WorldInfo>();
    LoadedWorldInfo->HighestVertex = 2;
    LoadedWorldInfo->LowestVertex = 3;
    LoadedWorldInfo->MidPoint = XMFLOAT2( 4, 5 );

    // Get start directory
    char dir[MAX_PATH];
    GetCurrentDirectoryA( MAX_PATH, dir );
    StartDirectory = dir;

    InitializeCriticalSection( &ResourceCriticalSection );

    SkyRenderer = std::make_unique<GSky>();
    SkyRenderer->InitSky();

    Inventory = std::make_unique<GInventory>();

    UpdateMTResourceManager();

#if defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F)
    HookedFunctions::OriginalFunctions.InitAnimatedInventoryHooks();
#endif
    void RegisterBinkPlayerHooks();
    RegisterBinkPlayerHooks();
}

/** Called to update the multi thread resource manager state */
void GothicAPI::UpdateMTResourceManager() {
    // It can lead to dead-lock so it is force-disabled until it is investigated
    if ( zCResourceManager* rsm = zCResourceManager::GetResourceManager() ) {
        rsm->SetThreadingEnabled( false );
    }
}

/** Called to update the texture quality */
void GothicAPI::UpdateTextureMaxSize() {
    zCResourceManager::RefreshTexMaxSize(RendererState.RendererSettings.textureMaxSize);
    if ( zCResourceManager* rsm = zCResourceManager::GetResourceManager() ) {
        rsm->PurgeCaches( GothicMemoryLocations::zCClassDef::zCTexture );
    }
}

/** Called to update the world, before rendering */
void GothicAPI::OnWorldUpdate() {
    ZoneScopedN( "GothicAPI::OnWorldUpdate" );
#if BUILD_SPACER
    zCBspBase* rootBsp = oCGame::GetGame()->_zCSession_world->GetBspTree()->GetRootNode();
    BspInfo* root = &BspLeafVobLists[rootBsp];

    if ( !root->OriginalNode )
        Engine::GAPI->OnWorldLoaded();
#endif
#ifdef BUILD_SPACER_NET
    if ( RendererState.RendererSettings.RunInSpacerNet ) {
        zCBspBase* rootBsp = oCGame::GetGame()->_zCSession_world->GetBspTree()->GetRootNode();
        BspInfo* root = &BspLeafVobLists[rootBsp];

        if ( !root->OriginalNode )
            Engine::GAPI->OnWorldLoaded();
    }
#endif

    RendererState.RendererInfo.Reset();
    RendererState.RendererInfo.FPS = GetFramesPerSecond();
    RendererState.GraphicsState.FF_Time = GetTimeSeconds();

    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        RendererState.RendererInfo.FarPlane = camera->GetFarPlane();
        RendererState.RendererInfo.NearPlane = camera->GetNearPlane();

        //zCCamera::GetCamera()->Activate();
        SetViewTransform( camera->GetTransformDX( zCCamera::ETransformType::TT_VIEW ), false );
    }

    // Apply the hints for the sound system to fix voices in indoor locations being quiet
    // This was originally done in zCBspTree::Render
    oCGame* game = oCGame::GetGame();
    zCWorld* world = game ? game->_zCSession_world : nullptr;
    if ( !GMPModeActive ) {
        if ( IsCameraIndoor() ) {
            // Set mode to 2, which means we are indoors, but can see the outside
            if ( zCSoundSystem* sndSystem = zCSoundSystem::GetSoundSystem() )
                sndSystem->SetGlobalReverbPreset( 2, 0.6f );

            if ( world && world->GetSkyControllerOutdoor() )
                world->GetSkyControllerOutdoor()->SetCameraLocationHint( 1 );
        } else {
            // Set mode to 0, which is the default
            if ( zCSoundSystem* sndSystem = zCSoundSystem::GetSoundSystem() )
                sndSystem->SetGlobalReverbPreset( 0, 0.0f );

            if ( world && world->GetSkyControllerOutdoor() )
                world->GetSkyControllerOutdoor()->SetCameraLocationHint( 0 );
        }
    }

    // Do rain-effects
    zCSkyController_Outdoor* skyController;
    if ( world && LoadedWorldInfo && LoadedWorldInfo->BspTree
        && (skyController = world->GetSkyControllerOutdoor()) != nullptr && _canRain ) {
        bool outdoor = (LoadedWorldInfo->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR);
        if ( RendererState.RendererSettings.AtmosphericScattering && outdoor ) {
            float lastMasterTime = skyController->GetLastMasterTime();
            float masterTime = skyController->GetMasterTime();
            if ( (lastMasterTime - masterTime) > 0.95f && masterTime < 0.02f ) {
#ifndef BUILD_GOTHIC_1_08k
                float timeStartRain = std::min<float>( float( rand() ) / float( RAND_MAX ), 0.958f );
                float timeStopRain = std::min<float>( timeStartRain + 0.042f + ( float( rand() ) / float( RAND_MAX ) * 0.06f ), 1.0f );
#else
                float timeStartRain = std::min<float>( float( rand() ) / float( RAND_MAX ), 0.96f );
                float timeStopRain = std::min<float>( timeStartRain + 0.04f + ( float( rand() ) / float( RAND_MAX ) * 0.04f ), 1.0f );
#endif
                const bool winterMode = RendererState.RendererSettings.GetEffectiveWinterPrecipitation();
                int renderLightning = 0;
                if ( !winterMode && skyController->GetRainingCounter() > 3 && ( float( rand() ) / float( RAND_MAX ) ) > 0.6f )
                    renderLightning = 1;

                skyController->SetTimeStartRain( timeStartRain );
                skyController->SetTimeStopRain( timeStopRain );
                skyController->SetRenderLighting( renderLightning );
                if ( winterMode ) {
                    if ( skyController->GetWeatherType() == zTWeather::zTWEATHER_RAIN ) {
                        skyController->SetWeatherType( zTWeather::zTWEATHER_SNOW );
                        ForcedWinterSkyWeather = true;
                    }
                } else if ( skyController->GetWeatherType() == zTWeather::zTWEATHER_SNOW && SnowFXWeight <= 0.02f ) {
                    skyController->SetWeatherType( zTWeather::zTWEATHER_RAIN );
                    ForcedWinterSkyWeather = false;
                }
            }

            skyController->SetLastMasterTime( masterTime );
        }

        if ( RendererState.RendererSettings.GetEffectiveWinterPrecipitation() ) {
            if ( skyController->GetWeatherType() == zTWeather::zTWEATHER_RAIN ) {
                skyController->SetWeatherType( zTWeather::zTWEATHER_SNOW );
                ForcedWinterSkyWeather = true;
            }
        } else if ( ForcedWinterSkyWeather && skyController->GetWeatherType() == zTWeather::zTWEATHER_SNOW ) {
            skyController->SetWeatherType( zTWeather::zTWEATHER_RAIN );
            ForcedWinterSkyWeather = false;
        }

#ifdef OPT_MANAGE_SKY_EFFECTS_SUPPORTED // see zCSkyController
        int enableSkyEffect = !RendererState.RendererSettings.GetEffectiveRain() || !outdoor
            ? 0
            : 1;
        int skyEffects = zCSkyController::GetSkyEffectsEnabled();
        zCSkyController::SetSkyEffectsEnabled(enableSkyEffect);
        skyController->ProcessRainFX();
        zCSkyController::SetSkyEffectsEnabled(skyEffects);
#endif
    }

    UpdatePrecipitationState();

    if ( !_canRain ) {
        srand( time( nullptr ) );
        _canRain = true;
    }
}

/** Returns gothics fps-counter */
int GothicAPI::GetFramesPerSecond() {
    return ((vidGetFPSRate)GothicMemoryLocations::Functions::vidGetFPSRate)();
}

/** Returns wether the camera is indoor or not */
bool GothicAPI::IsCameraIndoor() {
    oCGame* ogame = oCGame::GetGame();
    if ( !ogame || !ogame->_zCSession_camVob || !ogame->_zCSession_camVob->GetGroundPoly() )
        return false;

    return ogame->_zCSession_camVob->GetGroundPoly()->GetLightmap() != nullptr;
}

/** Returns total time */
float GothicAPI::GetTotalTime() {
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->totalTimeFloat;

    return 0.0f;
}

/** Returns total time DWORD */
DWORD GothicAPI::GetTotalTimeDW() {
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->totalTime;

    return 0;
}

/** Returns global time */
float GothicAPI::GetTimeSeconds() {
#ifdef BUILD_GOTHIC_1_08k
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->totalTimeFloat / 1000.0f; // Gothic 1 has this in seconds
#else
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->totalTimeFloatSecs;
#endif

    return 0.0f;
}

/** Returns the current frame time */
float GothicAPI::GetFrameTimeSec() {
#ifdef BUILD_GOTHIC_1_08k
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->frameTimeFloat / 1000.0f;
#else
    if ( zCTimer* timer = zCTimer::GetTimer() )
        return timer->frameTimeFloatSecs;
#endif
    return -1.0f;
}

/** Disables the input from gothic */
void GothicAPI::SetEnableGothicInput( bool value ) {
    zCInput* input = zCInput::GetInput();

    if ( !input )
        return;

    static int disableCounter = 0;

    // Check if everything has disabled input
    if ( disableCounter > 0 && value ) {
        disableCounter--;

        if ( disableCounter < 0 )
            disableCounter = 0;

        if ( disableCounter > 0 )
            return; // Do nothing, we decremented the counter and it's still not 0
    }

    if ( oCGame::GetPlayer() ) oCGame::GetPlayer()->SetSleeping( value ? 0 : 1 );
    if ( oCGame::GetGame() && oCGame::GetGame()->_zCSession_camVob ) oCGame::GetGame()->_zCSession_camVob->SetSleeping( value ? 0 : 1 );

    if ( !value ) {
        if ( disableCounter++ > 0 )
            return;
    }

#ifndef BUILD_SPACER
#ifndef BUILD_SPACER_NET
    // zMouse, false
    input->SetDeviceEnabled( 2, value ? 1 : 0 );
    input->SetDeviceEnabled( 1, value ? 1 : 0 );

    // ClearKeyBuffer - when using GD3D11 settings some keys will remain as pressed unless we do this
    input->ClearKeyBuffer();

    // Sometimes without this cursor aren't visible(it is only here as precaution)
    if ( value ) {
        while ( ShowCursor( false ) >= 0 );
    } else {
        while ( ShowCursor( true ) < 0 );
    }

    IDirectInputDevice7A* dInputMouse = *reinterpret_cast<IDirectInputDevice7A**>(GothicMemoryLocations::GlobalObjects::DInput7DeviceMouse);
    IDirectInputDevice7A* dInputKeyboard = *reinterpret_cast<IDirectInputDevice7A**>(GothicMemoryLocations::GlobalObjects::DInput7DeviceKeyboard);
    if ( dInputMouse ) {
        if ( !value )
            dInputMouse->Unacquire();
        else
            dInputMouse->Acquire();
    }

    if ( dInputKeyboard ) {
        if ( !value )
            dInputKeyboard->Unacquire();
        else
            dInputKeyboard->Acquire();
    }
#endif
#endif

}



/** Called when the window got set */
void GothicAPI::OnSetWindow( HWND hWnd ) {
    if ( OriginalGothicWndProc || !hWnd || !Engine::GraphicsEngine || Engine::IsShuttingDown() )
        return; // Dont do that twice

    OutputWindow = hWnd;

    // Start here, create our engine
    Engine::GraphicsEngine->SetWindow( hWnd );

    OriginalGothicWndProc = GetWindowLongPtrA( hWnd, GWL_WNDPROC );
    SetWindowLongPtrA( hWnd, GWL_WNDPROC, reinterpret_cast<LONG>(GothicWndProc) );
}

/** Returns the GraphicsState */
GothicRendererState& GothicAPI::GetRendererState() { return RendererState; }


/** Resets the object, like at level load */
void GothicAPI::ResetWorld() {
    ResetVobs();
    ClearWorldSectionBVH();
    ClearWorldMeshClusterBVH();
    PortalCuller.Clear();
    WorldSections.clear();
    ShoreFieldData.reset();
    ShoreFieldBaked = false;

    SAFE_DELETE( WrappedWorldMesh );

    // Clear inventory too?
}

void GothicAPI::ReloadVobs() {
    ResetVobs();
    OnWorldLoaded();
}
void GothicAPI::ReloadPlayerVob() {
    auto player = static_cast<zCVob*>(oCGame::GetPlayer());
    if ( !player ) return;
    auto playerHomeworld = player->GetHomeWorld();
    if ( !playerHomeworld ) return;

    OnRemovedVob( player, playerHomeworld );
    OnAddVob( player, playerHomeworld );
}

void GothicAPI::ReleasePointlightShadowResources() {
    // Complete pointlight work before releasing its D3D handles.
    if ( Engine::RenderingThreadPool ) {
        Engine::RenderingThreadPool->clearAndFlush();
    }
    if ( Engine::WorkerThreadPool ) {
        Engine::WorkerThreadPool->clearAndFlush();
    }

    if ( auto* graphicsEngine = dynamic_cast<D3D11GraphicsEngine*>( Engine::GraphicsEngine ) ) {
        graphicsEngine->FrameShadowUpdateLights.clear();
        graphicsEngine->DebugPointlight = nullptr;
    }

    // The custom deleters refer to the active PFX depth-stencil pool.
    for ( auto& [vob, lightInfo] : VobLightMap ) {
        (void)vob;
        if ( lightInfo ) {
            lightInfo->LightShadowBuffers.reset();
        }
    }
    for ( auto& rendererLight : RendererPointLights ) {
        if ( rendererLight ) {
            rendererLight->LightShadowBuffers.reset();
        }
    }
}

void GothicAPI::ReleasePointlightResources() {
    WorldRenderCacheReady.store( false, std::memory_order_release );
    ReleasePointlightShadowResources();
    RendererPointLights.clear();
}

/** Resets only the vobs */
void GothicAPI::ResetVobs() {
    bool expected = false;
    if ( !ResettingVobs.compare_exchange_strong(
            expected, true, std::memory_order_acq_rel, std::memory_order_acquire ) ) {
        // World disposal may arrive through more than one Gothic path.
        return;
    }
    struct ResetGuard final {
        std::atomic_bool& flag;
        ~ResetGuard() { flag.store( false, std::memory_order_release ); }
    } resetGuard{ ResettingVobs };

    WaterDisplacementWakes.clear();
    UnderwaterBubbles.clear();
    WaterDisplacementActors.clear();
    WaterDisplacementUpdateSerial = 0;
    WaterDisplacementLastFrame = ~DWORD( 0 );

    CameraReplacementPtr = nullptr;
    CurrentCamera = nullptr;

    if ( LoadedWorldInfo ) {
        // Do not publish the world while its renderer data is being dismantled.
        LoadedWorldInfo->MainWorld = nullptr;
    }

    // Release pointlight shadow handles before destroying world-owned lights/VOBs.
    ReleasePointlightResources();

    // Invalidate world-owned VOB references before destroying the objects below.
    ++CityWindowConfigurationGeneration;
    

    // Drop deferred references to textures before destruction.
    EnterResourceCriticalSection();
    for ( auto& [res, texture] : FrameStagingTextures ) {
        if ( res.second ) {
            res.second->Release();
        }
        if ( texture ) {
            texture->Release();
        }
    }
    FrameStagingTextures.clear();
    FrameMipMapGenerations.clear();
    for ( MyDirectDrawSurface7* surface : FrameLoadedTextures ) {
        if ( surface ) {
            surface->Release();
        }
    }
    FrameLoadedTextures.clear();
    LeaveResourceCriticalSection();
    // Delete light vobs, those depend on world sections and load stuff in the background.
    // by deleting them first we block the thread until the destructor finished
    for ( auto const& it : VobLightMap ) {
        if ( Engine::GraphicsEngine ) {
            Engine::GraphicsEngine->OnVobRemovedFromWorld( it.first );
        }
        delete it.second;
    }
    VobLightMap.clear();
    
    // Clear sections
    for ( auto&& itx : GetWorldSections() ) {
        for ( auto&& ity : itx.second ) {
            ity.second.Vobs.clear();
        }
    }

    // Clear helper-lists
    for ( zCVob* vob : ParticleEffectVobs ) {
        DestroyParticleEffect( vob );
    }

    FrameThunderPolyStrips.clear();
    FlashVisuals.clear();
    ParticleEffectVobs.clear();
    RegisteredVobs.clear();
    BspLeafVobLists.clear();
    LeafLinearCache.Clear();
    DynamicallyAddedVobs.clear();
    DecalVobs.clear();
    VobsByVisual.clear();
    SkeletalVobMap.clear();

    // Delete static mesh visuals
    for ( auto const& it : StaticMeshVisuals ) {
        delete it.second;
    }
    StaticMeshVisuals.clear();

    // Cancel any in-flight async skeletal extractions before deleting SkeletalMeshVisuals/SkeletalMeshNpcs.
    AsyncVisualExtractor::CancelAndWaitAll();

    // Delete skeletal mesh visuals
    for ( auto const& it : SkeletalMeshVisuals ) {
        delete it.second;
    }
    for ( auto const& it : SkeletalMeshNpcs ) {
        delete it.second;
    }
    SkeletalMeshVisuals.clear();
    SkeletalMeshNpcs.clear();

    // Delete static mesh vobs
    for ( auto const& it : VobMap ) {
        delete it.second;
    }
    VobMap.clear();

    // Delete skeletal mesh vobs
    for ( auto it : SkeletalMeshVobs ) {
        delete it;
    }
    SkeletalMeshVobs.clear();
    AnimatedSkeletalVobs.clear();
    PointlightAnimatedSkeletalVobs.clear();
    PointlightAnimatedVobCasters.clear();
    ActorWeatherStates.clear();
    ActorWeatherUpdateSerial = 0;
    PrecipitationStateInitialized = false;
    SmoothedPrecipitationWeight = 0.0f;
    SnowWeatherBlend = 0.0f;
    LiquidRainFXWeight = 0.0f;
    SnowFXWeight = 0.0f;
    SceneWetness = 0.0f;
    PuddleAccumulation = 0.0f;
    SnowAccumulation = 0.0f;
    SnowMeltDelayElapsed = 0.0f;
    SnowThawingActive = false;
    ForcedWinterSkyWeather = false;
    DynamicCloudRecoveryFade = 1.0f;
    if ( Engine::GraphicsEngine ) {
        Engine::GraphicsEngine->OnWorldReset();
    }
}

/** Called when the game loaded a new level */
void GothicAPI::OnGeometryLoaded( zCBspTree* tree ) {
    if ( !tree || !LoadedWorldInfo ) {
        LogError() << "World geometry load skipped because required world data is unavailable.";
        return;
    }

    LogInfo() << "World loaded, getting Levelmesh now!";
    LogInfo() << " - Found " << tree->GetNumPolys() << " polygons";
    LogInfo() << "Extracting world";

    std::vector<zCPolygon*> polys;
    tree->GetLOD0Polygons( polys );
    GetLoadedWorldInfo()->BspTree = tree;

    ResetWorld();
    ResetMaterialInfo();

    if ( polys.empty() ) {
        LogError() << "World geometry contains no polygons; renderer world data was cleared safely.";
        return;
    }

    bool indoorLocation = (LoadedWorldInfo->BspTree->GetBspTreeMode() == zBSP_MODE_INDOOR);
    std::string worldStr = "system\\Remaster\\meshes\\WLD_" + LoadedWorldInfo->WorldName + ".obj";
    // Convert world to our own format
#ifdef BUILD_GOTHIC_2_6_fix
    WorldConverter::ConvertWorldMesh( &polys[0], polys.size(), &WorldSections, LoadedWorldInfo.get(), &WrappedWorldMesh, indoorLocation );
#else
    if ( Toolbox::FileExists( worldStr ) ) {
        WorldConverter::LoadWorldMeshFromFile( worldStr, &WorldSections, LoadedWorldInfo.get(), &WrappedWorldMesh );
        LoadedWorldInfo->CustomWorldLoaded = true;
    } else {
        WorldConverter::ConvertWorldMesh( &polys[0], polys.size(), &WorldSections, LoadedWorldInfo.get(), &WrappedWorldMesh, indoorLocation );
    }
#endif
    BuildWorldSectionBVH();
    BuildWorldMeshClusterBVH();
    GetShoreField();
    LogInfo() << "Done extracting world!";
}

/** Called when the game is about to load a new level */
void GothicAPI::OnLoadWorld( const std::string& levelName, int loadMode ) {
    // Keep renderer hooks on Gothic's path until the new world cache is ready.
    WorldRenderCacheReady.store( false, std::memory_order_release );
    if ( !LoadedWorldInfo ) {
        LogError() << "World load skipped because renderer world state is unavailable.";
        return;
    }

    MeshOptimizeCache::SetMemoryCache( true );

    // Clear every renderer-owned reference while the old Gothic world is
    // still valid. MainWorld is nulled by ResetVobs; waiting until DisposeVobs
    // would otherwise lose the identity needed to recognize the main world.
    ResetVobs();

    _canClearVobsByVisual = true;
    if ( (loadMode == zWLD_LOAD_GAME_STARTUP || loadMode == zWLD_LOAD_GAME_SAVED_STAT) ) {
        if ( !levelName.empty() ) {
            std::string name = levelName;
            const size_t last_slash_idx = name.find_last_of( "\\/" );
            if ( std::string::npos != last_slash_idx ) {
                name.erase( 0, last_slash_idx + 1 );
            }

            // Remove extension if present.
            const size_t period_idx = name.rfind( '.' );
            if ( std::string::npos != period_idx ) {
                name.erase( period_idx );
            }

            // Initial load
            LoadedWorldInfo->WorldName = name;
        }

        extern MeshManager* s_MeshManager;
        if ( s_MeshManager ) {
            s_MeshManager->DropCaches();
        }
    }

#ifndef PUBLIC_RELEASE
    // Disable input here, so you can tab out
    if ( loadMode == 2 ) {
        SetEnableGothicInput( false );
    }
#endif
}

/** Called when the game is done loading the world */
void GothicAPI::OnWorldLoaded() {
    oCGame* game = oCGame::GetGame();
    zCWorld* loadedWorld = game ? game->_zCSession_world : nullptr;
    if ( !LoadedWorldInfo || !loadedWorld || !loadedWorld->GetBspTree() ) {
        MeshOptimizeCache::SetMemoryCache( false );
        LogError() << "World finalization skipped because required world data is unavailable.";
        return;
    }

    D3D11GraphicsEngine* graphicsEngine = static_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( graphicsEngine && graphicsEngine->GetPfxRenderer() ) {
        graphicsEngine->GetPfxRenderer()->ResetHDRAdaptation();
        graphicsEngine->GetPfxRenderer()->ResetXeGTAOHistory();
    }
    if ( graphicsEngine && graphicsEngine->GetTemporalState() ) {
        graphicsEngine->GetTemporalState()->RequestHistoryReset();
    }

    _canRain = false;

    LogInfo() << "Collecting vobs...";

    static bool s_firstLoad = true;
    if ( s_firstLoad ) {
        // Print information about the mod here.
        // The menu view is not available at this point.
        PrintModInfo();
        s_firstLoad = false;
    }

    LoadedWorldInfo->BspTree = loadedWorld->GetBspTree();
    LoadedWorldInfo->MainWorld = loadedWorld;

    // Get all VOBs
    zCTree<zCVob>* vobTree = loadedWorld->GetGlobalVobTree();
    if ( vobTree ) {
        TraverseVobTree( vobTree );
    }

    // Build instancing cache for the static vobs for each section
    BuildStaticMeshInstancingCache();

    // Build vob info cache for the bsp-leafs
    BuildBspVobMapCache();

#ifdef BUILD_GOTHIC_1_08k
    if ( LoadedWorldInfo->CustomWorldLoaded ) {
        CreatezCPolygonsForSections();
        PutCustomPolygonsIntoBspTree();
    }
#endif

    LogInfo() << "Done!";

    LogInfo() << "Settings sky texture for " << LoadedWorldInfo->WorldName;

    // Hard code the original games sky textures here, since we can't modify the scripts to use the ikarus bindings without
    // installing more content like a .mod file
    if ( LoadedWorldInfo->WorldName == "OLDWORLD" || LoadedWorldInfo->WorldName == "WORLD" ) {
        GetSky()->SetSkyTexture( ESkyTexture::ST_OldWorld ); // Sky for gothic 2s oldworld
        RendererState.RendererSettings.SetupOldWorldSpecificValues();
    } else if ( LoadedWorldInfo->WorldName == "ADDONWORLD" ) {
        GetSky()->SetSkyTexture( ESkyTexture::ST_NewWorld ); // Sky for gothic 2s addonworld
        RendererState.RendererSettings.SetupAddonWorldSpecificValues();
    } else {
        GetSky()->SetSkyTexture( ESkyTexture::ST_NewWorld ); // Make newworld default
        RendererState.RendererSettings.SetupNewWorldSpecificValues();
    }

    // Load global F11 draw distances first, then optional world-specific environment overrides.
    LoadRendererGlobalSettings( RendererState.RendererSettings, MENU_SETTINGS_FILE );
    LoadRendererWorldSettings( RendererState.RendererSettings );
    // Finalize the derived profile label only after all settings sources have
    // been applied. World files currently affect atmosphere only, but keeping
    // this at the end prevents future world overrides from leaving stale UI state.
    SyncGraphicsPresetSelection( RendererState.RendererSettings );
    RendererState.RendererSettings.ApplySkyColorValues( GetSky()->GetDaySkyTexture() == ESkyTexture::ST_OldWorld );
    RendererState.RendererSettings.ApplyWorldNightFogBrightness( LoadedWorldInfo->WorldName == "OLDWORLD" || LoadedWorldInfo->WorldName == "WORLD" );

PrecipitationStateInitialized = false;
SmoothedPrecipitationWeight = 0.0f;
SnowWeatherBlend = 0.0f;
LiquidRainFXWeight = 0.0f;
SnowFXWeight = 0.0f;
SceneWetness = GetLiquidRainFXWeight();
PuddleAccumulation = 0.0f;
SnowAccumulation = 0.0f;
SnowMeltDelayElapsed = 0.0f;
SnowThawingActive = false;
DynamicCloudRecoveryFade = 1.0f;
++WorldLoadSerial;
FootprintActors.clear();
PendingFootprintStamps.clear();
FootprintUpdateSerial = 0;
FootprintLastFrame = ~DWORD( 0 );
FootprintResetPending = true;
ActorWeatherStates.clear();
ActorWeatherUpdateSerial = 0;
ForcedWinterSkyWeather = false;
++WeatherTimeJumpSerial;
if ( graphicsEngine ) {
    graphicsEngine->OnWorldReset();
}
s_puddleClockInitialized = false;
s_puddleWetnessReleasing = false;
s_puddleLastMasterTime = 0.0f;
s_puddleReleaseElapsedDays = 0.0f;
s_puddleReleaseStartWetness = 0.0f;
s_puddleReleaseStartAccumulation = 0.0f;
s_hasLastRainWindow = false;

#ifndef PUBLIC_RELEASE
    // Enable input again, disabled it when loading started
    SetEnableGothicInput( true );
#endif


    if ( graphicsEngine ) {
        graphicsEngine->SyncGothicResolutionState( true );
    }

    MeshOptimizeCache::SetMemoryCache( false );
    _canClearVobsByVisual = false;
}

void GothicAPI::LoadRendererWorldSettings( GothicRendererSettings& s )
{
    if ( !LoadedWorldInfo || LoadedWorldInfo->WorldName.empty() ) {
        return;
    }

    auto gameName = GetGameName();
    std::string zenFolder;
    if ( gameName == "Original" ) {
        zenFolder = "system\\Remaster\\ZENResources\\";
    } else {
        zenFolder = "system\\Remaster\\ZENResources\\" + gameName + "\\";
    }
    if ( !Toolbox::FolderExists( zenFolder ) ) {
        LogInfo() << "Custom ZEN-Resources. Directory not found: " << zenFolder;
        return;
    }

    auto const ini = zenFolder + LoadedWorldInfo->WorldName + ".INI";

    LoadRendererWorldSettings(s, ini.c_str());
}

void GothicAPI::LoadRendererWorldSettings( GothicRendererSettings& s, const char* iniFile ) {
    if ( !Toolbox::FileExists( iniFile ) ) {
        return;
    }
    
    if ( !LoadedWorldInfo || LoadedWorldInfo->WorldName.empty() ) {
        return;
    }

    const std::string ini = iniFile;
    if ( !Toolbox::FileExists( ini ) ) {
        return;
    }

    s.FogHeight = GetPrivateProfileFloatA( "Fog", "Height", s.FogHeight, ini );
    s.FogHeightFalloff = GetPrivateProfileFloatA( "Fog", "HeightFalloff", s.FogHeightFalloff, ini );
    s.FogGlobalDensity = GetPrivateProfileFloatA( "Fog", "GlobalDensity", s.FogGlobalDensity, ini );

    s.SunLightColor = float3::FromColor(
        GetPrivateProfileIntStrictA( "Atmosphere", "SunLightColorR", static_cast<int>(s.SunLightColor.x * 255.0f), ini ),
        GetPrivateProfileIntStrictA( "Atmosphere", "SunLightColorG", static_cast<int>(s.SunLightColor.y * 255.0f), ini ),
        GetPrivateProfileIntStrictA( "Atmosphere", "SunLightColorB", static_cast<int>(s.SunLightColor.z * 255.0f), ini )
    );

    GetPrivateProfileRGB("Atmosphere", "SunLightColor", s.SunLightColor, ini);

    s.FogColorMod = float3::FromColor(
        GetPrivateProfileIntStrictA( "Atmosphere", "FogColorModR", static_cast<int>(s.FogColorMod.x * 255.0f), ini ),
        GetPrivateProfileIntStrictA( "Atmosphere", "FogColorModG", static_cast<int>(s.FogColorMod.y * 255.0f), ini ),
        GetPrivateProfileIntStrictA( "Atmosphere", "FogColorModB", static_cast<int>(s.FogColorMod.z * 255.0f), ini )
    );

    GetPrivateProfileRGB("Atmosphere", "FogColorMod", s.FogColorMod, ini);

    s.RainRadiusRange = GetPrivateProfileFloatA( "Rain", "RadiusRange", s.RainRadiusRange, ini );
    s.RainHeightRange = GetPrivateProfileFloatA( "Rain", "HeightRange", s.RainHeightRange, ini );
    s.RainNumParticles = GetPrivateProfileIntStrictA( "Rain", "NumParticles", s.RainNumParticles, ini );
    GetPrivateProfileArray( "Rain", "GlobalVelocity", &s.RainGlobalVelocity.x, 3, &s.RainGlobalVelocity.x, ini );
    s.RainSceneWettness = GetPrivateProfileFloatA( "Rain", "SceneWettness", s.RainSceneWettness, ini );
    s.RainSunLightStrength = GetPrivateProfileFloatA( "Rain", "SunLightStrength", s.RainSunLightStrength, ini );
    GetPrivateProfileRGB( "Rain", "FogColor", s.RainFogColor, ini );
    s.RainFogDensity = GetPrivateProfileFloatA( "Rain", "FogDensity", s.RainFogDensity, ini );
    if ( s.RainFogDensity > 0.00049f && s.RainFogDensity < 0.00051f ) {
        s.RainFogDensity = 0.00078f;
    }

    s.ReplaceSunDirection = GetPrivateProfileBoolA( "Atmosphere", "ReplaceSunDirection", s.ReplaceSunDirection, ini );

    AtmosphereSettings& aS = GetSky()->GetAtmosphereSettings();

    aS.LightDirection = XMFLOAT3(
        GetPrivateProfileFloatA( "Atmosphere", "LightDirectionX", aS.LightDirection.x, ini ),
        GetPrivateProfileFloatA( "Atmosphere", "LightDirectionY", aS.LightDirection.y, ini ),
        GetPrivateProfileFloatA( "Atmosphere", "LightDirectionZ", aS.LightDirection.z, ini )
    );

    GetPrivateProfileArray("Atmosphere", "LightDirection", &aS.LightDirection.x, 3, &aS.LightDirection.x, ini);
}

void GothicAPI::LoadRendererGlobalSettings( GothicRendererSettings& s, const char* iniFile ) {
    GothicRendererSettings defaultRendererSettings{};
    defaultRendererSettings.SetDefault();
    const GothicRendererSettings& ds = defaultRendererSettings;

    if ( !Toolbox::FileExists( iniFile ) ) {
        // Settings.ini may not exist on a first launch. The actual F11
        // values still determine the profile shown in the menu.
        s.GraphicsPreset = ds.GraphicsPreset;
        s.OutdoorSmallVobDrawRadius = ds.OutdoorSmallVobDrawRadius;
        s.SectionDrawRadius = ds.SectionDrawRadius;
        s.GrassDetailsLevel = ds.GrassDetailsLevel;
        SyncGraphicsPresetSelection( s );
        SaveRendererGlobalSettings( s, iniFile );
        return;
    }

    const std::string ini = iniFile;
    const int storedGraphicsPreset = GetPrivateProfileIntStrictA(
        "General", "GraphicsPreset", static_cast<int>(ds.GraphicsPreset), ini );
    s.GraphicsPreset = GothicRendererSettings::GraphicsPresetOrDefault( storedGraphicsPreset );
    s.OutdoorSmallVobDrawRadius = ds.OutdoorSmallVobDrawRadius;
    s.SectionDrawRadius = ds.SectionDrawRadius;

    if ( !GMPModeActive ) {
        s.OutdoorSmallVobDrawRadius = std::clamp(
            GetPrivateProfileFloatA( "General", "ObjectDrawDistance", ds.OutdoorSmallVobDrawRadius, ini ),
            2500.0f, 25000.0f );
        s.SectionDrawRadius = static_cast<decltype(s.SectionDrawRadius)>( std::clamp<int>(
            GetPrivateProfileIntStrictA( "General", "WorldDrawDistance", ds.SectionDrawRadius, ini ),
            1, 10 ) );
    }

    const int presetGrassDetails =
        s.GraphicsPreset == GothicRendererSettings::GRAPHICS_LOW ? 2 : 4;
    const int storedGrassDetails = GetPrivateProfileIntStrictA(
        "General", "GrassDetails", presetGrassDetails, ini );
    s.GrassDetailsLevel = storedGrassDetails >= 0 && storedGrassDetails <= 4
        ? storedGrassDetails
        : presetGrassDetails;

    // GraphicsPreset is derived metadata. Reconcile it with all individual
    // F11 values after loading the complete settings set.
    SyncGraphicsPresetSelection( s );
    SaveRendererGlobalSettings( s, iniFile );
}

void GothicAPI::SaveRendererGlobalSettings( const GothicRendererSettings& s, const char* iniFile ) {
    const std::string ini = iniFile;

    const auto storedGraphicsPreset = GothicRendererSettings::GraphicsPresetOrDefault(
        static_cast<int>(s.GraphicsPreset) );
    WritePrivateProfileStringA( "General", "GraphicsPreset", std::to_string( static_cast<int>(storedGraphicsPreset) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "WorldDrawDistance", std::to_string( s.SectionDrawRadius ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "ObjectDrawDistance", float_to_string( s.OutdoorSmallVobDrawRadius, 6 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "GrassDetails", std::to_string( s.GrassDetailsLevel ).c_str(), ini.c_str() );
}
/** Goes through the given zCTree and registers all found vobs */
void GothicAPI::TraverseVobTree( zCTree<zCVob>* tree ) {
    if ( !tree ) {
        return;
    }

    // Iterate through the nodes
    if ( tree->FirstChild != nullptr ) {
        TraverseVobTree( tree->FirstChild );
    }

    if ( tree->Next != nullptr ) {
        TraverseVobTree( tree->Next );
    }

    // Add the vob if it exists and has a visual
    if ( tree->Data ) {
        oCGame* game = oCGame::GetGame();
        if ( tree->Data->GetVisual() && game && game->_zCSession_world )
            OnAddVob( tree->Data, game->_zCSession_world );
    }
}

void GothicAPI::TraverseVobTree( zCTree<zCVob>* tree, std::function<void( zCVob* )> handler ) {
    if ( tree->FirstChild != nullptr ) {
        TraverseVobTree( tree->FirstChild, handler );
    }

    if ( tree->Next != nullptr ) {
        TraverseVobTree( tree->Next, handler );
    }

    if ( tree->Data ) {
        handler( tree->Data );
    }
}

/** Returns in which directory we started in */
const std::string& GothicAPI::GetStartDirectory() {
    return StartDirectory;
}

/** Builds the static mesh instancing cache */
void GothicAPI::BuildStaticMeshInstancingCache() {
    for ( auto const& it : StaticMeshVisuals ) {
        it.second->StartNewFrame();
    }
}

/** Returns if a player is NOT in a dialog with a npc */
int GothicAPI::DialogFinished() {
#ifdef BUILD_SPACER
    return 1;
#else
    static GetInformationManagerProc GetInformationManager = reinterpret_cast<GetInformationManagerProc>(GothicMemoryLocations::oCInformationManager::GetInformationManager);
    return *reinterpret_cast<int*>(GetInformationManager() + GothicMemoryLocations::oCInformationManager::IsDoneOffset);
#endif
}

static bool GetShouldRenderAsMorphMesh(SkeletalVobInfo* vi, zCModel* model) {
    auto& nodeAttachments = vi->NodeAttachments;
    auto nodeList = model->GetNodeList();
    auto numTransforms = static_cast<unsigned int>(nodeList->NumInArray);

    for ( unsigned int i = 0; i < numTransforms; ++i ) {
        // Check for new visual
        zCModelNodeInst* node = nodeList->Array[i];

        if ( !node->NodeVisual )
            continue; // Happens when you pull your sword for example

        // Check if this is loaded
        auto nodeAttachment = nodeAttachments.find( i );
        if ( node->NodeVisual && nodeAttachment == nodeAttachments.end() ) {
            // It's not, will be fixed in next frame.
            continue;
        }

        // Check for changed visual
        if ( nodeAttachments[i].size() && node->NodeVisual != nodeAttachments[i][0]->Visual ) {
            // will be fixed in next frame.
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

        if ( nodeAttachment != nodeAttachments.end() ) {
            // Go through all attachments this node has
            for ( MeshVisualInfo* mvi : nodeAttachment->second ) {
                if ( !mvi->Visual ) {
                    continue;
                }

                bool isMMS = strcmp( mvi->Visual->GetFileExtension( 0 ), ".MMS" ) == 0;
                if ( isMMS ) {
                    return true;
                }
            }
        }
    }
    return false;
}

/** Draws the world-mesh */
void GothicAPI::DrawWorldMeshNaive() {
    ZoneScopedN( "GothicAPI::DrawWorldMeshNaive" );
    FrameHasWaterfallParticles = false;
    if ( !zCCamera::GetCamera() || !oCGame::GetGame() )
        return;



    FrameParticleInfo.clear();
    FrameParticles.clear();
    FrameMeshInstances.clear();

    {
        ZoneScopedN( "World Mesh" );
        auto _1 = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "World Mesh" ) );
        Engine::GraphicsEngine->DrawWorldMesh();
    }

    const auto cameraPosXm = GetCameraPositionXM();

    if ( RendererState.RendererSettings.DrawSkeletalMeshes ) {
        ZoneScopedN( "Animated Skeletal Meshes" );
        auto _1 = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Animated Skeletal Meshes" ) );

        // Set up frustum for the camera
        RendererState.RasterizerState.SetDefault();
        RendererState.RasterizerState.SetDirty();
        zCCamera::GetCamera()->Activate();

        auto drawRadius = RendererState.RendererSettings.SkeletalMeshDrawRadius;
        D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

        static std::vector<SkeletalVobInfo*> drawAsMorphMesh;
        static std::vector<SkeletalVobInfo*> drawRegular;
        drawAsMorphMesh.reserve(50);
        drawRegular.reserve(200);

        for ( const auto& vobInfo : AnimatedSkeletalVobs ) {
            // Don't render if sleeping and has skeletal meshes available
            if ( !vobInfo->VisualInfo ) continue;

            float dist;
            XMStoreFloat( &dist, XMVector3Length( vobInfo->Vob->GetPositionWorldXM() - cameraPosXm ) );
            if ( dist > drawRadius )
                continue; // Skip out of range

            zCCamera::GetCamera()->SetTransform( zCCamera::ETransformType::TT_WORLD, *vobInfo->Vob->GetWorldMatrixPtr() );

            //Engine::GraphicsEngine->GetLineRenderer()->AddAABBMinMax(bb.Min, bb.Max, XMFLOAT4(1, 1, 1, 1));

            int clipFlags = EGothicCullFlags::CullSidesNear; // No far clip
            if ( GetCameraBBox3DInFrustum( vobInfo->Vob, clipFlags, true ) == ZTCAM_CLIPTYPE_OUT )
                continue;

            // Indoor?
            vobInfo->IndoorVob = vobInfo->Vob->IsIndoorVob();

            zCModel* model = static_cast<zCModel*>(vobInfo->Vob->GetVisual());
            if ( !model )
                continue; // Gothic fortunately sets this to 0 when it throws the model out of the cache

            if ( vobInfo->Vob->GetVobType() == zVOB_TYPE_NSC ) {
                g->RegisterFrameVisibleNpcVob( vobInfo );
            }

            // Gothic blends animation only below roughly 2000 units.
            model->SetDistanceToCamera( dist );

            // Schedule for drawing in later stage if this vob is ghost
            if ( vobInfo->Vob->GetVisualAlpha() ) {
                TransparencyVobs.emplace_back( dist, vobInfo->Vob->GetVobTransparency(), vobInfo, nullptr );
                std::push_heap( TransparencyVobs.begin(), TransparencyVobs.end(), CompareGhostDistance );
                continue;
            }

            if (dist < 1000 && GetShouldRenderAsMorphMesh(vobInfo, model ) ) {
                drawAsMorphMesh.push_back( vobInfo );
            } else {
                drawRegular.push_back( vobInfo );
            }

            if( RendererState.RendererSettings.ShowSkeletalVertexNormals )
                VNSkeletalVobs.emplace_back( vobInfo );
        }

        if (!drawAsMorphMesh.empty()) {
            auto _ = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Draw Skeletal Morph Meshes" ) ); 
            // force drawing as morph Mesh for those, by setting distance very close.
            g->DrawSkeletalMeshVobs( drawAsMorphMesh, 500, true, true );
            drawAsMorphMesh.clear();
        }
        if (!drawRegular.empty()) {
            auto _ = Engine::GraphicsEngine->RecordGraphicsEvent( GE_NAME( "Draw Skeletal Meshes" ) );
            g->DrawSkeletalMeshVobs( drawRegular, FLT_MAX, true, true );
            drawRegular.clear();
        }
    }

    // Draw vobs in view
    Engine::GraphicsEngine->DrawVOBs();

    ResetWorldTransform();
}

/** Draws particles, in a simple way */
void GothicAPI::DrawParticlesSimple(
    RenderToTextureBuffer* bufferParticleColor,
    RenderToTextureBuffer* bufferParticleDistortion,
    RenderToTextureBuffer* bufferParticleReactiveMask,
    RenderToTextureBuffer* bufferWaterfallColor) {
    ZoneScopedN( "GothicAPI::DrawParticlesSimple" );
    ParticleFrameData data;

    if ( RendererState.RendererSettings.DrawParticleEffects ) {
        std::vector<zCVob*> renderedParticleFXs;
        GetVisibleParticleEffectsList( renderedParticleFXs );

        // now it is save to render
        for ( auto const& it : renderedParticleFXs ) {
            const zCVisual* vis = it->GetVisual();
            if ( vis ) {
                DrawParticleFX( it, reinterpret_cast<zCParticleFX*>(const_cast<zCVisual*>(vis)), data );
            }
        }

        FrameHasWaterfallParticles = false;
        for ( const auto& particleBatch : FrameParticles ) {
            const auto infoIt = FrameParticleInfo.find( particleBatch.first );
            if ( infoIt != FrameParticleInfo.end()
                && infoIt->second.IsWaterfall
                && !particleBatch.second.empty() ) {
                FrameHasWaterfallParticles = true;
                break;
            }
        }

        Engine::GraphicsEngine->DrawFrameParticleMeshes( ParticleEffectProgMeshes );
        Engine::GraphicsEngine->DrawFrameParticles( FrameParticles, FrameParticleInfo,
            bufferParticleColor, bufferParticleDistortion, bufferParticleReactiveMask,
            bufferWaterfallColor );
    } else {
        FrameHasWaterfallParticles = false;
    }
}

// Converts poly strip visuals to render ready geometry
void GothicAPI::CapturePolyStripPoly( zCPolygon* poly ) {
    if ( !poly ) {
        return;
    }

    zCMaterial* mat = poly->GetMaterial();
    if ( !mat ) {
        return;
    }

    zCTexture* tx = mat->GetAniTexture();
    if ( !tx ) {
        tx = mat->GetTextureSingle();
    }
    if ( !tx ) {
        return;
    }

    const int numVerts = poly->GetNumPolyVertices();
    if ( numVerts < 3 ) {
        return;
    }

    zCVertex** verts = poly->getVertices();
    zCVertFeature** feats = poly->getFeatures();
    if ( !verts || !feats ) {
        return;
    }

    static std::vector<ExVertexStruct> polyFan;
    polyFan.resize( numVerts );
    for ( int n = 0; n < numVerts; ++n ) {
        if ( !verts[n] || !feats[n] ) {
            return;
        }
        ExVertexStruct& vert = polyFan[n];
        vert.Position = verts[n]->Position;
        vert.TexCoord = feats[n]->texCoord;
        vert.Normal = feats[n]->normal;
        vert.Color = feats[n]->lightStatic;
    }

    auto& stripInfo = PolyStripInfos[tx];
    stripInfo.vertices.reserve( stripInfo.vertices.size() + (numVerts - 2) * 3 );
    WorldConverter::TriangleFanToList( polyFan.data(), numVerts, &stripInfo.vertices );
    stripInfo.material = mat;
    stripInfo.alphaScale = ActivePolyStripAlphaScale;
    stripInfo.rgbScale = ActivePolyStripRgbScale;
}

void GothicAPI::CalcPolyStripMeshes() {
    ZoneScopedN( "GothicAPI::CalcPolyStripMeshes" );
    PolyStripInfos.clear();

    struct ScopedPolyStripCapture {
        bool& Flag;
        float& AlphaScale;
        float& RgbScale;
        ScopedPolyStripCapture( bool& flag, float& alphaScale, float& rgbScale )
            : Flag( flag ), AlphaScale( alphaScale ), RgbScale( rgbScale ) {
            Flag = true;
            AlphaScale = 1.0f;
            RgbScale = 1.0f;
        }
        ~ScopedPolyStripCapture() {
            Flag = false;
            AlphaScale = 1.0f;
            RgbScale = 1.0f;
        }
    } captureGuard( CapturingPolyStripPolys, ActivePolyStripAlphaScale, ActivePolyStripRgbScale );

    for ( const auto& pStrip : PolyStripVisuals ) {
        if ( !pStrip ) {
            continue;
        }

        // Attenuate weapon swing trails cleanly without affecting PFX or lightning PolyStrips.
        const bool isWeaponTrail = WeaponPolyStripVisuals.count( pStrip ) > 0;
        ActivePolyStripAlphaScale = isWeaponTrail ? 0.12f : 1.0f;
        ActivePolyStripRgbScale = isWeaponTrail ? 0.55f : 1.0f;

        // Gothic's zCPolyStrip::Render computes per-segment geometry, UVs, and vertex colors
        // and submits each segment to zCRnd_D3D::DrawPoly, which we capture directly in the hook.
        pStrip->Render( pStrip );
    }
};

void GothicAPI::CalcFlashMeshes() {
    ZoneScopedN( "GothicAPI::CalcFlashMeshes" );
    if ( !RendererState.RendererSettings.DrawParticleEffects || (FlashVisuals.empty() && FrameThunderPolyStrips.empty()) ) {
        return;
    }
    
    auto vVfxRangeSq = XMVectorReplicate(RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius() * RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius());

    FXMVECTOR camPos = GetCameraPositionXM();
    static std::vector<zCPolyStrip*> polyStrips; polyStrips.clear();
    for ( auto it = FlashVisuals.begin(); it != FlashVisuals.end();) {
        zCFlash* flash = it->first;
        if ( XMVector3Greater(XMVector3LengthSq( flash->GetStartPositionWorld() - camPos ), vVfxRangeSq) &&
            XMVector3Greater(XMVector3LengthSq( flash->GetEndPositionWorld() - camPos ), vVfxRangeSq) )
            continue;

        if ( flash->RenderFlash( polyStrips ) ) {
            zCVob* connectedVob = it->second;
            it = FlashVisuals.erase( it );
            if ( connectedVob ) {
                connectedVob->GetHomeWorld()->RemoveVob( connectedVob );
            }
            continue;
        }
        ++it;
    }

    if ( !FrameThunderPolyStrips.empty() ) {
        polyStrips.insert( polyStrips.end(), FrameThunderPolyStrips.begin(), FrameThunderPolyStrips.end() );
        FrameThunderPolyStrips.clear();
    }

    struct ScopedPolyStripCapture {
        bool& Flag;
        ScopedPolyStripCapture( bool& flag ) : Flag( flag ) { Flag = true; }
        ~ScopedPolyStripCapture() { Flag = false; }
    } captureGuard( CapturingPolyStripPolys );

    for ( const auto& pStrip : polyStrips ) {
        if ( !pStrip ) {
            continue;
        }
        pStrip->Render( pStrip );
    }
}

/** Returns a list of visible particle-effects */
void GothicAPI::GetVisibleParticleEffectsList( std::vector<zCVob*>& pfxList ) {
    ZoneScopedN( "GothicAPI::GetVisibleParticleEffectsList" );
    if ( RendererState.RendererSettings.DrawParticleEffects ) {
        FXMVECTOR camPos = GetCameraPositionXM();

        oCGame* game = oCGame::GetGame();
        auto sceneCam = game ? reinterpret_cast<zCCamera*>(game->_zCSession_camera) : nullptr;
        if ( !sceneCam ) {
            // No camera??
            return;
        }

        const float visualFxRange = RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius();
        const XMVECTOR vVfxRangeSq = XMVectorReplicate( visualFxRange * visualFxRange );

        for ( auto const& it : ParticleEffectVobs ) {
            const bool keepGroundFogVisible = IsGroundFogParticleVob( it );
            const bool keepLargeAreaParticleVisible = IsLargeAreaParticleVob( it );
            const bool keepLargeArea = keepLargeAreaParticleVisible || keepGroundFogVisible;
            if ( !keepLargeArea ) {
                if ( XMVector3Greater( XMVector3LengthSq( it->GetPositionWorldXM() - camPos ), vVfxRangeSq ) ) {
                    continue;
                }
            } else {
                // For large-area effects (snow, leaves, groundfog), measure distance to the bounding box volume
                // so the complete falling/fog volume reaching the player remains active. If the BBox is still
                // unexpanded (< 1 m) before initial particle spawn, allow up to 250 m so the emitter can seed.
                const zTBBox3D bbox = it->GetBBox();
                const float maxDim = (std::max)({
                    std::abs( bbox.Max.x - bbox.Min.x ),
                    std::abs( bbox.Max.y - bbox.Min.y ),
                    std::abs( bbox.Max.z - bbox.Min.z ) });
                const float effectiveRange = (maxDim < 100.0f) ? (std::max)( visualFxRange, 25000.0f ) : visualFxRange;
                XMFLOAT3 camPosF;
                XMStoreFloat3( &camPosF, camPos );

                float distSqToBBox = 0.0f;
                if ( camPosF.x < bbox.Min.x ) {
                    const float d = bbox.Min.x - camPosF.x;
                    distSqToBBox += d * d;
                } else if ( camPosF.x > bbox.Max.x ) {
                    const float d = camPosF.x - bbox.Max.x;
                    distSqToBBox += d * d;
                }

                if ( camPosF.y < bbox.Min.y ) {
                    const float d = bbox.Min.y - camPosF.y;
                    distSqToBBox += d * d;
                } else if ( camPosF.y > bbox.Max.y ) {
                    const float d = camPosF.y - bbox.Max.y;
                    distSqToBBox += d * d;
                }

                if ( camPosF.z < bbox.Min.z ) {
                    const float d = bbox.Min.z - camPosF.z;
                    distSqToBBox += d * d;
                } else if ( camPosF.z > bbox.Max.z ) {
                    const float d = camPosF.z - bbox.Max.z;
                    distSqToBBox += d * d;
                }

                if ( distSqToBBox > effectiveRange * effectiveRange ) {
                    continue;
                }
            }

            INT clipFlags = EGothicCullFlags::CullSides;
            if ( sceneCam->BBox3DInFrustum( it->GetBBox(), clipFlags ) == ZTCAM_CLIPTYPE_OUT
                && !keepLargeArea ) {
                if ( auto vis = it->GetVisual() ) {
                    // Do update particle state, even if not in frustum, so that if player turns back to it, it doesn't restart.
                    auto particleFx = reinterpret_cast<zCParticleFX*>(vis);
                    particleFx->UpdateParticleFX();
                    if ( !particleFx->GetVisualDied() ) {
                        zCParticleFX::GetStaticPFXList()->TouchPfx( particleFx );
                    }
                }
                continue;
            }

            if ( it->GetVisual() && (it->GetShowVisual() || keepLargeArea) ) {
                pfxList.push_back( it );
            }
    }
}
}

static bool DecalSortcmpFunc( const std::pair<zCVob*, float>& a, const std::pair<zCVob*, float>& b ) {
    return a.second > b.second; // Back to front
}

/** Gets a list of visible decals */
void GothicAPI::GetVisibleDecalList( std::vector<zCVob*>& decals ) {
    ZoneScopedN( "GothicAPI::GetVisibleDecalList" );
    FXMVECTOR camPos = GetCameraPositionXM();
    static std::vector<std::pair<zCVob*, float>> decalDistances; // Static to get around reallocations

    float vVfxRangeSq = RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius() * RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius();
    float dist;
    for ( auto const& it : DecalVobs ) {
        XMStoreFloat( &dist, XMVector3LengthSq( it->GetPositionWorldXM() - camPos ) );
        if ( dist > vVfxRangeSq )
            continue;

        if ( GetCameraBBox3DInFrustum( it->GetBBox(), EGothicCullFlags::CullSidesNear ) == ZTCAM_CLIPTYPE_OUT ) {
            continue;
        }

        if ( it->GetVisual() && it->GetShowVisual() ) {
            decalDistances.push_back( std::make_pair( it, dist ) );
        }
    }

    // Sort back to front
    std::sort( decalDistances.begin(), decalDistances.end(), DecalSortcmpFunc );

    // Put into output list
    decals.reserve(decalDistances.size());
    for ( auto const& it : decalDistances ) {
        decals.push_back( it.first );
    }

    decalDistances.clear();
}

/** Called when a material got removed */
void GothicAPI::OnMaterialDeleted( zCMaterial* mat ) {
#define UnloadMaterial(cont, m) \
do { \
    auto mit = cont.find(m); \
    if ( mit != cont.end() ) { \
        for ( auto& mi : mit->second ) { \
            delete mi; \
        } \
        cont.erase(mit); \
    } \
} while (0)

    LoadedMaterials.erase( mat );
    if ( !mat )
        return;
    for ( auto&& it : SkeletalMeshVisuals ) {
        if ( it.second ) {
            AsyncVisualExtractor::CancelAndWait( it.second );
            UnloadMaterial( it.second->Meshes, mat );
            UnloadMaterial( it.second->SkeletalMeshes, mat );
        }
    }
    for ( auto&& it : SkeletalMeshNpcs ) {
        if ( it.second ) {
            AsyncVisualExtractor::CancelAndWait( it.second );
            UnloadMaterial( it.second->Meshes, mat );
            UnloadMaterial( it.second->SkeletalMeshes, mat );
        }
    }
#undef UnloadMaterial
}

/** Called when a material got created */
void GothicAPI::OnMaterialCreated( zCMaterial* mat ) {
    LoadedMaterials.insert( mat );
}

/** Returns if the material is currently active */
bool GothicAPI::IsMaterialActive( zCMaterial* mat ) {
    std::set<zCMaterial*>::iterator it = LoadedMaterials.find( mat );
    if ( it != LoadedMaterials.end() ) {
        return true;
    }

    return false;
}

/** Called when a vob moved */
void GothicAPI::OnVobMoved( zCVob* vob ) {
    if ( !vob )
        return;

    auto invalidateLightShadow = []( VobLightInfo* info ) {
        if ( !info )
            return;

        // A light that was authored as static can still become movable at
        // runtime (for example when its owning item is picked up). Keep the
        // ordinary light update path intact, but permanently leave the
        // one-time shadow path for this source.
        info->RequiresDynamicShadowUpdates = true;
        info->UpdateShadows = true;
        if ( auto* pointLight = dynamic_cast<D3D11PointLight*>( info->LightShadowBuffers.get() ) )
            pointLight->Invalidate();
    };

    // zCVob::Set*Transform also calls this hook for zCVobLight instances.
    // Mark the original light and any renderer-owned replacement that follows
    // the same moved anchor/source.
    if ( auto lightIt = VobLightMap.find( reinterpret_cast<zCVobLight*>( vob ) );
        lightIt != VobLightMap.end() ) {
        invalidateLightShadow( lightIt->second );
    }
    for ( const auto& rendererLight : RendererPointLights ) {
        if ( !rendererLight )
            continue;

        const bool isAnchor = rendererLight->RendererLightAnchorVob == vob;
        const bool isSource =
            ( rendererLight->RendererLightSourceA
                && reinterpret_cast<zCVob*>( rendererLight->RendererLightSourceA ) == vob )
            || ( rendererLight->RendererLightSourceB
                && reinterpret_cast<zCVob*>( rendererLight->RendererLightSourceB ) == vob );
        if ( isAnchor || isSource )
            invalidateLightShadow( rendererLight.get() );
    }

    auto notifyPointLightCasterMoved = [this]( BaseVobInfo* movedVob,
        bool casterClassificationChanged ) {
        if ( !movedVob )
            return;

        std::unordered_set<D3D11PointLight*> notified;
        auto notify = [&notified, movedVob, casterClassificationChanged]( VobLightInfo* info ) {
            if ( !info )
                return;
            auto* pointLight = dynamic_cast<D3D11PointLight*>( info->LightShadowBuffers.get() );
            if ( pointLight && notified.insert( pointLight ).second )
                pointLight->OnVobMoved( movedVob, casterClassificationChanged );
        };

        for ( const auto& [_, info] : VobLightMap )
            notify( info );
        for ( const auto& rendererLight : RendererPointLights )
            notify( rendererLight.get() );
    };

    static auto checkMatrix = []( FXMMATRIX a, CXMMATRIX b ) -> bool {
        const uint32_t mask = _mm_movemask_epi8( _mm_packs_epi16(
            _mm_packs_epi32 (
            _mm_castps_si128( _mm_cmpeq_ps( a.r[0], b.r[0] ) ),
            _mm_castps_si128( _mm_cmpeq_ps( a.r[1], b.r[1] ) ) ),
            _mm_packs_epi32 (
            _mm_castps_si128( _mm_cmpeq_ps( a.r[2], b.r[2] ) ),
            _mm_castps_si128( _mm_cmpeq_ps( a.r[3], b.r[3] ) ) )
        ) );
        return (mask == 0xFFFF);
    };

    auto it = VobMap.find( vob );
    if ( it != VobMap.end() ) {
        VobInfo* vi = it->second;
        auto pointlightVobIt = std::find( PointlightAnimatedVobCasters.begin(),
            PointlightAnimatedVobCasters.end(), vi );
        const bool wasPointlightAnimatedCaster =
            pointlightVobIt != PointlightAnimatedVobCasters.end();
        const bool isPointlightAnimatedCaster = IsNpcOrAttachedVob( vob );
        const bool casterClassificationChanged =
            wasPointlightAnimatedCaster != isPointlightAnimatedCaster;
        if ( isPointlightAnimatedCaster ) {
            if ( pointlightVobIt == PointlightAnimatedVobCasters.end() ) {
                PointlightAnimatedVobCasters.push_back( vi );
            }
        } else if ( pointlightVobIt != PointlightAnimatedVobCasters.end() ) {
            PointlightAnimatedVobCasters.erase( pointlightVobIt );
        }
        if ( checkMatrix( vob->GetWorldMatrixXM(), XMLoadFloat4x4( &vi->WorldMatrix ) )
            && !casterClassificationChanged ) {
            // No transform or shadow-caster classification change.
            return;
        }

        if ( !vi->ParentBSPNodes.empty() ) {
            // Move vob into the dynamic list, if not already done
            MoveVobFromBspToDynamic( vi );
        }

        vi->UpdateState();
        Engine::GAPI->GetRendererState().RendererInfo.FrameVobUpdates++;
        notifyPointLightCasterMoved( vi, casterClassificationChanged );
    } else {
        auto sit = SkeletalVobMap.find( vob );
        if ( sit != SkeletalVobMap.end() ) {
            SkeletalVobInfo* vi = sit->second;
            auto pointlightSkeletalIt = std::find( PointlightAnimatedSkeletalVobs.begin(),
                PointlightAnimatedSkeletalVobs.end(), vi );
            const bool wasPointlightAnimatedCaster =
                pointlightSkeletalIt != PointlightAnimatedSkeletalVobs.end();
            const bool isPointlightAnimatedCaster = IsNpcOrAttachedVob( vob );
            const bool casterClassificationChanged =
                wasPointlightAnimatedCaster != isPointlightAnimatedCaster;
            if ( isPointlightAnimatedCaster ) {
                if ( pointlightSkeletalIt == PointlightAnimatedSkeletalVobs.end() ) {
                    PointlightAnimatedSkeletalVobs.push_back( vi );
                }
            } else if ( pointlightSkeletalIt != PointlightAnimatedSkeletalVobs.end()
                && !vi->ParentBSPNodes.empty() ) {
                PointlightAnimatedSkeletalVobs.erase( pointlightSkeletalIt );
            }
            const bool transformChanged = !checkMatrix(
                vob->GetWorldMatrixXM(), XMLoadFloat4x4( &vi->WorldMatrix ) );
            if ( (!transformChanged || vi->ParentBSPNodes.empty())
                && !casterClassificationChanged ) {
                // No transform or shadow-caster classification change.
                return;
            }
            // This is a mob, remove it from the bsp-cache and add to dynamic list
            if ( !vi->ParentBSPNodes.empty() ) {
                MoveVobFromBspToDynamic( vi );
            }
            vi->UpdateState();
            notifyPointLightCasterMoved( vi, casterClassificationChanged );
        }
    }
}

/** Called when a visual got removed */
void GothicAPI::OnVisualDeleted( zCVisual* visual ) {
    if ( !visual ) {
        return;
    }

    if ( !ResettingVobs.load( std::memory_order_acquire )
        && GetCurrentThreadId() == MainThreadID && Engine::WorkerThreadPool ) {
        Engine::WorkerThreadPool->clearAndFlush();
    }

    std::vector<std::string> extv;

    zCClassDef* classDef = reinterpret_cast<zCObject*>(visual)->_GetClassDef();
    const char* className = classDef ? classDef->className.ToChar() : "";

    // Some cleanup branches below delete BaseVobInfo objects. Preserve only
    // their Gothic VOB pointers and detach the owning lookup before that work.
    std::vector<zCVob*> visualVobs;
    auto visualIt = VobsByVisual.find( visual );
    if ( visualIt != VobsByVisual.end() ) {
        visualVobs.reserve( visualIt->second.size() );
        for ( BaseVobInfo* info : visualIt->second ) {
            if ( info && info->Vob )
                visualVobs.push_back( info->Vob );
        }
        VobsByVisual.erase( visualIt );
    }

    // Get the visuals possible file extensions
    int e = 0;
    while ( const char* extension = visual->GetFileExtension( e ) ) {
        if ( !extension[0] )
            break;
        extv.emplace_back( extension );
        e++;
    }

    // This is a poly strip vob
    if ( strcmp( className, "zCPolyStrip" ) == 0 ) {
        zCPolyStrip* polyStrip = reinterpret_cast<zCPolyStrip*>(visual);
        PolyStripVisuals.erase( polyStrip );
        WeaponPolyStripVisuals.erase( polyStrip );
    }

    // Check every extension
    for ( unsigned int i = 0; i < extv.size(); i++ ) {
        std::string& ext = extv[i];

        // Delete according to the type
        if ( ext == ".3DS" ) {
            // Clear the visual from all vobs (TODO: This may be slow!)
            for ( auto it = VobMap.begin(); it != VobMap.end();) {
                if ( !it->second->VisualInfo ) { // This happens sometimes, so get rid of it
                    delete it->second;
                    it = VobMap.erase( it );
                    continue;
                }

                if ( it->second->VisualInfo->Visual == static_cast<zCProgMeshProto*>(visual) ) {
                    it->second->VisualInfo = nullptr;
                }
                ++it;
            }

            delete StaticMeshVisuals[static_cast<zCProgMeshProto*>(visual)];
            StaticMeshVisuals.erase( static_cast<zCProgMeshProto*>(visual) );
            break;
        } else if ( ext == ".MDS" || ext == ".ASC" ) {
            // We can load some MDS/ASC models as inventory objects
            zCProgMeshProto* pm = static_cast<zCProgMeshProto*>(visual);
            auto vit = StaticMeshVisuals.find( pm );
            if ( vit != StaticMeshVisuals.end() ) {
                // Clear the visual from all vobs (TODO: This may be slow!)
                for ( auto it = VobMap.begin(); it != VobMap.end();) {
                    if ( !it->second->VisualInfo ) { // This happens sometimes, so get rid of it
                        delete it->second;
                        it = VobMap.erase( it );
                        continue;
                    }

                    if ( it->second->VisualInfo->Visual == pm ) {
                        it->second->VisualInfo = nullptr;
                    }
                    ++it;
                }

                delete StaticMeshVisuals[pm];
                StaticMeshVisuals.erase( pm );
            }

            zCModel* zmodel = static_cast<zCModel*>(visual);
            if ( zmodel->GetMainPrototypeReferences() <= 1 ) { // Check if it is the last reference in prototype so that we can delete this visual
                std::string str = zmodel->GetVisualName();
                if ( str.empty() ) { // Happens when the model has no skeletal-mesh
                    zSTRING mds = zmodel->GetModelName();
                    str = mds.ToChar();
                }

                auto it = SkeletalMeshVisuals.find( str );
                if ( it != SkeletalMeshVisuals.end() ) {
                    // Find vobs using this visual
                    for ( SkeletalVobInfo* vobInfo : SkeletalMeshVobs ) {
                        if ( vobInfo->VisualInfo == it->second ) {
                            vobInfo->VisualInfo = nullptr;
                        }
                    }

                    AsyncVisualExtractor::CancelAndWait( it->second );
                    delete SkeletalMeshVisuals[str];
                    SkeletalMeshVisuals.erase( str );
                }
            }

            zCVob* homeVob = zmodel->GetHomeVob();
            if ( homeVob && homeVob->GetVobType() == zVOB_TYPE_NSC ) {
                oCNPC* npc = static_cast<oCNPC*>(homeVob);
                auto it = SkeletalMeshNpcs.find( npc );
                if ( it != SkeletalMeshNpcs.end() ) {
                    // Find vobs using this visual
                    for ( SkeletalVobInfo* vobInfo : SkeletalMeshVobs ) {
                        if ( vobInfo->VisualInfo == it->second ) {
                            vobInfo->VisualInfo = nullptr;
                        }
                    }

                    AsyncVisualExtractor::CancelAndWait( it->second );
                    delete SkeletalMeshNpcs[npc];
                    SkeletalMeshNpcs.erase( npc );
                }
            }
            break;
        }
    }

    if ( _canClearVobsByVisual ) {
        zCWorld* mainWorld = LoadedWorldInfo ? LoadedWorldInfo->MainWorld : nullptr;
        for ( zCVob* vob : visualVobs ) {
            OnRemovedVob( vob, mainWorld );
        }
    }
    if ( !visualVobs.empty() ) {
#ifndef PUBLIC_RELEASE
        if ( RendererState.RendererSettings.EnableDebugLog )
            LogInfo() << std::string( className ) << " had " + std::to_string( visualVobs.size() ) << " vobs";
#endif
    }
}
/** Draws a MeshInfo */
void GothicAPI::DrawMeshInfo( zCMaterial* mat, MeshInfo* msh ) {
    // Check for material and bind the texture if it exists
    if ( mat ) {
        // Update the alpha-test state before drawing.
        if ( mat->GetAlphaFunc() == zRND_ALPHA_FUNC_TEST )
            RendererState.GraphicsState.FF_GSwitches |= GSWITCH_ALPHAREF;
        else
            RendererState.GraphicsState.FF_GSwitches &= ~GSWITCH_ALPHAREF;
    }

    if ( !msh->MeshIndexBuffer ) {
        Engine::GraphicsEngine->DrawVertexBuffer( msh->MeshVertexBuffer, msh->Vertices.size() );
    } else {
        Engine::GraphicsEngine->DrawVertexBufferIndexed( msh->MeshVertexBuffer, msh->MeshIndexBuffer, msh->Indices.size() );
    }
}

void GothicAPI::DrawMeshInfo_Layered( zCMaterial* mat, MeshInfo* msh ) {
    // Check for material and bind the texture if it exists
    if ( mat ) {
        // Update the alpha-test state before drawing.
        if ( mat->GetAlphaFunc() == zRND_ALPHA_FUNC_TEST )
            RendererState.GraphicsState.FF_GSwitches |= GSWITCH_ALPHAREF;
        else
            RendererState.GraphicsState.FF_GSwitches &= ~GSWITCH_ALPHAREF;
    }

    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( !msh->MeshIndexBuffer ) {
        g->DrawVertexBufferInstanced( msh->MeshVertexBuffer, msh->Vertices.size(), 6 );
    } else {
        g->DrawVertexBufferInstancedIndexed( msh->MeshVertexBuffer, msh->MeshIndexBuffer, msh->Indices.size(), 6 );
    }
}

/** Locks the resource CriticalSection */
void GothicAPI::EnterResourceCriticalSection() {

    EnterCriticalSection( &ResourceCriticalSection );
}

/** Unlocks the resource CriticalSection */
void GothicAPI::LeaveResourceCriticalSection() {

    LeaveCriticalSection( &ResourceCriticalSection );
}

/** Called when a VOB got removed from the world */
void GothicAPI::OnRemovedVob( zCVob* vob, zCWorld* world ) {
    if ( !vob )
        return;

    WaterDisplacementActors.erase( vob );
    WaterDisplacementWakes.erase(
        std::remove_if( WaterDisplacementWakes.begin(), WaterDisplacementWakes.end(),
            [vob]( const WaterDisplacementWake& wake ) {
                return wake.Owner == vob;
            } ),
        WaterDisplacementWakes.end() );
    ActorWeatherStates.erase( vob );
    FootprintActors.erase( vob );

    if ( Engine::GraphicsEngine ) {
        Engine::GraphicsEngine->OnVobRemovedFromWorld( vob );
    }

    auto it = RegisteredVobs.find( vob );
    if ( it == RegisteredVobs.end() ) {
        // Not registered
        return;
    }

    if ( GetCurrentThreadId() == MainThreadID && Engine::WorkerThreadPool ) {
        Engine::WorkerThreadPool->clearAndFlush();
    }

    RegisteredVobs.erase( it );

    zCVisual* visual = vob->GetVisual();
    if ( visual ) {
        zCClassDef* classDef = reinterpret_cast<zCObject*>(visual)->_GetClassDef();
        if ( classDef ) {
            const char* className = classDef->className.ToChar();
            if ( className && strcmp( className, "zCPolyStrip" ) == 0 ) {
                zCPolyStrip* polyStrip = reinterpret_cast<zCPolyStrip*>(visual);
                PolyStripVisuals.erase( polyStrip ); //remove it if it exists in polystrips array
                WeaponPolyStripVisuals.erase( polyStrip );
            }
        }
    }

    // Erase the vob from visual-vob map
    auto visualVobs = VobsByVisual.find( vob->GetVisual() );
    if ( visualVobs != VobsByVisual.end() ) {
        auto& vec = visualVobs->second;
        for ( size_t i = 0; i < vec.size(); ++i ) {
            if ( vec[i] && vec[i]->Vob == vob ) {
                // Overwrite the deleted item with the last item, then shrink by 1
                vec[i] = vec.back();
                vec.pop_back();
                break; // Can (should!) only be in here once
            }
        }
    }

    // Pointlight shadow caches must be invalidated before the inventory path
    // can return. A collectible item may leave the world by being transferred
    // directly into the inventory, while its VobInfo is still registered here.
    // OnVobRemovedFromWorld() only invalidates lights whose cached caster list
    // contains this item, so unaffected pointlights remain untouched.
    auto vobInfoIt = VobMap.find( vob );
    VobInfo* vi = vobInfoIt != VobMap.end() ? vobInfoIt->second : nullptr;
    auto skeletalVobInfoIt = SkeletalVobMap.find( vob );
    SkeletalVobInfo* svi = skeletalVobInfoIt != SkeletalVobMap.end() ? skeletalVobInfoIt->second : nullptr;

    for ( auto& vlit : VobLightMap ) {
        if ( !vlit.second )
            continue;

        if ( vi && vlit.second->LightShadowBuffers )
            vlit.second->LightShadowBuffers->OnVobRemovedFromWorld( vi );

        if ( svi && vlit.second->LightShadowBuffers )
            vlit.second->LightShadowBuffers->OnVobRemovedFromWorld( svi );
    }
    for ( const auto& rendererLight : RendererPointLights ) {
        if ( !rendererLight || !rendererLight->LightShadowBuffers )
            continue;
        if ( vi )
            rendererLight->LightShadowBuffers->OnVobRemovedFromWorld( vi );
        if ( svi )
            rendererLight->LightShadowBuffers->OnVobRemovedFromWorld( svi );
    }

    // TODO: This is sometimes NULL
    if ( world ) {
        // Check if this was in some inventory
        if ( Inventory && Inventory->OnRemovedVob( vob, world ) )
            return; // Don't search in the other lists since it wont be in it anyways

        if ( LoadedWorldInfo && world != LoadedWorldInfo->MainWorld )
            return; // *should* be already deleted from the inventory here. But watch out for dem leaks, dragons be here!
    }

    const bool reconfigureCityWindows = vi && vi->VisualInfo
        && IsSupportedCityWindowVisual( vi->VisualInfo->VisualName );

    auto isLightVob = []( zCVob* candidate ) {
        if ( !candidate )
            return false;
        for ( zCClassDef* classDef = reinterpret_cast<zCObject*>(candidate)->_GetClassDef();
              classDef; classDef = classDef->baseClassDef ) {
            const char* className = classDef->className.ToChar();
            if ( className && strcmp( className, "zCVobLight" ) == 0 )
                return true;
        }
        return false;
    };

    auto lightInfoIt = VobLightMap.end();
    if ( isLightVob( vob ) ) {
        lightInfoIt = VobLightMap.find( static_cast<zCVobLight*>(vob) );
    }
    VobLightInfo* li = lightInfoIt != VobLightMap.end() ? lightInfoIt->second : nullptr;

    // Oil-lamp emission links are non-owning world pointers. Revoke every
    // reference before Gothic destroys or recycles the linked light VOB;
    // otherwise the next visibility collection can call IsEnabled() through a
    // stale pointer while a world is being changed dynamically.
    if ( li ) {
        zCVobLight* removedLight = static_cast<zCVobLight*>(vob);
        for ( auto& [mappedVob, mappedInfo] : VobMap ) {
            (void)mappedVob;
            if ( mappedInfo
                && (mappedInfo->OilLampEmissionStaticLight == removedLight
                    || mappedInfo->OilLampEmissionDynamicLight == removedLight) ) {
                if ( mappedInfo->OilLampEmissionStaticLight == removedLight )
                    mappedInfo->OilLampEmissionStaticLight = nullptr;
                if ( mappedInfo->OilLampEmissionDynamicLight == removedLight )
                    mappedInfo->OilLampEmissionDynamicLight = nullptr;
                // Rebuilt after dynamic world changes; never retain a mixture
                // which was derived from a light that no longer exists.
                mappedInfo->OilLampEmissionColor = 0u;
            }
        }

        for ( const auto& rendererLight : RendererPointLights ) {
            if ( !rendererLight )
                continue;
            if ( rendererLight->RendererLightSourceA == removedLight )
                rendererLight->RendererLightSourceA = nullptr;
            if ( rendererLight->RendererLightSourceB == removedLight )
                rendererLight->RendererLightSourceB = nullptr;
            if ( rendererLight->Vob == removedLight )
                rendererLight->Vob = rendererLight->RendererLightSourceA
                    ? rendererLight->RendererLightSourceA
                    : rendererLight->RendererLightSourceB;
        }
    }

    for ( const auto& rendererLight : RendererPointLights ) {
        if ( !rendererLight )
            continue;

        if ( rendererLight->RendererLightFollowsFlameState ) {
            auto& flameVisuals = rendererLight->RendererLightFlameVisuals;
            flameVisuals.erase( std::remove_if( flameVisuals.begin(), flameVisuals.end(),
                [vob]( const RendererLightFlameVisual& visual ) {
                    return visual.Vob == vob;
                } ), flameVisuals.end() );
        }

        if ( rendererLight->RendererLightAnchorVob == vob ) {
            rendererLight->RendererLightAnchorVob = nullptr;
            rendererLight->RendererLightEnabled = false;
        }
    }

    // Erase it from the particle-effect list
    auto pit = std::find( ParticleEffectVobs.begin(), ParticleEffectVobs.end(), vob );
    if ( pit != ParticleEffectVobs.end() ) {
        DestroyParticleEffect( *pit );
        *pit = ParticleEffectVobs.back();
        ParticleEffectVobs.pop_back();
    }
    auto dit = std::find( DecalVobs.begin(), DecalVobs.end(), vob );
    if ( dit != DecalVobs.end() ) {
        *dit = DecalVobs.back();
        DecalVobs.pop_back();
    }

    // Erase it from the list of lights. Do not use operator[] here: doing so
    // inserts a null light entry for every ordinary VOB and the next removal
    // would dereference that entry while walking VobLightMap.
    if ( lightInfoIt != VobLightMap.end() ) {
        VobLightMap.erase( lightInfoIt );
    }

    // Remove from BSP-Cache
    std::vector<BspInfo*>* nodes = nullptr;
    if ( vi )
        nodes = &vi->ParentBSPNodes;
    else if ( li )
        nodes = &li->ParentBSPNodes;
    else if ( svi )
        nodes = &svi->ParentBSPNodes;

    if ( nodes ) {
        for ( unsigned int i = 0; i < nodes->size(); i++ ) {
            BspInfo* node = (*nodes)[i];
            if ( !node )
                continue;
            if ( vi ) {
                for ( auto bit = node->IndoorVobs.begin(); bit != node->IndoorVobs.end(); ++bit ) {
                    if ( (*bit) == vi ) {
                        (*bit) = node->IndoorVobs.back();
                        node->IndoorVobs.pop_back();
                        break;
                    }
                }

                for ( auto bit = node->Vobs.begin(); bit != node->Vobs.end(); ++bit ) {
                    if ( (*bit) == vi ) {
                        (*bit) = node->Vobs.back();
                        node->Vobs.pop_back();
                        break;
                    }
                }

                for ( auto bit = node->SmallVobs.begin(); bit != node->SmallVobs.end(); ++bit ) {
                    if ( (*bit) == vi ) {
                        (*bit) = node->SmallVobs.back();
                        node->SmallVobs.pop_back();
                        break;
                    }
                }
            }

            if ( li && nodes ) {
                for ( auto bit = node->Lights.begin(); bit != node->Lights.end(); ++bit ) {
                    if ( *bit && (*bit)->Vob == static_cast<zCVobLight*>(vob) ) {
                        (*bit) = node->Lights.back();
                        node->Lights.pop_back();
                        break;
                    }
                }

                for ( auto bit = node->IndoorLights.begin(); bit != node->IndoorLights.end(); ++bit ) {
                    if ( *bit && (*bit)->Vob == static_cast<zCVobLight*>(vob) ) {
                        (*bit) = node->IndoorLights.back();
                        node->IndoorLights.pop_back();
                        break;
                    }
                }
            }

            if ( svi && nodes ) {
                for ( auto bit = node->Mobs.begin(); bit != node->Mobs.end(); ++bit ) {
                    if ( (*bit)->Vob == vob ) {
                        (*bit) = node->Mobs.back();
                        node->Mobs.pop_back();
                        break;
                    }
                }
            }
        }
    }

    // Erase the vob from the section
    if ( vi && vi->VobSection ) {
        vi->VobSection->Vobs.remove( vi );
    }
    // Erase it from the skeletal vob-list
    for ( size_t i = 0; i< SkeletalMeshVobs.size(); ++i ) {
        if ( SkeletalMeshVobs[i]->Vob == vob ) {
            SkeletalMeshVobs[i] = SkeletalMeshVobs.back();
            SkeletalMeshVobs.pop_back();
            break;
        }
    }

    for ( size_t i = 0; i< AnimatedSkeletalVobs.size(); ++i ) {
        if ( AnimatedSkeletalVobs[i]->Vob == vob ) {
            AnimatedSkeletalVobs[i] = AnimatedSkeletalVobs.back();
            AnimatedSkeletalVobs.pop_back();
            break;
        }
    }

    for ( size_t i = 0; i< PointlightAnimatedSkeletalVobs.size(); ++i ) {
        if ( PointlightAnimatedSkeletalVobs[i]->Vob == vob ) {
            PointlightAnimatedSkeletalVobs[i] = PointlightAnimatedSkeletalVobs.back();
            PointlightAnimatedSkeletalVobs.pop_back();
            break;
        }
    }

    for ( size_t i = 0; i< PointlightAnimatedVobCasters.size(); ++i ) {
        if ( PointlightAnimatedVobCasters[i]->Vob == vob ) {
            PointlightAnimatedVobCasters[i] = PointlightAnimatedVobCasters.back();
            PointlightAnimatedVobCasters.pop_back();
            break;
        }
    }

    for ( size_t i = 0; i< DynamicallyAddedVobs.size(); ++i ) {
        if ( DynamicallyAddedVobs[i]->Vob == vob ) {
            DynamicallyAddedVobs[i] = DynamicallyAddedVobs.back();
            DynamicallyAddedVobs.pop_back();
            break;
        }
    }

    // Erase it from vob-map
    auto vit = VobMap.find( vob );
    if ( vit != VobMap.end() ) {
        delete (*vit).second;
        VobMap.erase( vit );
    }
    auto svit = SkeletalVobMap.find( vob );
    if ( svit != SkeletalVobMap.end() ) {
        delete (*svit).second;
        SkeletalVobMap.erase( svit );
    }

    // delete light info, if valid
    if ( li ) delete li;

    // Removal only invalidates renderer-owned raw-pointer caches. Revalidating
    // every remaining window here is both unnecessary and unsafe while Gothic
    // may be dismantling its BSP/world geometry during a level transition.
    if ( reconfigureCityWindows )
        ++CityWindowConfigurationGeneration;
}

/** Called on a SetVisual-Call of a vob */
void GothicAPI::OnSetVisual( zCVob* vob ) {
    if ( !vob || !oCGame::GetGame() || !oCGame::GetGame()->_zCSession_world
        || !vob->GetHomeWorld() )
        return;

    // Add the vob to the set
    if ( RegisteredVobs.find( vob ) != RegisteredVobs.end() ) {
        for ( auto const& it : SkeletalMeshVobs ) {
            if ( it->VisualInfo && it->Vob == vob && it->VisualInfo->Visual == static_cast<zCModel*>(vob->GetVisual()) ) {
                return; // No change, skip this.
            }
        }
        // This one is already there. Re-Add it!
        OnRemovedVob( vob, vob->GetHomeWorld() );
    }

    OnAddVob( vob, vob->GetHomeWorld() );
}

/** Called when a VOB got added to the BSP-Tree */
void GothicAPI::OnAddVob( zCVob* vob, zCWorld* world ) {
    if ( !vob || !vob->GetVisual() ) return; // Don't need it if we can't render it

    zCVisual* visual = vob->GetVisual();
    zCClassDef* classDef = reinterpret_cast<zCObject*>(visual)->_GetClassDef();
    const char* className = classDef ? classDef->className.ToChar() : nullptr;
    if ( !className ) {
        return;
    }

    oCGame* game = oCGame::GetGame();
    zCWorld* mainWorld = game ? game->_zCSession_world : nullptr;
    if ( !world ) {
        world = mainWorld;
    }
    if ( !world ) {
        return;
    }

    auto notifyPointLightVobAdded = [this]( BaseVobInfo* addedVob ) {
        if ( !addedVob )
            return;

        std::unordered_set<D3D11PointLight*> notified;
        auto notify = [&notified, addedVob]( VobLightInfo* info ) {
            if ( !info )
                return;
            auto* pointLight = dynamic_cast<D3D11PointLight*>( info->LightShadowBuffers.get() );
            if ( pointLight && notified.insert( pointLight ).second )
                pointLight->OnVobAdded( addedVob );
        };

        for ( const auto& [_, info] : VobLightMap )
            notify( info );
        for ( const auto& rendererLight : RendererPointLights )
            notify( rendererLight.get() );
    };

#ifdef BUILD_SPACER
    if ( strncmp( vob->GetVisual()->GetObjectName(), "INVISIBLE_", strlen( "INVISIBLE_" ) ) == 0 )
        return;
#endif

    // Add the vob to the set
    if ( RegisteredVobs.find( vob ) != RegisteredVobs.end() ) {
        // Already got that
        return;
    }

    if ( IsWorldRenderCacheReady() && GetCurrentThreadId() == MainThreadID
        && Engine::WorkerThreadPool ) {
        Engine::WorkerThreadPool->clearAndFlush();
    }
    RegisteredVobs.insert( vob );

    std::vector<std::string> extv;

    int e = 0;
    while ( const char* extension = visual->GetFileExtension( e ) ) {
        if ( !extension[0] )
            break;
        extv.emplace_back( extension );
        e++;
    }

    if ( strcmp( className, "zCPolyStrip" ) == 0 ) {
        zCPolyStrip* polyStrip = reinterpret_cast<zCPolyStrip*>(vob->GetVisual());
        PolyStripVisuals.insert( polyStrip );
        WeaponPolyStripVisuals.insert( polyStrip );
    }

    for ( unsigned int i = 0; i < extv.size(); i++ ) {
        std::string ext = extv[i];

        if ( ext == ".3DS" || ext == ".MMS" ) {
            zCProgMeshProto* pm;
            if ( ext == ".3DS" )
                pm = static_cast<zCProgMeshProto*>(vob->GetVisual());
            else
                pm = reinterpret_cast<zCMorphMesh*>(vob->GetVisual())->GetMorphMesh();

            if ( StaticMeshVisuals.count( pm ) == 0 ) {
                if ( pm->GetNumSubmeshes() == 0 )
                    return; // Empty mesh?

                // Load the new visual
                MeshVisualInfo* mi = new MeshVisualInfo;
                if ( ext == ".MMS" ) {
                    mi->MorphMeshVisual = reinterpret_cast<void*>(vob->GetVisual());
                    zCObject_AddRef( mi->MorphMeshVisual );
                }

                WorldConverter::Extract3DSMeshFromVisual2( pm, mi );
                StaticMeshVisuals[pm] = mi;
            }

            INT2 section = WorldConverter::GetSectionOfPos( vob->GetPositionWorld() );

            VobInfo* vi = new VobInfo;
            vi->Vob = vob;
            vi->VisualInfo = StaticMeshVisuals[pm];

            // Add to map
            VobsByVisual[vob->GetVisual()].push_back( vi );

            // Check for mainworld
            if ( world == mainWorld ) {
                VobMap[vob] = vi;

                vi->VobSection = &WorldSections[section.x][section.y];
                vi->VobSection->Vobs.push_back( vi );
                vi->UpdateState(); 

                if ( !BspLeafVobLists.empty() ) { // Check if this is the initial loading
                    // It's not, chose this as a dynamically added vob
                    DynamicallyAddedVobs.push_back( vi );
                    if ( IsWorldRenderCacheReady()
                        && IsSupportedCityWindowVisual( vi->VisualInfo->VisualName ) )
                        ConfigureCityWindows();
                }
                if ( IsNpcOrAttachedVob( vob ) ) {
                    PointlightAnimatedVobCasters.push_back( vi );
                }
                notifyPointLightVobAdded( vi );
            } else {
                // Must be inventory
                Inventory->OnAddVob( vi, world );
            }
            break;
        } else if ( ext == ".MDS" || ext == ".ASC" ) {
            // Some mods use MDS/ASC models for inventory
            if ( world != mainWorld ) {
                // Cast to zCProgMeshProto only to make it work with StaticMeshVisuals
                zCProgMeshProto* pm = static_cast<zCProgMeshProto*>(vob->GetVisual());

                if ( StaticMeshVisuals.count( pm ) == 0 ) {
                    // Load the new visual
                    MeshVisualInfo* mi = new MeshVisualInfo;
                    WorldConverter::ExtractProgMeshProtoFromModel( static_cast<zCModel*>(vob->GetVisual()), mi );
                    StaticMeshVisuals[pm] = mi;
                }

                VobInfo* vi = new VobInfo;
                vi->Vob = vob;
                vi->VisualInfo = StaticMeshVisuals[pm];

                // Add to map
                VobsByVisual[vob->GetVisual()].push_back( vi );

                // Must be inventory
                Inventory->OnAddVob( vi, world );
                break;
            }

            // Add vob to the skeletal list
            SkeletalVobInfo* vi = new SkeletalVobInfo;
            vi->Vob = vob;
            vi->VisualInfo = vob->GetVobType() == zVOB_TYPE_NSC ?
                LoadzCModelData( static_cast<oCNPC*>(vob) ) :
                LoadzCModelData( static_cast<zCModel*>(vob->GetVisual()) );

            // Add to map
            VobsByVisual[vob->GetVisual()].push_back( vi );

            // Save worldmatrix to see if this vob changed positions later
            XMStoreFloat4x4( &vi->WorldMatrix, vob->GetWorldMatrixXM() );

            // Check for mainworld
            if ( world == mainWorld ) {
                SkeletalMeshVobs.push_back( vi );
                SkeletalVobMap[vob] = vi;

                // If this can be animated, put it into another map as well
                if ( !BspLeafVobLists.empty() ) // Check if this is the initial loading
                {
                    AnimatedSkeletalVobs.push_back( vi );
                }
                if ( IsNpcOrAttachedVob( vob ) || !BspLeafVobLists.empty() ) {
                    PointlightAnimatedSkeletalVobs.push_back( vi );
                }
                notifyPointLightVobAdded( vi );
            }
            break;
        } else if ( ext == ".PFX" ) {
            ParticleEffectVobs.push_back( vob );
            break;
        } else if ( ext == ".TGA" ) {
            DecalVobs.push_back( vob );
            break;
        }
    }
}

/** Loads the data out of a zCModel */
SkeletalMeshVisualInfo* GothicAPI::LoadzCModelData( zCModel* model ) {
    std::string str = model->GetVisualName();
    if ( str.empty() ) { // Happens when the model has no skeletal-mesh
        zSTRING mds = model->GetModelName();
        str = mds.ToChar();
        mds.Delete();
    }

    SkeletalMeshVisualInfo* mi = SkeletalMeshVisuals[str];
    if ( !mi ) {
        mi = new SkeletalMeshVisualInfo;
        mi->Visual = model;
        SkeletalMeshVisuals[str] = mi;
        AsyncVisualExtractor::ExtractSkeletal( model, mi );
    } else if ( mi->Meshes.empty() && mi->Ready.load( std::memory_order_acquire ) && !AsyncVisualExtractor::IsPending( mi ) ) {
        mi->Visual = model;
        AsyncVisualExtractor::ExtractSkeletal( model, mi );
    }
    return mi;
}

SkeletalMeshVisualInfo* GothicAPI::LoadzCModelData( oCNPC* npc ) {
    SkeletalMeshVisualInfo* mi = SkeletalMeshNpcs[npc];
    if ( !mi ) {
        mi = new SkeletalMeshVisualInfo;
        SkeletalMeshNpcs[npc] = mi;
    }

    AsyncVisualExtractor::CancelAndWait( mi );
    zCModel* model = static_cast<zCModel*>(npc->GetVisual());
    mi->Visual = model;

    // Update visual information; stream across worker threads during world startup
    mi->ClearMeshes();
    if ( !WorldRenderCacheReady.load( std::memory_order_acquire ) ) {
        AsyncVisualExtractor::ExtractSkeletal( model, mi );
    } else {
        WorldConverter::ExtractSkeletalMeshFromVob( model, mi );
        mi->Ready.store( true, std::memory_order_release );
    }
    return mi;
}

int GothicAPI::GetLowestLODNumPolys_SkeletalMesh( zCModel* model ) {
    int numPolys = 0;

    SkeletalMeshVisualInfo* skeletalMesh = nullptr;
    zCVob* homeVob = model->GetHomeVob();
    if ( homeVob && homeVob->GetVobType() == zVOB_TYPE_NSC ) {
        oCNPC* npc = static_cast<oCNPC*>(homeVob);
        auto it = SkeletalMeshNpcs.find( npc );
        if ( it != SkeletalMeshNpcs.end() ) {
            skeletalMesh = it->second;
        }
    } else {
        std::string str = model->GetVisualName();
        if ( str.empty() ) { // Happens when the model has no skeletal-mesh
            zSTRING mds = model->GetModelName();
            str = mds.ToChar();
            mds.Delete();
        }

        auto it = SkeletalMeshVisuals.find( str );
        if ( it != SkeletalMeshVisuals.end() ) {
            skeletalMesh = it->second;
        }
    }

    if ( skeletalMesh && skeletalMesh->Ready.load( std::memory_order_acquire ) ) {
        for ( auto const& itm : skeletalMesh->SkeletalMeshes ) {
            for ( auto& mesh : itm.second ) {
                numPolys += static_cast<int>(mesh->Indices.size() / 3);
            }
        }
    }
    return numPolys;
}

float3* GothicAPI::GetLowestLODPoly_SkeletalMesh( zCModel* model, const int polyId, float3*& polyNormal ) {
    static float3 returnPositions[3];
    static float3 defaultPolyNormal( 0.f, 1.f, 0.f );
    size_t polyIndex = static_cast<size_t>(polyId) * 3;
    polyNormal = &defaultPolyNormal;

    SkeletalMeshVisualInfo* skeletalMesh = nullptr;
    zCVob* homeVob = model->GetHomeVob();
    if ( homeVob && homeVob->GetVobType() == zVOB_TYPE_NSC ) {
        oCNPC* npc = static_cast<oCNPC*>(homeVob);
        auto it = SkeletalMeshNpcs.find( npc );
        if ( it != SkeletalMeshNpcs.end() ) {
            skeletalMesh = it->second;
        }
    } else {
        std::string str = model->GetVisualName();
        if ( str.empty() ) { // Happens when the model has no skeletal-mesh
            zSTRING mds = model->GetModelName();
            str = mds.ToChar();
            mds.Delete();
        }

        auto it = SkeletalMeshVisuals.find( str );
        if ( it != SkeletalMeshVisuals.end() ) {
            skeletalMesh = it->second;
        }
    }

    if ( skeletalMesh && skeletalMesh->Ready.load( std::memory_order_acquire ) ) {
        static std::vector<XMFLOAT4X4> transforms;
        for ( auto const& itm : skeletalMesh->SkeletalMeshes ) {
            for ( auto& mesh : itm.second ) {
                if ( polyIndex >= mesh->Indices.size() ) {
                    polyIndex -= mesh->Indices.size();
                } else {
                    float fatness = model->GetModelFatness();
                    transforms.clear();
                    model->GetBoneTransforms( &transforms );

                    for ( int i = 0; i < 3; ++i ) {
                        VERTEX_INDEX _polyId = mesh->Indices[polyIndex + i];
                        ExSkelVertexStruct& _polyVert = mesh->Vertices[_polyId];

                        alignas(32) float floats_0[8];
                        alignas(32) float floats_1[8];
                        alignas(16) unsigned short half2float_0[8] = { _polyVert.Position[0][0], _polyVert.Position[0][1], _polyVert.Position[0][2], _polyVert.weights[0],
                                                                        _polyVert.Position[1][0], _polyVert.Position[1][1], _polyVert.Position[1][2], _polyVert.weights[1] };
                        alignas(16) unsigned short half2float_1[8] = { _polyVert.Position[2][0], _polyVert.Position[2][1], _polyVert.Position[2][2], _polyVert.weights[2],
                                                                        _polyVert.Position[3][0], _polyVert.Position[3][1], _polyVert.Position[3][2], _polyVert.weights[3] };
                        UnquantizeHalfFloat_X8( half2float_0, floats_0 );
                        UnquantizeHalfFloat_X8( half2float_1, floats_1 );

                        XMVECTOR position = XMVectorZero();
                        position += XMVectorReplicate( floats_0[3] ) * XMVector3Transform(
                            XMVectorSet( floats_0[0], floats_0[1], floats_0[2], 1.f ),
                            XMMatrixTranspose( XMLoadFloat4x4( &transforms[_polyVert.boneIndices[0]] ) ) );

                        position += XMVectorReplicate( floats_0[7] ) * XMVector3Transform(
                            XMVectorSet( floats_0[4], floats_0[5], floats_0[6], 1.f ),
                            XMMatrixTranspose( XMLoadFloat4x4( &transforms[_polyVert.boneIndices[1]] ) ) );

                        position += XMVectorReplicate( floats_1[3] ) * XMVector3Transform(
                            XMVectorSet( floats_1[0], floats_1[1], floats_1[2], 1.f ),
                            XMMatrixTranspose( XMLoadFloat4x4( &transforms[_polyVert.boneIndices[2]] ) ) );

                        position += XMVectorReplicate( floats_1[7] ) * XMVector3Transform(
                            XMVectorSet( floats_1[4], floats_1[5], floats_1[6], 1.f ),
                            XMMatrixTranspose( XMLoadFloat4x4( &transforms[_polyVert.boneIndices[3]] ) ) );

                        position += XMVectorReplicate( fatness ) * XMLoadFloat3( reinterpret_cast<const XMFLOAT3*>(&_polyVert.BindPoseNormal) ) ;

                        // world matrix is applied later when particle calculate world position
                        XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );
                        XMStoreFloat3( reinterpret_cast<XMFLOAT3*>(&returnPositions[i]), XMVector3Transform( position, XMMatrixTranspose( scale ) ) );
                    }
                    return returnPositions;
                }
            }
        }
    }

    returnPositions[0] = float3( 0.f, 0.f, 0.f );
    returnPositions[1] = float3( 0.f, 0.f, 0.f );
    returnPositions[2] = float3( 0.f, 0.f, 0.f );
    return returnPositions;
}

/** Called to update the compress backbuffer state */
void GothicAPI::UpdateCompressBackBuffer() {
    reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine)->OnResetBackBuffer();
}

/** Draws a skeletal mesh-vob */
void GothicAPI::DrawSkeletalMeshVob( SkeletalVobInfo* vi, float distance, bool updateState ) {
    // TODO: Put this into the renderer!!
    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

    zCModel* model = static_cast<zCModel*>(vi->Vob->GetVisual());
    SkeletalMeshVisualInfo* visual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);

    if ( !model || !vi->VisualInfo )
        return; // Gothic fortunately sets this to 0 when it throws the model out of the cache

    model->SetIsVisible( true );
    if ( !vi->Vob->GetShowVisual() )
        return;
    
    const auto now = Engine::GAPI->GetTotalTimeDW();

    if ( updateState ) {
        // Update attachments
        if ( vi->LastAniUpdateFrame != now ) {
            vi->LastAniUpdateFrame = now;
            model->UpdateAttachedVobs();
        }
        model->UpdateMeshLibTexAniState();
    }

    float4 modelColor;
    if ( Engine::GAPI->GetRendererState().RendererSettings.EnableShadows ) {
        // Let shadows do the work
        modelColor = 0xFFFFFFFF;
    } else {
        if ( vi->Vob->IsIndoorVob() ) {
            // All lightmapped polys have this color, so just use it
            modelColor = DEFAULT_LIGHTMAP_POLY_COLOR;
        } else {
            // Get the color from vob position of the ground poly
            if ( zCPolygon* polygon = vi->Vob->GetGroundPoly() ) {
                static const float inv255f = (1.0f / 255.0f);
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

    XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );

    XMMATRIX xmWorld = vi->Vob->GetWorldMatrixXM() * scale;
    XMFLOAT4X4 world; XMStoreFloat4x4(&world, xmWorld);

    float fatness = model->GetModelFatness();

    // Get the bone transforms
    static std::vector<XMFLOAT4X4> transforms;
    transforms.clear();
    model->GetBoneTransforms( &transforms );

    auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);
    if ( !skeletalVisual->Ready.load( std::memory_order_acquire ) ) {
        // Async skeletal extraction is still in progress on a worker thread.
    } else if ( !skeletalVisual->SkeletalMeshes.empty() ) {
#ifdef BUILD_GOTHIC_2_6_fix
        if ( !model->GetDrawHandVisualsOnly() || *reinterpret_cast<BYTE*>(0x57A694) == 0x90 ) {
#else
        if ( !model->GetDrawHandVisualsOnly() ) {
#endif
            Engine::GraphicsEngine->DrawSkeletalMesh( vi, std::span( transforms ), modelColor, world, fatness );
        }
    } else {
        auto* softSkins = model->GetMeshSoftSkinList();
        if ( softSkins && softSkins->NumInArray > 0
            && !skeletalVisual->SoftSkinExtracted.load( std::memory_order_acquire )
            && !AsyncVisualExtractor::IsPending( skeletalVisual ) ) {
            AsyncVisualExtractor::ExtractSkeletal( model, skeletalVisual );
        }
    }

    if ( g->GetRenderingStage() == DES_SHADOWMAP_CUBE )
        g->SetActiveVertexShader( VShaderID::VS_ExNodeCube );
    else
        g->SetActiveVertexShader( VShaderID::VS_ExNode );

    // Set up instance info
    VS_ExConstantBuffer_PerInstanceNode instanceInfo;
    instanceInfo.Color = modelColor;

    g->SetupVS_ExMeshDrawCall();
    g->SetupVS_ExConstantBuffer();

    const std::vector<XMFLOAT4X4>& prevBoneTransforms = (vi->HasValidPrevTransforms && !vi->PrevBoneTransforms.empty())
        ? vi->PrevBoneTransforms
        : transforms;
    const XMMATRIX prevWorldMatrix = vi->HasValidPrevTransforms
        ? XMLoadFloat4x4( &vi->PrevWorldMatrix )
        : XMLoadFloat4x4( &world );
    
    gtl::flat_hash_map<int, std::vector<MeshVisualInfo*>>& nodeAttachments = vi->NodeAttachments;
    auto vsBufMPI = g->GetActiveVS()->GetBuffer( "Matrices_PerInstances" );
    vsBufMPI.Bind();

    for ( unsigned int i = 0; i < transforms.size(); i++ ) {
        // Check for new visual
        zCModel* mvis = static_cast<zCModel*>( vi->Vob->GetVisual() );
        zCModelNodeInst* node = mvis->GetNodeList()->Array[i];

        if ( !node->NodeVisual )
            continue; // Happens when you pull your sword for example

        // Check if this is loaded
        if ( node->NodeVisual && nodeAttachments.find( i ) == nodeAttachments.end() ) {
            // It's not, extract it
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
            // Load the new one
            WorldConverter::ExtractNodeVisual( i, node, nodeAttachments );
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

        auto nodeAttachment = nodeAttachments.find( i );
        if ( nodeAttachment != nodeAttachments.end() ) {
            // Go through all attachments this node has
            for ( MeshVisualInfo* mvi : nodeAttachment->second ) {
                XMMATRIX curTransform = XMLoadFloat4x4( &transforms[i] );
                XMFLOAT4X4 finalWorld;
                XMStoreFloat4x4( &finalWorld, xmWorld * curTransform );

                XMMATRIX prevTransform = XMLoadFloat4x4( &prevBoneTransforms[i] );
                auto prevWorldNode = prevWorldMatrix * prevTransform;

                if ( !mvi->Visual ) {
                    LogWarn() << "Attachment without visual on model: " << model->GetVisualName();
                    continue;
                }

                // Setup pixel shader here so that we get correct normals
                // Somehow BindShaderForTexture make normals to be inversed
                if ( g->GetRenderingStage() == DES_MAIN ) {
                    g->SetActivePixelShader( PShaderID::PS_DiffuseAlphaTest );
                    g->BindActivePixelShader();
                }

                // Update animated textures
                bool isMMS = strcmp( mvi->Visual->GetFileExtension( 0 ), ".MMS" ) == 0;
                if ( updateState ) {
                    node->TexAniState.UpdateTexList();
                    if ( isMMS ) {
                        zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>(mvi->Visual);
                        mm->GetTexAniState()->UpdateTexList();
                    }
                }

                if ( isMMS ) {
                    // Only 0.35f of the fatness wanted by gothic.
                    // They seem to compensate for that with the scaling.
                    instanceInfo.Fatness = std::max<float>( 0.f, fatness * 0.35f );
                    instanceInfo.Scaling = fatness * 0.02f + 1.f;
                } else {
                    instanceInfo.Fatness = 0.f;
                    instanceInfo.Scaling = 1.f;
                }

                auto& VShader = g->GetActiveVS();
                if ( distance < 1000 && isMMS ) {
                    zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>( mvi->Visual );
                    // Only draw this as a morphmesh when rendering the main scene or when rendering as ghost
                    if ( g->GetRenderingStage() == DES_MAIN || g->GetRenderingStage() == DES_GHOST ) {
                        // Update constantbuffer
                        instanceInfo.World = finalWorld;
                        XMStoreFloat4x4( &instanceInfo.PrevWorld, prevWorldNode );
                        vsBufMPI.Update( &instanceInfo ).Bind();

                        if ( updateState ) {
                            if ( mvi->LastAniUpdateFrame != now ) {
                                WorldConverter::UpdateMorphMeshVisual( mm, mvi );
                                mvi->LastAniUpdateFrame = now;
                            }
                        }
                        const float materialClassMarker = (vi && vi->Vob && vi->Vob->GetVobType() == zVOB_TYPE_NSC)
                            ? -1.25f : 0.0f;
                        DrawMorphMesh( mm, mvi->Meshes, materialClassMarker, vi ? vi->Vob : nullptr );
                        continue;
                    }
                }

                instanceInfo.World = finalWorld;
                XMStoreFloat4x4( &instanceInfo.PrevWorld, prevWorldNode );
                vsBufMPI.Update( &instanceInfo ).Bind();

                // Go through all materials registered here

                if ( g->GetRenderingStage() == DES_SHADOWMAP
                    || g->GetRenderingStage() == DES_SHADOWMAP_CUBE ) {
                    for ( auto const& itm : mvi->Meshes ) {
                        // no texture binding for shadowmap

                        // Go through all meshes using that material
                        for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                            DrawMeshInfo( itm.first, itm.second[m] );
                        }
                    }
                } else {
                    for ( auto const& itm : mvi->Meshes ) {
                        zCTexture* texture;
                        if ( itm.first && (texture = itm.first->GetAniTexture()) != nullptr ) {
                            if ( !g->BindTextureNRFX( texture, (g->GetRenderingStage() == DES_MAIN) ) )
                                continue;
                        }

                        // Go through all meshes using that material
                        for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                            DrawMeshInfo( itm.first, itm.second[m] );
                        }
                    }
                }
            }
        }
    }

    RendererState.RendererInfo.FrameDrawnVobs++;
}

void GothicAPI::DrawSkeletalMeshVob_Layered( SkeletalVobInfo * vi, float distance, bool updateState ) {
    // TODO: Put this into the renderer!!
    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

    zCModel* model = static_cast<zCModel*>(vi->Vob->GetVisual());
    SkeletalMeshVisualInfo* visual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);

    if ( !model || !vi->VisualInfo )
        return; // Gothic fortunately sets this to 0 when it throws the model out of the cache

    model->SetIsVisible( true );
    if ( !vi->Vob->GetShowVisual() )
        return;

    const auto now = Engine::GAPI->GetTotalTimeDW();

    if ( updateState ) {
        // Update attachments
        if ( vi->LastAniUpdateFrame != now ) {
            vi->LastAniUpdateFrame = now;
            model->UpdateAttachedVobs();
        }
        model->UpdateMeshLibTexAniState();
    }

    float4 modelColor;
    if ( Engine::GAPI->GetRendererState().RendererSettings.EnableShadows ) {
        // Let shadows do the work
        modelColor = 0xFFFFFFFF;
    } else {
        if ( vi->Vob->IsIndoorVob() ) {
            // All lightmapped polys have this color, so just use it
            modelColor = DEFAULT_LIGHTMAP_POLY_COLOR;
        } else {
            // Get the color from vob position of the ground poly
            if ( zCPolygon* polygon = vi->Vob->GetGroundPoly() ) {
                static const float inv255f = (1.0f / 255.0f);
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

    XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );

    XMMATRIX xmWorld = vi->Vob->GetWorldMatrixXM() * scale;
    XMFLOAT4X4 world; XMStoreFloat4x4( &world, xmWorld );

    float fatness = model->GetModelFatness();

    // Get the bone transforms
    static std::vector<XMFLOAT4X4> transforms;
    transforms.clear();
    model->GetBoneTransforms( &transforms );

    auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);
    if ( !skeletalVisual->Ready.load( std::memory_order_acquire ) ) {
        // Async skeletal extraction is still in progress on a worker thread.
    } else if ( !skeletalVisual->SkeletalMeshes.empty() ) {
#ifdef BUILD_GOTHIC_2_6_fix
        if ( !model->GetDrawHandVisualsOnly() || *reinterpret_cast<BYTE*>(0x57A694) == 0x90 ) {
#else
        if ( !model->GetDrawHandVisualsOnly() ) {
#endif
            g->DrawSkeletalMesh_Layered( vi, std::span( transforms ), modelColor, world, fatness );
        }
    } else {
        auto* softSkins = model->GetMeshSoftSkinList();
        if ( softSkins && softSkins->NumInArray > 0
            && !skeletalVisual->SoftSkinExtracted.load( std::memory_order_acquire )
            && !AsyncVisualExtractor::IsPending( skeletalVisual ) ) {
            AsyncVisualExtractor::ExtractSkeletal( model, skeletalVisual );
        }
    }
    g->SetActiveVertexShader( VShaderID::VS_ExNodeLayered );

    // Set up instance info
    VS_ExConstantBuffer_PerInstanceNode instanceInfo;
    instanceInfo.Color = modelColor;

    g->SetupVS_ExMeshDrawCall();
    g->SetupVS_ExConstantBuffer();

    auto& nodeAttachments = vi->NodeAttachments;
    auto vsBufMPI = g->GetActiveVS()->GetBuffer( "Matrices_PerInstances" );
    vsBufMPI.Bind();

    g->GetWhiteTexture()->BindToPixelShader( 0 );
    void* lastTex = g->GetWhiteTexture()->GetShaderResourceView().Get();

    for ( unsigned int i = 0; i < transforms.size(); i++ ) {
        // Check for new visual
        zCModel* mvis = static_cast<zCModel*>( vi->Vob->GetVisual() );
        zCModelNodeInst* node = mvis->GetNodeList()->Array[i];

        if ( !node->NodeVisual )
            continue; // Happens when you pull your sword for example

        // Check if this is loaded
        if ( node->NodeVisual && nodeAttachments.find( i ) == nodeAttachments.end() ) {
            // It's not, extract it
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
            // Load the new one
            WorldConverter::ExtractNodeVisual( i, node, nodeAttachments );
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

        auto nodeAttachment = nodeAttachments.find( i );
        if ( nodeAttachment != nodeAttachments.end() ) {
            // Go through all attachments this node has
            for ( MeshVisualInfo* mvi : nodeAttachment->second ) {
                XMMATRIX curTransform = XMLoadFloat4x4( &transforms[i] );
                XMFLOAT4X4 finalWorld;
                XMStoreFloat4x4( &finalWorld, xmWorld * curTransform );

                if ( !mvi->Visual ) {
                    LogWarn() << "Attachment without visual on model: " << model->GetVisualName();
                    continue;
                }

                // Setup pixel shader here so that we get correct normals
                // Somehow BindShaderForTexture make normals to be inversed
                if ( g->GetRenderingStage() == DES_MAIN ) {
                    g->SetActivePixelShader( PShaderID::PS_DiffuseAlphaTest );
                    g->BindActivePixelShader();
                }

                // Update animated textures
                bool isMMS = strcmp( mvi->Visual->GetFileExtension( 0 ), ".MMS" ) == 0;
                if ( updateState ) {
                    node->TexAniState.UpdateTexList();
                    if ( isMMS ) {
                        zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>(mvi->Visual);
                        mm->GetTexAniState()->UpdateTexList();
                    }
                }

                if ( isMMS ) {
                    // Only 0.35f of the fatness wanted by gothic.
                    // They seem to compensate for that with the scaling.
                    instanceInfo.Fatness = std::max<float>( 0.f, fatness * 0.35f );
                    instanceInfo.Scaling = fatness * 0.02f + 1.f;
                } else {
                    instanceInfo.Fatness = 0.f;
                    instanceInfo.Scaling = 1.f;
                }

                instanceInfo.World = finalWorld;
                instanceInfo.PrevWorld = finalWorld;
                // Update constantbuffer
                vsBufMPI.Update( &instanceInfo ).Bind();

                auto& VShader = g->GetActiveVS();
                if ( distance < 1000 && isMMS ) {
                    zCMorphMesh* mm = reinterpret_cast<zCMorphMesh*>( mvi->Visual );
                    // Only draw this as a morphmesh when rendering the main scene or when rendering as ghost
                    if ( g->GetRenderingStage() == DES_MAIN || g->GetRenderingStage() == DES_GHOST ) {
                        if ( updateState && mvi->LastAniUpdateFrame != now ) {
                            WorldConverter::UpdateMorphMeshVisual( mm, mvi );
                        }
                        DrawMorphMesh_Layered( mm, mvi->Meshes );
                        continue;
                    }
                }

                // Go through all materials registered here
                for ( auto const& itm : mvi->Meshes ) {
                    zCTexture* texture;
                    if ( itm.first && (texture = itm.first->GetAniTexture()) != nullptr ) {
                        if ( texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                            continue; // we cant determine if we need to draw this, alpha data is only available after loading a texture.
                        }

                        const bool needTex = texture != lastTex
                            && (texture->HasAlphaChannel() || itm.first->HasAlphaTest());

                        if ( needTex ) {
                            MyDirectDrawSurface7* surface = texture->GetSurface();
                            D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                            if ( engineTex ) {
                                engineTex->BindToPixelShader( 0 );
                                lastTex = texture;
                            }
                        } else if ( lastTex != g->GetWhiteTexture()->GetShaderResourceView().Get() ) {
                            g->GetWhiteTexture()->BindToPixelShader( 0 );
                            lastTex = g->GetWhiteTexture()->GetShaderResourceView().Get();
                        }
                    }

                    // Go through all meshes using that material
                    for ( unsigned int m = 0; m < itm.second.size(); m++ ) {
                        DrawMeshInfo_Layered( itm.first, itm.second[m] );
                    }
                }
            }
        }
    }

    RendererState.RendererInfo.FrameDrawnVobs++;
}


void GothicAPI::DrawTransparencyVobs() {
    ZoneScopedN( "GothicAPI::DrawTransparencyVobs" );
    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    if ( !TransparencyVobs.empty() ) {
        // Setup alpha blending
        RendererState.RasterizerState.SetDefault();
        RendererState.RasterizerState.SetDirty();
        RendererState.BlendState.SetAlphaBlending();
        RendererState.BlendState.SetDirty();
        RendererState.DepthState.SetDefault();
        RendererState.DepthState.SetDirty();
    }

    auto psBufGAI = g->GetShaderManager().GetPShader( PShaderID::PS_Transparency )->GetBuffer( "GhostAlphaInfo" );


    VS_ExConstantBuffer_PerInstance cbPerInstance;
    while ( !TransparencyVobs.empty() ) {
        auto const& TransVobInfo = TransparencyVobs.front();

        if ( TransVobInfo.skeletalVob ) {
            // We need to do Z-prepass first
            g->UnbindActivePS();
            D3D11PipelineStateCache::SetPixelShader( g->GetContext().Get(), nullptr );
            DrawSkeletalMeshVob( TransVobInfo.skeletalVob, TransVobInfo.distance );
            RendererState.RendererInfo.FrameDrawnVobs--; // Don't calculate prepass as drawn vob

            // Now actually draw mesh using transparency pixel shader
            g->SetActivePixelShader( PShaderID::PS_TransparencySkel );
            g->BindActivePixelShader();

            // Update transparency alpha information
            GhostAlphaConstantBuffer gacb = {};
            gacb.GA_ViewportSize = float2( Engine::GraphicsEngine->GetResolution().x, Engine::GraphicsEngine->GetResolution().y );
            gacb.GA_Alpha = TransVobInfo.alpha;
            gacb.GA_LightingScale = 1.0f;
            gacb.GA_LightingTint = float3( 1.0f, 1.0f, 1.0f );
            psBufGAI.Update( &gacb ).Bind();
            DrawSkeletalMeshVob( TransVobInfo.skeletalVob, TransVobInfo.distance, false );
        } else if ( TransVobInfo.normalVob ) {
            g->SetActiveVertexShader( VShaderID::VS_Ex );
            g->SetupVS_ExMeshDrawCall();
            
            TransVobInfo.normalVob->UpdateVobConstantBuffer( cbPerInstance );
            g->GetActiveVS()->GetBuffer( 1 ).Update(&cbPerInstance, sizeof(cbPerInstance)).Bind();

            // We need to do Z-prepass first
            g->UnbindActivePS();
            D3D11PipelineStateCache::SetPixelShader( g->GetContext().Get(), nullptr );

            for ( auto const& materialMesh : TransVobInfo.normalVob->VisualInfo->Meshes ) {
                if ( materialMesh.first && materialMesh.first->GetTexture() ) {
                    if ( materialMesh.first->GetTexture()->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
                        materialMesh.first->GetTexture()->Bind( 0 );
                    }
                }

                for ( auto const& meshInfo : materialMesh.second ) {
                    g->DrawVertexBufferIndexed(
                        meshInfo->MeshVertexBuffer,
                        meshInfo->MeshIndexBuffer,
                        meshInfo->Indices.size() );
                }
            }
            RendererState.RendererInfo.FrameDrawnVobs--; // Don't calculate prepass as drawn vob

            // Now actually draw mesh using transparency pixel shader
            g->SetActivePixelShader( PShaderID::PS_Transparency );
            g->BindActivePixelShader();

            // Update transparency alpha information
            GhostAlphaConstantBuffer gacb = {};
            gacb.GA_ViewportSize = float2( Engine::GraphicsEngine->GetResolution().x, Engine::GraphicsEngine->GetResolution().y );
            gacb.GA_Alpha = TransVobInfo.alpha;
            gacb.GA_LightingScale = 1.0f;
            gacb.GA_LightingTint = float3( 1.0f, 1.0f, 1.0f );
            psBufGAI.Update( &gacb ).Bind();

            for ( auto const& materialMesh : TransVobInfo.normalVob->VisualInfo->Meshes ) {
                if ( materialMesh.first && materialMesh.first->GetTexture() ) {
                    if ( materialMesh.first->GetTexture()->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
                        materialMesh.first->GetTexture()->Bind( 0 );
                    }
                }

                for ( auto const& meshInfo : materialMesh.second ) {
                    g->DrawVertexBufferIndexed(
                        meshInfo->MeshVertexBuffer,
                        meshInfo->MeshIndexBuffer,
                        meshInfo->Indices.size() );
                }
            }
        }

        std::pop_heap( TransparencyVobs.begin(), TransparencyVobs.end(), CompareGhostDistance );
        TransparencyVobs.pop_back();
    }
}

void GothicAPI::DrawSkeletalVN() {
    while ( !VNSkeletalVobs.empty() ) {
        SkeletalVobInfo* vi = VNSkeletalVobs.back();

        RendererState.RasterizerState.SetDefault();
        RendererState.RasterizerState.SetDirty();
        RendererState.BlendState.SetAlphaBlending();
        RendererState.BlendState.SetDirty();
        RendererState.DepthState.SetDefault();
        RendererState.DepthState.SetDirty();

        D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

        zCModel* model = static_cast<zCModel*>(vi->Vob->GetVisual());

        if ( model && vi->VisualInfo ) {
            XMMATRIX scale = XMMatrixScalingFromVector( model->GetModelScaleXM() );

            XMMATRIX xmWorld = vi->Vob->GetWorldMatrixXM() * scale;
            XMFLOAT4X4 world; XMStoreFloat4x4( &world, xmWorld );

            float fatness = model->GetModelFatness();

            // Get the bone transforms
            static std::vector<XMFLOAT4X4> transforms;
            transforms.clear();
            model->GetBoneTransforms( &transforms );

            auto* skeletalVisual = static_cast<SkeletalMeshVisualInfo*>(vi->VisualInfo);
            if ( skeletalVisual->Ready.load( std::memory_order_acquire ) && !skeletalVisual->SkeletalMeshes.empty() ) {
                g->DrawSkeletalVertexNormals( vi, world, std::span( transforms ), 0xFFFFFF, fatness);
            }
        }

        VNSkeletalVobs.pop_back();
    }
}

/** Called when a particle system got removed */
void GothicAPI::OnParticleFXDeleted( zCParticleFX* pfx ) {
    // Remove this from our list
    size_t i = 0, end = ParticleEffectVobs.size();
    while ( i < end ) {
        zCVob* pfxVob = ParticleEffectVobs[i];
        if ( pfxVob->GetVisual() == reinterpret_cast<zCVisual*>(pfx) ) {
            DestroyParticleEffect( ParticleEffectVobs[i] );
            ParticleEffectVobs[i] = ParticleEffectVobs.back();
            ParticleEffectVobs.pop_back();
            --end;
        } else {
            ++i;
        }
    }
}


/** Draws a zCParticleFX */
void GothicAPI::DrawParticleFX( zCVob* source, zCParticleFX* fx, ParticleFrameData& data ) {
    // Update effects time
    fx->UpdateTime();

    // Maybe create more emitters?
    fx->CheckDependentEmitter();

    zTParticle* pfx = fx->GetFirstParticle();
    if ( pfx ) {
        // Get texture
        zCTexture* texture = nullptr;
        zCParticleEmitter* emitter = fx->GetEmitter();
        if ( !emitter ) {
            return;
        }
        if ( (texture = emitter->GetVisTexture( pfx )) != nullptr ) {
            // Check if it's loaded
            if ( texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                return;
            }
        } else {
            return;
        }

        // Resolve the texture before creating any PFX mesh data. This is the
        // single authoritative suppression point for the obsolete WaterRing
        // visual while its particle simulation continues.
        const bool suppressLegacyWaterRing = IsLegacyWaterRingTexture( texture );
        if ( emitter->GetVisShpType() == 5 && !suppressLegacyWaterRing
            && ParticleEffectProgMeshes.find(source) == ParticleEffectProgMeshes.end() ) {
            AddParticleEffect( source );
        }

        // Keep the legacy PFX simulation alive, but do not build render data
        // for its obsolete WaterRing texture.
        const bool waterfallParticle =
            IsWaterfallParticleTexture( texture )
            || IsWaterfallParticleVob( source );
        const int sourceBlendMode = static_cast<int>(fx->GetEmitter()->GetVisAlphaFunc());
        const int blendMode = sourceBlendMode;
        const bool alphaTestParticle = (blendMode == zRND_ALPHA_FUNC_NONE || blendMode == zRND_ALPHA_FUNC_TEST)
            || HasTextureNamePrefix( texture, "leaf" );

        const bool groundFogParticle =
            IsGroundFogParticleVob( source )
            || IsGroundFogParticleTexture( texture );

        const bool soapFoamParticle =
            HasTextureNamePrefix( texture, "soapfoam" );

        const bool dustParticle =
            HasTextureNamePrefix( texture, "dust" )
            || HasTextureNamePrefix( texture, "stomperdust" );

        const bool smokeOrFogParticle =
            groundFogParticle
            || IsSmokeParticleVob( source )
            || IsSmokeParticleTexture( texture );
        const bool emissiveParticle = !groundFogParticle && !waterfallParticle
            && IsEmissiveParticleTexture( texture, sourceBlendMode );
        const bool isSmokeParticle = !alphaTestParticle
            && !waterfallParticle
            && !groundFogParticle
            && smokeOrFogParticle;
        const ParticleBatchKey batchKey = { texture, blendMode };

        std::vector<ParticleInstanceInfo>* part = nullptr;
        if ( !suppressLegacyWaterRing ) {
            // Blend mode is part of the batch key because Gothic reuses particle textures
            // across effects with incompatible blend states (for example LAVAFOG and smoke).
            ParticleRenderInfo& inf = FrameParticleInfo[batchKey];
            const auto& rendererSettings = RendererState.RendererSettings;
            const bool particleDarkeningActive = rendererSettings.EnableParticleLighting
                && rendererSettings.ParticleLightingStrength > 0.0f;
            inf.TextureOverrideRequired = false;
            inf.TextureOverride = particleDarkeningActive
                ? GetParticleLightingTextureReplacement(
                    texture, &inf.TextureOverrideRequired )
                : nullptr;
            inf.IsWaterfall = waterfallParticle;

            switch ( blendMode ) {
            case zRND_ALPHA_FUNC_ADD:
                inf.BlendState.SetAdditiveBlending();
                inf.BlendMode = zRND_ALPHA_FUNC_ADD;
                break;

            case zRND_ALPHA_FUNC_MUL:
                inf.BlendState.SetModulateBlending();
                inf.BlendMode = zRND_ALPHA_FUNC_MUL;
                break;

            case zRND_ALPHA_FUNC_NONE:
            case zRND_ALPHA_FUNC_TEST:
                inf.BlendState.SetAlphaBlending();
                inf.BlendMode = blendMode;
                break;

            default:
                inf.BlendState.SetAlphaBlending();
                inf.BlendMode = zRND_ALPHA_FUNC_BLEND;
                break;
            }

            part = &FrameParticles[batchKey];
        }

        // Check for kill
        zTParticle* kill = nullptr;
        zTParticle* p = nullptr;

        for ( ;;) {
            kill = pfx;
            if ( kill && (kill->LifeSpan < *fx->GetPrivateTotalTime()) ) {
                if ( kill->PolyStrip )
                    zCObject_Release( kill->PolyStrip ); // TODO: MEMLEAK RIGHT HERE!

                pfx = kill->Next;
                fx->SetFirstParticle( pfx );

                kill->Next = *reinterpret_cast<zTParticle**>(GothicMemoryLocations::GlobalObjects::s_globFreePart);
                *reinterpret_cast<zTParticle**>(GothicMemoryLocations::GlobalObjects::s_globFreePart) = kill;
                continue;
            }
            break;
        }

        for ( p = pfx; p; p = p->Next ) {
            for ( ;;) {
                kill = p->Next;
                if ( kill && (kill->LifeSpan < *fx->GetPrivateTotalTime()) ) {
                    if ( kill->PolyStrip )
                        zCObject_Release( kill->PolyStrip );

                    p->Next = kill->Next;
                    kill->Next = *reinterpret_cast<zTParticle**>(GothicMemoryLocations::GlobalObjects::s_globFreePart);
                    *reinterpret_cast<zTParticle**>(GothicMemoryLocations::GlobalObjects::s_globFreePart) = kill;
                    continue;
                }
                break;
            }

            if ( p->PolyStrip && !suppressLegacyWaterRing ) {
                PolyStripVisuals.insert( p->PolyStrip );
            };

            if ( suppressLegacyWaterRing ) {
                fx->UpdateParticle( p );
                continue;
            }

            // Generate instance info
            part->emplace_back();
            ParticleInstanceInfo& ii = part->back();
            ii.scale = float3( p->Size.x, p->Size.y, 0.f );

            // Construct world matrix
            int visAlignment = fx->GetEmitter()->GetVisAlignment();
            if ( alphaTestParticle || (!emissiveParticle && IsLargeAreaParticleVob( source, false )) ) {
                visAlignment = 0;
            }
            ii.drawMode = visAlignment;
            if ( fx->GetEmitter()->GetVisIsQuadPoly() ) {
                ii.drawMode += 10;
            }

            float4 color;
            color.x = p->Color.x / 255.0f;
            color.y = p->Color.y / 255.0f;
            color.z = p->Color.z / 255.0f;

            if ( fx->GetEmitter()->GetVisTexAniIsLooping() != 2 ) { // 2 seems to be some magic case with sinus smoothing
                color.w = std::min( p->Alpha, 255.0f ) / 255.0f;
            } else {
                color.w = std::min( (zCParticleFX::SinSmooth( fabs( (p->Alpha - fx->GetEmitter()->GetVisAlphaStart()) * fx->GetEmitter()->GetAlphaDist() ) ) * p->Alpha) / 255.0f, 1.0f );
            }

            color.w = std::max( color.w, 0.0f );
            if ( alphaTestParticle ) {
                // Particles with visalphafunc NONE or TEST (and solid matter like leaves) are solid.
                // Keep alpha solid; particle lifespan is visually governed by size shrink.
                color.w = 1.0f;
            } else if ( groundFogParticle ) {
                // The particle VS gamma-encodes alpha for legacy effects. Undo it
                // here for translucent ground fog so its original linear emitter opacity survives.
                color.w = std::pow( color.w, 1.0f / 2.2f );
            }

            ii.position = p->PositionWS;
            ii.color = color;
            ii.velocity = p->Vel;
            // Values above one are scoped markers; the shaders still use full
            // lighting strength but select separate night floors for dense
            // ground fog and water particles.
            ii.particleLightingScale = emissiveParticle ? -1.0f
                : (groundFogParticle ? 2.0f
                : (waterfallParticle ? 3.0f
                : (alphaTestParticle ? 4.0f
                : (isSmokeParticle ? 5.0f
                : (soapFoamParticle ? 6.0f
                : (dustParticle ? 7.0f : 1.0f))))));

            if ( fx->GetEmitter()->GetVisAlignment() == 2 ) {
                if ( zCVob* connectedVob = fx->GetConnectedVob() ) {
                    XMFLOAT4X4* worldMatrix = connectedVob->GetWorldMatrixPtr();
                    ii.scale = float3( worldMatrix->m[0][0] * p->Size.x, worldMatrix->m[1][0] * p->Size.x, worldMatrix->m[2][0] * p->Size.x );
                    ii.velocity = float3( worldMatrix->m[0][2] * p->Size.y, worldMatrix->m[1][2] * p->Size.y, worldMatrix->m[2][2] * p->Size.y );
                }
            }

            fx->UpdateParticle( p );
        }
    }

    // Create new particles?
    fx->CreateParticlesUpdateDependencies();

    if ( fx->GetVisualDied() ) {
        if ( zCVob* connectedVob = fx->GetConnectedVob() ) {
            // delete FX, it will be invalid after this call!
            connectedVob->GetHomeWorld()->RemoveVob( connectedVob );
        }
    } else {
        zCParticleFX::GetStaticPFXList()->TouchPfx( fx );
    }
}


/** Debugging */
void GothicAPI::DrawTriangle( float3 pos = { 0.0f,0.0f,0.0f } ) {
    D3D11VertexBuffer* vxb;
    Engine::GraphicsEngine->CreateVertexBuffer( &vxb );
    vxb->Init( nullptr, 6 * sizeof( ExVertexStruct ), D3D11VertexBuffer::EBindFlags::B_VERTEXBUFFER, D3D11VertexBuffer::EUsageFlags::U_DYNAMIC, D3D11VertexBuffer::CA_WRITE );

    ExVertexStruct vx[6];
    ZeroMemory( vx, sizeof( vx ) );

    float scale = 50.0f;
    vx[0].Position = float3( 0.0f, 0.5f * scale, 0.0f );
    vx[1].Position = float3( 0.45f * scale, -0.5f * scale, 0.0f );
    vx[2].Position = float3( -0.45f * scale, -0.5f * scale, 0.0f );

    vx[0].Color = float4( 1, 0, 0, 1 ).ToDWORD();
    vx[1].Color = float4( 0, 1, 0, 1 ).ToDWORD();
    vx[2].Color = float4( 0, 0, 1, 1 ).ToDWORD();

    vx[3].Position = vx[0].Position;
    vx[5].Position = vx[1].Position;
    vx[4].Position = vx[2].Position;

    vx[3].Color = vx[0].Color;
    vx[5].Color = vx[1].Color;
    vx[4].Color = vx[2].Color;

    for ( int i = 0; i < 6; i++ ) {
        vx[i].Position.x += pos.x;
        vx[i].Position.y += pos.y;
        vx[i].Position.z += pos.z;
    }

    vxb->UpdateBuffer( vx );

    Engine::GraphicsEngine->DrawVertexBuffer( vxb, 6 );

    delete vxb;
}

/** Sets the Projection matrix */
void XM_CALLCONV GothicAPI::SetProjTransformXM( const XMMATRIX proj ) {
    XMStoreFloat4x4( &RendererState.TransformState.TransformProj, proj );
}

/** Sets the Projection matrix */
XMFLOAT4X4 GothicAPI::GetProjTransform() {
    return RendererState.TransformState.TransformProj;
}

/** Sets the world matrix */
void XM_CALLCONV GothicAPI::SetWorldTransformXM( XMMATRIX world, bool transpose ) {
    if ( transpose )
        XMStoreFloat4x4( &RendererState.TransformState.TransformWorld, XMMatrixTranspose( world ) );
    else
        XMStoreFloat4x4( &RendererState.TransformState.TransformWorld, world );
}

/** Sets the world matrix */
void XM_CALLCONV GothicAPI::SetViewTransformXM( XMMATRIX view, bool transpose ) {
    if ( transpose )
        XMStoreFloat4x4( &RendererState.TransformState.TransformView, XMMatrixTranspose( view ) );
    else
        XMStoreFloat4x4( &RendererState.TransformState.TransformView, view );
}

/** Sets the world matrix */
void GothicAPI::SetViewTransform( const XMFLOAT4X4& view, bool transpose ) {
    if ( transpose )
        XMStoreFloat4x4( &RendererState.TransformState.TransformView, XMMatrixTranspose( XMLoadFloat4x4( &view ) ) );
    else
        RendererState.TransformState.TransformView = view;
}

/** Sets the world matrix */
void GothicAPI::SetWorldViewTransform( const XMFLOAT4X4& world, const XMFLOAT4X4& view ) {
    RendererState.TransformState.TransformWorld = world;
    RendererState.TransformState.TransformView = view;
}

/** Sets the world matrix */
void XM_CALLCONV  GothicAPI::SetWorldViewTransform( XMMATRIX world, CXMMATRIX view ) {
    XMStoreFloat4x4( &RendererState.TransformState.TransformWorld, world );
    XMStoreFloat4x4( &RendererState.TransformState.TransformView, view );
}

/** Sets the world matrix */
void GothicAPI::ResetWorldTransform() {
    XMStoreFloat4x4( &RendererState.TransformState.TransformWorld, XMMatrixTranspose( XMMatrixIdentity() ) );
}

/** Sets the world matrix */
void GothicAPI::ResetViewTransform() {
    XMStoreFloat4x4( &RendererState.TransformState.TransformView, XMMatrixTranspose( XMMatrixIdentity() ) );
}

/** Returns the wrapped world mesh */
MeshInfo* GothicAPI::GetWrappedWorldMesh() {
    return WrappedWorldMesh;
}

/** Returns the baked shoreline field for coastal waves and foam */
ShoreField* GothicAPI::GetShoreField() {
    if ( !ShoreFieldBaked ) {
        ShoreFieldBaked = true;
        ShoreFieldData = ShoreField::Bake( WorldSections );
    }
    return ShoreFieldData.get();
}

/** Returns the loaded sections */
std::map<int, std::map<int, WorldMeshSectionInfo>>& GothicAPI::GetWorldSections() {
    return WorldSections;
}

static bool TraceWorldMeshBoxCmp( const std::pair<WorldMeshSectionInfo*, float>& a, const std::pair<WorldMeshSectionInfo*, float>& b ) {
    return a.second > b.second;
}

/** Traces vobs with static mesh visual */
VobInfo* GothicAPI::TraceStaticMeshVobsBB( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit, zCMaterial** hitMaterial ) {
    float closest = FLT_MAX;

    std::list<VobInfo*> hitBBs;

    XMFLOAT3 min;
    XMFLOAT3 max;

    for ( auto& [vob, vobInfo] : VobMap ) {
        XMMATRIX world = XMMatrixTranspose( XMLoadFloat4x4( vob->GetWorldMatrixPtr() ) );
        XMStoreFloat3( &min, XMVector3TransformCoord( XMLoadFloat3( &vobInfo->VisualInfo->BBox.Min ), world ) );
        XMStoreFloat3( &max, XMVector3TransformCoord( XMLoadFloat3( &vobInfo->VisualInfo->BBox.Max ), world ) );

        float t = 0;
        if ( Toolbox::IntersectBox( min, max, origin, dir, t ) ) {
            if ( t < closest ) {
                closest = t;
                hitBBs.push_back( vobInfo );
            }
        }
    }

    // Now trace the actual triangles to find the real hit

    closest = FLT_MAX;
    zCMaterial* closestMaterial = nullptr;
    VobInfo* closestVob = nullptr;
    XMFLOAT3 localOrigin;
    XMFLOAT3 localDir;

    for ( VobInfo* vobInfo : hitBBs ) {
        XMMATRIX invWorld = XMMatrixInverse( nullptr, XMMatrixTranspose( XMLoadFloat4x4( vobInfo->Vob->GetWorldMatrixPtr() ) ) );
        XMStoreFloat3( &localOrigin, XMVector3TransformCoord( XMLoadFloat3( &origin ), invWorld ) );
        XMStoreFloat3( &localDir, XMVector3TransformNormal( XMLoadFloat3( &dir ), invWorld ) );

        zCMaterial* hitMat = nullptr;
        float t = TraceVisualInfo( localOrigin, localDir, vobInfo->VisualInfo, &hitMat );
        if ( t > 0.0f && t < closest ) {
            closest = t;
            closestVob = vobInfo;
            closestMaterial = hitMat;
        }
    }

    if ( closest == FLT_MAX )
        return nullptr;

    if ( hitMaterial )
        *hitMaterial = closestMaterial;

    XMStoreFloat3( &hit, XMLoadFloat3( &origin ) + XMLoadFloat3( &dir ) * closest );

    return closestVob;
}

SkeletalVobInfo* GothicAPI::TraceSkeletalMeshVobsBB( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit ) {
    float closest = FLT_MAX;
    SkeletalVobInfo* vob = nullptr;
    XMFLOAT3 BBoxlocal_min;
    XMFLOAT3 BBoxlocal_max;

    for ( auto const& it : SkeletalMeshVobs ) {
        float t = 0;
        XMStoreFloat3( &BBoxlocal_min, XMVectorSet( it->Vob->GetBBoxLocal().Min.x, it->Vob->GetBBoxLocal().Min.y, it->Vob->GetBBoxLocal().Min.z, 0 ) + it->Vob->GetPositionWorldXM() );
        XMStoreFloat3( &BBoxlocal_max, XMVectorSet( it->Vob->GetBBoxLocal().Max.x, it->Vob->GetBBoxLocal().Max.y, it->Vob->GetBBoxLocal().Max.z, 0 ) + it->Vob->GetPositionWorldXM() );
        if ( Toolbox::IntersectBox( BBoxlocal_min, BBoxlocal_max, origin, dir, t ) ) {
            if ( t < closest ) {
                closest = t;
                vob = it;
            }
        }
    }

    if ( closest == FLT_MAX )
        return nullptr;

    XMStoreFloat3( &hit, XMLoadFloat3( &origin ) + XMLoadFloat3( &dir ) * closest );

    return vob;
}

float GothicAPI::TraceVisualInfo( const XMFLOAT3& origin, const XMFLOAT3& dir, BaseVisualInfo* visual, zCMaterial** hitMaterial ) {
    float u, v, t;
    float closest = FLT_MAX;

    for ( auto const& it : visual->Meshes ) {
        for ( unsigned int m = 0; m < it.second.size(); m++ ) {
            MeshInfo* mesh = it.second[m];

            for ( unsigned int i = 0; i < mesh->Indices.size(); i += 3 ) {
                if ( Toolbox::IntersectTri( *mesh->Vertices[mesh->Indices[i]].Position.toXMFLOAT3(),
                    *mesh->Vertices[mesh->Indices[i + 1]].Position.toXMFLOAT3(),
                    *mesh->Vertices[mesh->Indices[i + 2]].Position.toXMFLOAT3(),
                    origin, dir, u, v, t ) ) {
                    if ( t > 0 && t < closest ) {
                        closest = t;

                        if ( hitMaterial )
                            *hitMaterial = it.first;
                    }
                }
            }
        }
    }

    return closest == FLT_MAX ? -1.0f : closest;
}

/** Traces the worldmesh and returns the hit-location */
static bool IsTraceTriangleIndoor( const MeshInfo* mesh, unsigned int firstIndex ) {
    if ( !mesh || firstIndex + 2 >= mesh->Indices.size() ) {
        return false;
    }

    const DWORD c0 = mesh->Vertices[mesh->Indices[firstIndex]].Color;
    const DWORD c1 = mesh->Vertices[mesh->Indices[firstIndex + 1]].Color;
    const DWORD c2 = mesh->Vertices[mesh->Indices[firstIndex + 2]].Color;
    const unsigned int a0 = (c0 >> 24) & 0xFFu;
    const unsigned int a1 = (c1 >> 24) & 0xFFu;
    const unsigned int a2 = (c2 >> 24) & 0xFFu;
    return (a0 + a1 + a2) < (128u * 3u);
}

bool GothicAPI::TraceWorldMesh( const XMFLOAT3& origin, const XMFLOAT3& dir, XMFLOAT3& hit, std::string* hitTextureName, XMFLOAT3* hitTriangle, MeshInfo** hitMesh, zCMaterial** hitMaterial, bool* hitTriangleIndoor, bool useSectionBVH ) {
    const int maxSections = 2;
    float closest = FLT_MAX;
    if ( hitTriangleIndoor ) {
        *hitTriangleIndoor = false;
    }
    std::list<std::pair<WorldMeshSectionInfo*, float>> hitSections;

    auto appendHitSection = [&]( WorldMeshSectionInfo& section ) {
        if ( section.WorldMeshes.empty() )
            return;

        float t = 0.0f;
        if ( Toolbox::PositionInsideBox( origin, section.BoundingBox.Min, section.BoundingBox.Max )
            || Toolbox::IntersectBox( section.BoundingBox.Min, section.BoundingBox.Max, origin, dir, t ) ) {
            if ( t < maxSections * WORLD_SECTION_SIZE )
                hitSections.push_back( std::make_pair( &section, t ) );
        }
    };

    if ( useSectionBVH && WorldSectionBVHValid && !WorldSectionBVHNodes.empty() ) {
        // City-window validation performs thousands of short world rays. Use
        // the already-built section BVH only for that opt-in path; the normal
        // TraceWorldMesh callers retain their original full section scan.
        auto visitNode = [&]( auto&& self, uint32_t nodeIndex ) -> void {
            if ( nodeIndex >= WorldSectionBVHNodes.size() )
                return;

            const WorldSectionBVHNode& node = WorldSectionBVHNodes[nodeIndex];
            const XMFLOAT3 nodeMin(
                node.Bounds.Center.x - node.Bounds.Extents.x,
                node.Bounds.Center.y - node.Bounds.Extents.y,
                node.Bounds.Center.z - node.Bounds.Extents.z );
            const XMFLOAT3 nodeMax(
                node.Bounds.Center.x + node.Bounds.Extents.x,
                node.Bounds.Center.y + node.Bounds.Extents.y,
                node.Bounds.Center.z + node.Bounds.Extents.z );
            float nodeDistance = 0.0f;
            if ( !Toolbox::PositionInsideBox( origin, nodeMin, nodeMax )
                && !Toolbox::IntersectBox( nodeMin, nodeMax, origin, dir, nodeDistance ) ) {
                return;
            }
            if ( nodeDistance >= maxSections * WORLD_SECTION_SIZE )
                return;

            if ( node.IsLeaf() ) {
                const uint32_t leafEnd = std::min<uint32_t>(
                    node.LeafStart + node.LeafCount,
                    static_cast<uint32_t>(WorldSectionBVHSections.size()) );
                for ( uint32_t i = node.LeafStart; i < leafEnd; ++i ) {
                    if ( WorldSectionBVHSections[i] )
                        appendHitSection( *WorldSectionBVHSections[i] );
                }
                return;
            }

            self( self, node.LeftChild );
            self( self, node.RightChild );
        };

        visitNode( visitNode, 0u );
    } else {
        // Trace bounding-boxes first. This is the original fallback for all
        // regular traces and for worlds without a valid section BVH.
        for ( auto&& itx : WorldSections ) {
            for ( auto&& ity : itx.second ) {
                appendHitSection( ity.second );
            }
        }
    }
    // Distance-sort
    hitSections.sort( TraceWorldMeshBoxCmp );

    int numProcessed = 0;
    for ( auto const& bit : hitSections ) {
        for ( auto it = bit.first->WorldMeshes.begin(); it != bit.first->WorldMeshes.end(); ++it ) {
            float u, v, t;

            for ( unsigned int i = 0; i < it->second->Indices.size(); i += 3 ) {
                if ( Toolbox::IntersectTri( *it->second->Vertices[it->second->Indices[i]].Position.toXMFLOAT3(),
                    *it->second->Vertices[it->second->Indices[i + 1]].Position.toXMFLOAT3(),
                    *it->second->Vertices[it->second->Indices[i + 2]].Position.toXMFLOAT3(),
                    origin, dir, u, v, t ) ) {
                    if ( t > 0 && t < closest ) {
                        closest = t;

                        if ( hitTriangle ) {
                            hitTriangle[0] = *it->second->Vertices[it->second->Indices[i]].Position.toXMFLOAT3();
                            hitTriangle[1] = *it->second->Vertices[it->second->Indices[i + 1]].Position.toXMFLOAT3();
                            hitTriangle[2] = *it->second->Vertices[it->second->Indices[i + 2]].Position.toXMFLOAT3();
                        }

                        if ( hitMesh ) {
                            *hitMesh = it->second;
                        }

                        if ( hitMaterial ) {
                            *hitMaterial = it->first.Material;
                        }

                        if ( hitTriangleIndoor ) {
                            *hitTriangleIndoor = IsTraceTriangleIndoor( it->second, i );
                        }

                        if ( hitTextureName && it->first.Material && it->first.Material->GetTexture() )
                            *hitTextureName = it->first.Material->GetTexture()->GetNameWithoutExt();
                    }
                }
            }

            numProcessed++;

            if ( numProcessed == maxSections && closest != FLT_MAX )
                break;
        }
    }
    if ( closest == FLT_MAX )
        return false;


    XMStoreFloat3( &hit, XMLoadFloat3( &origin ) + XMLoadFloat3( &dir ) * closest );

    return true;
}

/** Unprojects a pixel-position on the screen */
void XM_CALLCONV GothicAPI::UnprojectXM(float2 p, XMVECTOR& worldPos, XMVECTOR& worldDir) {
    worldPos = g_XMZero;
    worldDir = g_XMZero;
    if ( Engine::IsShuttingDown() || !Engine::GraphicsEngine ) {
        return;
    }

    const auto res = Engine::GraphicsEngine->GetBackbufferResolution();
    zCCamera* camera = zCCamera::GetCamera();
    if ( !camera || res.x <= 0 || res.y <= 0 ) {
        return;
    }

    XMMATRIX proj    = XMMatrixTranspose(XMLoadFloat4x4(&RendererState.TransformState.TransformProj));
    XMMATRIX invView = XMMatrixTranspose(XMLoadFloat4x4(&camera->GetTransformDX( zCCamera::ETransformType::TT_VIEW_INV )));

    const float ux = (((2.0f * p.x) / res.x) - 1.0f) / XMVectorGetX(proj.r[0]);
    const float uy = -(((2.0f * p.y) / res.y) - 1.0f) / XMVectorGetY(proj.r[1]);
    XMVECTOR u = XMVectorSet(ux, uy, 1.0f, 0.0f);

    XMVECTOR wPos = XMVector3TransformCoord(u, invView);
    worldPos = wPos;

    XMVECTOR dir  = XMVector3Normalize(u);
    dir = XMVector3TransformNormal(dir, invView);
    worldDir = dir;
}

/** Unprojects the current cursor */
XMVECTOR GothicAPI::UnprojectCursorXM() {
    XMVECTOR mPos, mDir;
    POINT p = GetCursorPosition();

    Engine::GAPI->UnprojectXM( float2(static_cast<float>(p.x), static_cast<float>(p.y)), mPos, mDir );

    return mDir;
}

/** Returns the current cameraposition */
XMFLOAT3 GothicAPI::GetCameraPosition() {
    if ( CameraReplacementPtr )
        return CameraReplacementPtr->PositionReplacement;

    oCGame* game = oCGame::GetGame();
    zCVob* cameraVob = game ? game->_zCSession_camVob : nullptr;
    return cameraVob ? cameraVob->GetPositionWorld() : XMFLOAT3( 0, 0, 0 );
}
/** Returns the current cameraposition */
FXMVECTOR GothicAPI::GetCameraPositionXM() {
    if ( CameraReplacementPtr )
        return XMLoadFloat3( &CameraReplacementPtr->PositionReplacement );

    oCGame* game = oCGame::GetGame();
    zCVob* cameraVob = game ? game->_zCSession_camVob : nullptr;
    return cameraVob ? cameraVob->GetPositionWorldXM() : g_XMZero;
}

zTCam_ClipType GothicAPI::GetCameraBBox3DInFrustum( const zTBBox3D& box, int clipFlags ) {
    if ( CameraReplacementPtr ) {
        auto result = CameraReplacementPtr->frustum.Contains(box);
        if ( result == ContainmentType::DISJOINT )
            return zTCam_ClipType::ZTCAM_CLIPTYPE_OUT;
        if ( result == ContainmentType::INTERSECTS )
            return zTCam_ClipType::ZTCAM_CLIPTYPE_CROSSING;
        return zTCam_ClipType::ZTCAM_CLIPTYPE_IN;
    }

    oCGame* game = oCGame::GetGame();
    if ( !game || !game->_zCSession_camVob )
        return zTCam_ClipType::ZTCAM_CLIPTYPE_IN;

    if (auto cam = zCCamera::GetCamera(); cam) {
        return cam->BBox3DInFrustum(box, clipFlags);
    }
    
    return zTCam_ClipType::ZTCAM_CLIPTYPE_IN;
}

zTCam_ClipType GothicAPI::GetCameraBBox3DInFrustum( const zCVob* vob, int clipFlags, bool isLocalCamera ) {
    if ( !vob ) {
        return zTCam_ClipType::ZTCAM_CLIPTYPE_IN;
    }

    if ( CameraReplacementPtr ) {
        auto box = vob->GetBBox();
        return GetCameraBBox3DInFrustum(box, clipFlags);
    }
    if (auto cam = zCCamera::GetCamera(); cam) {
        auto box = isLocalCamera ? vob->GetBBoxLocal() : vob->GetBBox();
        return GetCameraBBox3DInFrustum(box, clipFlags);
    }
    
    return zTCam_ClipType::ZTCAM_CLIPTYPE_IN;
}


/** Returns the view matrix */
void GothicAPI::GetViewMatrix( XMFLOAT4X4* view ) {
    if ( !view ) {
        return;
    }

    if ( CameraReplacementPtr ) {
        *view = CameraReplacementPtr->ViewReplacement;
        return;
    }

    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        *view = camera->GetTransformDX( zCCamera::ETransformType::TT_VIEW );
    } else {
        XMStoreFloat4x4( view, XMMatrixIdentity() );
    }
}

/** Returns the view matrix */
XMMATRIX GothicAPI::GetViewMatrixXM() {
    if ( CameraReplacementPtr ) {
        return XMLoadFloat4x4( &CameraReplacementPtr->ViewReplacement );
    }
    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        return XMLoadFloat4x4( &camera->GetTransformDX( zCCamera::ETransformType::TT_VIEW ) );
    }
    return XMMatrixIdentity();
}

/** Returns the view matrix */
void GothicAPI::GetInverseViewMatrixXM( XMFLOAT4X4* invView ) {
    if ( !invView ) {
        return;
    }

    if ( CameraReplacementPtr ) {
        XMStoreFloat4x4( invView, XMMatrixInverse( nullptr, XMLoadFloat4x4( &CameraReplacementPtr->ViewReplacement ) ) );
        return;
    }

    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        *invView = camera->GetTransformDX( zCCamera::ETransformType::TT_VIEW_INV );
    } else {
        XMStoreFloat4x4( invView, XMMatrixIdentity() );
    }
}

/** Returns the projection-matrix in Column-Major format, with reversed depth buffer */
XMFLOAT4X4& GothicAPI::GetProjectionMatrix() {
    if ( CameraReplacementPtr ) {
        return CameraReplacementPtr->ProjectionReplacement;
    }

    // Reverse depth buffer with infinite far plane:
    // depth = NearClip / viewZ, where NearClip is fixed at 1.0 in engine units.
    constexpr float NearClip = 1.0f;
    RendererState.TransformState.TransformProj._33 = 0.0f;
    RendererState.TransformState.TransformProj._34 = NearClip;
    return RendererState.TransformState.TransformProj;
}

/** Returns the GSky-Object */
GSky* GothicAPI::GetSky() const {
    return SkyRenderer.get();
}

/** Returns the inventory */
GInventory* GothicAPI::GetInventory() {
    return Inventory.get();
}

/** Returns the far Z */
float GothicAPI::GetFarZ() {
    oCGame* game = oCGame::GetGame();
    zCWorld* world = game ? game->_zCSession_world : nullptr;
    zCSkyController_Outdoor* sc = world ? world->GetSkyControllerOutdoor() : nullptr;
    return sc ? sc->GetFarZ() : RendererState.RendererInfo.FarPlane;
}

/** Returns the fog-color */
FXMVECTOR GothicAPI::GetFogColor() {
    FXMVECTOR FogColorMod = XMLoadFloat3( RendererState.RendererSettings.FogColorMod.toXMFLOAT3() );

    oCGame* game = oCGame::GetGame();
    zCWorld* world = game ? game->_zCSession_world : nullptr;
    zCSkyController_Outdoor* sc = world ? world->GetSkyControllerOutdoor() : nullptr;

    // Only give the overridden color out if the flag is set
    if ( !sc || !sc->GetOverrideFlag() )

        return FogColorMod;

    const XMFLOAT3 overrideColor = sc->GetOverrideColor();
    XMVECTOR color = XMLoadFloat3( &overrideColor );

    // Clamp to length of 0.5f. Gothic does it at an intensity of 120 / 255.
    float len;
    XMStoreFloat( &len, XMVector3Length( color ) );
    if ( len > 0.5f ) {
        color = XMVector3Normalize( color ) * 0.5f;
        len = 0.5f;
    }

    // Mix these, so the fog won't get black at transitions
    color = XMVectorLerpV( FogColorMod, color, XMVectorSet( len * 2.0f, len * 2.0f, len * 2.0f, 0 ) );

    return color;
}

/** Returns true, if the game was paused */
bool GothicAPI::IsGamePaused() {
    oCGame* game = oCGame::GetGame();
    if ( !game )
        return true;

    return game->GetSingleStep();
}

/** Returns true while an in-game menu holds the game paused */
bool GothicAPI::IsIngameMenuPaused() {
    oCGame* game = oCGame::GetGame();
    return game && game->GetSingleStep();
}

/** Checks if a game is being saved now */
bool GothicAPI::IsSavingGameNow() {
    oCGame* game = oCGame::GetGame();
    if ( !game )
        return false;

    return (game->save_screen || (game->load_screen && game->inLevelChange));
}

/** Checks if a game is being saved or loaded now */
bool GothicAPI::IsInSavingLoadingState() {
    oCGame* game = oCGame::GetGame();
    if ( !game )
        return false;

    return (game->save_screen || game->load_screen);
}

/** Returns true if the game is overwriting the fog color with a fog-zone */
float GothicAPI::GetFogOverride() {
    oCGame* game = oCGame::GetGame();
    zCWorld* world = game ? game->_zCSession_world : nullptr;
    zCSkyController_Outdoor* sc = world ? world->GetSkyControllerOutdoor() : nullptr;

    // Catch invalid controller
    if ( !sc )
        return 0.0f;
    float veclenght;
    const XMFLOAT3 overrideColor = sc->GetOverrideColor();
    XMStoreFloat( &veclenght, XMVector3Length( XMLoadFloat3( &overrideColor ) ) );
    return sc->GetOverrideFlag() ? std::min( veclenght, 0.5f ) * 2.0f : 0.0f;
}

/** Draws the inventory */
void GothicAPI::DrawInventory( zCWorld* world, zCCamera& camera ) {
    Inventory->DrawInventory( world, camera );
}

LRESULT CALLBACK GothicAPI::GothicWndProc(
    HWND hWnd,
    UINT msg,
    WPARAM wParam,
    LPARAM lParam
) {
    if ( Engine::GAPI ) {
        return Engine::GAPI->OnWindowMessage( hWnd, msg, wParam, lParam );
    }

    return DefWindowProc( hWnd, msg, wParam, lParam );
}

/** Sends a message to the original gothic-window */
void GothicAPI::SendMessageToGameWindow( UINT msg, WPARAM wParam, LPARAM lParam ) {
    if ( OriginalGothicWndProc ) {
        CallWindowProc( (WNDPROC)OriginalGothicWndProc, OutputWindow, msg, wParam, lParam );
    }
}

/** Message-Callback for the main window */
LRESULT GothicAPI::OnWindowMessage( HWND hWnd, UINT msg, WPARAM wParam, LPARAM lParam ) {
    // WM_DESTROY/WM_NCDESTROY are also used during window recreation. They
    // are not a safe point for dismantling renderer-owned world state.
    if ( msg == WM_CLOSE ) {
        Engine::OnShutDown();
        ExitProcess( 0 );
    }

    if ( Engine::IsShuttingDown() ) {
        if ( OriginalGothicWndProc ) {
            return CallWindowProc( (WNDPROC)OriginalGothicWndProc, hWnd, msg, wParam, lParam );
        }
        return DefWindowProc( hWnd, msg, wParam, lParam );
    }

    if ( !Engine::GraphicsEngine || !Engine::ImGuiHandle ) {
        if ( OriginalGothicWndProc ) {
            return CallWindowProc( (WNDPROC)OriginalGothicWndProc, hWnd, msg, wParam, lParam );
        }
        return DefWindowProc( hWnd, msg, wParam, lParam );
    }

    // Always notify ImGui and GraphicsEngine so focus, clipping, and UI states stay synchronized:
    Engine::ImGuiHandle->OnWindowMessage( hWnd, msg, wParam, lParam );
    Engine::GraphicsEngine->OnWindowMessage( hWnd, msg, wParam, lParam );

    // Handle renderer-specific hotkeys:
    if ( msg == WM_KEYDOWN ) {
        Engine::GraphicsEngine->OnKeyDown( wParam );
        if ( wParam == VK_F11 ) {
            Engine::GraphicsEngine->OnUIEvent( BaseGraphicsEngine::EUIEvent::UI_OpenSettings );
            return 0;
        }
        if ( wParam == VK_ESCAPE && Engine::ImGuiHandle->GetIsActive() ) {
            Engine::GraphicsEngine->OnUIEvent( BaseGraphicsEngine::EUIEvent::UI_ClosedSettings );
            return 0;
        }
    }

    // Disable any GDI painting that zengine might attempt over the D3D11 swapchain:
    if ( msg == WM_PAINT || msg == WM_NCPAINT ) {
        return DefWindowProc( hWnd, msg, wParam, lParam );
    }

#ifdef BUILD_SPACER
    if ( msg == WM_SIZE ) {
        // Reset resolution to window size
        Engine::GraphicsEngine->SetWindow( hWnd );
    }
    if ( msg == WM_RBUTTONDOWN ) {
        return 0; // Handled directly in spacer
    }
#endif

    // When settings or an interactive UI is active, consume gameplay input messages so the hero
    // doesn't attack/jump while interacting with the menu.
    // System, lifecycle, focus, and activation messages MUST always reach OriginalGothicWndProc!
    if ( Engine::ImGuiHandle->GetIsActive() ) {
        bool isInputMessage = false;
        switch ( msg ) {
            case WM_KEYDOWN:
            case WM_KEYUP:
            case WM_CHAR:
            case WM_DEADCHAR:
            case WM_SYSCHAR:
            case WM_UNICHAR:
            case WM_LBUTTONDOWN:
            case WM_LBUTTONUP:
            case WM_LBUTTONDBLCLK:
            case WM_RBUTTONDOWN:
            case WM_RBUTTONUP:
            case WM_RBUTTONDBLCLK:
            case WM_MBUTTONDOWN:
            case WM_MBUTTONUP:
            case WM_MBUTTONDBLCLK:
            case WM_MOUSEWHEEL:
            case WM_MOUSEHWHEEL:
            case WM_MOUSEMOVE:
                isInputMessage = true;
                break;
            case WM_SYSKEYDOWN:
            case WM_SYSKEYUP:
                // Do not block Alt+Tab (VK_TAB) or Alt+F4 (VK_F4) - Windows needs them:
                if ( wParam != VK_TAB && wParam != VK_F4 ) {
                    isInputMessage = true;
                }
                break;
            default:
                break;
        }

        if ( isInputMessage ) {
            return DefWindowProc( hWnd, msg, wParam, lParam );
        }
    }

    if ( OriginalGothicWndProc ) {
        return CallWindowProc( (WNDPROC)OriginalGothicWndProc, hWnd, msg, wParam, lParam );
    }
    return DefWindowProc( hWnd, msg, wParam, lParam );
}

/** Recursive helper function to draw the BSP-Tree */
void GothicAPI::DebugDrawTreeNode( zCBspBase* base, zTBBox3D boxCell, int clipFlags ) {
    if ( !LoadedWorldInfo || !LoadedWorldInfo->BspTree
        || !LoadedWorldInfo->BspTree->GetRootNode() ) {
        return;
    }

    auto camPos = GetCameraPosition();
    auto camPosXm = GetCameraPositionXM();
    while ( base ) {
        if ( clipFlags > 0 ) {
            float yMaxWorld = Engine::GAPI->GetLoadedWorldInfo()->BspTree->GetRootNode()->BBox3D.Max.y;

            zTBBox3D nodeBox = base->BBox3D;
            float nodeYMax = std::min( yMaxWorld, camPos.y );
            nodeYMax = std::max( nodeYMax, base->BBox3D.Max.y );
            nodeBox.Max.y = nodeYMax;

            zTCam_ClipType nodeClip = GetCameraBBox3DInFrustum( nodeBox, clipFlags );

            if ( nodeClip == ZTCAM_CLIPTYPE_OUT )
                return; // Nothig to see here. Discard this node and the subtree
        }

        if ( base->IsLeaf() ) {
            // Check if this leaf is inside the frustum
            if ( clipFlags > 0 && RendererState.RendererSettings.DebugSettings.Culling.CullBspSections ) {
                if ( GetCameraBBox3DInFrustum( base->BBox3D, clipFlags ) == ZTCAM_CLIPTYPE_OUT )
                    return;
            }

            zCBspLeaf* leaf = static_cast<zCBspLeaf*>(base);
            if ( !leaf->sectorIndex )
                return;

            Engine::GraphicsEngine->GetLineRenderer()->AddAABBMinMax( base->BBox3D.Min, base->BBox3D.Max );
            return;
        } else {
            zCBspNode* node = static_cast<zCBspNode*>(base);

            int	planeAxis = node->PlaneSignbits;

            boxCell.Min.y = node->BBox3D.Min.y;
            boxCell.Max.y = node->BBox3D.Min.y;

            zTBBox3D tmpbox = boxCell;
            XMVECTOR dotResult = XMVector3Dot( XMLoadFloat3( &node->Plane.Normal ), camPosXm );
            if ( XMVectorGetX( dotResult ) > node->Plane.Distance ) {
                if ( node->Front ) {
                    reinterpret_cast<float*>(&tmpbox.Min)[planeAxis] = node->Plane.Distance;
                    DebugDrawTreeNode( node->Front, tmpbox, clipFlags );
                }

                reinterpret_cast<float*>(&boxCell.Max)[planeAxis] = node->Plane.Distance;
                base = node->Back;
            } else {
                if ( node->Back ) {
                    reinterpret_cast<float*>(&tmpbox.Max)[planeAxis] = node->Plane.Distance;
                    DebugDrawTreeNode( node->Back, tmpbox, clipFlags );
                }

                reinterpret_cast<float*>(&boxCell.Min)[planeAxis] = node->Plane.Distance;
                base = node->Front;
            }
        }
    }
}

/** Draws the AABB for the BSP-Tree using the line renderer*/
void GothicAPI::DebugDrawBSPTree() {
    zCBspTree* tree = LoadedWorldInfo->BspTree;
    zCBspBase* root = tree->GetRootNode();

    // Recursively go through the tree and draw all nodes
    DebugDrawTreeNode( root, root->BBox3D );
}

/** Collects vobs using gothics BSP-Tree */
void GothicAPI::CollectVisibleVobs( 
    std::vector<VobInfo*>& vobs,
    std::vector<VobLightInfo*>& lights, 
    std::vector<SkeletalVobInfo*>& mobs, 
    EGothicCullFlags cullFlags,
    EBspTreeCollectFlags collectFlags,
    bool skipVobFrustumCull ) {
    ZoneScopedN( "GothicAPI::CollectVisibleVobsLegacy" );
    zCBspTree* tree = LoadedWorldInfo->BspTree;

    zCBspBase* rootBsp = tree->GetRootNode();
    Frustum frustum = Frustum::AlwaysContainingFrustum();
    XMMATRIX worldToClip = XMMatrixIdentity();
    bool haveCameraMatrices = false;
    if ( auto cam = zCCamera::GetCamera() ) {
        cam->Activate();

        // Row-Major view
        const auto& view = cam->trafoView;
        const auto& proj = cam->trafoProjection;
        const XMMATRIX mView = XMMatrixTranspose( XMLoadFloat4x4( &view ) );
        const XMMATRIX mProj = XMLoadFloat4x4( &proj );
        frustum.BuildPerspective( mView, mProj );
        worldToClip = mView * mProj;
        haveCameraMatrices = true;
    }

    if ( CameraReplacementPtr ) {
        LogError() << "Invalid usage of legacy API. Must not use this withCameraReplacementPtr.";
    }

    XMVECTOR cameraPosition = GetCameraPositionXM();
    // LegacyRenderQueueProxy marks every found item and only pushes unique ones.
    LegacyRenderQueueProxy renderQueue(vobs, lights, mobs );

    RndCullContext ctx;
    ctx.queue = &renderQueue;
    ctx.cameraPosition = GetCameraPosition();
    ctx.stage = RenderStage::STAGE_DRAW_WORLD;
    ctx.frustum = frustum;
    if ( haveCameraMatrices && PortalCuller.IsActive() ) {
        ZoneScopedN( "CVV: portal solve" );
        oCGame* game = oCGame::GetGame();
        PortalCuller.Solve( worldToClip, ctx.cameraPosition, game ? game->_zCSession_camVob : nullptr );
        ctx.portalCuller = &PortalCuller;
    }
    ctx.drawDistances.OutdoorVobs = RendererState.RendererSettings.OutdoorVobDrawRadius;
    ctx.drawDistances.OutdoorVobsSmall = RendererState.RendererSettings.OutdoorSmallVobDrawRadius;
    ctx.drawDistances.IndoorVobs = RendererState.RendererSettings.IndoorVobDrawRadius;
    ctx.drawDistances.VisualFX = RendererState.RendererSettings.GetEffectiveVisualFXDrawRadius();
    ctx.drawDistancesSq.OutdoorVobs = ctx.drawDistances.OutdoorVobs * ctx.drawDistances.OutdoorVobs;
    ctx.drawDistancesSq.OutdoorVobsSmall = ctx.drawDistances.OutdoorVobsSmall * ctx.drawDistances.OutdoorVobsSmall;
    ctx.drawDistancesSq.IndoorVobs = ctx.drawDistances.IndoorVobs * ctx.drawDistances.IndoorVobs;
    ctx.drawDistancesSq.VisualFX = ctx.drawDistances.VisualFX * ctx.drawDistances.VisualFX;
    ctx.drawFlags.DrawVOBs = RendererState.RendererSettings.DrawVOBs;
    ctx.drawFlags.DrawMobs = RendererState.RendererSettings.DrawMobs;
    ctx.drawFlags.EnableDynamicLighting = RendererState.RendererSettings.EnableDynamicLighting;
    ctx.drawFlags.CullVobs = RendererState.RendererSettings.DebugSettings.Culling.CullVobs;
    ctx.drawFlags.CollectIndoorVobs = true;
    ctx.drawFlags.CollectLargeVobs = true;
    ctx.drawFlags.CollectSmallVobs = true;
    ctx.drawFlags.CollectMobs = true;
    ctx.drawFlags.CollectLights = true;
    ctx.drawFlags.SkipVobFrustumCull = skipVobFrustumCull;
    CollectVisibleVobs( ctx );

    if ( RendererState.RendererSettings.SortRenderQueue ) {
        struct SortableVob {
            VobInfo* vob;
            float distSq;
        };
        static thread_local std::vector<SortableVob> sortList;
        sortList.clear();
        sortList.reserve( vobs.size() );

        for ( auto* v : vobs ) {
            float d = XMVectorGetX( XMVector3LengthSq( v->Vob->GetPositionWorldXM() - cameraPosition ) );
            sortList.push_back( { v, d } );
        }

        std::sort( sortList.begin(), sortList.end(), []( const SortableVob& a, const SortableVob& b ) {
            return a.distSq < b.distSq;
        } );
        for ( size_t i = 0; i < vobs.size(); ++i ) vobs[i] = sortList[i].vob;

        struct SortableSkeletalVob {
            SkeletalVobInfo* vob;
            float distSq;
        };
        static thread_local std::vector<SortableSkeletalVob> skelsortList;
        skelsortList.clear();
        skelsortList.reserve( mobs.size() );
        for ( auto* v : mobs ) {
            float d = XMVectorGetX( XMVector3LengthSq( v->Vob->GetPositionWorldXM() - cameraPosition ) );
            skelsortList.push_back( { v, d } );
        }

        std::sort( skelsortList.begin(), skelsortList.end(), []( const SortableSkeletalVob& a, const SortableSkeletalVob& b ) {
            return a.distSq < b.distSq;
        } );
        for ( size_t i = 0; i < mobs.size(); ++i ) mobs[i] = skelsortList[i].vob;
    }

    // Copy them into the target
    // they should be unique at this point.

    if ( collectFlags & COLLECT_MUTATE ) {
        const bool cityWindowFeatureReady = IsWorldRenderCacheReady();
        auto isWindowBackFacing = [&cameraPosition, cityWindowFeatureReady]( const VobInfo* window ) {
            if ( !cityWindowFeatureReady || !window
                || !window->CityWindowFacingInitialized )
                return false;

            // Keep the visible window pane for fifteen degrees beyond its geometric
            // edge. The associated world cutout has its own strict 0-degree
            // back-face gate in UpdateAndBindWindowCutouts().
            // Comparing squared values avoids a normalize/square-root per window.
            constexpr float BackfaceToleranceSinSq = 0.0669872981f; // sin(15 deg)^2
            const XMVECTOR toCamera = cameraPosition
                - XMLoadFloat3( &window->CityWindowCenter );
            const float facing = XMVectorGetX( XMVector3Dot(
                toCamera, XMLoadFloat3( &window->CityWindowFrontNormal ) ) );
            const float distanceSq = XMVectorGetX( XMVector3LengthSq( toCamera ) );
            return facing < 0.0f
                && facing * facing > distanceSq * BackfaceToleranceSinSq;
        };

        size_t visibleVobWriteIndex = 0;
        for ( VobInfo* it : renderQueue.vobs ) {
            if ( isWindowBackFacing( it ) ) {
                // Every supported window is governed solely by its real glass
                // face, so its untextured back never reaches the draw list.
                continue;
            }

            renderQueue.vobs[visibleVobWriteIndex++] = it;

            it->UpdateState();

            VobInstanceInfo vii = {};
            vii.world = it->WorldMatrix;
            vii.prevWorld = it->HasValidPrevMatrix ? it->PrevWorldMatrix : it->WorldMatrix;
            vii.color = it->GroundColor;
            if ( it->IndoorLightMask ) {
                // INSTANCE_COLOR is R8G8B8A8_UNORM. Keep RGB lighting and mark alpha as indoor.
                // This lets indoor point lights affect static indoor vobs/decorations like BSP polys.
                vii.color = (vii.color & 0x00FFFFFFu) | 0x0D000000u;
            }

            auto linkedEmissionLightIsEnabled = [&]( zCVobLight* light ) {
                if ( !light )
                    return false;
                const auto lightInfo = VobLightMap.find( light );
                if ( lightInfo == VobLightMap.end() || !lightInfo->second
                    || !light->IsEnabled() ) {
                    return false;
                }

                const float range = light->GetLightRange();
                return std::isfinite( range ) && range > 0.0f;
            };
            if ( IsWorldRenderCacheReady() && it->OilLampEmissionColor != 0u
                && (linkedEmissionLightIsEnabled( it->OilLampEmissionStaticLight )
                    || linkedEmissionLightIsEnabled( it->OilLampEmissionDynamicLight )) ) {
                // The color is captured when the world cache is built.
                vii.emissiveColor = it->OilLampEmissionColor;
            }
            vii.windStrenth = 0.0f;
            vii.canBeAffectedByPlayer = 0;

            zTAnimationMode aniMode = it->Vob->GetVisualAniMode();
            if ( aniMode != zVISUAL_ANIMODE_NONE ) {
                vii.canBeAffectedByPlayer = (!it->Vob->GetDynColl() ? 1.0f : 0.0f);
                ProcessVobAnimation( it->Vob, aniMode, vii );
            }
            auto* meshVisual = reinterpret_cast<MeshVisualInfo*>(it->VisualInfo);
            meshVisual->Instances.push_back( vii );
            meshVisual->InstanceVobs.push_back( it );
        }
        renderQueue.vobs.resize( visibleVobWriteIndex );

        if ( renderQueue.transparent.size() ) {
            TransparencyVobs.insert( TransparencyVobs.end(), 
                std::make_move_iterator(renderQueue.transparent.begin()), 
                std::make_move_iterator(renderQueue.transparent.end()) );
            // ignore dead items in renderQueue.transparent after move-insert

            // sort back to front
            std::sort( TransparencyVobs.begin(), TransparencyVobs.end(), CompareGhostDistance );
        }
    
        for ( auto vi : renderQueue.lights ) {
            if ( vi->IsEffectivelyEnabled() /*&& vob->GetShowVisual()*/ ) {
                vi->VisibleInFrame = true;
            }
        }
    }
}

void GothicAPI::BuildWorldSectionBVH() {
    ClearWorldSectionBVH();

    std::vector<WorldSectionBVHBuildPrimitive> primitives;
    primitives.reserve( 4096 );

    for ( auto& [_, byY] : WorldSections ) {
        for ( auto& [__, section] : byY ) {
            if ( !IsValidSectionBounds( section.BoundingBox ) ) {
                continue;
            }

            WorldSectionBVHBuildPrimitive primitive;
            primitive.Section = &section;
            primitive.Bounds = Frustum::BBoxFromzTBBox3D( section.BoundingBox );
            primitive.Center = primitive.Bounds.Center;
            primitives.push_back( primitive );
        }
    }

    if ( primitives.empty() ) {
        return;
    }

    std::vector<uint32_t> primitiveIndices( primitives.size() );
    std::iota( primitiveIndices.begin(), primitiveIndices.end(), 0u );

    WorldSectionBVHNodes.reserve( primitives.size() * 2 );
    WorldSectionBVHSections.reserve( primitives.size() );

    auto buildRecursive = [&]( auto&& self, uint32_t begin, uint32_t end ) -> uint32_t {
        const uint32_t nodeIndex = static_cast<uint32_t>(WorldSectionBVHNodes.size());
        WorldSectionBVHNodes.emplace_back();
        auto& node = WorldSectionBVHNodes.back();

        DirectX::BoundingBox bounds = primitives[primitiveIndices[begin]].Bounds;
        XMFLOAT3 centroidMin = primitives[primitiveIndices[begin]].Center;
        XMFLOAT3 centroidMax = centroidMin;

        for ( uint32_t i = begin + 1; i < end; ++i ) {
            const auto& primitive = primitives[primitiveIndices[i]];
            bounds = MergeBoundingBoxes( bounds, primitive.Bounds );

            centroidMin.x = std::min( centroidMin.x, primitive.Center.x );
            centroidMin.y = std::min( centroidMin.y, primitive.Center.y );
            centroidMin.z = std::min( centroidMin.z, primitive.Center.z );
            centroidMax.x = std::max( centroidMax.x, primitive.Center.x );
            centroidMax.y = std::max( centroidMax.y, primitive.Center.y );
            centroidMax.z = std::max( centroidMax.z, primitive.Center.z );
        }

        node.Bounds = bounds;

        const uint32_t primitiveCount = end - begin;
        const XMFLOAT3 centroidExtent(
            centroidMax.x - centroidMin.x,
            centroidMax.y - centroidMin.y,
            centroidMax.z - centroidMin.z );

        int splitAxis = 0;
        float axisExtent = centroidExtent.x;
        if ( centroidExtent.y > axisExtent ) {
            splitAxis = 1;
            axisExtent = centroidExtent.y;
        }
        if ( centroidExtent.z > axisExtent ) {
            splitAxis = 2;
            axisExtent = centroidExtent.z;
        }

        if ( primitiveCount <= WORLD_SECTION_BVH_LEAF_SIZE || axisExtent <= 0.001f ) {
            node.LeafStart = static_cast<uint32_t>(WorldSectionBVHSections.size());
            node.LeafCount = primitiveCount;
            for ( uint32_t i = begin; i < end; ++i ) {
                WorldSectionBVHSections.push_back( primitives[primitiveIndices[i]].Section );
            }
            return nodeIndex;
        }

        const uint32_t splitIndex = begin + primitiveCount / 2;
        std::nth_element(
            primitiveIndices.begin() + begin,
            primitiveIndices.begin() + splitIndex,
            primitiveIndices.begin() + end,
            [&]( uint32_t a, uint32_t b ) {
                return GetAxisValue( primitives[a].Center, splitAxis )
                    < GetAxisValue( primitives[b].Center, splitAxis );
            } );

        node.LeftChild = self( self, begin, splitIndex );
        node.RightChild = self( self, splitIndex, end );
        return nodeIndex;
    };

    buildRecursive( buildRecursive, 0, static_cast<uint32_t>(primitiveIndices.size()) );
    WorldSectionBVHValid = !WorldSectionBVHNodes.empty();
}

bool GothicAPI::AreSunShadowsFullyOccluded() const {
    return RendererState.RendererSettings.EnablePortalShadowSkip
        && PortalCuller.IsActive()
        && !PortalCuller.IsOutdoorVisible();
}

void GothicAPI::BuildWorldMeshClusterBVH() {
    ClearWorldMeshClusterBVH();

    std::vector<WorldMeshClusterRef> primitives;
    primitives.reserve( 8192 );

    for ( auto& [_, byY] : WorldSections ) {
        for ( auto& [__, section] : byY ) {
            if ( !IsValidSectionBounds( section.BoundingBox ) ) {
                continue;
            }

            for ( auto& [key, mesh] : section.WorldMeshes ) {
                if ( !mesh ) {
                    continue;
                }

                if ( mesh->Clusters.empty() ) {
                    WorldMeshClusterRef ref;
                    ref.Bounds = Frustum::BBoxFromzTBBox3D( mesh->HasBoundingBox ? mesh->BoundingBox : section.BoundingBox );
                    ref.Center = ref.Bounds.Center;
                    ref.Mesh = mesh;
                    ref.Key = key;
                    ref.ClusterIndex = WorldMeshClusterRef::WHOLE_MESH_CLUSTER;
                    primitives.push_back( ref );
                    continue;
                }

                for ( uint32_t i = 0; i < static_cast<uint32_t>(mesh->Clusters.size()); ++i ) {
                    const MeshCluster& cluster = mesh->Clusters[i];
                    WorldMeshClusterRef ref;
                    ref.Bounds = Frustum::BBoxFromzTBBox3D( cluster.Bounds );
                    ref.Center = ref.Bounds.Center;
                    ref.Mesh = mesh;
                    ref.Key = key;
                    ref.ClusterIndex = i;
                    primitives.push_back( ref );
                }
            }
        }
    }

    if ( primitives.empty() ) {
        return;
    }

    WorldMeshClusterTree = SpatialBVH::Build( std::move( primitives ), WORLD_SECTION_BVH_LEAF_SIZE );
}

void GothicAPI::ClearWorldMeshClusterBVH() {
    WorldMeshClusterTree = {};
}

bool GothicAPI::CollectVisibleMeshRanges( const Frustum& frustum,
    bool useSectionRadiusFilter,
    std::vector<MeshDrawRange>& outRanges,
    bool merge ) {
    if ( !WorldMeshClusterTree.IsValid() ) {
        return false;
    }

    ZoneScopedN( "GothicAPI::CollectVisibleMeshRanges" );

    XMFLOAT3 camPos = {};
    float sectionViewDistWorldSq = 0.0f;
    if ( useSectionRadiusFilter ) {
        camPos = Engine::GAPI->GetCameraPosition();
        const float sectionViewDistWorld = Engine::GAPI->GetRendererState().RendererSettings.SectionDrawRadius * WORLD_SECTION_SIZE;
        sectionViewDistWorldSq = sectionViewDistWorld * sectionViewDistWorld;
    }

    static thread_local std::vector<MeshDrawRange> hits;
    hits.clear();
    std::vector<MeshDrawRange>& sink = merge ? hits : outRanges;

    SpatialBVH::Query( WorldMeshClusterTree, frustum,
        [&]( const WorldMeshClusterRef& ref ) {
            if ( !ref.Mesh ) {
                return;
            }

            if ( useSectionRadiusFilter ) {
                const XMFLOAT3 boundsMin( ref.Bounds.Center.x - ref.Bounds.Extents.x,
                    ref.Bounds.Center.y - ref.Bounds.Extents.y,
                    ref.Bounds.Center.z - ref.Bounds.Extents.z );
                const XMFLOAT3 boundsMax( ref.Bounds.Center.x + ref.Bounds.Extents.x,
                    ref.Bounds.Center.y + ref.Bounds.Extents.y,
                    ref.Bounds.Center.z + ref.Bounds.Extents.z );
                if ( Toolbox::ComputePointAABBDistanceSq( camPos, boundsMin, boundsMax ) >= sectionViewDistWorldSq )
                    return;
            }

            MeshDrawRange range;
            range.Mesh = ref.Mesh;
            range.Key = ref.Key;
            if ( ref.ClusterIndex == WorldMeshClusterRef::WHOLE_MESH_CLUSTER ) {
                range.IndexOffset = 0;
                range.IndexCount = static_cast<uint32_t>(ref.Mesh->Indices.size());
            } else {
                const MeshCluster& cluster = ref.Mesh->Clusters[ref.ClusterIndex];
                range.IndexOffset = cluster.IndexOffset;
                range.IndexCount = cluster.IndexCount;
            }

            sink.push_back( range );
        } );

    if ( !merge || hits.empty() ) {
        return true;
    }

    std::sort( hits.begin(), hits.end(), []( const MeshDrawRange& a, const MeshDrawRange& b ) {
        return a.Mesh != b.Mesh ? std::less<>{}( a.Mesh, b.Mesh ) : a.IndexOffset < b.IndexOffset;
    } );

    MeshDrawRange run = hits[0];
    for ( size_t i = 1; i < hits.size(); ++i ) {
        const MeshDrawRange& next = hits[i];
        if ( next.Mesh == run.Mesh && run.IndexOffset + run.IndexCount == next.IndexOffset ) {
            run.IndexCount += next.IndexCount;
        } else {
            outRanges.push_back( run );
            run = next;
        }
    }
    outRanges.push_back( run );
    return true;
}

void GothicAPI::ClearWorldSectionBVH() {
    WorldSectionBVHValid = false;
    WorldSectionBVHNodes.clear();
    WorldSectionBVHSections.clear();
}

bool GothicAPI::IsWorldMeshVisibleInFrustum( const WorldMeshInfo* mesh, const Frustum& frustum ) const {
    if ( !mesh ) {
        return false;
    }

    if ( !mesh->HasBoundingBox ) {
        return true;
    }

    return frustum.Intersects( mesh->BoundingBox );
}

void GothicAPI::QueryWorldSectionBVH( const Frustum& frustum,
    std::vector<WorldMeshSectionInfo*>& sections,
    bool useSectionRadiusFilter,
    bool useLegacyCameraFrustum,
    bool useAabbDistanceFilter ) {
    if ( !WorldSectionBVHValid || WorldSectionBVHNodes.empty() ) {
        return;
    }

    static thread_local std::vector<uint32_t> nodeStack;
    nodeStack.clear();
    nodeStack.push_back( 0 );

    INT2 camSection = {};
    int sectionViewDist = 0;
    // Keep the legacy camera/frustum and section-radius predicates at the
    // leaves. The BVH only prunes groups of sections; it must not change the
    // exact set accepted by the existing world-visibility path.
    const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
    const float sectionViewDistWorld = Engine::GAPI->GetRendererState()
        .RendererSettings.SectionDrawRadius * WORLD_SECTION_SIZE;
    if ( useSectionRadiusFilter ) {
        camSection = WorldConverter::GetSectionOfPos( camPos );
        sectionViewDist = Engine::GAPI->GetRendererState().RendererSettings.SectionDrawRadius;
    }

    while ( !nodeStack.empty() ) {
        const uint32_t nodeIndex = nodeStack.back();
        nodeStack.pop_back();

        const WorldSectionBVHNode& node = WorldSectionBVHNodes[nodeIndex];
        bool nodeVisible = false;
        if ( useLegacyCameraFrustum ) {
            zTBBox3D nodeBox = {};
            nodeBox.Min = XMFLOAT3(
                node.Bounds.Center.x - node.Bounds.Extents.x,
                node.Bounds.Center.y - node.Bounds.Extents.y,
                node.Bounds.Center.z - node.Bounds.Extents.z );
            nodeBox.Max = XMFLOAT3(
                node.Bounds.Center.x + node.Bounds.Extents.x,
                node.Bounds.Center.y + node.Bounds.Extents.y,
                node.Bounds.Center.z + node.Bounds.Extents.z );
            nodeVisible = GetCameraBBox3DInFrustum(
                nodeBox, EGothicCullFlags::CullSidesNear ) != ZTCAM_CLIPTYPE_OUT;
        } else {
            nodeVisible = frustum.Contains( node.Bounds ) != DirectX::ContainmentType::DISJOINT;
        }
        if ( !nodeVisible ) {
            continue;
        }

        if ( node.IsLeaf() ) {
            const uint32_t leafEnd = node.LeafStart + node.LeafCount;
            for ( uint32_t i = node.LeafStart; i < leafEnd; ++i ) {
                WorldMeshSectionInfo* section = WorldSectionBVHSections[i];
                if ( !section ) {
                    continue;
                }

                if ( useSectionRadiusFilter ) {
                    if ( useAabbDistanceFilter ) {
                        if ( Toolbox::ComputePointAABBDistance(
                                camPos, section->BoundingBox.Min, section->BoundingBox.Max )
                            >= sectionViewDistWorld ) {
                            continue;
                        }
                    } else {
                        if ( abs( section->WorldCoordinates.x - camSection.x ) >= sectionViewDist ) {
                            continue;
                        }
                        if ( abs( section->WorldCoordinates.y - camSection.y ) >= sectionViewDist ) {
                            continue;
                        }
                    }
                }

                const bool sectionVisible = useLegacyCameraFrustum
                    ? GetCameraBBox3DInFrustum(
                        section->BoundingBox, EGothicCullFlags::CullSidesNear )
                        != ZTCAM_CLIPTYPE_OUT
                    : frustum.Contains( Frustum::BBoxFromzTBBox3D( section->BoundingBox ) )
                        != DirectX::ContainmentType::DISJOINT;
                if ( !sectionVisible ) {
                    continue;
                }

                sections.push_back( section );
            }
        } else {
            nodeStack.push_back( node.LeftChild );
            nodeStack.push_back( node.RightChild );
        }
    }
}

bool GothicAPI::UseWorldSectionBVH() const {
    return RendererState.RendererSettings.GetEffectiveWorldSectionBVH();
}

/** Collects visible sections from the current camera perspective */
void GothicAPI::CollectVisibleSections( std::vector<WorldMeshSectionInfo*>& sections,
    const Frustum* queryFrustum,
    bool useSectionRadiusFilter ) {
    const XMFLOAT3 camPos = Engine::GAPI->GetCameraPosition();
    const INT2 camSection = WorldConverter::GetSectionOfPos( camPos );
    auto cullingEnabled = Engine::GAPI->GetRendererState().RendererSettings.DebugSettings.Culling.CullBspSections;
    auto drawSectionIntersections = Engine::GAPI->GetRendererState().RendererSettings.DrawSectionIntersections;

    auto sectionInFrustum = [&]( const WorldMeshSectionInfo& section ) {
        if ( !cullingEnabled ) {
            return true;
        }

        if ( queryFrustum ) {
            if ( !queryFrustum->IsValid() ) {
                return true;
            }
            return queryFrustum->Contains( section.BoundingBox ) != DirectX::ContainmentType::DISJOINT;
        }

        return GetCameraBBox3DInFrustum( section.BoundingBox, EGothicCullFlags::CullSidesNear ) != ZTCAM_CLIPTYPE_OUT;
    };

    const bool queryFrustumValid = queryFrustum == nullptr || queryFrustum->IsValid();
    // The BVH is valid for both explicit frusta (shadow/cubemap passes) and
    // the main camera path. Leaf tests below preserve the old predicate that
    // was previously selected by DrawSectionIntersections.
    if ( UseWorldSectionBVH() && WorldSectionBVHValid && cullingEnabled && queryFrustumValid ) {
        ZoneScopedN( "GothicAPI::CollectVisibleSections->BVH" );

        Frustum generatedFrustum;
        const Frustum* activeFrustum = queryFrustum;

        if ( !activeFrustum ) {
            oCGame* game = oCGame::GetGame();
            if ( auto cam = game ? reinterpret_cast<zCCamera*>(game->_zCSession_camera) : nullptr ) {
                const auto& view = cam->trafoView; // Column-Major, needs Transpose for DxMath
                const auto& proj = cam->trafoProjection; // Row-Major, does not need transpose.

                generatedFrustum.BuildPerspective(
                    XMMatrixTranspose( XMLoadFloat4x4( &view ) ),
                    XMLoadFloat4x4( &proj )
                );
            } else {
                generatedFrustum = Frustum::AlwaysContainingFrustum();
            }
            activeFrustum = &generatedFrustum;
        }

        QueryWorldSectionBVH( *activeFrustum, sections, useSectionRadiusFilter,
            queryFrustum == nullptr, drawSectionIntersections );
        return;
    }

    ZoneScopedN( "GothicAPI::CollectVisibleSections" );
    if ( drawSectionIntersections ) {
        if ( !useSectionRadiusFilter ) {
            for ( auto& [_, byY] : WorldSections ) {
                for ( auto& [__, section] : byY ) {
                    if ( sectionInFrustum( section ) ) {
                        sections.push_back( &section );
                    }
                }
            }
            return;
        }

        const float sectionViewDist = Engine::GAPI->GetRendererState().RendererSettings.SectionDrawRadius * WORLD_SECTION_SIZE;
        for ( auto& itx : WorldSections ) {
            for ( auto& ity : itx.second ) {
                WorldMeshSectionInfo& section = ity.second;

                float dist = Toolbox::ComputePointAABBDistance( camPos, section.BoundingBox.Min, section.BoundingBox.Max );
                if ( dist < sectionViewDist ) {
                    if ( !sectionInFrustum( section ) )
                        continue;

                    sections.push_back( &section );
                }
            }
        }
    } else {
        if ( !useSectionRadiusFilter ) {
            for ( auto& [_, byY] : WorldSections ) {
                for ( auto& [__, section] : byY ) {
                    if ( sectionInFrustum( section ) ) {
                        sections.push_back( &section );
                    }
                }
            }
            return;
        }

        // run through every section and check for range and frustum
        const int sectionViewDist = Engine::GAPI->GetRendererState().RendererSettings.SectionDrawRadius;
        for ( auto& itx : WorldSections ) {
            if ( abs( itx.first - camSection.x ) >= sectionViewDist ) {
                continue;
            }

            for ( auto& ity : itx.second ) {
                WorldMeshSectionInfo& section = ity.second;

                // Simple range-check
                if ( abs( ity.first - camSection.y ) < sectionViewDist ) {
                    if ( !sectionInFrustum( section ) )
                        continue;

                    sections.push_back( &section );
                }
            }
        }
    }
}

/** Moves the given vob from a BSP-Node to the dynamic vob list */
void GothicAPI::MoveVobFromBspToDynamic( SkeletalVobInfo* vob ) {
    auto& parentBspNodes = vob->ParentBSPNodes;
    for ( auto const& node : parentBspNodes ) {
        // Remove from possible lists
        for ( std::vector<SkeletalVobInfo*>::iterator it = node->Mobs.begin(); it != node->Mobs.end(); ++it ) {
            if ( (*it) == vob ) {
                (*it) = node->Mobs.back();
                node->Mobs.pop_back();
                break;
            }
        }
    }

    parentBspNodes.clear();

    AnimatedSkeletalVobs.push_back( vob );
    if ( std::find( PointlightAnimatedSkeletalVobs.begin(),
                    PointlightAnimatedSkeletalVobs.end(), vob ) == PointlightAnimatedSkeletalVobs.end() ) {
        PointlightAnimatedSkeletalVobs.push_back( vob );
    }
}

/** Moves the given vob from a BSP-Node to the dynamic vob list */
void GothicAPI::MoveVobFromBspToDynamic( VobInfo* vob ) {
    // Remove from all nodes
    for ( size_t i = 0; i < vob->ParentBSPNodes.size(); i++ ) {
        BspInfo* node = vob->ParentBSPNodes[i];

        // Remove from possible lists
        for ( std::vector<VobInfo*>::iterator it = node->IndoorVobs.begin(); it != node->IndoorVobs.end(); ++it ) {
            if ( (*it) == vob ) {
                (*it) = node->IndoorVobs.back();
                node->IndoorVobs.pop_back();
                break;
            }
        }

        for ( std::vector<VobInfo*>::iterator it = node->SmallVobs.begin(); it != node->SmallVobs.end(); ++it ) {
            if ( (*it) == vob ) {
                (*it) = node->SmallVobs.back();
                node->SmallVobs.pop_back();
                break;
            }
        }

        for ( std::vector<VobInfo*>::iterator it = node->Vobs.begin(); it != node->Vobs.end(); ++it ) {
            if ( (*it) == vob ) {
                (*it) = node->Vobs.back();
                node->Vobs.pop_back();
                break;
            }
        }
    }
    vob->ParentBSPNodes.clear();

    // Add to dynamic vob list
    DynamicallyAddedVobs.push_back( vob );
    if ( IsNpcOrAttachedVob( vob->Vob )
        && std::find( PointlightAnimatedVobCasters.begin(),
            PointlightAnimatedVobCasters.end(), vob ) == PointlightAnimatedVobCasters.end() ) {
        PointlightAnimatedVobCasters.push_back( vob );
    }
}

std::vector<VobInfo*>::iterator GothicAPI::MoveVobFromBspToDynamic( VobInfo* vob, std::vector<VobInfo*>* source ) {
    std::vector<VobInfo*>::iterator itn = source->end();
    std::vector<VobInfo*>::iterator itc;

    // Remove from all nodes
    for ( size_t i = 0; i < vob->ParentBSPNodes.size(); i++ ) {
        BspInfo* node = vob->ParentBSPNodes[i];

        // Remove from possible lists
        for ( auto it = node->IndoorVobs.begin(); it != node->IndoorVobs.end(); ++it ) {
            if ( (*it) == vob ) {
                itc = node->IndoorVobs.erase( it );
                break;
            }
        }

        if ( &node->IndoorVobs == source )
            itn = itc;

        for ( auto it = node->SmallVobs.begin(); it != node->SmallVobs.end(); ++it ) {
            if ( (*it) == vob ) {
                itc = node->SmallVobs.erase( it );
                break;
            }
        }

        if ( &node->SmallVobs == source )
            itn = itc;

        for ( auto it = node->Vobs.begin(); it != node->Vobs.end(); ++it ) {
            if ( (*it) == vob ) {
                itc = node->Vobs.erase( it );
                break;
            }
        }

        if ( &node->Vobs == source )
            itn = itc;
    }

    // Add to dynamic vob list
    DynamicallyAddedVobs.push_back( vob );

    return itn;
}

static void CVVH_AddNotDrawnVobToList(
        std::vector<VobInfo*>& source,
        float distSq,
        const RndCullContext& ctx,
        DirectX::ContainmentType bspContainment,
        BspTreeVobVisitor* visitor,
        const BspInfo* portalLeaf = nullptr
    ) {
    const auto camPos = XMLoadFloat3( &ctx.cameraPosition );
    const bool cullingEnabled = ctx.drawFlags.CullVobs && !ctx.drawFlags.SkipVobFrustumCull;
    const bool needFrustumTest = cullingEnabled && bspContainment != ContainmentType::CONTAINS;

    for ( auto const& it : source ) {
        float vdSq;
        XMStoreFloat( &vdSq, XMVector3LengthSq( camPos - XMLoadFloat3( &it->LastRenderPosition ) ) );
        if ( vdSq > distSq ) continue;

        if ( !it->Vob->GetShowVisual() ) continue;

        if ( portalLeaf && ctx.portalCuller
            && !ctx.portalCuller->IsBoxVisibleInLeafSectors( *portalLeaf, it->LastRenderBBox.Min, it->LastRenderBBox.Max ) ) {
            continue;
        }

        if ( !visitor->Visit( it ) ) continue;

        if ( ctx.minVobSize > 0.0f && it->VisualInfo && it->VisualInfo->MeshSize < ctx.minVobSize )
            continue;

        if ( needFrustumTest && !ctx.frustum.Intersects( it->LastRenderBBox ) ) {
            continue;
        }
        if ( it->Vob->GetVisualAlpha() ) {
            ctx.queue->PushTransparencyVob( TransparencyVobInfo{ std::sqrtf( vdSq ), it->Vob->GetVobTransparency(), nullptr, it } );
            continue;
        }

        ctx.queue->PushStaticVob( it );
    }
}

static void CVVH_AddNotDrawnVobToList(
    std::vector<SkeletalVobInfo*>& source,
    float distSq, const RndCullContext& ctx,
    DirectX::ContainmentType bspContainment,
    BspTreeVobVisitor* visitor) {
    const auto camPos = XMLoadFloat3( &ctx.cameraPosition );

    const bool cullingEnabled = ctx.drawFlags.CullVobs && !ctx.drawFlags.SkipVobFrustumCull;
    const bool needFrustumTest = cullingEnabled && bspContainment != ContainmentType::CONTAINS;
    const auto vDistSq = XMVectorReplicate( distSq );

    for ( auto const& it : source ) {
        if ( XMVector3Greater( XMVector3LengthSq( camPos - it->Vob->GetPositionWorldXM() ), vDistSq ) ) {
            continue;
        }
        if ( !it->Vob->GetShowVisual() )
            continue;

        if ( !visitor->Visit( it ) ) continue;

        if ( ctx.minVobSize > 0.0f && it->VisualInfo && it->VisualInfo->MeshSize < ctx.minVobSize )
            continue;

        if ( needFrustumTest && !ctx.frustum.Intersects( it->Vob->GetBBox() ) ) {
            continue;
        }

        ctx.queue->PushSkeletalVob( it );
    }
}

void GothicAPI::ConfigurePointlightShadowSource( VobLightInfo* lightInfo ) const {
    if ( !lightInfo )
        return;

    lightInfo->AllowsPointlightShadows = false;
    lightInfo->HasFlameAnchor = false;
    lightInfo->FlameAnchorOffset = {};
    lightInfo->IsVisualFXLight = false;
    lightInfo->IsRendererLight = false;
    lightInfo->IsRendererLightSuppressed = false;
    lightInfo->RendererLightEnabled = true;
    lightInfo->RendererLightStatic = false;
    lightInfo->RendererLightFlicker = false;
    lightInfo->RendererLightIntensity = 1.0f;
    lightInfo->RendererLightFlickerPhase = 0.0f;
    lightInfo->RendererLightRange = 0.0f;
    lightInfo->RendererLightBaseColor = 0u;
    lightInfo->RendererLightPosition = {};
    lightInfo->RendererLightPositionOffset = {};
    lightInfo->RendererLightAnchorVob = nullptr;
    lightInfo->RendererLightSourceA = nullptr;
    lightInfo->RendererLightSourceB = nullptr;
    lightInfo->RendererLightFollowsFlameState = false;
    lightInfo->RendererLightFlameVisuals.clear();
    lightInfo->RequiresDynamicShadowUpdates = false;

    zCVobLight* light = lightInfo->Vob;
    if ( !light )
        return;

    if ( lightInfo->StableLightColor == 0u )
        lightInfo->StableLightColor = light->GetLightColor();

    auto isLightVob = []( zCVob* vob ) {
        if ( !vob )
            return false;
        for ( zCClassDef* classDef = reinterpret_cast<zCObject*>(vob)->_GetClassDef(); classDef; classDef = classDef->baseClassDef ) {
            if ( strcmp( classDef->className.ToChar(), "zCVobLight" ) == 0 )
                return true;
        }
        return false;
    };

    for ( zCVob* current = light->GetVobParent(); current; current = current->GetVobParent() ) {
        if ( current->As<oCVisualFX>() ) {
            lightInfo->IsVisualFXLight = true;
            lightInfo->AllowsPointlightShadows = true;
            return;
        }
    }

    zCVob* persistentParent = light->GetVobParent();
    while ( persistentParent && isLightVob( persistentParent ) )
        persistentParent = persistentParent->GetVobParent();

    if ( persistentParent && !persistentParent->As<oCNPC>() )
        lightInfo->AllowsPointlightShadows = true;
}

void GothicAPI::ConfigureCityWindows() {
    ++CityWindowConfigurationGeneration;

    // Initial world setup calls this immediately before publishing the renderer
    // cache; dynamic reconfiguration is gated by its caller.
    if ( !LoadedWorldInfo || !LoadedWorldInfo->BspTree )
        return;

    const oCGame* game = oCGame::GetGame();
    if ( !game || !game->_zCSession_world )
        return;

    std::vector<CityWindowVolume> windows;
    windows.reserve( 64 );
    for ( const auto& vobEntry : VobMap ) {
        VobInfo* info = vobEntry.second;
        if ( !info )
            continue;

        info->CityWindowFacingInitialized = false;
        info->CityWindowTransparencyValid = true;
        info->CityWindowValidationInitialized = false;
        CityWindowVolume volume;
        if ( BuildCityWindowVolume( info, volume ) ) {
            info->CityWindowCenter = volume.Center;
            info->CityWindowFrontNormal = volume.FrontNormal;
            info->CityWindowFacingInitialized = volume.HasReliableFrontNormal;
            windows.push_back( volume );
        }
    }

    for ( const CityWindowVolume& window : windows ) {
        const bool valid = ValidateCityWindowTransparency( this, window );
        window.Info->CityWindowTransparencyValid = valid;
        window.Info->CityWindowValidationInitialized = true;
    }

    size_t validCount = 0;
    size_t fallbackCount = 0;
    for ( const CityWindowVolume& window : windows ) {
        const bool valid = window.Info->CityWindowTransparencyValid;
        valid ? ++validCount : ++fallbackCount;
    }
    LogInfo() << "City window validation: " << validCount << " transparent, "
        << fallbackCount << " opaque fallback";
}

void GothicAPI::ConfigureAllPointlightShadowSources() {
    constexpr float LINK_RADIUS = 150.0f;
    constexpr float LINK_RADIUS_SQ = LINK_RADIUS * LINK_RADIUS;
    constexpr float PARTICLE_FLAME_HEIGHT_OFFSET = 25.0f;
    constexpr float FIREPLACE_FLAME_HEIGHT_OFFSET = 100.0f;
    const size_t INVALID_INDEX = static_cast<size_t>(-1);

    // Clear old replacements before rebuilding the source associations.
    ReleasePointlightResources();

    auto isLightVob = []( zCVob* vob ) {
        if ( !vob )
            return false;
        for ( zCClassDef* classDef = reinterpret_cast<zCObject*>(vob)->_GetClassDef(); classDef; classDef = classDef->baseClassDef ) {
            if ( strcmp( classDef->className.ToChar(), "zCVobLight" ) == 0 )
                return true;
        }
        return false;
    };
    auto hasVisualFXAncestor = []( zCVob* vob ) {
        for ( zCVob* current = vob ? vob->GetVobParent() : nullptr; current; current = current->GetVobParent() ) {
            if ( current->As<oCVisualFX>() )
                return true;
        }
        return false;
    };
    auto getPersistentParent = [&isLightVob]( zCVob* vob ) {
        zCVob* parent = vob ? vob->GetVobParent() : nullptr;
        while ( parent && isLightVob( parent ) )
            parent = parent->GetVobParent();
        return parent;
    };
    auto distanceSq = []( const XMFLOAT3& left, const XMFLOAT3& right ) {
        return XMVectorGetX( XMVector3LengthSq( XMLoadFloat3( &left ) - XMLoadFloat3( &right ) ) );
    };
    auto isFireplaceVisualName = []( std::string name ) {
        name = ToLowerMaterialName( std::move( name ) );
        const size_t slash = name.find_last_of( "\\/" );
        if ( slash != std::string::npos )
            name.erase( 0, slash + 1 );
        const size_t extension = name.find_last_of( '.' );
        if ( extension != std::string::npos )
            name.erase( extension );
        if ( name == "oc_fireplacebig_v01_chicken_v01" )
            return false;

        // These fireplace visuals are stored in either VobMap or
        // SkeletalVobMap depending on their file type.
        return name.rfind( "nw_misc_fireplace", 0 ) == 0
            || name.rfind( "barbq_", 0 ) == 0
            || name.rfind( "oc_fireplacebig_v01", 0 ) == 0;
    };
    auto isFireplaceVob = [&]( BaseVobInfo* vobInfo ) {
        if ( !vobInfo || !vobInfo->Vob || !vobInfo->Vob->GetShowVisual() )
            return false;
        if ( vobInfo->VisualInfo
            && isFireplaceVisualName( vobInfo->VisualInfo->VisualName ) )
            return true;
        if ( zCVisual* visual = vobInfo->Vob->GetVisual() ) {
            if ( const char* objectName = visual->GetObjectName() )
                return isFireplaceVisualName( objectName );
        }
        return false;
    };
    auto isAncestorOrSame = []( zCVob* possibleAncestor, zCVob* vob ) {
        if ( !possibleAncestor || !vob )
            return false;
        for ( zCVob* current = vob; current; current = current->GetVobParent() ) {
            if ( current == possibleAncestor )
                return true;
        }
        return false;
    };
    auto parentsRelated = [&isAncestorOrSame]( zCVob* first, zCVob* second ) {
        return first && second
            && (isAncestorOrSame( first, second ) || isAncestorOrSame( second, first ));
    };

    struct LightRecord {
        VobLightInfo* Info = nullptr;
        zCVob* Parent = nullptr;
        XMFLOAT3 Position = {};
    };
    std::vector<LightRecord> lights;
    lights.reserve( VobLightMap.size() );

    for ( const auto& lightEntry : VobLightMap ) {
        VobLightInfo* info = lightEntry.second;
        ConfigurePointlightShadowSource( info );
        if ( !info || !info->Vob || info->IsVisualFXLight )
            continue;

        info->AllowsPointlightShadows = false;
        info->HasFlameAnchor = false;
        info->FlameAnchorOffset = {};

        zCVob* parent = getPersistentParent( info->Vob );
        if ( parent && parent->As<oCNPC>() )
            parent = nullptr;

        LightRecord record;
        record.Info = info;
        record.Parent = parent;
        XMStoreFloat3( &record.Position, info->Vob->GetPositionWorldXM() );
        lights.push_back( record );
    }

    auto getOriginalLightRange = []( const LightRecord& light ) {
        if ( !light.Info || !light.Info->Vob )
            return 0.0f;

        const float range = light.Info->Vob->GetLightRange();
        return std::isfinite( range ) && range > 0.0f ? range : 0.0f;
    };

    struct FireplaceVisual {
        zCVob* Vob = nullptr;
        XMFLOAT3 Center = {};
    };
    std::vector<FireplaceVisual> fireplaceVisuals;
    auto addFireplaceVisual = [&]( BaseVobInfo* vobInfo ) {
        if ( !isFireplaceVob( vobInfo ) )
            return;

        const zTBBox3D bbox = vobInfo->Vob->GetBBox();
        fireplaceVisuals.push_back( {
            vobInfo->Vob,
            XMFLOAT3(
                (bbox.Min.x + bbox.Max.x) * 0.5f,
                (bbox.Min.y + bbox.Max.y) * 0.5f,
                (bbox.Min.z + bbox.Max.z) * 0.5f )
        } );
    };
    for ( const auto& vobEntry : VobMap ) {
        addFireplaceVisual( vobEntry.second );
    }
    for ( const auto& vobEntry : SkeletalVobMap ) {
        addFireplaceVisual( vobEntry.second );
    }

    struct FlameVisual {
        zCVob* Vob = nullptr;
        XMFLOAT3 Position = {};
        XMFLOAT3 BoundsMin = {};
        XMFLOAT3 BoundsMax = {};
        XMFLOAT3 Center = {};
        bool HasNearbyFireplace = false;
        float Size = 1.0f;
    };
    struct FlameGroup {
        zCVob* Parent = nullptr;
        std::vector<FlameVisual> Particles;
        std::vector<FlameVisual> Decals;
    };
    std::vector<FlameGroup> flameGroups;

    auto addFlame = [&]( zCVob* flameVob, bool isParticle ) {
        if ( !flameVob || !flameVob->GetShowVisual() || hasVisualFXAncestor( flameVob ) )
            return;

        zCVob* parent = getPersistentParent( flameVob );
        if ( !parent )
            parent = flameVob;

        auto groupIt = std::find_if( flameGroups.begin(), flameGroups.end(), [parent]( const FlameGroup& group ) {
            return group.Parent == parent;
        } );
        if ( groupIt == flameGroups.end() ) {
            flameGroups.push_back( {} );
            groupIt = std::prev( flameGroups.end() );
            groupIt->Parent = parent;
        }

        FlameVisual flame;
        flame.Vob = flameVob;
        XMStoreFloat3( &flame.Position, flameVob->GetPositionWorldXM() );
        const zTBBox3D bbox = flameVob->GetBBox();
        flame.BoundsMin = bbox.Min;
        flame.BoundsMax = bbox.Max;
        flame.Center = XMFLOAT3(
            (bbox.Min.x + bbox.Max.x) * 0.5f,
            (bbox.Min.y + bbox.Max.y) * 0.5f,
            (bbox.Min.z + bbox.Max.z) * 0.5f );
        if ( isParticle ) {
            flame.HasNearbyFireplace = std::any_of( fireplaceVisuals.begin(), fireplaceVisuals.end(),
                [&]( const FireplaceVisual& fireplace ) {
                    return distanceSq( flame.Center, fireplace.Center ) <= LINK_RADIUS_SQ;
                } );
        }
        const XMFLOAT3 extents(
            std::abs( bbox.Max.x - bbox.Min.x ),
            std::abs( bbox.Max.y - bbox.Min.y ),
            std::abs( bbox.Max.z - bbox.Min.z ) );
        flame.Size = std::max( 1.0f, std::max( extents.x, std::max( extents.y, extents.z ) ) );
        (isParticle ? groupIt->Particles : groupIt->Decals).push_back( flame );
    };

    for ( zCVob* particleVob : ParticleEffectVobs ) {
        if ( !particleVob || !particleVob->GetVisual() )
            continue;
        zCVisual* visual = particleVob->GetVisual();
        zCParticleFX* particle = reinterpret_cast<zCParticleFX*>(visual);
        zCParticleEmitter* emitter = particle->GetEmitter();
        if ( IsPfxFlameVisual( particle, emitter ) )
            addFlame( particleVob, true );
    }

    for ( zCVob* decalVob : DecalVobs ) {
        if ( !decalVob || !decalVob->GetVisual() )
            continue;
        zCVisual* visual = decalVob->GetVisual();
        zCDecal* decal = reinterpret_cast<zCDecal*>(visual);
        DecalSettings* settings = decal->GetDecalSettings();
        zCMaterial* material = settings ? settings->DecalMaterial : nullptr;
        zCTexture* texture = material ? material->GetTexture() : nullptr;
        if ( IsTgaFlameTexture( texture ) )
            addFlame( decalVob, false );
    }

    struct ResolvedFlameGroup {
        zCVob* Parent = nullptr;
        bool IsMultiFlame = false;
        // A paired PFX/TGA visual uses the PFX light characteristics.
        bool HasPfx = false;
        bool HasNearbyFireplace = false;
        XMFLOAT3 Anchor = {};
        float Size = 1.0f;
        float HeightOffset = 0.0f;
        std::vector<XMFLOAT3> Positions;
        std::vector<zCVob*> Vobs;
        std::vector<RendererLightFlameVisual> FlameVisuals;
    };
    std::vector<ResolvedFlameGroup> resolvedFlames;
    resolvedFlames.reserve( flameGroups.size() );

    auto appendResolvedFlameGroup = [&]( zCVob* parent,
        const std::vector<FlameVisual>& particles,
        const std::vector<FlameVisual>& decals ) {
        if ( particles.empty() && decals.empty() )
            return;

        ResolvedFlameGroup resolved;
        resolved.Parent = parent;
        // Only TGA decals form multi-flame groups. PFX visuals are resolved
        // individually, except for the explicit single PFX/TGA pairing below.
        resolved.IsMultiFlame = decals.size() > 1;
        resolved.HasPfx = !particles.empty();
        XMFLOAT3 boundsMin( FLT_MAX, FLT_MAX, FLT_MAX );
        XMFLOAT3 boundsMax( -FLT_MAX, -FLT_MAX, -FLT_MAX );
        auto includeFlame = [&]( const FlameVisual& flame, bool isParticle ) {
            resolved.Positions.push_back( flame.Position );
            resolved.Vobs.push_back( flame.Vob );
            resolved.FlameVisuals.push_back( { flame.Vob, isParticle } );
            resolved.HasNearbyFireplace = resolved.HasNearbyFireplace || flame.HasNearbyFireplace;
            boundsMin.x = std::min( boundsMin.x, flame.BoundsMin.x );
            boundsMin.y = std::min( boundsMin.y, flame.BoundsMin.y );
            boundsMin.z = std::min( boundsMin.z, flame.BoundsMin.z );
            boundsMax.x = std::max( boundsMax.x, flame.BoundsMax.x );
            boundsMax.y = std::max( boundsMax.y, flame.BoundsMax.y );
            boundsMax.z = std::max( boundsMax.z, flame.BoundsMax.z );
        };
        for ( const FlameVisual& flame : particles ) {
            includeFlame( flame, true );
        }
        for ( const FlameVisual& flame : decals ) {
            includeFlame( flame, false );
        }

        resolved.Anchor = XMFLOAT3(
            (boundsMin.x + boundsMax.x) * 0.5f,
            (boundsMin.y + boundsMax.y) * 0.5f,
            (boundsMin.z + boundsMax.z) * 0.5f );
        if ( resolved.IsMultiFlame ) {
            float totalSize = 0.0f;
            for ( const FlameVisual& flame : particles )
                totalSize += flame.Size;
            for ( const FlameVisual& flame : decals )
                totalSize += flame.Size;
            // Use the average size for the candle multi-flame group.
            resolved.Size = totalSize / static_cast<float>( resolved.Vobs.size() );
        } else if ( !particles.empty() ) {
            // A PFX/TGA pair uses the PFX size and remains one PFX flame.
            resolved.Size = particles.front().Size;
        } else {
            resolved.Size = decals.front().Size;
        }
        resolvedFlames.push_back( std::move( resolved ) );
    };

    const std::vector<FlameVisual> emptyFlames;
    for ( const FlameGroup& group : flameGroups ) {
        std::vector<bool> pairedDecals( group.Decals.size(), false );
        for ( const FlameVisual& particle : group.Particles ) {
            size_t nearestDecal = INVALID_INDEX;
            float nearestDistanceSq = FLT_MAX;
            for ( size_t decalIndex = 0; decalIndex < group.Decals.size(); ++decalIndex ) {
                if ( pairedDecals[decalIndex] )
                    continue;

                const float candidateDistanceSq = distanceSq(
                    particle.Center, group.Decals[decalIndex].Center );
                if ( candidateDistanceSq < nearestDistanceSq ) {
                    nearestDistanceSq = candidateDistanceSq;
                    nearestDecal = decalIndex;
                }
            }

            const std::vector<FlameVisual> singleParticle = { particle };
            if ( nearestDecal == INVALID_INDEX ) {
                appendResolvedFlameGroup( group.Parent, singleParticle, emptyFlames );
                continue;
            }

            pairedDecals[nearestDecal] = true;
            const std::vector<FlameVisual> matchingDecal = { group.Decals[nearestDecal] };
            // A PFX/TGA pair is one PFX flame, never a multi-flame group.
            appendResolvedFlameGroup( group.Parent, singleParticle, matchingDecal );
        }

        // Unmatched TGA decals retain the existing candle multi-flame behavior.
        std::vector<FlameVisual> unpairedDecals;
        for ( size_t decalIndex = 0; decalIndex < group.Decals.size(); ++decalIndex ) {
            if ( !pairedDecals[decalIndex] )
                unpairedDecals.push_back( group.Decals[decalIndex] );
        }
        appendResolvedFlameGroup( group.Parent, emptyFlames, unpairedDecals );
    }

    gtl::flat_hash_set<zCVob*> flameVisualVobs;
    for ( const ResolvedFlameGroup& flame : resolvedFlames ) {
        for ( zCVob* vob : flame.Vobs ) {
            if ( vob )
                flameVisualVobs.insert( vob );
        }
    }

    auto isFireplaceVisualVob = [&]( zCVob* vob ) {
        return std::any_of( fireplaceVisuals.begin(), fireplaceVisuals.end(),
            [vob]( const FireplaceVisual& fireplace ) {
                return fireplace.Vob == vob;
            } );
    };

    auto traceFireplaceFlameObstacle = [&]( const ResolvedFlameGroup& flame ) {
        constexpr float TRACE_CLEARANCE = 3.0f;
        const XMFLOAT3 origin = flame.Anchor;
        const XMFLOAT3 direction( 0.0f, 1.0f, 0.0f );
        float closestHit = FIREPLACE_FLAME_HEIGHT_OFFSET;

        XMFLOAT3 worldHit;
        if ( TraceWorldMesh( origin, direction, worldHit ) ) {
            const float hitDistance = worldHit.y - origin.y;
            if ( std::isfinite( hitDistance ) && hitDistance > 0.0f
                && hitDistance < closestHit ) {
                closestHit = hitDistance;
            }
        }

        // Use world AABBs only as a cheap broad phase. The final hit comes
        // from the transformed visual triangles, so rotated objects remain exact.
        for ( const auto& [vob, vobInfo] : VobMap ) {
            if ( !vob || !vobInfo || !vobInfo->VisualInfo
                || vobInfo->VisualInfo->Meshes.empty()
                || !vob->GetShowVisual()
                || flameVisualVobs.find( vob ) != flameVisualVobs.end()
                || isFireplaceVisualVob( vob ) ) {
                continue;
            }

            const zTBBox3D bounds = vob->GetBBox();
            const float minX = std::min( bounds.Min.x, bounds.Max.x );
            const float maxX = std::max( bounds.Min.x, bounds.Max.x );
            const float minY = std::min( bounds.Min.y, bounds.Max.y );
            const float maxY = std::max( bounds.Min.y, bounds.Max.y );
            const float minZ = std::min( bounds.Min.z, bounds.Max.z );
            const float maxZ = std::max( bounds.Min.z, bounds.Max.z );

            if ( !std::isfinite( minX ) || !std::isfinite( maxX )
                || !std::isfinite( minY ) || !std::isfinite( maxY )
                || !std::isfinite( minZ ) || !std::isfinite( maxZ )
                || origin.x < minX || origin.x > maxX
                || origin.z < minZ || origin.z > maxZ
                || maxY <= origin.y ) {
                continue;
            }

            const float boxHitDistance = std::max( minY - origin.y, 0.0f );
            if ( boxHitDistance >= closestHit )
                continue;

            const XMMATRIX world = XMMatrixTranspose(
                XMLoadFloat4x4( vob->GetWorldMatrixPtr() ) );
            XMVECTOR determinant;
            const XMMATRIX inverseWorld = XMMatrixInverse( &determinant, world );
            const float determinantValue = XMVectorGetX( determinant );
            if ( !std::isfinite( determinantValue )
                || std::abs( determinantValue ) <= 0.000001f ) {
                continue;
            }

            XMFLOAT3 localOrigin;
            XMFLOAT3 localDirection;
            XMStoreFloat3( &localOrigin,
                XMVector3TransformCoord( XMLoadFloat3( &origin ), inverseWorld ) );
            XMStoreFloat3( &localDirection,
                XMVector3TransformNormal( XMLoadFloat3( &direction ), inverseWorld ) );

            const float hitDistance = TraceVisualInfo(
                localOrigin, localDirection, vobInfo->VisualInfo );
            if ( std::isfinite( hitDistance ) && hitDistance > 0.0f
                && hitDistance < closestHit ) {
                closestHit = hitDistance;
            }
        }

        if ( closestHit < FIREPLACE_FLAME_HEIGHT_OFFSET ) {
            return std::clamp( closestHit - TRACE_CLEARANCE, 0.0f,
                FIREPLACE_FLAME_HEIGHT_OFFSET );
        }
        return FIREPLACE_FLAME_HEIGHT_OFFSET;
    };

    for ( ResolvedFlameGroup& flame : resolvedFlames ) {
        if ( !flame.HasPfx )
            continue;
        flame.HeightOffset = flame.HasNearbyFireplace
            ? traceFireplaceFlameObstacle( flame )
            : PARTICLE_FLAME_HEIGHT_OFFSET;
    }

    struct OilLampAnchor {
        zCVob* Vob = nullptr;
        VobInfo* Info = nullptr;
        XMFLOAT3 Position = {};
        XMFLOAT3 ShadowAnchor = {};
        size_t NearestStaticLight = static_cast<size_t>(-1);
        size_t NearestDynamicLight = static_cast<size_t>(-1);
    };
    std::vector<OilLampAnchor> oilLampAnchors;

    for ( const auto& vobEntry : VobMap ) {
        VobInfo* vobInfo = vobEntry.second;
        if ( !vobInfo )
            continue;

        vobInfo->OilLampEmissionStaticLight = nullptr;
        vobInfo->OilLampEmissionDynamicLight = nullptr;
        vobInfo->OilLampEmissionColor = 0u;

        if ( !vobInfo->Vob || !vobInfo->Vob->GetShowVisual() || hasVisualFXAncestor( vobInfo->Vob ) )
            continue;

        std::string identity;
        if ( vobInfo->VisualInfo )
            identity += vobInfo->VisualInfo->VisualName;
        if ( zCVisual* visual = vobInfo->Vob->GetVisual() ) {
            identity += " ";
            if ( const char* objectName = visual->GetObjectName() )
                identity += objectName;
        }
        identity += " ";
        identity += vobInfo->Vob->GetName();
        if ( !IsOilLampShadowAnchorName( std::move( identity ) ) )
            continue;

        const zTBBox3D bbox = vobInfo->Vob->GetBBox();
        XMFLOAT3 midpoint;
        XMStoreFloat3( &midpoint, 0.5f * (XMLoadFloat3( &bbox.Min ) + XMLoadFloat3( &bbox.Max )) );

        OilLampAnchor anchor;
        anchor.Vob = vobInfo->Vob;
        anchor.Info = vobInfo;
        anchor.Position = midpoint;
        anchor.ShadowAnchor = midpoint;
        anchor.ShadowAnchor.y += 50.0f;
        anchor.NearestStaticLight = INVALID_INDEX;
        anchor.NearestDynamicLight = INVALID_INDEX;
        oilLampAnchors.push_back( anchor );
    }

    // Emission and shadow links for oil lamps.
    // Explicit hierarchy (lights placed as children/parents in the VOB tree) takes
    // absolute precedence regardless of distance. For loose world lights, the link
    // requires proximity within LINK_RADIUS_SQ (<= 150 units).
    for ( size_t oilLampIndex = 0; oilLampIndex < oilLampAnchors.size(); ++oilLampIndex ) {
        OilLampAnchor& oilLamp = oilLampAnchors[oilLampIndex];
        for ( int staticKind = 0; staticKind < 2; ++staticKind ) {
            size_t bestLight = INVALID_INDEX;
            float bestDistanceSq = LINK_RADIUS_SQ;
            bool bestIsRelated = false;
            for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
                if ( static_cast<int>(lights[lightIndex].Info->Vob->IsStatic()) != staticKind )
                    continue;

                const bool candidateIsRelated = isAncestorOrSame( oilLamp.Vob, lights[lightIndex].Info->Vob )
                    || isAncestorOrSame( lights[lightIndex].Info->Vob, oilLamp.Vob )
                    || parentsRelated( lights[lightIndex].Parent, getPersistentParent( oilLamp.Vob ) );

                const float candidateDistanceSq = distanceSq( lights[lightIndex].Position, oilLamp.Position );
                if ( !candidateIsRelated && candidateDistanceSq > LINK_RADIUS_SQ )
                    continue;

                if ( bestLight == INVALID_INDEX
                    || (candidateIsRelated && !bestIsRelated)
                    || (candidateIsRelated == bestIsRelated && candidateDistanceSq < bestDistanceSq) ) {
                    bestLight = lightIndex;
                    bestIsRelated = candidateIsRelated;
                    bestDistanceSq = candidateDistanceSq;
                }
            }
            if ( bestLight != INVALID_INDEX ) {
                if ( staticKind != 0 ) {
                    oilLamp.NearestStaticLight = bestLight;
                } else {
                    oilLamp.NearestDynamicLight = bestLight;
                }
            }
        }
    }

    auto assignAnchor = [&]( LightRecord& light, const XMFLOAT3& anchor ) {
        light.Info->AllowsPointlightShadows = true;
        light.Info->HasFlameAnchor = true;
        XMStoreFloat3( &light.Info->FlameAnchorOffset,
            XMLoadFloat3( &anchor ) - XMLoadFloat3( &light.Position ) );
    };

    enum class VisualAnchorKind {
        SingleFlame,
        MultiFlame,
        OilLamp
    };
    struct VisualAnchorCandidate {
        VisualAnchorKind Kind = VisualAnchorKind::SingleFlame;
        size_t SourceIndex = INVALID_INDEX;
        zCVob* Parent = nullptr;
        zCVob* Vob = nullptr;
        XMFLOAT3 Position = {};
    };
    std::vector<VisualAnchorCandidate> visualAnchors;
    visualAnchors.reserve( resolvedFlames.size() + oilLampAnchors.size() );
    for ( size_t flameIndex = 0; flameIndex < resolvedFlames.size(); ++flameIndex ) {
        const ResolvedFlameGroup& flame = resolvedFlames[flameIndex];
        if ( flame.IsMultiFlame ) {
            // Match the original multi-flame source selection by using the
            // actual member VOB positions, not the union bounding-box center.
            for ( const XMFLOAT3& position : flame.Positions ) {
                visualAnchors.push_back( {
                    VisualAnchorKind::MultiFlame, flameIndex,
                    flame.Parent, nullptr, position } );
            }
        } else {
            visualAnchors.push_back( {
                VisualAnchorKind::SingleFlame, flameIndex,
                flame.Parent, flame.Vobs.empty() ? nullptr : flame.Vobs.front(),
                flame.Anchor } );
        }
    }
    for ( size_t oilLampIndex = 0; oilLampIndex < oilLampAnchors.size(); ++oilLampIndex ) {
        const OilLampAnchor& oilLamp = oilLampAnchors[oilLampIndex];
        visualAnchors.push_back( {
            VisualAnchorKind::OilLamp, oilLampIndex,
            getPersistentParent( oilLamp.Vob ), oilLamp.Vob,
            oilLamp.Position } );
    }

    auto lightIsRelatedToAnchor = [&]( const LightRecord& light,
        const VisualAnchorCandidate& anchor ) {
        if ( parentsRelated( light.Parent, anchor.Parent ) )
            return true;
        if ( anchor.Kind == VisualAnchorKind::MultiFlame ) {
            const ResolvedFlameGroup& flame = resolvedFlames[anchor.SourceIndex];
            return std::any_of( flame.Vobs.begin(), flame.Vobs.end(),
                [&]( zCVob* flameVob ) {
                    return isAncestorOrSame( light.Info->Vob, flameVob )
                        || isAncestorOrSame( flameVob, light.Info->Vob );
                } );
        }
        return isAncestorOrSame( light.Info->Vob, anchor.Vob )
            || isAncestorOrSame( anchor.Vob, light.Info->Vob );
    };

    // Prefer related anchors, then choose the nearest one.
    auto findBestVisualAnchor = [&]( size_t lightIndex ) {
        size_t bestAnchor = INVALID_INDEX;
        float bestDistanceSq = LINK_RADIUS_SQ;
        bool bestIsRelated = false;
        for ( size_t anchorIndex = 0; anchorIndex < visualAnchors.size(); ++anchorIndex ) {
            const VisualAnchorCandidate& candidate = visualAnchors[anchorIndex];
            const float candidateDistanceSq = distanceSq(
                lights[lightIndex].Position, candidate.Position );
            if ( candidateDistanceSq > LINK_RADIUS_SQ )
                continue;
            const bool candidateIsRelated = lightIsRelatedToAnchor(
                lights[lightIndex], candidate );
            if ( bestAnchor == INVALID_INDEX
                || (candidateIsRelated && !bestIsRelated)
                || (candidateIsRelated == bestIsRelated
                    && candidateDistanceSq < bestDistanceSq) ) {
                bestAnchor = anchorIndex;
                bestDistanceSq = candidateDistanceSq;
                bestIsRelated = candidateIsRelated;
            }
        }
        return bestAnchor;
    };

    // Anchor ownership is immutable during this configuration pass. Resolve
    // it once per source light instead of repeating the same hierarchy and
    // distance scan in the multi-flame, single-flame and final anchor passes.
    std::vector<size_t> bestVisualAnchorByLight( lights.size(), INVALID_INDEX );
    for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
        bestVisualAnchorByLight[lightIndex] = findBestVisualAnchor( lightIndex );
    }

    auto suppressRendererSource = [this]( VobLightInfo* info ) {
        if ( !info )
            return;
        info->IsRendererLightSuppressed = true;
        info->AllowsPointlightShadows = false;
        info->HasFlameAnchor = false;
        info->FlameAnchorOffset = {};
        info->UpdateShadows = false;

        // Remove queue references before releasing the source light.
        if ( auto* graphicsEngine = dynamic_cast<D3D11GraphicsEngine*>( Engine::GraphicsEngine ) ) {
            graphicsEngine->FrameShadowUpdateLights.remove( info );
            if ( info->LightShadowBuffers
                && graphicsEngine->DebugPointlight
                    == dynamic_cast<D3D11PointLight*>( info->LightShadowBuffers.get() ) ) {
                graphicsEngine->DebugPointlight = nullptr;
            }
        }
        info->LightShadowBuffers.reset();
    };

    auto belongsToPlayer = [this, &isAncestorOrSame]( zCVob* vob ) {
        return vob && GetPlayerVob() && isAncestorOrSame( GetPlayerVob(), vob );
    };

    auto createRendererLight = [&]( zCVob* anchorVob, const XMFLOAT3& position,
        DWORD baseColor, float intensity, float range, bool flicker,
        zCVobLight* sourceA, zCVobLight* sourceB,
        std::vector<RendererLightFlameVisual> flameVisuals ) {
        auto rendererLight = std::make_unique<VobLightInfo>();
        const bool attachedToPlayer = belongsToPlayer( anchorVob )
            || belongsToPlayer( reinterpret_cast<zCVob*>( sourceA ) )
            || belongsToPlayer( reinterpret_cast<zCVob*>( sourceB ) )
            || std::any_of( flameVisuals.begin(), flameVisuals.end(),
                [&belongsToPlayer]( const RendererLightFlameVisual& visual ) {
                    return belongsToPlayer( visual.Vob );
                } );
        rendererLight->IsRendererLight = true;
        rendererLight->AllowsPointlightShadows = true;
        rendererLight->RendererLightEnabled = true;
        // Ordinary flame/oil-lamp replacements are static shadow sources.
        // Only a light attached to the player (the hand torch) stays dynamic.
        rendererLight->RendererLightStatic = !attachedToPlayer;
        rendererLight->RendererLightFlicker = flicker;
        rendererLight->RendererLightIntensity = std::max( intensity, 0.0f );
        rendererLight->RendererLightRange = std::max( range, 1.0f );
        rendererLight->RendererLightBaseColor = baseColor;
        rendererLight->RendererLightPosition = position;
        rendererLight->RendererLightAnchorVob = anchorVob;
        rendererLight->RendererLightSourceA = sourceA;
        rendererLight->RendererLightSourceB = sourceB;
        rendererLight->RendererLightFollowsFlameState = !flameVisuals.empty();
        rendererLight->RendererLightFlameVisuals = std::move( flameVisuals );
        // Match the authored indoor/outdoor classification.
        rendererLight->IgnoreIndoorOutdoorLimit = false;
        rendererLight->IsIndoorVob = anchorVob && anchorVob->IsIndoorVob();
        rendererLight->Vob = sourceA;
        rendererLight->RendererLightFlickerPhase = static_cast<float>(
            (reinterpret_cast<uintptr_t>(anchorVob) >> 4u) & 0xFFu ) * 0.071f;

        if ( anchorVob ) {
            XMStoreFloat3( &rendererLight->RendererLightPositionOffset,
                XMLoadFloat3( &position ) - anchorVob->GetPositionWorldXM() );
        }

        VobLightInfo* result = rendererLight.get();
        RendererPointLights.push_back( std::move( rendererLight ) );
        return result;
    };

    // zColor is BGRA; PFX groups use the warmer torch profile.
    const DWORD TGA_FLAME_LIGHT_COLOR = zColor( 105, 180, 255, 255 ).dword;
    const DWORD PFX_FLAME_LIGHT_COLOR = zColor( 55, 145, 255, 255 ).dword;
    auto flameLightColor = [&]( bool hasPfx ) {
        return hasPfx ? PFX_FLAME_LIGHT_COLOR : TGA_FLAME_LIGHT_COLOR;
    };
    auto flameLightRange = []( float size ) {
        return std::clamp( size * 6.0f, 300.0f, 600.0f );
    };
    auto flameLightIntensity = []( float size, size_t flameCount = 1, bool hasPfx = false ) {
        const float countScale = std::sqrt( static_cast<float>(
            std::max<size_t>( flameCount, 1u ) ) );
        const float typeScale = hasPfx ? 1.08f : 1.04f;
        return std::clamp(
            (0.70f + size * 0.0035f * countScale) * typeScale,
            0.70f, 1.15f );
    };

    // Resolve oil-lamp sources before generic flame links.
    for ( OilLampAnchor& oilLamp : oilLampAnchors ) {
        const size_t staticIndex = oilLamp.NearestStaticLight;
        const size_t dynamicIndex = oilLamp.NearestDynamicLight;
        const bool hasStatic = staticIndex != INVALID_INDEX;
        const bool hasDynamic = dynamicIndex != INVALID_INDEX;
        // Oil lamps only emit light and shadows when a nearby or parent light is linked.
        if ( !hasStatic && !hasDynamic )
            continue;

        zCVobLight* staticLight = hasStatic ? lights[staticIndex].Info->Vob : nullptr;
        zCVobLight* dynamicLight = hasDynamic ? lights[dynamicIndex].Info->Vob : nullptr;
        zCVobLight* sourceA = staticLight ? staticLight : dynamicLight;
        zCVobLight* sourceB = staticLight ? dynamicLight : nullptr;
        const DWORD staticColor = staticLight
            ? lights[staticIndex].Info->StableLightColor : 0u;
        const DWORD dynamicColor = dynamicLight
            ? lights[dynamicIndex].Info->StableLightColor : 0u;
        DWORD stableColor = staticLight && dynamicLight
            ? MixOilLampEmissionColors( staticColor, dynamicColor )
            : (sourceA == staticLight ? staticColor : dynamicColor);
        const float staticRange = hasStatic
            ? getOriginalLightRange( lights[staticIndex] ) : 0.0f;
        const float dynamicRange = hasDynamic
            ? getOriginalLightRange( lights[dynamicIndex] ) : 0.0f;
        const float stableRange = std::max( staticRange, dynamicRange );

        if ( hasStatic )
            suppressRendererSource( lights[staticIndex].Info );
        if ( hasDynamic )
            suppressRendererSource( lights[dynamicIndex].Info );

        createRendererLight( oilLamp.Vob, oilLamp.ShadowAnchor,
            stableColor, 1.0f, stableRange, false, sourceA, sourceB, {} );
    }

    auto flameBelongsToOilLamp = [&]( const ResolvedFlameGroup& flame ) {
        return std::any_of( oilLampAnchors.begin(), oilLampAnchors.end(),
            [&]( const OilLampAnchor& oilLamp ) {
                return flame.Parent == oilLamp.Vob
                    || std::any_of( flame.Vobs.begin(), flame.Vobs.end(),
                        [&]( zCVob* flameVob ) { return flameVob == oilLamp.Vob; } );
            } );
    };

    // One renderer light represents each TGA candle multi-flame group.
    for ( size_t flameIndex = 0; flameIndex < resolvedFlames.size(); ++flameIndex ) {
        const ResolvedFlameGroup& flame = resolvedFlames[flameIndex];
        if ( !flame.IsMultiFlame || flame.Vobs.empty() )
            continue;
        if ( flameBelongsToOilLamp( flame ) )
            continue;

        size_t nearestSource = INVALID_INDEX;
        float nearestDistanceSq = LINK_RADIUS_SQ;
        for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
            if ( lights[lightIndex].Info->IsRendererLightSuppressed )
                continue;

            const size_t bestAnchor = bestVisualAnchorByLight[lightIndex];
            if ( bestAnchor == INVALID_INDEX )
                continue;

            const VisualAnchorCandidate& winner = visualAnchors[bestAnchor];
            if ( winner.Kind != VisualAnchorKind::MultiFlame
                || winner.SourceIndex != flameIndex )
                continue;

            const float candidateDistanceSq = distanceSq(
                lights[lightIndex].Position, winner.Position );
            if ( candidateDistanceSq < nearestDistanceSq ) {
                nearestDistanceSq = candidateDistanceSq;
                nearestSource = lightIndex;
            }
            suppressRendererSource( lights[lightIndex].Info );
        }

        // Keep the authored TGA candle multi-flame source position when one is
        // linked; otherwise use the persistent parent and the original offset.
        zCVob* lightAnchor = flame.Parent ? flame.Parent : flame.Vobs.front();
        XMFLOAT3 lightPosition = lightAnchor->GetPositionWorld();
        if ( nearestSource != INVALID_INDEX ) {
            lightPosition = lights[nearestSource].Position;
        } else {
            lightPosition.y += PARTICLE_FLAME_HEIGHT_OFFSET;
        }

        zCVobLight* source = nearestSource != INVALID_INDEX
            ? lights[nearestSource].Info->Vob : nullptr;
        createRendererLight( lightAnchor, lightPosition,
            flameLightColor( flame.HasPfx ),
            flameLightIntensity( flame.Size, flame.Vobs.size(), flame.HasPfx ),
            std::clamp( flame.Size * 6.0f, 180.0f, 600.0f ),
            true, source, nullptr, flame.FlameVisuals );
    }

    // A single visual or matching PFX/TGA pair becomes one renderer light.
    for ( size_t flameIndex = 0; flameIndex < resolvedFlames.size(); ++flameIndex ) {
        const ResolvedFlameGroup& flame = resolvedFlames[flameIndex];
        if ( flame.IsMultiFlame || flame.Vobs.empty() )
            continue;
        if ( flameBelongsToOilLamp( flame ) )
            continue;

        size_t nearestSource = INVALID_INDEX;
        float nearestDistanceSq = LINK_RADIUS_SQ;
        float originalSourceRange = 0.0f;
        for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
            if ( lights[lightIndex].Info->IsRendererLightSuppressed )
                continue;
            const size_t bestAnchor = bestVisualAnchorByLight[lightIndex];
            if ( bestAnchor == INVALID_INDEX )
                continue;
            const VisualAnchorCandidate& winner = visualAnchors[bestAnchor];
            if ( winner.Kind != VisualAnchorKind::SingleFlame
                || winner.SourceIndex != flameIndex )
                continue;

            const float candidateDistanceSq = distanceSq(
                lights[lightIndex].Position, flame.Anchor );
            if ( candidateDistanceSq < nearestDistanceSq ) {
                nearestDistanceSq = candidateDistanceSq;
                nearestSource = lightIndex;
            }
            originalSourceRange = std::max(
                originalSourceRange, getOriginalLightRange( lights[lightIndex] ) );
            suppressRendererSource( lights[lightIndex].Info );
        }

        zCVobLight* source = nearestSource != INVALID_INDEX
            ? lights[nearestSource].Info->Vob : nullptr;
        XMFLOAT3 shadowAnchor = flame.Anchor;
        shadowAnchor.y += flame.HeightOffset;
        const float lightRange = originalSourceRange > 0.0f
            ? originalSourceRange : flameLightRange( flame.Size );
        createRendererLight( flame.Vobs.front(), shadowAnchor,
            flameLightColor( flame.HasPfx ),
            flameLightIntensity( flame.Size, 1, flame.HasPfx ),
            lightRange, true, source, nullptr, flame.FlameVisuals );
    }

    std::vector<bool> resolvedByVisualAnchor( lights.size(), false );
    for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
        if ( lights[lightIndex].Info->IsRendererLightSuppressed )
            continue;
        const size_t bestAnchor = bestVisualAnchorByLight[lightIndex];
        if ( bestAnchor == INVALID_INDEX )
            continue;

        resolvedByVisualAnchor[lightIndex] = true;
        lights[lightIndex].Info->AllowsPointlightShadows = true;
        const VisualAnchorCandidate& winner = visualAnchors[bestAnchor];
        if ( winner.Kind == VisualAnchorKind::SingleFlame ) {
            const ResolvedFlameGroup& flame = resolvedFlames[winner.SourceIndex];
            XMFLOAT3 shadowAnchor = flame.Anchor;
            shadowAnchor.y += flame.HeightOffset;
            assignAnchor( lights[lightIndex], shadowAnchor );
        } else if ( winner.Kind == VisualAnchorKind::OilLamp ) {
            assignAnchor( lights[lightIndex],
                oilLampAnchors[winner.SourceIndex].ShadowAnchor );
        }
        // Source lights keep authored shadow ownership.
    }

    // Emission-color linking is independent of shadow-anchor ownership. One
    // authored light may legitimately tint several nearby lamps even though it
    // cannot be moved to more than one shadow anchor. Capture static and dynamic
    // sources together: their colors are mixed once, while later color
    // animation remains exclusive to scene illumination.
    for ( OilLampAnchor& oilLamp : oilLampAnchors ) {
        if ( !oilLamp.Info )
            continue;

        zCVobLight* staticLight = oilLamp.NearestStaticLight != INVALID_INDEX
            ? lights[oilLamp.NearestStaticLight].Info->Vob : nullptr;
        zCVobLight* dynamicLight = oilLamp.NearestDynamicLight != INVALID_INDEX
            ? lights[oilLamp.NearestDynamicLight].Info->Vob : nullptr;
        oilLamp.Info->OilLampEmissionStaticLight = staticLight;
        oilLamp.Info->OilLampEmissionDynamicLight = dynamicLight;

        DWORD mixedColor = 0u;
        if ( staticLight && dynamicLight ) {
            mixedColor = MixOilLampEmissionColors(
                lights[oilLamp.NearestStaticLight].Info->StableLightColor,
                lights[oilLamp.NearestDynamicLight].Info->StableLightColor );
        } else if ( staticLight ) {
            mixedColor = lights[oilLamp.NearestStaticLight].Info->StableLightColor;
        } else if ( dynamicLight ) {
            mixedColor = lights[oilLamp.NearestDynamicLight].Info->StableLightColor;
        }
        if ( mixedColor != 0u )
            oilLamp.Info->OilLampEmissionColor =
                QuantizeOilLampEmissionColor( mixedColor );
    }

    struct ParentAnchor {
        zCVob* Parent = nullptr;
        XMFLOAT3 Position = {};
    };
    std::vector<ParentAnchor> parentAnchors;

    auto parentContainsFlame = [&]( zCVob* parent ) {
        return std::any_of( resolvedFlames.begin(), resolvedFlames.end(), [parent]( const ResolvedFlameGroup& group ) {
            return group.Parent == parent;
        } );
    };

    for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
        if ( lights[lightIndex].Info->IsRendererLightSuppressed
            || resolvedByVisualAnchor[lightIndex]
            || !lights[lightIndex].Parent
            || parentContainsFlame( lights[lightIndex].Parent ) )
            continue;

        auto anchorIt = std::find_if( parentAnchors.begin(), parentAnchors.end(), [&]( const ParentAnchor& anchor ) {
            return anchor.Parent == lights[lightIndex].Parent;
        } );
        if ( anchorIt == parentAnchors.end() ) {
            ParentAnchor anchor;
            anchor.Parent = lights[lightIndex].Parent;
            anchor.Position = lights[lightIndex].Position;
            parentAnchors.push_back( anchor );
        } else {
            XMFLOAT3 parentPosition;
            XMStoreFloat3( &parentPosition, lights[lightIndex].Parent->GetPositionWorldXM() );
            if ( distanceSq( lights[lightIndex].Position, parentPosition ) < distanceSq( anchorIt->Position, parentPosition ) )
                anchorIt->Position = lights[lightIndex].Position;
        }
    }

    struct ParentClaim {
        size_t ParentIndex = static_cast<size_t>(-1);
        float DistanceSq = FLT_MAX;
    };
    std::vector<ParentClaim> parentClaims( lights.size() );

    for ( size_t parentIndex = 0; parentIndex < parentAnchors.size(); ++parentIndex ) {
        const ParentAnchor& anchor = parentAnchors[parentIndex];
        for ( int staticKind = 0; staticKind < 2; ++staticKind ) {
            size_t bestLight = INVALID_INDEX;
            float bestDistanceSq = LINK_RADIUS_SQ;
            for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
                if ( lights[lightIndex].Info->IsRendererLightSuppressed
                    || resolvedByVisualAnchor[lightIndex] )
                    continue;
                if ( static_cast<int>(lights[lightIndex].Info->Vob->IsStatic()) != staticKind )
                    continue;
                const float candidateDistanceSq = distanceSq( lights[lightIndex].Position, anchor.Position );
                if ( candidateDistanceSq <= bestDistanceSq ) {
                    bestDistanceSq = candidateDistanceSq;
                    bestLight = lightIndex;
                }
            }
            if ( bestLight != INVALID_INDEX && bestDistanceSq < parentClaims[bestLight].DistanceSq )
                parentClaims[bestLight] = { parentIndex, bestDistanceSq };
        }
    }

    for ( size_t lightIndex = 0; lightIndex < lights.size(); ++lightIndex ) {
        if ( parentClaims[lightIndex].ParentIndex == INVALID_INDEX )
            continue;
        assignAnchor( lights[lightIndex], parentAnchors[parentClaims[lightIndex].ParentIndex].Position );
    }

}

namespace {
    bool IsValidWorldBBox( const zTBBox3D& box ) {
        return std::isfinite( box.Min.x ) && std::isfinite( box.Min.y ) && std::isfinite( box.Min.z )
            && std::isfinite( box.Max.x ) && std::isfinite( box.Max.y ) && std::isfinite( box.Max.z )
            && box.Min.x <= box.Max.x && box.Min.y <= box.Max.y && box.Min.z <= box.Max.z
            && (box.Max.x - box.Min.x) < 1.0e7f
            && (box.Max.y - box.Min.y) < 1.0e7f
            && (box.Max.z - box.Min.z) < 1.0e7f;
    }

    void ExpandBBoxWith( zTBBox3D& dst, bool& hasBounds, const zTBBox3D& src ) {
        if ( !IsValidWorldBBox( src ) ) {
            return;
        }
        if ( !hasBounds ) {
            dst = src;
            hasBounds = true;
            return;
        }
        dst.Min.x = std::min( dst.Min.x, src.Min.x );
        dst.Min.y = std::min( dst.Min.y, src.Min.y );
        dst.Min.z = std::min( dst.Min.z, src.Min.z );
        dst.Max.x = std::max( dst.Max.x, src.Max.x );
        dst.Max.y = std::max( dst.Max.y, src.Max.y );
        dst.Max.z = std::max( dst.Max.z, src.Max.z );
    }
}

/** Helper function for going through the bsp-tree */
void GothicAPI::BuildBspVobMapCacheHelper( zCBspBase* base ) {
    if ( !base )
        return;

    // Put it into the cache
    BspInfo& bvi = BspLeafVobLists[base];
    bvi.OriginalNode = base;

    bool outdoorLocation = (LoadedWorldInfo->BspTree->GetBspTreeMode() == zBSP_MODE_OUTDOOR);
    if ( base->IsLeaf() ) {
        zCBspLeaf* leaf = static_cast<zCBspLeaf*>(base);

        bvi.Front = nullptr;
        bvi.Back = nullptr;

        for ( int i = 0; i < leaf->LeafVobList.NumInArray; i++ ) {
            zCVob* vob = leaf->LeafVobList.Array[i];
            const bool indoorVobInOutdoorLeaf = outdoorLocation && vob->IsIndoorVob();

            // Get the vob info for this one
            auto vit = VobMap.find( vob );
            if ( vit != VobMap.end() ) {
                VobInfo* v = vit->second;
                if ( v ) {
                    float vobSmallSize = Engine::GAPI->GetRendererState().RendererSettings.SmallVobSize;

                    // Treat indoor vobs as indoor vobs only in outdoor locations
                    if ( indoorVobInOutdoorLeaf ) {
                        // Only add once
                        if ( std::find( bvi.IndoorVobs.begin(), bvi.IndoorVobs.end(), v ) == bvi.IndoorVobs.end() ) {
                            v->ParentBSPNodes.push_back( &bvi );
                            bvi.IndoorVobs.push_back( v );
                            v->IsIndoorVob = true;
                        }
                    } else if ( v->VisualInfo->MeshSize < vobSmallSize ) {
                        // Only add once
                        if ( std::find( bvi.SmallVobs.begin(), bvi.SmallVobs.end(), v ) == bvi.SmallVobs.end() ) {
                            v->ParentBSPNodes.push_back( &bvi );
                            bvi.SmallVobs.push_back( v );
                        }
                    } else {
                        // Only add once
                        if ( std::find( bvi.Vobs.begin(), bvi.Vobs.end(), v ) == bvi.Vobs.end() ) {
                            v->ParentBSPNodes.push_back( &bvi );
                            bvi.Vobs.push_back( v );
                        }
                    }

                }
            }

            // Get mobs
            auto sit = SkeletalVobMap.find( vob );
            if ( sit != SkeletalVobMap.end() ) {
                SkeletalVobInfo* v = sit->second;
                if ( v ) {
                    // Only add once
                    if ( std::find( bvi.Mobs.begin(), bvi.Mobs.end(), v ) == bvi.Mobs.end() ) {
                        v->ParentBSPNodes.push_back( &bvi );
                        bvi.Mobs.push_back( v );
                    }
                    v->IndoorVob = vob->IsIndoorVob();
                }
            }
        }


        for ( int i = 0; i < leaf->LightVobList.NumInArray; i++ ) {
            zCVobLight* vob = leaf->LightVobList.Array[i];

            // Add the light to the map if not already done
            auto vit = VobLightMap.find( vob );
            if ( vit == VobLightMap.end() ) {
                VobLightInfo* vi = new VobLightInfo;
                vi->Vob = vob;
                VobLightMap[vob] = vi;
                // Shadow resources are created lazily when this eligible light becomes visible.

                vi->IsIndoorVob = vob->IsIndoorVob();
            }
        }

        bvi.NumStaticLights = leaf->LightVobList.NumInArray;

        zTBBox3D expanded = base->BBox3D;
        bool hasBounds = false;
        ExpandBBoxWith( expanded, hasBounds, base->BBox3D );
        auto expandFromVobList = [&]( const std::vector<VobInfo*>& list ) {
            for ( const VobInfo* v : list ) {
                if ( v && v->Vob ) {
                    ExpandBBoxWith( expanded, hasBounds, v->Vob->GetBBox() );
                }
            }
        };
        expandFromVobList( bvi.IndoorVobs );
        expandFromVobList( bvi.SmallVobs );
        expandFromVobList( bvi.Vobs );
        for ( const SkeletalVobInfo* m : bvi.Mobs ) {
            if ( m && m->Vob ) {
                ExpandBBoxWith( expanded, hasBounds, m->Vob->GetBBox() );
            }
        }
        for ( int i = 0; i < leaf->LightVobList.NumInArray; i++ ) {
            zCVobLight* light = leaf->LightVobList.Array[i];
            if ( !light )
                continue;
            const float range = light->GetLightRange();
            if ( !std::isfinite( range ) || range <= 0.0f )
                continue;
            const XMFLOAT3 pos = light->GetPositionWorld();
            zTBBox3D lightBox;
            lightBox.Min = { pos.x - range, pos.y - range, pos.z - range };
            lightBox.Max = { pos.x + range, pos.y + range, pos.z + range };
            ExpandBBoxWith( expanded, hasBounds, lightBox );
        }
        bvi.ExpandedBBox = hasBounds ? expanded : base->BBox3D;
    } else {
        zCBspNode* node = static_cast<zCBspNode*>(base);

        bvi.OriginalNode = base;

        BuildBspVobMapCacheHelper( node->Front );
        BuildBspVobMapCacheHelper( node->Back );

        // Save front and back to this
        bvi.Front = &BspLeafVobLists[node->Front];
        bvi.Back = &BspLeafVobLists[node->Back];

        zTBBox3D expanded = base->BBox3D;
        bool hasBounds = false;
        ExpandBBoxWith( expanded, hasBounds, base->BBox3D );
        if ( node->Front && bvi.Front && bvi.Front->OriginalNode ) {
            ExpandBBoxWith( expanded, hasBounds, bvi.Front->ExpandedBBox );
        }
        if ( node->Back && bvi.Back && bvi.Back->OriginalNode ) {
            ExpandBBoxWith( expanded, hasBounds, bvi.Back->ExpandedBBox );
        }
        bvi.ExpandedBBox = hasBounds ? expanded : base->BBox3D;
    }
}

/** Builds the flat leaf cache by DFS over the BspInfo mirror tree */
void BspLeafLinearCache::Build( BspInfo* root ) {
    std::vector<BspInfo*> stack;
    stack.reserve( 512 );
    stack.push_back( root );

    while ( !stack.empty() ) {
        BspInfo* base = stack.back();
        stack.pop_back();

        if ( !base || !base->OriginalNode )
            continue;

        if ( base->OriginalNode->IsLeaf() ) {
            const zTBBox3D& bb = base->ExpandedBBox;
            MinX.push_back( bb.Min.x );
            MinY.push_back( bb.Min.y );
            MinZ.push_back( bb.Min.z );
            MaxX.push_back( bb.Max.x );
            MaxY.push_back( bb.Max.y );
            MaxZ.push_back( bb.Max.z );
            Leaves.push_back( base );
        } else {
            if ( base->Front ) stack.push_back( base->Front );
            if ( base->Back )  stack.push_back( base->Back );
        }
    }

    Count = static_cast<uint32_t>( Leaves.size() );

    // Pad to the next multiple of 8 with sentinel values that always fail frustum and distance tests.
    // Padding Min with +FLT_MAX and Max with -FLT_MAX makes any AABB distance check return infinity
    // and the p-vertex dot product will be < 0 for any valid frustum plane.
    const uint32_t padded = (Count + 7u) & ~7u;
    MinX.resize( padded,  FLT_MAX ); MinY.resize( padded,  FLT_MAX ); MinZ.resize( padded,  FLT_MAX );
    MaxX.resize( padded, -FLT_MAX ); MaxY.resize( padded, -FLT_MAX ); MaxZ.resize( padded, -FLT_MAX );
    Leaves.resize( padded, nullptr );
}

void BspLeafLinearCache::Clear() {
    MinX.clear(); MinY.clear(); MinZ.clear();
    MaxX.clear(); MaxY.clear(); MaxZ.clear();
    Leaves.clear();
    Count = 0;
}

/** Builds our BspTreeVobMap */
void GothicAPI::BuildBspVobMapCache() {
    ZoneScopedN( "GothicAPI::BuildBspVobMapCache" );

    WorldRenderCacheReady.store( false, std::memory_order_release );
    if ( !LoadedWorldInfo || !LoadedWorldInfo->BspTree
        || !LoadedWorldInfo->BspTree->GetRootNode() ) {
        LeafLinearCache.Clear();
        return;
    }

    BuildBspVobMapCacheHelper( LoadedWorldInfo->BspTree->GetRootNode() );

    // Publish the linear BSP cache first. Window validation performs world
    // queries and must never run while Gothic is still constructing/loading
    // the world or while startup/menu rendering is active.
    BuildBspLeafLinearCache();

    // Needs the BspInfo mirror tree above to exist - tags leaves with their sector ids.
    PortalCuller.SetEnabled( RendererState.RendererSettings.EnablePortalCulling );
    PortalCuller.SetNearSectorRadius( RendererState.RendererSettings.PortalCullingNearRadius );
    PortalCuller.BuildFromWorld( LoadedWorldInfo->BspTree );

    // Resolve static window and light/flame data only after the complete world
    // and renderer-side BSP cache have been built. Publish readiness only after
    // both feature configurations are complete, so loading-screen callbacks can
    // never observe partially initialized window/light links.
    ConfigureCityWindows();
    ConfigureAllPointlightShadowSources();
    WorldRenderCacheReady.store(
        LeafLinearCache.Count != 0, std::memory_order_release );
}

void GothicAPI::BuildBspLeafLinearCache() {
    WorldRenderCacheReady.store( false, std::memory_order_release );
    LeafLinearCache.Clear();
    if ( !LoadedWorldInfo || !LoadedWorldInfo->BspTree ) {
        return;
    }
    zCBspBase* rootNode = LoadedWorldInfo->BspTree->GetRootNode();
    auto rootIt = BspLeafVobLists.find( rootNode );
    if ( !rootNode || rootIt == BspLeafVobLists.end() || !rootIt->second.OriginalNode ) {
        return;
    }
    LeafLinearCache.Build( &rootIt->second );
    LogInfo() << "BspLeafLinearCache: " << LeafLinearCache.Count << " leaves indexed for SIMD culling";
}

/** Cleans empty BSPNodes */
void GothicAPI::CleanBSPNodes() {
    for ( auto&& it = BspLeafVobLists.begin(); it != BspLeafVobLists.end();) {
        if ( it->second.IsEmpty() ) {
            it = BspLeafVobLists.erase( it );
        } else {
            ++it;
        }
    }
}

/** Returns the new node from tha base node */
BspInfo* GothicAPI::GetNewBspNode( zCBspBase* base ) {
    return &BspLeafVobLists[base];
}

/** Sets/Gets the far-plane */
void GothicAPI::SetFarPlane( float value ) {
    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        camera->SetFarPlane( value );
        camera->Activate();
    }
}

float GothicAPI::GetFarPlane() {
    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        return camera->GetFarPlane();
    }
    return RendererState.RendererInfo.FarPlane;
}

/** Sets/Gets the far-plane */
void GothicAPI::SetNearPlane( float value ) {
    LogWarn() << "SetNearPlane not implemented yet!";
}

float GothicAPI::GetNearPlane() {
    if ( zCCamera* camera = zCCamera::GetCamera() ) {
        return camera->GetNearPlane();
    }
    return RendererState.RendererInfo.NearPlane;
}

/** Get material by texture name */
zCMaterial* GothicAPI::GetMaterialByTextureName( const std::string& name ) {
    for ( auto const& it : LoadedMaterials ) {
        if ( it->GetTexture() ) {
            std::string tn = it->GetTexture()->GetNameWithoutExt();
            if ( _strnicmp( name.c_str(), tn.c_str(), 255 ) == 0 )
                return it;
        }
    }

    return nullptr;
}

void GothicAPI::GetMaterialListByTextureName( const std::string& name, std::list<zCMaterial*>& list ) {
    for ( auto const& it : LoadedMaterials ) {
        if ( it->GetTexture() ) {
            std::string tn = it->GetTexture()->GetNameWithoutExt();
            if ( _strnicmp( name.c_str(), tn.c_str(), 255 ) == 0 )
                list.push_back( it );
        }
    }
}

/** Returns the time since the last frame */
float GothicAPI::GetDeltaTime() {
    const zCTimer* timer = zCTimer::GetTimer();
    return timer ? timer->frameTimeFloat / 1000.0f : 0.0f;
}

/** Sets the current texture test bind mode status */
void GothicAPI::SetTextureTestBindMode( bool enable, const std::string& currentTexture ) {
    TextureTestBindMode = enable;

    if ( enable )
        BoundTestTexture = currentTexture;
}

/** If this returns true, the property holds the name of the currently bound texture. If that is the case, any MyDirectDrawSurfaces should not bind themselfes
to the pipeline, but rather check if there are additional textures to load */
bool GothicAPI::IsInTextureTestBindMode( std::string& currentBoundTexture ) {
    if ( TextureTestBindMode )
        currentBoundTexture = BoundTestTexture;

    return TextureTestBindMode;
}

/** Lets Gothic draw its sky */
void GothicAPI::DrawSkyGothicOriginal() {
    oCGame* game = oCGame::GetGame();
    zCCamera* camera = zCCamera::GetCamera();
    if ( game && game->_zCSession_world && camera ) {
        HookedFunctions::OriginalFunctions.original_zCWorldRender( game->_zCSession_world, *camera );
    }
}

/** Reset's the material info that were previously gathered */
void GothicAPI::ResetMaterialInfo() {
    MaterialInfos.clear();
}

/** Returns the material info associated with the given material */
MaterialInfo* GothicAPI::GetMaterialInfoFrom( zCTexture* tex ) {
    auto it = MaterialInfos.find( tex );
    MaterialInfo* mi = nullptr;
    if ( it == MaterialInfos.end() ) {

        // Make a new one and try to load it
        auto info = std::make_unique<MaterialInfo>();
        MaterialInfos.emplace(tex, std::move(info));
        mi = MaterialInfos[tex].get();
        if ( tex ) {
            mi->LoadFromFile( tex->GetNameWithoutExtView() );
            if ( tex->GetNameView() == "NW_MISC_FULLALPHA_01.TGA" ) {
                mi->MaterialType = MaterialInfo::MT_FullAlpha;
            }
        }
    } else {
        mi = it->second.get();
    }

    return mi;
}

MaterialInfo* GothicAPI::GetMaterialInfoFrom( zCTexture* tex, const std::string_view textureName ) {
        auto it = MaterialInfos.find( tex );
        MaterialInfo* mi = nullptr;
        if ( it == MaterialInfos.end() ) {
            auto info = std::make_unique<MaterialInfo>();
            MaterialInfos.emplace( tex, std::move( info ) );
            mi = MaterialInfos[tex].get();
            if ( tex ) {
                mi->LoadFromFile( textureName );
                if ( textureName == "NW_MISC_FULLALPHA_01" ) {
                    mi->MaterialType = MaterialInfo::MT_FullAlpha;
                }
            }
        } else {
            mi = it->second.get();
        }

        return mi;
}

/** Adds a surface */
void GothicAPI::AddSurface( const std::string& name, MyDirectDrawSurface7* surface ) {
    std::lock_guard<std::mutex> lock( SurfacesMutex );
    SurfacesByName[name] = surface;

    for ( size_t i = 0; i < PARTICLE_TEXTURE_REPLACEMENTS.size(); ++i ) {
        if ( _stricmp( name.c_str(), PARTICLE_TEXTURE_REPLACEMENTS[i].darkName ) == 0 ) {
            ParticleDarkSurfaces[i] = surface;
            return;
        }
        if ( _stricmp( name.c_str(), PARTICLE_TEXTURE_REPLACEMENTS[i].brightName ) == 0 ) {
            ParticleBrightSurfaces[i] = surface;
            ParticleBrightTextures[i] = surface ? surface->GetGothicTexture() : nullptr;
            ParticleBrightTextureLoadAttempted[i] = surface != nullptr;
            return;
        }
    }
}

/** Gets a surface by texturename */
MyDirectDrawSurface7* GothicAPI::GetSurface( const std::string& name ) {
    std::lock_guard<std::mutex> lock( SurfacesMutex );
    auto it = SurfacesByName.find( name );
    return it != SurfacesByName.end() ? it->second : nullptr;
}

/** Removes a surface */
void GothicAPI::RemoveSurface( MyDirectDrawSurface7* surface ) {
    if ( !surface )
        return;

    std::lock_guard<std::mutex> lock( SurfacesMutex );
    SurfacesByName.erase( surface->GetTextureName() );

    for ( size_t i = 0; i < ParticleDarkSurfaces.size(); ++i ) {
        if ( ParticleDarkSurfaces[i] == surface )
            ParticleDarkSurfaces[i] = nullptr;
        if ( ParticleBrightSurfaces[i] == surface ) {
            ParticleBrightSurfaces[i] = nullptr;
            ParticleBrightTextures[i] = nullptr;
            ParticleBrightTextureLoadAttempted[i] = false;
        }
    }
}

/** Loads missing normal/FX/displacement maps for already resident surfaces when Surface Detail is enabled live. */
void GothicAPI::ReloadSurfaceDetailMaps() {
    if ( Engine::IsShuttingDown() || !RendererState.RendererSettings.AllowNormalmaps )
        return;

    bool foundAny = false;
    {
        std::lock_guard<std::mutex> lock( SurfacesMutex );
        for ( const auto& entry : SurfacesByName ) {
            MyDirectDrawSurface7* surface = entry.second;
            if ( !surface || surface->IsMovieSurface() )
                continue;

            if ( surface->GetNormalmap() != nullptr ) {
                foundAny = true;
                continue;
            }

            if ( zCTexture* tex = surface->GetGothicTexture() ) {
                surface->LoadAdditionalResources( tex );
                if ( surface->GetNormalmap() != nullptr ) {
                    foundAny = true;
                }
            }
        }
    }

    if ( foundAny ) {
        m_HasAvailableNormalmaps = true;
        m_NormalmapsChecked = true;
    } else {
        RefreshAvailableNormalmapsCache();
    }
}

void GothicAPI::RefreshAvailableNormalmapsCache() {
    m_NormalmapsChecked = true;

    // 1. Check already loaded surfaces.
    {
        std::lock_guard<std::mutex> lock( SurfacesMutex );
        for ( const auto& entry : SurfacesByName ) {
            MyDirectDrawSurface7* surface = entry.second;
            if ( surface && !surface->IsMovieSurface() && surface->GetNormalmap() != nullptr ) {
                m_HasAvailableNormalmaps = true;
                return;
            }
        }
    }

    // 2. Collect resident non-movie texture names of the currently active mod.
    std::vector<std::string> textureNames;
    std::vector<std::string> lowerTextureNames;
    {
        std::lock_guard<std::mutex> lock( SurfacesMutex );
        textureNames.reserve( SurfacesByName.size() );
        lowerTextureNames.reserve( SurfacesByName.size() );
        for ( const auto& entry : SurfacesByName ) {
            if ( entry.second && !entry.second->IsMovieSurface() ) {
                textureNames.push_back( entry.first );
                std::string lower = ToLowerMaterialName( entry.first );
                const size_t dotPos = lower.find_last_of( '.' );
                if ( dotPos != std::string::npos ) {
                    lower.resize( dotPos );
                }
                lowerTextureNames.push_back( std::move( lower ) );
            }
        }
    }

    // 3. Check filesystem replacement roots by priority tier (remaster > gd3d11 > system\replacements),
    // matching MyDirectDrawSurface7::LoadAdditionalResources exactly:
    // only normalmaps_0, normalmaps_1, ... and normalmaps_<gameName>, matched against
    // loaded textures of the active mod when resident textures are present.
    static const char* const kPrio1Roots[] = {
        "system\\remaster\\textures\\replacements\\",
        "system\\remaster\\replacements\\"
    };
    static const char* const kPrio2Roots[] = {
        "system\\gd3d11\\textures\\replacements\\",
        "system\\gd3d11\\replacements\\"
    };
    static const char* const kPrio3Roots[] = {
        "system\\replacements\\"
    };

    const std::string& gameName = GetGameName();
    auto collectFolderNormalmaps = [&]( const std::string& folderPath, std::vector<std::string>& outNames ) -> bool {
        WIN32_FIND_DATAA fileData;
        HANDLE hFile = FindFirstFileA( (folderPath + "\\*_normal.dds").c_str(), &fileData );
        if ( hFile == INVALID_HANDLE_VALUE ) {
            return false;
        }
        bool foundAny = false;
        constexpr size_t kSuffixLen = 11; // "_normal.dds"
        do {
            if ( !(fileData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ) {
                foundAny = true;
                if ( lowerTextureNames.empty() ) {
                    break;
                }
                std::string name( fileData.cFileName );
                if ( name.size() > kSuffixLen ) {
                    name.resize( name.size() - kSuffixLen );
                    outNames.push_back( ToLowerMaterialName( std::move( name ) ) );
                }
            }
        } while ( FindNextFileA( hFile, &fileData ) );
        FindClose( hFile );
        return foundAny;
    };

    auto tierHasAnyReplacementPack = [&]( const char* const* roots, size_t rootCount ) -> bool {
        for ( size_t r = 0; r < rootCount; r++ ) {
            for ( const char* prefix : { "normalmaps_", "displacementmaps_" } ) {
                if ( Toolbox::FolderExists( std::string( roots[r] ) + prefix + "0" )
                    || Toolbox::FolderExists( std::string( roots[r] ) + prefix + gameName ) ) {
                    return true;
                }
            }
        }
        return false;
    };

    auto checkTierNormalmaps = [&]( const char* const* roots, size_t rootCount ) -> bool {
        std::vector<std::string> availableStems;
        for ( int j = 0;; ++j ) {
            bool anyFolderExists = false;
            const std::string suffix = std::to_string( j );
            for ( size_t r = 0; r < rootCount; r++ ) {
                const std::string folder = std::string( roots[r] ) + "normalmaps_" + suffix;
                if ( !Toolbox::FolderExists( folder ) ) {
                    continue;
                }
                anyFolderExists = true;
                if ( collectFolderNormalmaps( folder, availableStems ) && lowerTextureNames.empty() ) {
                    return true;
                }
            }
            if ( !anyFolderExists ) {
                break;
            }
        }
        for ( size_t r = 0; r < rootCount; r++ ) {
            const std::string folder = std::string( roots[r] ) + "normalmaps_" + gameName;
            if ( Toolbox::FolderExists( folder ) ) {
                if ( collectFolderNormalmaps( folder, availableStems ) && lowerTextureNames.empty() ) {
                    return true;
                }
            }
        }
        if ( availableStems.empty() ) {
            return false;
        }
        if ( lowerTextureNames.empty() ) {
            return true;
        }
        std::sort( availableStems.begin(), availableStems.end() );
        availableStems.erase( std::unique( availableStems.begin(), availableStems.end() ), availableStems.end() );
        for ( const std::string& tex : lowerTextureNames ) {
            if ( std::binary_search( availableStems.begin(), availableStems.end(), tex ) ) {
                return true;
            }
        }
        return false;
    };

    if ( tierHasAnyReplacementPack( kPrio1Roots, std::size( kPrio1Roots ) ) ) {
        m_HasAvailableNormalmaps = checkTierNormalmaps( kPrio1Roots, std::size( kPrio1Roots ) );
        return;
    }

    if ( tierHasAnyReplacementPack( kPrio2Roots, std::size( kPrio2Roots ) ) ) {
        m_HasAvailableNormalmaps = checkTierNormalmaps( kPrio2Roots, std::size( kPrio2Roots ) );
        return;
    }

    if ( tierHasAnyReplacementPack( kPrio3Roots, std::size( kPrio3Roots ) ) ) {
        m_HasAvailableNormalmaps = checkTierNormalmaps( kPrio3Roots, std::size( kPrio3Roots ) );
        return;
    }

    // 4. Fallback: check VDFS roots for any resident texture if normalmaps were disabled at load time.
    static const char* const kVdfsRoots[] = {
        "\\_work\\data\\textures\\replacements\\",
        "\\_work\\data\\replacements\\"
    };
    for ( const std::string& texName : textureNames ) {
        for ( const char* vdfsRoot : kVdfsRoots ) {
            const std::string directPath = std::string( vdfsRoot ) + texName + "_normal.dds";
            if ( auto f = zFILE_VDFS::Create( directPath.c_str() ); f && f->Exists() ) {
                m_HasAvailableNormalmaps = true;
                return;
            }
            const std::string pack0Path = std::string( vdfsRoot ) + "normalmaps_0\\" + texName + "_normal.dds";
            if ( auto f = zFILE_VDFS::Create( pack0Path.c_str() ); f && f->Exists() ) {
                m_HasAvailableNormalmaps = true;
                return;
            }
            const std::string packGamePath = std::string( vdfsRoot ) + "normalmaps_" + gameName + "\\" + texName + "_normal.dds";
            if ( auto f = zFILE_VDFS::Create( packGamePath.c_str() ); f && f->Exists() ) {
                m_HasAvailableNormalmaps = true;
                return;
            }
        }
    }

    m_HasAvailableNormalmaps = false;
}

bool GothicAPI::HasAvailableNormalmaps() {
    if ( !m_NormalmapsChecked ) {
        RefreshAvailableNormalmapsCache();
    }
    return m_HasAvailableNormalmaps;
}

zCTexture* GothicAPI::GetParticleLightingTextureReplacement(
    zCTexture* texture, bool* replacementRequired ) {
    if ( replacementRequired )
        *replacementRequired = false;
    if ( !texture || Engine::IsShuttingDown() )
        return nullptr;

    MyDirectDrawSurface7* sourceSurface = texture->GetSurface();
    for ( size_t i = 0; i < ParticleDarkSurfaces.size(); ++i ) {
        if ( ParticleDarkSurfaces[i] != sourceSurface )
            continue;

        MyDirectDrawSurface7* replacement = ParticleBrightSurfaces[i];
        if ( replacement && !replacement->IsSurfaceReady() )
            replacement = nullptr;

        if ( !replacement && !ParticleBrightTextureLoadAttempted[i]
            && !Engine::IsShuttingDown() ) {
            ParticleBrightTextureLoadAttempted[i] = true;
            const std::string textureName =
                std::string( PARTICLE_TEXTURE_REPLACEMENTS[i].brightName ) + ".TGA";
            ParticleBrightTextures[i] = zCTexture::Load( textureName.c_str() );
        }

        if ( !replacement && ParticleBrightTextures[i] && !Engine::IsShuttingDown()
            && ParticleBrightTextures[i]->CacheIn( 0.6f ) == zRES_CACHED_IN ) {
            replacement = ParticleBrightTextures[i]->GetSurface();
        }

        if ( replacement ) {
            if ( replacementRequired )
                *replacementRequired = true;
            return replacement->GetGothicTexture();
        }

        // Once Gothic accepted a Bright resource, do not expose Dark while
        // the replacement surface is still being prepared. A missing Bright
        // resource is the only case where the original Dark texture remains
        // the fallback.
        if ( ParticleBrightTextures[i] && replacementRequired )
            *replacementRequired = true;

        return nullptr;
    }

    return nullptr;
}

/** Returns the loaded skeletal mesh vobs */
std::vector<SkeletalVobInfo*>& GothicAPI::GetSkeletalMeshVobs() {
    return SkeletalMeshVobs;
}

/** Returns the loaded skeletal mesh vobs */
std::vector<SkeletalVobInfo*>& GothicAPI::GetAnimatedSkeletalMeshVobs() {
    return AnimatedSkeletalVobs;
}

std::vector<SkeletalVobInfo*>& GothicAPI::GetPointlightAnimatedSkeletalMeshVobs() {
    return PointlightAnimatedSkeletalVobs;
}

std::vector<VobInfo*>& GothicAPI::GetPointlightAnimatedVobCasters() {
    return PointlightAnimatedVobCasters;
}

std::vector<VobInfo*>& GothicAPI::GetDynamicallyAddedVobs() {
    return DynamicallyAddedVobs;
}
    
/** Returns a texture from the given surface */
zCTexture* GothicAPI::GetTextureBySurface( MyDirectDrawSurface7* surface ) {
    for ( auto const& it : LoadedMaterials ) {
        auto const texture = it->GetTexture();
        if ( texture && texture->GetSurface() == surface )
            return texture;
    }

    return nullptr;
}

/** Resets all vob-stats drawn this frame */
void GothicAPI::ResetVobFrameStats( ) {
    for ( auto&& it : VobLightMap ) {
        it.second->VisibleInFrame = false;
    }
    for ( const auto& rendererLight : RendererPointLights ) {
        if ( rendererLight )
            rendererLight->VisibleInFrame = false;
    }
}

/** Sets the currently bound texture */
void GothicAPI::SetBoundTexture( int idx, zCTexture* tex ) {
    BoundTextures[idx] = tex;
}

zCTexture* GothicAPI::GetBoundTexture( int idx ) {
    return BoundTextures[idx];
}

/** Teleports the player to the given location */
void GothicAPI::SetPlayerPosition( const XMFLOAT3& pos ) {
    if ( oCGame::GetPlayer() )
        oCGame::GetPlayer()->ResetPos( pos );
}

/** Returns the player-vob */
zCVob* GothicAPI::GetPlayerVob() {
    return oCGame::GetPlayer();
}

void GothicAPI::AddWaterDisplacementWake(
    zCVob* owner,
    const XMFLOAT3& position, const XMFLOAT3& velocity,
    float strength, float mode, float age ) {
    if ( !owner ) {
        return;
    }

    strength = std::clamp( strength, 0.0f, 1.0f );
    const bool isLiveBow = (age < 0.0f);
    if ( !isLiveBow && strength <= 0.0f ) {
        return;
    }

    mode = std::clamp( mode, 0.0f, 2.0f );
    age = isLiveBow ? -1.0f : std::clamp( age, 0.0f, 4.0f );

    WaterDisplacementWake wake;
    wake.Owner = owner;
    wake.Position = position;
    wake.Velocity = velocity;
    wake.Strength = strength;
    wake.Mode = mode;
    wake.Age = age;

    constexpr size_t MaxTrailWakesPerActor = 9;
    size_t trailWakeCount = 0;
    auto oldestTrailForActor = WaterDisplacementWakes.end();
    auto liveBowForActor = WaterDisplacementWakes.end();
    float oldestAge = -1.0f;
    for ( auto it = WaterDisplacementWakes.begin();
        it != WaterDisplacementWakes.end(); ++it ) {
        if ( it->Owner != owner ) {
            continue;
        }

        if ( it->Age < 0.0f ) {
            liveBowForActor = it;
            continue;
        }

        ++trailWakeCount;
        if ( it->Age > oldestAge ) {
            oldestAge = it->Age;
            oldestTrailForActor = it;
        }
    }

    if ( isLiveBow ) {
        if ( strength <= 0.005f ) {
            if ( liveBowForActor != WaterDisplacementWakes.end() ) {
                WaterDisplacementWakes.erase( liveBowForActor );
            }
            return;
        }
        if ( liveBowForActor != WaterDisplacementWakes.end() ) {
            *liveBowForActor = wake;
            return;
        }
        if ( trailWakeCount + 1 > 10 && oldestTrailForActor != WaterDisplacementWakes.end() ) {
            *oldestTrailForActor = wake;
            return;
        }
        WaterDisplacementWakes.push_back( wake );
        return;
    }

    if ( trailWakeCount < MaxTrailWakesPerActor ) {
        WaterDisplacementWakes.push_back( wake );
        return;
    }

    // Keep a chronological trail per NPC matched to wave lifetime so pulses
    // fade out cleanly instead of snapping away mid-trail.
    if ( oldestTrailForActor != WaterDisplacementWakes.end() ) {
        *oldestTrailForActor = wake;
    }
}

void GothicAPI::UpdateWaterDisplacement() {
    const DWORD frame = GetTotalTimeDW();
    if ( frame == WaterDisplacementLastFrame ) {
        return;
    }
    WaterDisplacementLastFrame = frame;

    const float deltaTime = std::clamp( GetDeltaTime(), 0.0f, 0.10f );
    constexpr float MaxActorDistance = 3200.0f;
    constexpr float MaxActorDistanceSq = MaxActorDistance * MaxActorDistance;

    // Age emitted Huygens ring pulses; live bow entries (Age < 0) are updated per actor below.
    for ( auto it = WaterDisplacementWakes.begin(); it != WaterDisplacementWakes.end(); ) {
        if ( it->Age < 0.0f ) {
            ++it;
            continue;
        }
        it->Age += deltaTime;
        const float lifetime = it->Mode >= 0.5f ? 2.6f : 3.2f;
        if ( it->Age >= lifetime ) {
            it = WaterDisplacementWakes.erase( it );
        } else {
            ++it;
        }
    }

    // Update 3D underwater air bubbles (wake drag, radius-dependent buoyancy, subtle wobble, surface pop)
    for ( auto it = UnderwaterBubbles.begin(); it != UnderwaterBubbles.end(); ) {
        it->Age += deltaTime;
        // Slightly lower horizontal drag lets bubbles drift backward into the swimmer's wake before curving up.
        const float drag = std::exp( -2.0f * deltaTime );
        it->Velocity.x *= drag;
        it->Velocity.z *= drag;

        // Real air bubbles rise faster when larger (micro-bubbles linger in the wake trail; large bubbles overtake).
        const float sizeFactor = std::clamp( (it->Radius - 0.40f) / 1.95f, 0.0f, 1.0f );
        const float buoyancyAccel = 26.0f + sizeFactor * 52.0f;  // ~26..78 cm/s^2
        const float maxRiseSpeed  = 28.0f + sizeFactor * 56.0f;  // ~28..84 cm/s
        it->Velocity.y = std::min( maxRiseSpeed, it->Velocity.y + buoyancyAccel * deltaTime );

        const float wobbleAmp = 7.0f + sizeFactor * 8.0f;
        const float wobble = std::sin( it->Age * 6.5f + it->Phase ) * wobbleAmp * deltaTime;
        it->Position.x += it->Velocity.x * deltaTime + wobble;
        it->Position.y += it->Velocity.y * deltaTime;
        it->Position.z += it->Velocity.z * deltaTime + std::cos( it->Age * 5.2f + it->Phase ) * (wobbleAmp * 0.55f) * deltaTime;
        if ( it->Age >= it->MaxAge || it->Position.y >= it->SurfaceY - 3.0f ) {
            it = UnderwaterBubbles.erase( it );
        } else {
            ++it;
        }
    }

    const ShoreField* bubbleShoreField = GetShoreField();
    auto spawnActorBubbles = [&]( const XMFLOAT3& basePos, const XMFLOAT3& actorVel, float surfaceY, int count, float spread, float minRadius, float maxRadius ) {
        constexpr size_t MaxUnderwaterBubbles = 512;
        static uint32_t s_bubbleRng = 0x9E3779B9u;
        auto nextRand = [&]() -> float {
            s_bubbleRng = s_bubbleRng * 1664525u + 1013904223u;
            return static_cast<float>((s_bubbleRng >> 8) & 0x00FFFFFFu) / static_cast<float>(0x01000000u);
        };
        for ( int b = 0; b < count; ++b ) {
            if ( UnderwaterBubbles.size() >= MaxUnderwaterBubbles ) {
                UnderwaterBubbles.erase( UnderwaterBubbles.begin() );
            }
            UnderwaterBubble bubble;
            bubble.Position = XMFLOAT3(
                basePos.x + (nextRand() * 2.0f - 1.0f) * spread,
                basePos.y + (nextRand() * 2.0f - 1.0f) * spread * 0.65f,
                basePos.z + (nextRand() * 2.0f - 1.0f) * spread );
            if ( bubble.Position.y >= surfaceY - 4.0f ) {
                continue;
            }
            // Power-law size distribution: mostly fine micro-bubbles with occasional clearly larger bubbles.
            const float rRand = nextRand();
            const float rFrac = rRand * rRand;
            bubble.Radius = minRadius + rFrac * (maxRadius - minRadius);
            // Swept backward into the trailing wake first, with gentle initial upward speed.
            bubble.Velocity = XMFLOAT3(
                -actorVel.x * 0.38f + (nextRand() * 2.0f - 1.0f) * 20.0f,
                8.0f + nextRand() * 12.0f + rFrac * 10.0f,
                -actorVel.z * 0.38f + (nextRand() * 2.0f - 1.0f) * 20.0f );
            bubble.Age = 0.0f;
            // Small bubbles linger longer in the wake trail; large bubbles rise out sooner.
            bubble.MaxAge = 1.25f + (1.0f - rFrac) * 0.55f + nextRand() * 0.45f;
            bubble.SurfaceY = surfaceY;
            bubble.Phase = nextRand() * 6.283185f;
            UnderwaterBubbles.push_back( bubble );
        }
    };

    ++WaterDisplacementUpdateSerial;
    const XMFLOAT3 cameraPosition = GetCameraPosition();

    oCNPC* player = oCGame::GetPlayer();
    bool playerInCache = false;

    auto eraseLiveBowWakeForOwner = [&]( zCVob* owner ) {
        if ( !owner ) {
            return;
        }
        WaterDisplacementWakes.erase(
            std::remove_if( WaterDisplacementWakes.begin(), WaterDisplacementWakes.end(),
                [owner]( const WaterDisplacementWake& wake ) {
                    return wake.Owner == owner && wake.Age < 0.0f;
                } ),
            WaterDisplacementWakes.end() );
    };

    auto processWaterActor = [&]( oCNPC* npc ) {
        if ( !npc ) {
            return;
        }

        if ( !npc->GetShowVisual() ) {
            eraseLiveBowWakeForOwner( npc );
            return;
        }

        const XMFLOAT3 position = npc->GetPositionWorld();
        const float cameraDX = position.x - cameraPosition.x;
        const float cameraDZ = position.z - cameraPosition.z;
        if ( cameraDX * cameraDX + cameraDZ * cameraDZ > MaxActorDistanceSq ) {
            eraseLiveBowWakeForOwner( npc );
            auto stateIt = WaterDisplacementActors.find( npc );
            if ( stateIt != WaterDisplacementActors.end() ) {
                stateIt->second.LastSeenUpdate = WaterDisplacementUpdateSerial;
            }
            return;
        }

        auto stateIt = WaterDisplacementActors.find( npc );
        if ( stateIt == WaterDisplacementActors.end() ) {
            stateIt = WaterDisplacementActors.emplace( npc, WaterDisplacementActorState{} ).first;
        }
        WaterDisplacementActorState& state = stateIt->second;
        state.LastSeenUpdate = WaterDisplacementUpdateSerial;

        if ( !state.Initialized ) {
            state.Position = position;
            state.Initialized = true;
            return;
        }

        const float moveDX = position.x - state.Position.x;
        const float moveDZ = position.z - state.Position.z;
        const float moveDistance = std::sqrt( moveDX * moveDX + moveDZ * moveDZ );

        // A large jump is a teleport/reset, not a water interaction. Re-anchor
        // the actor so a teleport cannot leave a long streak of ripples.
        if ( moveDistance > 500.0f ) {
            eraseLiveBowWakeForOwner( npc );
            state.Position = position;
            state.Velocity = XMFLOAT3( 0.0f, 0.0f, 0.0f );
            state.Speed = 0.0f;
            state.FallVelocityY = 0.0f;
            state.WakeStrength = 0.0f;
            state.WakeEmitTimer = 0.0f;
            state.TreadEmitTimer = 0.0f;
            state.WakeMoving = false;
            state.WasActiveInWater = false;
            return;
        }

        const float inverseDeltaTime = deltaTime > 0.001f ? 1.0f / deltaTime : 0.0f;
        const XMFLOAT3 rawVelocity(
            moveDX * inverseDeltaTime, 0.0f, moveDZ * inverseDeltaTime );
        const float rawSpeed = std::sqrt(
            rawVelocity.x * rawVelocity.x + rawVelocity.z * rawVelocity.z );
        const float velocityResponse = 1.0f - std::exp( -12.0f * deltaTime );
        state.Velocity.x += (rawVelocity.x - state.Velocity.x) * velocityResponse;
        state.Velocity.z += (rawVelocity.z - state.Velocity.z) * velocityResponse;
        state.Speed += (rawSpeed - state.Speed) * velocityResponse;
        const float rawVelY = (position.y - state.Position.y) * inverseDeltaTime;
        if ( rawVelY < state.FallVelocityY ) {
            state.FallVelocityY = rawVelY;
        } else {
            state.FallVelocityY += (rawVelY - state.FallVelocityY) * velocityResponse;
        }

        int bodyState = -1;
#if !defined(BUILD_SPACER)
        bodyState = npc->GetBodyState() & NPC_BODY_STATE_MASK;
#endif

        // The native bodyState is the authoritative swim/dive animation
        // state. Do not add the model-channel idle heuristic here: a paused
        // or single-channel swim animation must still disturb the water.
        const bool swimming = bodyState == NPC_BODY_SWIM
            || bodyState == NPC_BODY_DIVE;

        bool waterGroundContact = false;
        if ( zCPolygon* groundPolygon = npc->GetGroundPoly() ) {
            if ( zCMaterial* groundMaterial = groundPolygon->GetMaterial() ) {
                waterGroundContact = groundMaterial->GetMatGroup() == zMAT_GROUP_WATER;
            }
        }

        constexpr float MinimumWaterMovementSpeed = 0.035f;
        const bool movingThroughWater = rawSpeed > MinimumWaterMovementSpeed
            || state.Speed > MinimumWaterMovementSpeed;

        auto findWaterSurfaceInColumn = [&]( const XMFLOAT3& pos, float minWaterY, float maxWaterY, bool stopAtFirst, float& outWaterY ) -> bool {
            static std::vector<WorldMeshSectionInfo*> nearbySections;
            nearbySections.clear();
            GetIntersectingSections(
                XMFLOAT3( pos.x - 10.0f, minWaterY, pos.z - 10.0f ),
                XMFLOAT3( pos.x + 10.0f, maxWaterY, pos.z + 10.0f ),
                nearbySections );

            bool found = false;
            float bestWaterY = FLT_MAX;

            auto testTriangleRange = [&]( const WorldMeshInfo* mesh, size_t startIdx, size_t count ) -> bool {
                const size_t endIdx = (std::min)( startIdx + count, mesh->Indices.size() );
                for ( size_t i = startIdx; i + 2 < endIdx; i += 3 ) {
                    const VERTEX_INDEX i0 = mesh->Indices[i];
                    const VERTEX_INDEX i1 = mesh->Indices[i + 1];
                    const VERTEX_INDEX i2 = mesh->Indices[i + 2];
                    if ( i0 >= mesh->Vertices.size() || i1 >= mesh->Vertices.size() || i2 >= mesh->Vertices.size() ) {
                        continue;
                    }
                    const auto& p0 = mesh->Vertices[i0].Position;
                    const auto& p1 = mesh->Vertices[i1].Position;
                    const auto& p2 = mesh->Vertices[i2].Position;
                    const float v0x = p2.x - p0.x, v0z = p2.z - p0.z;
                    const float v1x = p1.x - p0.x, v1z = p1.z - p0.z;
                    const float v2x = pos.x - p0.x, v2z = pos.z - p0.z;
                    const float dot00 = v0x * v0x + v0z * v0z;
                    const float dot01 = v0x * v1x + v0z * v1z;
                    const float dot02 = v0x * v2x + v0z * v2z;
                    const float dot11 = v1x * v1x + v1z * v1z;
                    const float dot12 = v1x * v2x + v1z * v2z;
                    const float denom = dot00 * dot11 - dot01 * dot01;
                    if ( std::abs( denom ) < 1e-4f ) {
                        continue;
                    }
                    const float invDenom = 1.0f / denom;
                    const float u = (dot11 * dot02 - dot01 * dot12) * invDenom;
                    const float v = (dot00 * dot12 - dot01 * dot02) * invDenom;
                    if ( u < -0.02f || v < -0.02f || (u + v) > 1.02f ) {
                        continue;
                    }
                    const float waterY = p0.y + u * (p2.y - p0.y) + v * (p1.y - p0.y);
                    if ( waterY >= minWaterY && waterY <= maxWaterY ) {
                        if ( stopAtFirst ) {
                            outWaterY = waterY;
                            return true;
                        }
                        if ( waterY < bestWaterY ) {
                            bestWaterY = waterY;
                            found = true;
                        }
                    }
                }
                return false;
            };

            for ( WorldMeshSectionInfo* section : nearbySections ) {
                if ( !section ) {
                    continue;
                }
                for ( const auto& [key, mesh] : section->WorldMeshes ) {
                    if ( !mesh || !key.Info ) {
                        continue;
                    }
                    if ( key.Info->MaterialType != MaterialInfo::MT_Water
                        && key.Info->MaterialType != MaterialInfo::MT_Ocean ) {
                        continue;
                    }
                    if ( mesh->Vertices.empty() || mesh->Indices.size() < 3 ) {
                        continue;
                    }
                    if ( mesh->HasBoundingBox ) {
                        const auto& bMin = mesh->BoundingBox.Min;
                        const auto& bMax = mesh->BoundingBox.Max;
                        if ( pos.x < bMin.x || pos.x > bMax.x || pos.z < bMin.z || pos.z > bMax.z
                            || bMax.y < minWaterY || bMin.y > maxWaterY ) {
                            continue;
                        }
                    }
                    if ( !mesh->Clusters.empty() ) {
                        for ( const MeshCluster& cluster : mesh->Clusters ) {
                            const auto& cMin = cluster.Bounds.Min;
                            const auto& cMax = cluster.Bounds.Max;
                            if ( pos.x < cMin.x || pos.x > cMax.x || pos.z < cMin.z || pos.z > cMax.z
                                || cMax.y < minWaterY || cMin.y > maxWaterY ) {
                                continue;
                            }
                            if ( testTriangleRange( mesh, cluster.IndexOffset, cluster.IndexCount ) ) {
                                return true;
                            }
                        }
                    } else if ( testTriangleRange( mesh, 0, mesh->Indices.size() ) ) {
                        return true;
                    }
                }
            }
            if ( found ) {
                outWaterY = bestWaterY;
            }
            return found;
        };

        auto isActorWadingInWaterMesh = [&]( oCNPC* actor, const XMFLOAT3& pos ) -> bool {
            const zTBBox3D npcBox = actor->GetBBox();
            float feetY = npcBox.Min.y;
            float headY = npcBox.Max.y;
            if ( !std::isfinite( feetY ) || !std::isfinite( headY ) || headY <= feetY ) {
                feetY = pos.y - 85.0f;
                headY = pos.y + 85.0f;
            }
            const float minWaterY = feetY + 6.0f;
            if ( minWaterY > headY ) {
                return false;
            }
            float hitY = 0.0f;
            return findWaterSurfaceInColumn( pos, minWaterY, headY, true, hitY );
        };

        if ( !swimming && !waterGroundContact && movingThroughWater ) {
            waterGroundContact = isActorWadingInWaterMesh( npc, position );
        }
        // GroundPoly is the primary shallow-water signal. During the swim ->
        // wade transition Gothic can briefly keep the old ground polygon (or
        // report a non-walk body state), so retain a moving water interaction
        // for the transition instead of dropping the wading wake entirely.
        // The carry is only valid while movement continues; stopping on dry
        // land clears it on the next update.
        const bool continuedWaterMovement = state.WakeMoving
            && movingThroughWater && !swimming;
        const bool wading = !swimming && movingThroughWater
            && (waterGroundContact || continuedWaterMovement);
        const bool active = swimming || wading;
        const bool movementWakeActive = active && state.Speed > MinimumWaterMovementSpeed;
        const bool isDiving = bodyState == NPC_BODY_DIVE;
        bool hasDiveSurfaceY = false;
        float diveSurfaceY = position.y + 140.0f;
        if ( isDiving ) {
            if ( bubbleShoreField ) {
                const float shoreH = bubbleShoreField->SampleSurfaceHeight( position.x, position.z );
                if ( shoreH > -1.0e8f ) {
                    diveSurfaceY = shoreH;
                    hasDiveSurfaceY = true;
                }
            }
            if ( !hasDiveSurfaceY ) {
                constexpr float MaxDiveSurfaceQueryHeight = 2500.0f;
                hasDiveSurfaceY = findWaterSurfaceInColumn(
                    position, position.y - 20.0f, position.y + MaxDiveSurfaceQueryHeight, false, diveSurfaceY );
            }
        }

        // Smoothly fade surface wakes out as a diving actor descends below the water surface:
        // full effect within 40 cm, zero past 180 cm so deep dives leave no surface ripples.
        // If no surface is found above a diving actor, keep surface wakes suppressed (0.0f).
        float wakeDepthFactor = 1.0f;
        if ( isDiving ) {
            if ( hasDiveSurfaceY ) {
                const float submersion = (std::max)( 0.0f, diveSurfaceY - position.y );
                const float t = std::clamp( (submersion - 40.0f) / 140.0f, 0.0f, 1.0f );
                wakeDepthFactor = 1.0f - (t * t * (3.0f - 2.0f * t));
            } else {
                wakeDepthFactor = 0.0f;
            }
        }

        const float targetStrength = swimming
            ? std::clamp( 0.24f + state.Speed * 0.0034f, 0.24f, 0.96f ) * wakeDepthFactor
            : (wading
                ? std::clamp( 0.24f + state.Speed * 0.0034f, 0.24f, 0.82f )
                : 0.0f);

        // Emit an entry splash ring pulse and ballistic splash burst only on actual
        // water impact or swim entry; calm wading starts directly with wading ripples.
        const bool justEnteredWater = active && !state.WasActiveInWater;
        if ( justEnteredWater ) {
            const float impactSpeed = (std::max)( 0.0f, -state.FallVelocityY );
            const float splashIntensity = std::clamp( (impactSpeed - 70.0f) / 680.0f, 0.12f, 1.0f );
            if ( swimming || impactSpeed > 85.0f ) {
                const float wakeStrength = (swimming
                    ? (0.85f + 0.90f * splashIntensity)
                    : (0.62f + 0.45f * splashIntensity)) * wakeDepthFactor;
                if ( wakeStrength > 0.015f ) {
                    AddWaterDisplacementWake(
                        npc,
                        position, XMFLOAT3( 0.0f, 0.0f, 0.0f ),
                        wakeStrength,
                        2.0f, 0.0f );
                }
            } else {
                state.WakeStrength = (std::max)( state.WakeStrength, targetStrength * 0.75f );
                AddWaterDisplacementWake(
                    npc,
                    position, state.Velocity,
                    state.WakeStrength,
                    1.0f, 0.0f );
            }
            state.TreadEmitTimer = 0.0f;
        }
        state.WasActiveInWater = active;

        const float nextWakeMode = swimming ? 0.0f : 1.0f;
        const bool wakeModeChanged = movementWakeActive
            && state.WakeMoving
            && std::abs( state.WakeMode - nextWakeMode ) > 0.5f;
        if ( wakeModeChanged ) {
            // Remove only nearby opposite-mode trail rings on swim<->wade transition.
            for ( auto wakeIt = WaterDisplacementWakes.begin();
                wakeIt != WaterDisplacementWakes.end(); ) {
                const float dx = wakeIt->Position.x - position.x;
                const float dz = wakeIt->Position.z - position.z;
                if ( wakeIt->Owner == npc
                    && wakeIt->Age >= 0.0f
                    && wakeIt->Mode < 1.5f
                    && wakeIt->Mode != nextWakeMode
                    && dx * dx + dz * dz < 420.0f * 420.0f ) {
                    wakeIt = WaterDisplacementWakes.erase( wakeIt );
                } else {
                    ++wakeIt;
                }
            }
            state.WakeEmitTimer = 0.0f;
        }

        // Cadence matched to trail slot count (9) & ring lifetime (3.2s swim / 2.6s wade)
        // so rings complete their smooth fadeout before being recycled.
        const float emissionInterval = swimming ? 0.36f : 0.29f;
        if ( movementWakeActive ) {
            if ( !state.WakeMoving ) {
                state.WakeEmitTimer = justEnteredWater ? 0.0f : emissionInterval * 0.75f;
            } else {
                state.WakeEmitTimer = std::min(
                    state.WakeEmitTimer + deltaTime, emissionInterval * 1.25f );
            }
            state.TreadEmitTimer = 0.0f;
        } else {
            state.WakeEmitTimer = 0.0f;
            if ( swimming ) {
                state.TreadEmitTimer += deltaTime;
            } else {
                state.TreadEmitTimer = 0.0f;
            }
        }
        state.WakeMoving = movementWakeActive;

        const float wakeResponse = 1.0f - std::exp( -(active ? 10.0f : 7.0f) * deltaTime );
        state.WakeStrength += (targetStrength - state.WakeStrength) * wakeResponse;

        if ( active ) {
            state.WakeMode = nextWakeMode;
        } else {
            // Let the last wake fade out briefly after leaving the water.
            state.Velocity.x *= std::exp( -8.0f * deltaTime );
            state.Velocity.z *= std::exp( -8.0f * deltaTime );
            state.WakeMode = 0.0f;
        }

        // Maintain one live bow/body wake updated every frame at the swimmer's real position;
        // erase it once depth-fade or inactivity brings WakeStrength down to zero.
        if ( state.WakeStrength > 0.01f ) {
            AddWaterDisplacementWake(
                npc,
                position, state.Velocity, state.WakeStrength,
                state.WakeMode, -1.0f );
        } else {
            eraseLiveBowWakeForOwner( npc );
        }

        if ( movementWakeActive && state.WakeStrength > 0.015f ) {
            if ( state.WakeEmitTimer >= emissionInterval ) {
                state.WakeEmitTimer -= emissionInterval;
                AddWaterDisplacementWake(
                    npc,
                    position, state.Velocity, state.WakeStrength,
                    state.WakeMode, 0.0f );
            }
        } else if ( swimming && state.TreadEmitTimer >= 1.35f ) {
            state.TreadEmitTimer -= 1.35f;
            if ( wakeDepthFactor > 0.05f && state.WakeStrength > 0.015f ) {
                AddWaterDisplacementWake(
                    npc,
                    position, XMFLOAT3( 0.0f, 0.0f, 0.0f ),
                    std::clamp( state.WakeStrength * 0.48f, 0.14f, 0.28f ) * wakeDepthFactor,
                    0.0f, 0.0f );
            }
        }

        // Spawn physical 3D underwater air bubbles on dive/swim movement and water entry
        if ( swimming ) {
            float actorSurfaceY = isDiving && hasDiveSurfaceY
                ? (diveSurfaceY + 2.0f)
                : (position.y + (isDiving ? 140.0f : 18.0f));
            if ( !isDiving && bubbleShoreField ) {
                const float shoreH = bubbleShoreField->SampleSurfaceHeight( position.x, position.z );
                if ( shoreH > -1.0e8f ) {
                    actorSurfaceY = shoreH + 2.0f;
                }
            }
            // Dedicated bubble threshold (cm/s) so tiny dive-idle drift and smoothed speed
            // tail do not keep full-rate swim bubbles firing while hovering in place.
            const bool bubbleMoving = (rawSpeed > 20.0f && state.Speed > 18.0f)
                || std::abs( rawVelY ) > 35.0f;
            if ( justEnteredWater ) {
                spawnActorBubbles( XMFLOAT3( position.x, position.y - 12.0f, position.z ), state.Velocity, actorSurfaceY, 22, 34.0f, 0.55f, 2.75f );
                state.BubbleEmitTimer = 0.0f;
            } else if ( isDiving && bubbleMoving ) {
                state.BubbleEmitTimer += deltaTime;
                if ( state.BubbleEmitTimer >= 0.055f ) {
                    state.BubbleEmitTimer = 0.0f;
                    const XMFLOAT3 emitPos( position.x, position.y + 6.0f, position.z );
                    spawnActorBubbles( emitPos, state.Velocity, actorSurfaceY, 5, 30.0f, 0.40f, 2.25f );
                }
            } else if ( isDiving ) {
                state.BubbleEmitTimer += deltaTime;
                if ( state.BubbleEmitTimer >= 0.48f ) {
                    state.BubbleEmitTimer = 0.0f;
                    const XMFLOAT3 emitPos( position.x, position.y + 10.0f, position.z );
                    spawnActorBubbles( emitPos, state.Velocity, actorSurfaceY, 1, 18.0f, 0.45f, 1.60f );
                }
            } else if ( bubbleMoving ) {
                state.BubbleEmitTimer += deltaTime;
                if ( state.BubbleEmitTimer >= 0.085f ) {
                    state.BubbleEmitTimer = 0.0f;
                    const XMFLOAT3 emitPos( position.x, position.y - 18.0f, position.z );
                    spawnActorBubbles( emitPos, state.Velocity, actorSurfaceY, 3, 30.0f, 0.40f, 2.25f );
                }
            } else {
                state.BubbleEmitTimer = 0.0f;
            }
        } else {
            state.BubbleEmitTimer = 0.0f;
        }

        state.Position = position;
    };

    for ( SkeletalVobInfo* vobInfo : SkeletalMeshVobs ) {
        if ( !vobInfo || !vobInfo->Vob || vobInfo->Vob->GetVobType() != zVOB_TYPE_NSC ) {
            continue;
        }

        oCNPC* npc = static_cast<oCNPC*>( vobInfo->Vob );
        playerInCache |= npc == player;
        processWaterActor( npc );
    }

    // The player can be temporarily absent from the skeletal cache while its
    // model is reloaded. Water interaction must remain independent of that
    // render-cache lifetime.
    if ( player && !playerInCache ) {
        processWaterActor( player );
    }

    for ( auto it = WaterDisplacementActors.begin(); it != WaterDisplacementActors.end(); ) {
        if ( it->second.LastSeenUpdate != WaterDisplacementUpdateSerial ) {
            eraseLiveBowWakeForOwner( it->first );
            it = WaterDisplacementActors.erase( it );
        } else {
            ++it;
        }
    }

}

void GothicAPI::UpdateFootprints() {
    if ( !RendererState.RendererSettings.GetEffectiveFootsteps() ) {
        if ( !FootprintActors.empty() || !PendingFootprintStamps.empty() ) {
            FootprintActors.clear();
            PendingFootprintStamps.clear();
            FootprintResetPending = true;
        }
        return;
    }
    if ( IsGamePaused() || !LoadedWorldInfo || !LoadedWorldInfo->MainWorld ) {
        return;
    }

    const DWORD frame = GetTotalTimeDW();
    if ( frame == FootprintLastFrame ) {
        return;
    }
    FootprintLastFrame = frame;

    ++FootprintUpdateSerial;
    const XMFLOAT3 cameraPosition = GetCameraPosition();
    constexpr float MaxActorDistance = 2400.0f;
    constexpr float MaxActorDistanceSq = MaxActorDistance * MaxActorDistance;
    constexpr size_t MaxStampsPerFrame = 96;

    const bool isIndoorWorld = LoadedWorldInfo->BspTree
        && LoadedWorldInfo->BspTree->GetBspTreeMode() == zBSP_MODE_INDOOR;
    const bool snowCoverAllowed = RendererState.RendererSettings.GetEffectiveSnowAccumulation();
    const bool dynamicSnowReady = snowCoverAllowed
        && !isIndoorWorld
        && GetSnowAccumulation() >= 0.14f;

    oCNPC* player = oCGame::GetPlayer();
    bool playerProcessed = false;

    auto classifyFootprintActor = [this]( oCNPC* npc, zCVisual* visual, GothicAPI::FootprintActorState& state ) {
        std::string combinedUpper;
        auto appendUpper = [&]( const char* raw ) {
            if ( !raw || !raw[0] ) {
                return;
            }
            if ( !combinedUpper.empty() ) {
                combinedUpper.push_back( ' ' );
            }
            for ( const unsigned char* p = reinterpret_cast<const unsigned char*>(raw); *p; ++p ) {
                combinedUpper.push_back( static_cast<char>(std::toupper( *p )) );
            }
        };

        float modelScaleXZ = 1.0f;
        if ( visual ) {
            appendUpper( visual->GetObjectName() );
            bool isModelVisual = false;
            for ( int extIdx = 0; extIdx < 4; ++extIdx ) {
                const char* ext = visual->GetFileExtension( extIdx );
                if ( !ext || !ext[0] ) {
                    break;
                }
                if ( _stricmp( ext, ".MDS" ) == 0 || _stricmp( ext, ".ASC" ) == 0 ) {
                    isModelVisual = true;
                    break;
                }
            }
            if ( isModelVisual ) {
                zCModel* model = static_cast<zCModel*>(visual);
                appendUpper( model->GetVisualName() );
                zSTRING mdsName = model->GetModelName();
                appendUpper( mdsName.ToChar() );
                mdsName.Delete();

                XMFLOAT3 scaleVec;
                XMStoreFloat3( &scaleVec, model->GetModelScaleXM() );
                if ( std::isfinite( scaleVec.x ) && std::isfinite( scaleVec.z ) && scaleVec.x > 0.1f && scaleVec.z > 0.1f ) {
                    modelScaleXZ = std::clamp( (scaleVec.x + scaleVec.z) * 0.5f, 0.45f, 2.25f );
                }
            }
        }

        state.CachedVisual = visual;
        state.CachedVisualKey = combinedUpper;
        state.RearLegs = {};
        state.FrontLegs = {};
        state.FootNodesSearched = false;
        state.TrackFrontLegs = false;
        state.StepAccumulated = 0.0f;
        state.PrintsEnabled = true;
        state.ProfileType = 0.0f;
        state.PrintScale = 1.0f;
        state.LateralSpread = 8.0f;
        state.StepWalk = 74.0f;
        state.StepSneak = 56.0f;
        state.StepSprint = 98.0f;
        state.StrengthScale = 1.0f;
        state.FootOutwardAngle = 0.0f;
        state.FrontFootOutwardAngle = 0.0f;

        if ( !FootprintDatabaseLoaded ) {
            LoadFootprintDatabase();
        }

        if ( FootprintCreatureRules.empty() ) {
            state.PrintsEnabled = false;
            return;
        }

        auto applyRule = [&]( const FootprintCreatureRule& rule ) {
            state.ProfileType = rule.Profile;
            state.PrintScale = rule.Scale * modelScaleXZ;
            state.LateralSpread = rule.Spread * modelScaleXZ;
            state.StepSneak = rule.StepSneak * modelScaleXZ;
            state.StepWalk = rule.StepWalk * modelScaleXZ;
            state.StepSprint = rule.StepSprint * modelScaleXZ;
            state.StrengthScale = rule.StrengthScale;
            state.FootOutwardAngle = rule.OutwardAngle;
            state.FrontFootOutwardAngle = rule.FrontOutwardAngle;
            state.TrackFrontLegs = rule.TrackFrontLegs;
        };

        for ( const std::string& kw : FootprintDisabledKeywords ) {
            if ( combinedUpper.find( kw ) != std::string::npos ) {
                state.PrintsEnabled = false;
                return;
            }
        }
        for ( const FootprintCreatureRule& rule : FootprintCreatureRules ) {
            bool matched = false;
            for ( const std::string& kw : rule.Keywords ) {
                if ( combinedUpper.find( kw ) != std::string::npos ) {
                    matched = true;
                    break;
                }
            }
            if ( matched ) {
                if ( !rule.PrintsEnabled ) {
                    state.PrintsEnabled = false;
                    return;
                }
                applyRule( rule );
                return;
            }
        }
        state.PrintsEnabled = false;
    };

    auto isGroundMaterialSoft = [&]( zCMaterial* groundMat, int matGroup ) -> bool {
        if ( groundMat ) {
            if ( zCTexture* groundTex = groundMat->GetAniTexture() ) {
                if ( const MaterialInfo* mi = GetMaterialInfoFrom( groundTex ) ) {
                    if ( mi->buffer.Padding2 > 0.01f ) {
                        return true;
                    }
                }
            }
        }
        return matGroup == zMAT_GROUP_SNOW;
    };

    auto processFootprintActor = [&]( oCNPC* npc ) {
        if ( !npc || !npc->GetShowVisual() ) {
            return;
        }

        const XMFLOAT3 position = npc->GetPositionWorld();
        const float camDX = position.x - cameraPosition.x;
        const float camDZ = position.z - cameraPosition.z;
        if ( camDX * camDX + camDZ * camDZ > MaxActorDistanceSq ) {
            auto it = FootprintActors.find( npc );
            if ( it != FootprintActors.end() ) {
                it->second.LastSeenUpdate = FootprintUpdateSerial;
            }
            return;
        }

        auto& state = FootprintActors[npc];
        state.LastSeenUpdate = FootprintUpdateSerial;

        if ( !state.Initialized ) {
            state.Position = position;
            state.StepAccumulated = 0.0f;
            state.Initialized = true;
            return;
        }

        const float moveDX = position.x - state.Position.x;
        const float moveDZ = position.z - state.Position.z;
        const float moveDistance = std::sqrt( moveDX * moveDX + moveDZ * moveDZ );
        state.Position = position;

        // Ignore teleports/world wraps so they do not smear footprints across the map.
        if ( moveDistance > 300.0f || moveDistance < 0.05f ) {
            if ( moveDistance < 0.05f && (state.WasMoving || state.WasAirborne) && state.PrintsEnabled ) {
                const bool stampBoth = state.WasStrafing || state.WasAirborne || (state.LastStampedFoot < 0);
                const size_t neededStamps = stampBoth ? 2 : 1;
                if ( zCPolygon* stopPoly = npc->GetGroundPoly() ) {
                    zCMaterial* stopMat = stopPoly->GetMaterial();
                    const int stopMatGroup = stopMat ? stopMat->GetMatGroup() : 0;
                    const bool stopSoft = (stopMatGroup != zMAT_GROUP_WATER)
                        && isGroundMaterialSoft( stopMat, stopMatGroup );
                    if ( (stopSoft || dynamicSnowReady) && stopMatGroup != zMAT_GROUP_WATER
                        && PendingFootprintStamps.size() + neededStamps <= MaxStampsPerFrame ) {
                        float faceX = 0.0f, faceZ = 1.0f;
                        if ( const XMFLOAT4X4* wm = npc->GetWorldMatrixPtr() ) {
                            const float ax = wm->m[0][2], az = wm->m[2][2];
                            const float lenSq = ax * ax + az * az;
                            if ( lenSq > 1.0e-5f ) {
                                const float invL = 1.0f / std::sqrt( lenSq );
                                faceX = ax * invL;
                                faceZ = az * invL;
                            }
                        }
                        const zTPlane& stopPlane = stopPoly->GetPolyPlane();
                        auto stopPlaneY = [&]( float x, float z, float fb ) {
                            if ( std::abs( stopPlane.Normal.y ) > 0.30f ) {
                                const float py = (stopPlane.Distance - stopPlane.Normal.x * x - stopPlane.Normal.z * z) / stopPlane.Normal.y;
                                if ( std::isfinite( py ) && std::abs( py - position.y ) < 320.0f ) return py;
                            }
                            return fb;
                        };
                        const float dynS = dynamicSnowReady ? std::clamp( (GetSnowAccumulation() - 0.12f) / 0.35f, 0.35f, 1.0f ) : 0.0f;
                        const float matS = stopSoft ? 0.90f : 0.0f;
                        const float str = (std::max)( dynS, matS ) * state.StrengthScale;
                        const float hdg = std::atan2( faceX, faceZ );
                        const int startFoot = stampBoth ? 0 : ((state.LastStampedFoot == 0) ? 1 : 0);
                        const int endFoot = stampBoth ? 2 : (startFoot + 1);
                        for ( int footIdx = startFoot; footIdx < endFoot; ++footIdx ) {
                            const float sgn = (footIdx == 0) ? -1.0f : 1.0f;
                            const float fx = position.x + faceZ * (sgn * state.LateralSpread);
                            const float fz = position.z - faceX * (sgn * state.LateralSpread);
                            const float fy = stopPlaneY( fx, fz, position.y - 82.0f );
                            FootprintStamp st;
                            st.Position = XMFLOAT3( fx, fy, fz );
                            st.HeadingRadians = hdg + ((footIdx == 1) ? state.FootOutwardAngle : -state.FootOutwardAngle);
                            st.Scale = state.PrintScale;
                            st.Strength = str;
                            st.IsRightFoot = (footIdx == 1) ? 1.0f : 0.0f;
                            st.SurfaceY = fy;
                            st.ProfileType = state.ProfileType;
                            PendingFootprintStamps.push_back( st );
                        }
                    }
                }
            }
            if ( moveDistance > 300.0f || state.WasMoving || state.WasAirborne ) {
                state.StepAccumulated = 0.0f;
                state.NextRightFoot = false;
                state.HasPrevDir = false;
                state.WasMoving = false;
                state.LastBodyState = -1;
                state.RearLegs.ResetSample();
                state.FrontLegs.ResetSample();
                state.WasStrafing = false;
                state.WasAirborne = false;
                state.LastStampedFoot = -1;
            }
            return;
        }

        int bodyState = -1;
#if !defined(BUILD_SPACER)
        bodyState = npc->GetBodyState() & NPC_BODY_STATE_MASK;
#endif
        const bool walkingOnFoot = (bodyState == 0)
            || (bodyState >= NPC_BODY_WALK && bodyState <= NPC_BODY_SPRINT);
        if ( !walkingOnFoot ) {
            if ( zCPolygon* gp = npc->GetGroundPoly() ) {
                zCMaterial* gm = gp->GetMaterial();
                if ( (!gm || gm->GetMatGroup() != zMAT_GROUP_WATER) && moveDistance > 2.0f ) {
                    const zTPlane& gpPlane = gp->GetPolyPlane();
                    float gpY = position.y - 82.0f;
                    if ( std::abs( gpPlane.Normal.y ) > 0.30f ) {
                        const float py = (gpPlane.Distance - gpPlane.Normal.x * position.x - gpPlane.Normal.z * position.z) / gpPlane.Normal.y;
                        if ( std::isfinite( py ) && std::abs( py - position.y ) < 320.0f ) {
                            gpY = py;
                        }
                    }
#if !defined(BUILD_SPACER)
                    const float abY = npc->GetBBox().Min.y;
#else
                    const float abY = position.y + npc->GetBBoxLocal().Min.y;
#endif
                    if ( std::isfinite( abY ) && (abY - gpY) > 18.0f ) {
                        state.WasAirborne = true;
                    }
                }
            }
            state.StepAccumulated = 0.0f;
            state.NextRightFoot = false;
            state.HasPrevDir = false;
            state.WasMoving = false;
            state.LastBodyState = -1;
            state.RearLegs.ResetSample();
            state.FrontLegs.ResetSample();
            return;
        }

        zCPolygon* groundPoly = npc->GetGroundPoly();
        if ( !groundPoly ) {
            return;
        }

        zCMaterial* groundMat = groundPoly->GetMaterial();
        const int matGroup = groundMat ? groundMat->GetMatGroup() : 0;
        if ( matGroup == zMAT_GROUP_WATER ) {
            return;
        }

        const bool isMaterialSoft = isGroundMaterialSoft( groundMat, matGroup );

        if ( !isMaterialSoft && !dynamicSnowReady ) {
            return;
        }

        zCVisual* visual = npc->GetVisual();
        if ( state.CachedVisual != visual ) {
            classifyFootprintActor( npc, visual, state );
        }
        if ( !state.PrintsEnabled ) {
            return;
        }

        const zTPlane& plane = groundPoly->GetPolyPlane();
        auto computePlaneY = [&]( float x, float z, float fallbackY ) {
            if ( std::abs( plane.Normal.y ) > 0.30f ) {
                const float planeY = (plane.Distance - plane.Normal.x * x - plane.Normal.z * z) / plane.Normal.y;
                if ( std::isfinite( planeY ) && std::abs( planeY - position.y ) < 320.0f ) {
                    return planeY;
                }
            }
            return fallbackY;
        };

        const float centerGroundY = computePlaneY( position.x, position.z, position.y - 82.0f );
#if !defined(BUILD_SPACER)
        const zTBBox3D actorBox = npc->GetBBox();
        const float actorBottomY = actorBox.Min.y;
#else
        const zTBBox3D actorBox = npc->GetBBoxLocal();
        const float actorBottomY = position.y + actorBox.Min.y;
#endif
        if ( actorBox.Max.y > actorBox.Min.y && std::isfinite( actorBottomY )
            && (actorBottomY - centerGroundY) > 34.0f ) {
            // Suppress prints while airborne (flying, hovering, jumping, falling), even for unknown mod flyers.
            state.WasAirborne = true;
            state.StepAccumulated = 0.0f;
            state.NextRightFoot = false;
            state.HasPrevDir = false;
            state.WasMoving = false;
            state.LastBodyState = -1;
            state.RearLegs.ResetSample();
            state.FrontLegs.ResetSample();
            return;
        }

        const float invDist = 1.0f / moveDistance;
        const float dirX = moveDX * invDist;
        const float dirZ = moveDZ * invDist;
        float faceX = dirX;
        float faceZ = dirZ;
        if ( const XMFLOAT4X4* worldMatrix = npc->GetWorldMatrixPtr() ) {
            const float atX = worldMatrix->m[0][2];
            const float atZ = worldMatrix->m[2][2];
            const float atLenSq = atX * atX + atZ * atZ;
            if ( atLenSq > 1.0e-5f ) {
                const float invAtLen = 1.0f / std::sqrt( atLenSq );
                faceX = atX * invAtLen;
                faceZ = atZ * invAtLen;
            }
        }
        const float dotForward = dirX * faceX + dirZ * faceZ;
        const bool walkingBackward = (dotForward < -0.5f);
        state.WasStrafing = (std::abs( dotForward ) < 0.45f);
        const float orientX = walkingBackward ? faceX : dirX;
        const float orientZ = walkingBackward ? faceZ : dirZ;

        const float dynStrength = dynamicSnowReady
            ? std::clamp( (GetSnowAccumulation() - 0.12f) / 0.35f, 0.35f, 1.0f )
            : 0.0f;
        const float matStrength = isMaterialSoft ? 0.90f : 0.0f;
        const float stampStrength = (std::max)( dynStrength, matStrength ) * state.StrengthScale;
        const float stampHeading = std::atan2( orientX, orientZ );
        const float stampScale = state.PrintScale * ((bodyState == NPC_BODY_SPRINT) ? 1.10f : 1.0f);

        auto emitFootStamp = [&]( float footX, float footY, float footZ, bool isRightFoot, float outwardAngle ) {
            if ( PendingFootprintStamps.size() >= MaxStampsPerFrame ) {
                return;
            }
            FootprintStamp stamp;
            stamp.Position = XMFLOAT3( footX, footY, footZ );
            stamp.HeadingRadians = stampHeading + (isRightFoot ? outwardAngle : -outwardAngle);
            stamp.Scale = stampScale;
            stamp.Strength = stampStrength;
            stamp.IsRightFoot = isRightFoot ? 1.0f : 0.0f;
            stamp.SurfaceY = footY;
            stamp.ProfileType = state.ProfileType;
            PendingFootprintStamps.push_back( stamp );
            state.LastStampedFoot = isRightFoot ? 1 : 0;
        };

        // Bone-based footfall detection: uses actual 3D left/right foot bones so stride length,
        // left/right start phase, strafing, and curved turns match the skeletal animation directly.
        zCModel* model = (visual && visual->GetVisualType() == zCVisual::VT_MODEL)
            ? static_cast<zCModel*>(visual)
            : nullptr;

        if ( model ) {
            zCArray<zCModelNodeInst*>* nodeList = model->GetNodeList();
            if ( nodeList && nodeList->NumInArray > 0 && nodeList->Array ) {
                if ( !state.FootNodesSearched ) {
                    state.FootNodesSearched = true;
                    int leftFootScore = 0;
                    int rightFootScore = 0;
                    int leftHandScore = 0;
                    int rightHandScore = 0;
                    for ( int i = 0; i < nodeList->NumInArray; ++i ) {
                        zCModelNodeInst* node = nodeList->Array[i];
                        if ( !node || !node->ProtoNode ) {
                            continue;
                        }
                        const char* rawName = node->ProtoNode->NodeName.ToChar();
                        if ( !rawName || !rawName[0] ) {
                            continue;
                        }
                        std::string upperName = rawName;
                        for ( char& c : upperName ) {
                            c = static_cast<char>(std::toupper( static_cast<unsigned char>(c) ));
                        }
                        if ( upperName.rfind( "ZS_", 0 ) == 0 ) {
                            continue;
                        }
                        const bool hasFoot = (upperName.find( "FOOT" ) != std::string::npos);
                        const bool hasToe = (upperName.find( "TOE" ) != std::string::npos);
                        const bool hasHand = state.TrackFrontLegs && (upperName.find( "HAND" ) != std::string::npos);
                        const bool hasFinger = state.TrackFrontLegs && (upperName.find( "FINGER" ) != std::string::npos);
                        const int footScore = hasFoot ? 2 : (hasToe ? 1 : 0);
                        const int handScore = hasHand ? 2 : (hasFinger ? 1 : 0);
                        if ( footScore == 0 && handScore == 0 ) {
                            continue;
                        }
                        const bool isLeft = (upperName.find( "L " ) != std::string::npos
                            || upperName.find( "L_" ) != std::string::npos
                            || upperName.find( "_L" ) != std::string::npos
                            || upperName.find( "LEFT" ) != std::string::npos);
                        const bool isRight = (upperName.find( "R " ) != std::string::npos
                            || upperName.find( "R_" ) != std::string::npos
                            || upperName.find( "_R" ) != std::string::npos
                            || upperName.find( "RIGHT" ) != std::string::npos);
                        if ( isLeft == isRight ) {
                            continue;
                        }
                        if ( footScore > 0 ) {
                            if ( isLeft && footScore > leftFootScore ) {
                                state.RearLegs.LeftNodeIndex = i;
                                leftFootScore = footScore;
                            } else if ( isRight && footScore > rightFootScore ) {
                                state.RearLegs.RightNodeIndex = i;
                                rightFootScore = footScore;
                            }
                        }
                        if ( handScore > 0 ) {
                            if ( isLeft && handScore > leftHandScore ) {
                                state.FrontLegs.LeftNodeIndex = i;
                                leftHandScore = handScore;
                            } else if ( isRight && handScore > rightHandScore ) {
                                state.FrontLegs.RightNodeIndex = i;
                                rightHandScore = handScore;
                            }
                        }
                    }
                }

                auto computeNodeWorldPos = [&]( int nodeIdx, const XMMATRIX& xmWorld, XMFLOAT3& outPos ) -> bool {
                    zCModelNodeInst* node = nodeList->Array[nodeIdx];
                    if ( !node ) {
                        return false;
                    }
                    const zCModelNodeInst* chain[32];
                    int depth = 0;
                    for ( const zCModelNodeInst* cur = node; cur && depth < 32; cur = cur->ParentNode ) {
                        chain[depth++] = cur;
                    }
                    XMMATRIX objMat = XMMatrixIdentity();
                    for ( int k = depth - 1; k >= 0; --k ) {
                        objMat = XMMatrixMultiply( objMat, XMLoadFloat4x4( &chain[k]->Trafo ) );
                    }
                    XMFLOAT4X4 finalWorld;
                    XMStoreFloat4x4( &finalWorld, xmWorld * objMat );
                    outPos = XMFLOAT3( finalWorld.m[0][3], finalWorld.m[1][3], finalWorld.m[2][3] );
                    return std::isfinite( outPos.x ) && std::isfinite( outPos.y ) && std::isfinite( outPos.z );
                };

                const XMMATRIX xmWorld = npc->GetWorldMatrixXM() * XMMatrixScalingFromVector( model->GetModelScaleXM() );
                const bool landingThisFrame = state.WasAirborne;
                const bool actorOnGroundForLanding = !landingThisFrame
                    || (actorBox.Max.y <= actorBox.Min.y)
                    || !std::isfinite( actorBottomY )
                    || ((actorBottomY - centerGroundY) <= 10.0f);
                if ( landingThisFrame && !actorOnGroundForLanding ) {
                    return;
                }

                auto updateLimbPair = [&]( GothicAPI::FootprintActorState::LimbPairState& limb, float outwardAngle, float maxGroundRelY ) -> bool {
                    if ( limb.LeftNodeIndex < 0 || limb.RightNodeIndex < 0
                        || limb.LeftNodeIndex >= nodeList->NumInArray
                        || limb.RightNodeIndex >= nodeList->NumInArray ) {
                        return false;
                    }
                    XMFLOAT3 leftPos, rightPos;
                    if ( !computeNodeWorldPos( limb.LeftNodeIndex, xmWorld, leftPos )
                        || !computeNodeWorldPos( limb.RightNodeIndex, xmWorld, rightPos ) ) {
                        return false;
                    }
                    const float leftGroundY = computePlaneY( leftPos.x, leftPos.z, centerGroundY );
                    const float rightGroundY = computePlaneY( rightPos.x, rightPos.z, centerGroundY );
                    const float leftRelY = leftPos.y - leftGroundY;
                    const float rightRelY = rightPos.y - rightGroundY;
                    const float frameMinRelY = (std::max)( 0.0f, (std::min)( leftRelY, rightRelY ) );
                    const bool actorTouchingGround = (actorBox.Max.y <= actorBox.Min.y)
                        || !std::isfinite( actorBottomY )
                        || ((actorBottomY - centerGroundY) <= 10.0f);

                    if ( !limb.HasSample ) {
                        limb.MinObservedRelY = frameMinRelY;
                    } else if ( actorTouchingGround && frameMinRelY <= maxGroundRelY ) {
                        const float blendRate = (frameMinRelY < limb.MinObservedRelY) ? 0.15f : 0.05f;
                        limb.MinObservedRelY += (frameMinRelY - limb.MinObservedRelY) * blendRate;
                    }
                    const float groundThreshold = (std::min)(
                        maxGroundRelY,
                        limb.MinObservedRelY + 22.0f * (std::max)( 1.0f, state.PrintScale ) );

                    if ( landingThisFrame ) {
                        const float landHeading = std::atan2( faceX, faceZ );
                        auto emitLandBone = [&]( const XMFLOAT3& bp, float gy, bool isRight ) {
                            if ( PendingFootprintStamps.size() >= MaxStampsPerFrame ) {
                                return;
                            }
                            FootprintStamp st;
                            st.Position = XMFLOAT3( bp.x, gy, bp.z );
                            st.HeadingRadians = landHeading + (isRight ? outwardAngle : -outwardAngle);
                            st.Scale = stampScale;
                            st.Strength = stampStrength;
                            st.IsRightFoot = isRight ? 1.0f : 0.0f;
                            st.SurfaceY = gy;
                            st.ProfileType = state.ProfileType;
                            PendingFootprintStamps.push_back( st );
                        };
                        if ( leftRelY <= groundThreshold ) {
                            emitLandBone( leftPos, leftGroundY, false );
                        }
                        if ( rightRelY <= groundThreshold ) {
                            emitLandBone( rightPos, rightGroundY, true );
                        }
                        limb.PrevLeftRelY = leftRelY;
                        limb.PrevRightRelY = rightRelY;
                        limb.HasSample = true;
                        return true;
                    }

                    if ( !limb.HasSample ) {
                        limb.PrevLeftRelY = leftRelY;
                        limb.PrevRightRelY = rightRelY;
                        limb.HasSample = true;
                    } else {
                        if ( leftRelY < limb.PrevLeftRelY - 0.15f ) {
                            limb.LeftDescending = true;
                        }
                        if ( rightRelY < limb.PrevRightRelY - 0.15f ) {
                            limb.RightDescending = true;
                        }

                        // Stamp at actual ground touchdown (local minimum after downward swing), independent of sideways terrain slope.
                        // For bipeds (!TrackFrontLegs), an airborne swinging foot higher than the planted foot cannot stamp.
                        const bool leftIsGroundFoot = state.TrackFrontLegs || (leftRelY <= rightRelY + 4.0f);
                        const bool rightIsGroundFoot = state.TrackFrontLegs || (rightRelY <= leftRelY + 4.0f);
                        const float outwardNudge = (outwardAngle > 0.1f) ? (state.LateralSpread * 0.30f) : 0.0f;
                        if ( limb.LeftDescending && leftRelY >= limb.PrevLeftRelY - 0.05f ) {
                            if ( !limb.LeftPlanted && leftRelY <= groundThreshold && leftIsGroundFoot ) {
                                emitFootStamp(
                                    leftPos.x - faceZ * outwardNudge,
                                    leftGroundY,
                                    leftPos.z + faceX * outwardNudge,
                                    false,
                                    outwardAngle );
                                limb.LeftPlanted = true;
                            }
                            limb.LeftDescending = false;
                        }
                        if ( limb.RightDescending && rightRelY >= limb.PrevRightRelY - 0.05f ) {
                            if ( !limb.RightPlanted && rightRelY <= groundThreshold && rightIsGroundFoot ) {
                                emitFootStamp(
                                    rightPos.x + faceZ * outwardNudge,
                                    rightGroundY,
                                    rightPos.z - faceX * outwardNudge,
                                    true,
                                    outwardAngle );
                                limb.RightPlanted = true;
                            }
                            limb.RightDescending = false;
                        }

                        if ( leftRelY > limb.PrevLeftRelY + 0.25f ) {
                            limb.LeftPlanted = false;
                        }
                        if ( rightRelY > limb.PrevRightRelY + 0.25f ) {
                            limb.RightPlanted = false;
                        }

                        limb.PrevLeftRelY = leftRelY;
                        limb.PrevRightRelY = rightRelY;
                    }
                    return true;
                };

                const float maxLimbGroundRelY = 120.0f * (std::max)( 1.0f, state.PrintScale );
                bool trackedLimbs = updateLimbPair( state.RearLegs, state.FootOutwardAngle, maxLimbGroundRelY );
                if ( state.TrackFrontLegs ) {
                    trackedLimbs |= updateLimbPair( state.FrontLegs, state.FrontFootOutwardAngle, maxLimbGroundRelY );
                }
                if ( trackedLimbs ) {
                    if ( landingThisFrame ) {
                        state.WasAirborne = false;
                        return;
                    }
                    state.PrevDirX = dirX;
                    state.PrevDirZ = dirZ;
                    state.HasPrevDir = true;
                    state.WasMoving = true;
                    state.LastBodyState = bodyState;
                    return;
                }
            }
        }

        if ( state.WasAirborne ) {
            const bool actorOnGround = (actorBox.Max.y <= actorBox.Min.y)
                || !std::isfinite( actorBottomY )
                || ((actorBottomY - centerGroundY) <= 10.0f);
            if ( !actorOnGround ) {
                return;
            }
            state.WasAirborne = false;
            const float landHeading = std::atan2( faceX, faceZ );
            for ( int footIdx = 0; footIdx < 2; ++footIdx ) {
                if ( PendingFootprintStamps.size() >= MaxStampsPerFrame ) {
                    break;
                }
                const float sgn = (footIdx == 0) ? -1.0f : 1.0f;
                const float fx = position.x + faceZ * (sgn * state.LateralSpread);
                const float fz = position.z - faceX * (sgn * state.LateralSpread);
                const float fy = computePlaneY( fx, fz, centerGroundY );
                FootprintStamp st;
                st.Position = XMFLOAT3( fx, fy, fz );
                st.HeadingRadians = landHeading + ((footIdx == 1) ? state.FootOutwardAngle : -state.FootOutwardAngle);
                st.Scale = stampScale;
                st.Strength = stampStrength;
                st.IsRightFoot = (footIdx == 1) ? 1.0f : 0.0f;
                st.SurfaceY = fy;
                st.ProfileType = state.ProfileType;
                PendingFootprintStamps.push_back( st );
            }
        }

        const float stepLength = (bodyState == NPC_BODY_RUN || bodyState == NPC_BODY_SPRINT)
            ? state.StepSprint
            : (bodyState == NPC_BODY_SNEAK ? state.StepSneak : state.StepWalk);
        if ( !state.WasMoving || state.LastBodyState != bodyState ) {
            const float startPhaseFraction = (bodyState == NPC_BODY_RUN || bodyState == NPC_BODY_SPRINT)
                ? 0.0f
                : (bodyState == NPC_BODY_SNEAK ? 0.45f : 0.25f);
            state.StepAccumulated = stepLength * startPhaseFraction;
            state.NextRightFoot = false;
            state.LastBodyState = bodyState;
            state.WasMoving = true;
        }
        state.StepAccumulated += moveDistance;
        if ( state.StepAccumulated < stepLength ) {
            return;
        }
        state.StepAccumulated = std::fmod( state.StepAccumulated, stepLength );

        float curveOutwardOffset = 0.0f;
        if ( state.HasPrevDir && !walkingBackward ) {
            const float turnCross = state.PrevDirX * dirZ - state.PrevDirZ * dirX;
            curveOutwardOffset = std::clamp( turnCross * 36.0f, -16.0f, 16.0f );
        }
        state.PrevDirX = dirX;
        state.PrevDirZ = dirZ;
        state.HasPrevDir = true;

        const float sideSign = state.NextRightFoot ? 1.0f : -1.0f;
        state.NextRightFoot = !state.NextRightFoot;

        // rightXZ = (orientZ, -orientX) matches PS_PFX_Footprint.hlsl so NextRightFoot=false (sideSign=-1) stamps on the left.
        const float lateralOffset = sideSign * state.LateralSpread + (walkingBackward ? 0.0f : curveOutwardOffset);
        const float footX = position.x + orientZ * lateralOffset;
        const float footZ = position.z - orientX * lateralOffset;
        const float footY = computePlaneY( footX, footZ, centerGroundY );

        emitFootStamp( footX, footY, footZ, (sideSign > 0.0f), state.FootOutwardAngle );
    };

    for ( SkeletalVobInfo* vobInfo : SkeletalMeshVobs ) {
        if ( !vobInfo || !vobInfo->Vob || vobInfo->Vob->GetVobType() != zVOB_TYPE_NSC ) {
            continue;
        }
        oCNPC* npc = static_cast<oCNPC*>( vobInfo->Vob );
        playerProcessed |= (npc == player);
        processFootprintActor( npc );
    }

    if ( player && !playerProcessed ) {
        processFootprintActor( player );
    }

    for ( auto it = FootprintActors.begin(); it != FootprintActors.end(); ) {
        if ( it->second.LastSeenUpdate != FootprintUpdateSerial ) {
            it = FootprintActors.erase( it );
        } else {
            ++it;
        }
    }
}

size_t GothicAPI::CollectNearbyNpcInteractionPositions( const XMFLOAT3& center, float maxDistanceWorld, size_t maxCount, float4* outPositions ) {
    if ( !outPositions || maxCount == 0 || maxDistanceWorld <= 0.0f ) {
        return 0;
    }

    constexpr size_t LocalCapacity = 5;
    maxCount = std::min( maxCount, LocalCapacity );

    struct Candidate {
        float DistanceSq = FLT_MAX;
        XMFLOAT3 Position = XMFLOAT3( 0, 0, 0 );
    };

    Candidate nearest[LocalCapacity];
    const float maxDistanceSq = maxDistanceWorld * maxDistanceWorld;
    zCVob* player = GetPlayerVob();
    zCWorld* playerWorld = player ? player->GetHomeWorld() : nullptr;

    // Use the registered world-vob list rather than the NPC model cache. The
    // latter can be rebuilt when armor/models change and does not reliably
    // represent every currently active NPC.
    for ( SkeletalVobInfo* vobInfo : SkeletalMeshVobs ) {
        if ( !vobInfo || !vobInfo->Vob || vobInfo->Vob->GetVobType() != zVOB_TYPE_NSC ) {
            continue;
        }
        oCNPC* npc = static_cast<oCNPC*>(vobInfo->Vob);
        if ( npc->IsAPlayer() || !npc->GetShowVisual() ) {
            continue;
        }
        if ( playerWorld && npc->GetHomeWorld() != playerWorld ) {
            continue;
        }

        const XMFLOAT3 npcPos = npc->GetPositionWorld();
        const float dx = npcPos.x - center.x;
        const float dz = npcPos.z - center.z;
        const float distanceSq = dx * dx + dz * dz;
        if ( distanceSq > maxDistanceSq ) {
            continue;
        }

        for ( size_t i = 0; i < maxCount; ++i ) {
            if ( distanceSq >= nearest[i].DistanceSq ) {
                continue;
            }
            for ( size_t j = maxCount - 1; j > i; --j ) {
                nearest[j] = nearest[j - 1];
            }
            nearest[i].DistanceSq = distanceSq;
            nearest[i].Position = npcPos;
            break;
        }
    }

    size_t count = 0;
    for ( size_t i = 0; i < maxCount && nearest[i].DistanceSq < FLT_MAX; ++i ) {
        outPositions[count++] = float4( nearest[i].Position.x, nearest[i].Position.y, nearest[i].Position.z, 1.0f );
    }

    return count;
}



/** Saves the users settings from the menu */
XRESULT GothicAPI::SaveMenuSettings( const std::string& file ) {
    TCHAR NPath[MAX_PATH];
    // Returns Gothic directory.
    int len = GetCurrentDirectory( MAX_PATH, NPath );
    // Get path to Gothic.Ini
    auto ini = std::string( NPath, len ).append( "\\" + file );

    LogInfo() << "Saving menu settings to " << ini;
    GothicRendererSettings& s = RendererState.RendererSettings;

    // [General]
    const auto storedGraphicsPreset = GothicRendererSettings::GraphicsPresetOrDefault(
        static_cast<int>( s.GraphicsPreset ) );
    WritePrivateProfileStringA( "General", "GraphicsPreset", std::to_string( static_cast<int>( storedGraphicsPreset ) ).c_str(), ini.c_str() );
    const char* langStr = "EN";
    if ( s.D3D11Language == GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_GERMAN ) {
        langStr = "DE";
    } else if ( s.D3D11Language == GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_POLISH ) {
        langStr = "PL";
    } else if ( s.D3D11Language == GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_RUSSIAN ) {
        langStr = "RU";
    }
    WritePrivateProfileStringA( "General", "Language", langStr, ini.c_str() );
    WritePrivateProfileStringA( "General", "WorldDrawDistance", std::to_string( s.SectionDrawRadius ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "ObjectDrawDistance", float_to_string( s.OutdoorSmallVobDrawRadius, 6 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "GrassDetails", std::to_string( s.GrassDetailsLevel ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "General", "TextureQuality", std::to_string(
        TextureQualityOrDefault( s.textureMaxSize ) ).c_str(), ini.c_str() );

    // [Display]
    auto res = Engine::GraphicsEngine ? Engine::GraphicsEngine->GetBackbufferResolution() : s.LoadedResolution;
    if ( res.x <= 0 || res.y <= 0 ) {
        RECT desktopRect;
        GetClientRect( GetDesktopWindow(), &desktopRect );
        res.x = desktopRect.right;
        res.y = desktopRect.bottom;
    }
    WritePrivateProfileStringA( "Display", "Width", std::to_string( res.x ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "Height", std::to_string( res.y ).c_str(), ini.c_str() );
    const int displayMode = ( s.ChangeWindowPreset == WINDOW_MODE_WINDOWED || ( s.ChangeWindowPreset == 0 && !s.StretchWindow ) ) ? 1 : 0;
    WritePrivateProfileStringA( "Display", "DisplayMode", std::to_string( displayMode ).c_str(), ini.c_str() );
    static int s_lastWrittenDisplayMode = -1;
    if ( s_lastWrittenDisplayMode != displayMode ) {
        s_lastWrittenDisplayMode = displayMode;
        char gothicIniPath[MAX_PATH];
        int dirLen = GetCurrentDirectoryA( MAX_PATH, gothicIniPath );
        std::string gothicIni = std::string( gothicIniPath, dirLen ).append( "\\Gothic.ini" );
        WritePrivateProfileStringA( "VIDEO", "zStartupWindowed", displayMode == 1 ? "1" : "0", gothicIni.c_str() );
    }
    WritePrivateProfileStringA( "Display", "ResolutionScale", std::to_string( s.ResolutionScalePercent ).c_str(), ini.c_str() );
    const auto storedAntiAliasing = GothicRendererSettings::AntiAliasingModeOrDefault(
        static_cast<int>( s.AntiAliasingMode ) );
    WritePrivateProfileStringA( "Display", "AntiAliasing", std::to_string(
        static_cast<int>( storedAntiAliasing ) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "VSync", std::to_string( s.EnableVSync ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "FpsLimit", std::to_string( s.FpsLimit ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "Contrast", float_to_string( s.GammaValue, 6 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "Brightness", float_to_string( s.BrightnessValue, 6 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Display", "Saturation", float_to_string( s.SaturationValue, 6 ).c_str(), ini.c_str() );

    // [Effects]
    WritePrivateProfileStringA( "Effects", "HDRTonemapping", std::to_string( s.EnableHDR ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "HDRTonemappingStrength", float_to_string( s.BloomStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "MotionBlur", std::to_string( s.EnableMotionBlur ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "MotionBlurStrength", float_to_string( s.MotionBlurStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "LightShafts", std::to_string( s.AreGodRaysEnabled() ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "LightShaftsStrength", float_to_string( s.GodRayStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "DepthOfField", std::to_string( s.EnableDoF ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "DepthOfFieldStrength", float_to_string( s.DoFBokehRadius / 3.5f, 2 ).c_str(), ini.c_str() );
    const auto storedWindState = GothicRendererSettings::WindEffectsStateOrDefault(
        static_cast<int>( s.WindEffectsEnabled ) );
    WritePrivateProfileStringA( "Effects", "WindEffects", std::to_string(
        storedWindState == GothicRendererSettings::EWindEffectsState::ENABLED ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "WindEffectsStrength", float_to_string( s.WindEffectsStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "WaterReflections", std::to_string( s.EnableSSR ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "WaterReflectionsStrength", float_to_string( s.SSRStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "WaterWaves", std::to_string( s.AdvancedWaterAnimation ? TRUE : FALSE ).c_str(), ini.c_str() );
    auto storedWeatherSystem = GothicRendererSettings::WeatherSystemOrDefault( static_cast<int>(s.WeatherSystem) );
    if ( s.AdvancedPerformanceOptions ) {
        GothicRendererSettings::E_WeatherSystem matchedPreset = storedWeatherSystem;
        if ( s.DetectMatchingWeatherSystemPreset( matchedPreset ) ) {
            storedWeatherSystem = matchedPreset;
        }
    }
    WritePrivateProfileStringA( "Effects", "WeatherSystem", std::to_string( static_cast<int>(storedWeatherSystem) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_WeatherPrecipitation", std::to_string( static_cast<int>(s.GetEffectivePrecipitationMode()) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_WeatherLowClouds", std::to_string( s.EnableDynamicClouds ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_WeatherPuddles", std::to_string( s.RainPuddles ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_WeatherWetReflections", std::to_string( s.WeatherWetReflections ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_WeatherSnowCover", std::to_string( static_cast<int>(s.GetEffectiveSnowCoverMode()) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "SurfaceDetail", std::to_string( s.AllowNormalmaps ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "SurfaceDetailStrength", float_to_string( s.SurfaceDetailStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_NormalmapStrength", float_to_string( s.AdvancedNormalmapStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_NormalmapFormat", std::to_string( static_cast<int>(
        GothicRendererSettings::NormalmapConventionOrDefault( static_cast<int>(s.NormalmapConvention) )) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_DisplacementMaps", std::to_string( s.AdvancedDisplacementMapsEnabled ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_DisplacementStrength", float_to_string( s.AdvancedDisplacementStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Effects", "Advanced_DisplacementMode", std::to_string( static_cast<int>(
        GothicRendererSettings::DisplacementPolarityOrDefault( static_cast<int>(s.DisplacementPolarity) )) ).c_str(), ini.c_str() );

    // [Shadows]
    const auto storedShadowQuality = GothicRendererSettings::ShadowQualityOrDefault(
        static_cast<int>( s.ShadowQuality ) );
    WritePrivateProfileStringA( "Shadows", "ShadowQuality", std::to_string( static_cast<int>( storedShadowQuality ) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_CSMEnabled", std::to_string( s.EnableShadows ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_CSMResolution", std::to_string( s.ShadowMapSize ).c_str(), ini.c_str() );
    const auto storedCsmFilter = GothicRendererSettings::ShadowKernelQualityOrDefault(
        static_cast<int>( s.CSMShadowKernel ), GothicRendererSettings::SHADOW_KERNEL_PCF_MEDIUM );
    WritePrivateProfileStringA( "Shadows", "Advanced_CSMFilter", std::to_string(
        static_cast<int>( storedCsmFilter ) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_CSMRange", float_to_string( s.WorldShadowRangeScale, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_CSMSoftness", float_to_string( s.ShadowSoftness, 2 ).c_str(), ini.c_str() );
    const bool pointlightShadowsEnabled = s.EnablePointlightShadows != GothicRendererSettings::PLS_DISABLED;
    WritePrivateProfileStringA( "Shadows", "Advanced_PointlightEnabled", std::to_string( pointlightShadowsEnabled ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_PointlightResolution", std::to_string( s.PointlightShadowMapSize ).c_str(), ini.c_str() );
    const auto storedPointlightFilter = GothicRendererSettings::ShadowKernelQualityOrDefault(
        static_cast<int>( s.PointlightShadowKernel ), GothicRendererSettings::SHADOW_KERNEL_PCF_LOW );
    WritePrivateProfileStringA( "Shadows", "Advanced_PointlightFilter", std::to_string(
        static_cast<int>( storedPointlightFilter ) ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_PointlightDynamicShadows", std::to_string( s.EnablePointlightDynamicCasters ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Shadows", "Advanced_PointlightSoftness", float_to_string( s.PointlightShadowSoftness, 2 ).c_str(), ini.c_str() );

    // [AO]
    const auto storedAoMode = GothicRendererSettings::AmbientOcclusionModeOrDefault(
        static_cast<int>( s.AoMode ) );
    WritePrivateProfileStringA( "AO", "AmbientOcclusion", std::to_string(
        storedAoMode == AOMode::AO_XEGTAO ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "AO", "AmbientOcclusionStrength", float_to_string( s.AOStrength, 2 ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "AO", "Advanced_Quality", std::to_string( s.XegtaoSettings.QualityLevel ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "AO", "Advanced_Denoise", std::to_string( s.XegtaoSettings.DenoisePasses ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "AO", "Advanced_Radius", float_to_string( s.XegtaoSettings.Radius, 1 ).c_str(), ini.c_str() );

    // [Advanced]
    WritePrivateProfileStringA( "Advanced", "Enabled", std::to_string( s.AdvancedPerformanceOptions ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Advanced", "WindowTransparency", std::to_string( s.AdvancedCityWindowTransparency ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Advanced", "BacklitVegetation", std::to_string( s.AdvancedBacklitVegetation ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Advanced", "VegetationInteraction", std::to_string( s.HeroAffectsObjects ? TRUE : FALSE ).c_str(), ini.c_str() );
    WritePrivateProfileStringA( "Advanced", "Footsteps", std::to_string( s.EnableFootsteps ? TRUE : FALSE ).c_str(), ini.c_str() );

    return XR_SUCCESS;
}

/** Loads the users settings from the menu */
XRESULT GothicAPI::LoadMenuSettings( const std::string& file ) {
    TCHAR NPath[MAX_PATH];
    // Returns Gothic directory.
    int len = GetCurrentDirectory( MAX_PATH, NPath );
    // Get path to Gothic.Ini
    auto ini = std::string( NPath, len ).append( "\\" + file );

    GothicRendererSettings& s = RendererState.RendererSettings;
    GothicRendererSettings defaultRendererSettings{};
    defaultRendererSettings.SetDefault();
    const GothicRendererSettings& ds = defaultRendererSettings;
    s.NormalizeGodRayMode( FeatureLevel10Compatibility );
    if ( Toolbox::FileExists( ini ) ) {
        LogInfo() << "Loading menu settings from " << ini;

        // [General]
        const int storedGraphicsPreset = GetPrivateProfileIntStrictA(
            "General", "GraphicsPreset", static_cast<int>(ds.GraphicsPreset), ini );
        s.GraphicsPreset = GothicRendererSettings::GraphicsPresetOrDefault( storedGraphicsPreset );
        char langBuffer[16] = {};
        ::GetPrivateProfileStringA( "General", "Language", "EN", langBuffer, sizeof( langBuffer ), ini.c_str() );
        std::string_view langView = trim( langBuffer );
        if ( _stricmp( std::string( langView ).c_str(), "DE" ) == 0 ) {
            s.D3D11Language = GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_GERMAN;
        } else if ( _stricmp( std::string( langView ).c_str(), "PL" ) == 0 ) {
            s.D3D11Language = GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_POLISH;
        } else if ( _stricmp( std::string( langView ).c_str(), "RU" ) == 0 ) {
            s.D3D11Language = GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_RUSSIAN;
        } else {
            s.D3D11Language = GothicRendererSettings::E_D3D11Language::D3D11_LANGUAGE_ENGLISH;
        }
        s.SectionDrawRadius = static_cast<decltype(s.SectionDrawRadius)>( std::clamp<int>(
            GetPrivateProfileIntStrictA( "General", "WorldDrawDistance", ds.SectionDrawRadius, ini ), 1, 10 ) );
        s.OutdoorSmallVobDrawRadius = std::clamp(
            GetPrivateProfileFloatA( "General", "ObjectDrawDistance", ds.OutdoorSmallVobDrawRadius, ini ), 2500.0f, 25000.0f );
        const int presetGrassDetails = s.GraphicsPreset == GothicRendererSettings::GRAPHICS_LOW ? 2 : 4;
        const int storedGrassDetails = GetPrivateProfileIntStrictA( "General", "GrassDetails", presetGrassDetails, ini );
        s.GrassDetailsLevel = (storedGrassDetails >= 0 && storedGrassDetails <= 4) ? storedGrassDetails : presetGrassDetails;
        s.textureMaxSize = TextureQualityOrDefault(
            GetPrivateProfileIntStrictA( "General", "TextureQuality", ds.textureMaxSize, ini ), ds.textureMaxSize );

        if ( GMPModeActive ) {
            s.OutdoorVobDrawRadius = std::max( 20000.f, s.OutdoorVobDrawRadius );
            s.OutdoorSmallVobDrawRadius = std::clamp( s.OutdoorSmallVobDrawRadius, 20000.0f, 25000.0f );
            s.SectionDrawRadius = std::max( 3, s.SectionDrawRadius );
            s.EnableHDR = false;
        }

        // [Display]
        INT2 res = {};
        RECT desktopRect;
        GetClientRect( GetDesktopWindow(), &desktopRect );
        res.x = GetPrivateProfileIntStrictA( "Display", "Width", desktopRect.right, ini );
        res.y = GetPrivateProfileIntStrictA( "Display", "Height", desktopRect.bottom, ini );
        const int storedDisplayMode = GetPrivateProfileIntStrictA( "Display", "DisplayMode", 0, ini );
        const bool windowedMode = ( storedDisplayMode == 1 );
        s.ChangeWindowPreset = 0;
        s.DisplayFlip = true;
        s.StretchWindow = !windowedMode;
        s.ResolutionScalePercent = std::clamp<int>(
            GetPrivateProfileIntStrictA( "Display", "ResolutionScale", ds.ResolutionScalePercent, ini ), 25, 200 );
        s.AntiAliasingMode = GothicRendererSettings::AntiAliasingModeOrDefault(
            GetPrivateProfileIntStrictA( "Display", "AntiAliasing", static_cast<int>(ds.AntiAliasingMode), ini ) );
        s.Upscaler = ds.Upscaler;
        s.SharpeningMode = ds.SharpeningMode;
        s.SharpenFactor = s.GetUsesTemporalReconstruction() ? 1.0f : 0.2f;
        s.EnableVSync = GetPrivateProfileBoolA( "Display", "VSync", ds.EnableVSync, ini );
        const int storedFpsLimit = GetPrivateProfileIntStrictA( "Display", "FpsLimit", ds.FpsLimit, ini );
        s.FpsLimit = ( storedFpsLimit == 0 || ( storedFpsLimit >= 10 && storedFpsLimit <= 300 ) )
            ? storedFpsLimit
            : ds.FpsLimit;
        s.FpsLimitLastEnabled = ( s.FpsLimit > 0 ) ? std::clamp( s.FpsLimit, 10, 300 ) : 60;
        s.GammaValue = std::clamp( GetPrivateProfileFloatA( "Display", "Contrast", ds.GammaValue, ini ), 0.0f, 2.0f );
        s.BrightnessValue = std::clamp( GetPrivateProfileFloatA( "Display", "Brightness", ds.BrightnessValue, ini ), 0.0f, 2.0f );
        s.SaturationValue = std::clamp( GetPrivateProfileFloatA( "Display", "Saturation", ds.SaturationValue, ini ), 0.0f, 2.0f );

        // [Effects]
        s.EnableHDR = GetPrivateProfileBoolA( "Effects", "HDRTonemapping", ds.EnableHDR, ini );
        if ( GMPModeActive ) s.EnableHDR = false;
        s.BloomStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "HDRTonemappingStrength", ds.BloomStrength, ini ), 0.0f, 2.0f );
        s.EnableMotionBlur = GetPrivateProfileBoolA( "Effects", "MotionBlur", ds.EnableMotionBlur, ini );
        s.MotionBlurStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "MotionBlurStrength", ds.MotionBlurStrength, ini ), 0.0f, 2.0f );
        s.EnableGodRays = GetPrivateProfileBoolA( "Effects", "LightShafts", ds.EnableGodRays, ini );
        s.NormalizeGodRayMode( FeatureLevel10Compatibility );
        s.GodRayStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "LightShaftsStrength", ds.GodRayStrength, ini ), 0.0f, 2.0f );
        s.EnableDoF = GetPrivateProfileBoolA( "Effects", "DepthOfField", ds.EnableDoF, ini );
        const float dofStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "DepthOfFieldStrength", ds.DoFBokehRadius / 3.5f, ini ), 0.0f, 2.0f );
        s.DoFBokehRadius = s.EnableDoF ? (dofStrength * 3.5f) : 0.0f;
        const bool windEffectsEnabled = GetPrivateProfileBoolA(
            "Effects", "WindEffects", ds.AreWindEffectsEnabled(), ini );
        s.WindEffectsEnabled = windEffectsEnabled
            ? GothicRendererSettings::EWindEffectsState::ENABLED
            : GothicRendererSettings::EWindEffectsState::DISABLED;
        s.WindEffectsStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "WindEffectsStrength", ds.WindEffectsStrength, ini ), 0.0f, 2.0f );
        s.EnableSSR = GetPrivateProfileBoolA( "Effects", "WaterReflections", ds.EnableSSR, ini );
        s.SSRStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "WaterReflectionsStrength", ds.SSRStrength, ini ), 0.0f, 2.0f );
        s.AdvancedWaterAnimation = GetPrivateProfileBoolA(
            "Effects", "WaterWaves", ds.AdvancedWaterAnimation, ini );
        s.WeatherSystem = GothicRendererSettings::WeatherSystemOrDefault(
            GetPrivateProfileIntStrictA( "Effects", "WeatherSystem", static_cast<int>(ds.WeatherSystem), ini ) );
        s.ApplyWeatherSystemSettings();
        const bool surfaceDetail = GetPrivateProfileBoolA(
            "Effects", "SurfaceDetail", ds.AllowNormalmaps, ini );
        s.AllowNormalmaps = surfaceDetail;
        s.EnableParallaxOcclusionMapping = surfaceDetail;
        s.SurfaceDetailStrength = std::clamp(
            GetPrivateProfileFloatA( "Effects", "SurfaceDetailStrength", surfaceDetail ? 1.0f : 0.0f, ini ), 0.0f, 2.0f );

        if ( !s.EnableMotionBlur ) s.MotionBlurStrength = 0.0f;
        if ( !s.AreGodRaysEnabled() ) s.GodRayStrength = 0.0f;
        if ( !s.EnableDoF ) s.DoFBokehRadius = 0.0f;
        if ( !s.EnableSSR ) s.SSRStrength = 0.0f;
        if ( !s.AreWindEffectsEnabled() ) s.WindEffectsStrength = 0.0f;
        if ( !s.AllowNormalmaps ) s.SurfaceDetailStrength = 0.0f;

        // [Advanced] Master Switch & Additional Features
        s.AdvancedPerformanceOptions = GetPrivateProfileBoolA(
            "Advanced", "Enabled", ds.AdvancedPerformanceOptions, ini );
        s.AdvancedCityWindowTransparency = ds.AdvancedCityWindowTransparency;
        s.AdvancedBacklitVegetation = ds.AdvancedBacklitVegetation;
        s.HeroAffectsObjects = true;
        s.EnableFootsteps = ds.EnableFootsteps;
        s.AdvancedDisplacementMapsEnabled = true;
        s.NormalmapConvention = GothicRendererSettings::NORMALMAP_DIRECTX;
        s.DisplacementPolarity = GothicRendererSettings::DISPLACEMENT_STANDARD;
        s.AdvancedNormalmapStrength = 1.0f;
        s.AdvancedDisplacementStrength = 1.0f;
        if ( s.AdvancedPerformanceOptions ) {
            s.AdvancedNormalmapStrength = std::clamp(
                GetPrivateProfileFloatA( "Effects", "Advanced_NormalmapStrength", s.AdvancedNormalmapStrength, ini ), 0.0f, 2.0f );
            s.NormalmapConvention = GothicRendererSettings::NormalmapConventionOrDefault(
                GetPrivateProfileIntStrictA( "Effects", "Advanced_NormalmapFormat", static_cast<int>(s.NormalmapConvention), ini ) );
            s.AdvancedDisplacementMapsEnabled = GetPrivateProfileBoolA(
                "Effects", "Advanced_DisplacementMaps", s.AdvancedDisplacementMapsEnabled, ini );
            s.AdvancedDisplacementStrength = std::clamp(
                GetPrivateProfileFloatA( "Effects", "Advanced_DisplacementStrength", s.AdvancedDisplacementStrength, ini ), 0.0f, 2.0f );
            s.DisplacementPolarity = GothicRendererSettings::DisplacementPolarityOrDefault(
                GetPrivateProfileIntStrictA( "Effects", "Advanced_DisplacementMode", static_cast<int>(s.DisplacementPolarity), ini ) );
            if ( !s.AllowNormalmaps ) s.AdvancedNormalmapStrength = 0.0f;
            if ( !s.AdvancedDisplacementMapsEnabled ) s.AdvancedDisplacementStrength = 0.0f;
            s.AdvancedCityWindowTransparency = GetPrivateProfileBoolA(
                "Advanced", "WindowTransparency", s.AdvancedCityWindowTransparency, ini );
            s.AdvancedBacklitVegetation = GetPrivateProfileBoolA(
                "Advanced", "BacklitVegetation", s.AdvancedBacklitVegetation, ini );
            s.HeroAffectsObjects = GetPrivateProfileBoolA(
                "Advanced", "VegetationInteraction", s.HeroAffectsObjects, ini );
            s.EnableFootsteps = GetPrivateProfileBoolA(
                "Advanced", "Footsteps", s.EnableFootsteps, ini );
            s.PrecipitationMode = GothicRendererSettings::PrecipitationModeOrDefault(
                GetPrivateProfileIntStrictA( "Effects", "Advanced_WeatherPrecipitation", static_cast<int>(s.PrecipitationMode), ini ) );
            s.EnableRain = (s.PrecipitationMode != GothicRendererSettings::PRECIP_OFF);
            s.EnableDynamicClouds = GetPrivateProfileBoolA(
                "Effects", "Advanced_WeatherLowClouds", s.EnableDynamicClouds, ini );
            s.RainPuddles = GetPrivateProfileBoolA(
                "Effects", "Advanced_WeatherPuddles", s.RainPuddles, ini );
            s.WeatherWetReflections = GetPrivateProfileBoolA(
                "Effects", "Advanced_WeatherWetReflections", s.WeatherWetReflections, ini );
            s.WeatherSnowCoverMode = GothicRendererSettings::SnowCoverModeOrDefault(
                GetPrivateProfileIntStrictA( "Effects", "Advanced_WeatherSnowCover", static_cast<int>(s.WeatherSnowCoverMode), ini ) );
            if ( s.WeatherSnowCoverMode == GothicRendererSettings::SNOW_COVER_PERMANENT ) {
                s.PrecipitationMode = GothicRendererSettings::PRECIP_WINTER;
                s.EnableRain = true;
            }
        }

        // [Shadows]
        s.ShadowFilterMode = FeatureLevel10Compatibility
            ? GothicRendererSettings::E_ShadowFilterMode::SHADOW_FILTER_SIMPLE
            : GothicRendererSettings::E_ShadowFilterMode::SHADOW_FILTER_PCSS;
        s.ShadowQuality = GothicRendererSettings::ShadowQualityOrDefault(
            GetPrivateProfileIntStrictA( "Shadows", "ShadowQuality", static_cast<int>(ds.ShadowQuality), ini ) );
        s.ApplyShadowQualitySettings();
        s.ShadowFrustumCullingMode = ds.ShadowFrustumCullingMode;
        s.EnableDynamicLighting = ds.EnableDynamicLighting;
        s.SmoothShadowCameraUpdate = ds.SmoothShadowCameraUpdate;
        s.SmoothShadowFrequency = ds.SmoothShadowFrequency;
        s.ShadowStrength = ds.ShadowStrength;
        s.ShadowAOStrength = ds.ShadowAOStrength;
        s.WorldAOStrength = ds.WorldAOStrength;
        s.ShadowCasterMinTexels = ds.ShadowCasterMinTexels;
        s.DebugSettings.ShadowCascades.LazyCascadeUpdate = ds.DebugSettings.ShadowCascades.LazyCascadeUpdate;
        s.DoZPrepass = ds.DoZPrepass;

        if ( s.AdvancedPerformanceOptions ) {
            s.EnableShadows = GetPrivateProfileBoolA( "Shadows", "Advanced_CSMEnabled", s.EnableShadows, ini );
            s.ShadowMapSize = GothicRendererSettings::SnapCSMShadowMapSize(
                GetPrivateProfileIntStrictA( "Shadows", "Advanced_CSMResolution", s.ShadowMapSize, ini ) );
            s.CSMShadowKernel = GothicRendererSettings::ShadowKernelQualityOrDefault(
                GetPrivateProfileIntStrictA( "Shadows", "Advanced_CSMFilter", static_cast<int>(s.CSMShadowKernel), ini ),
                s.CSMShadowKernel );
            s.NumShadowCascades = s.GetStoredShadowCascadeCount();
            s.WorldShadowRangeScale = std::clamp(
                GetPrivateProfileFloatA( "Shadows", "Advanced_CSMRange", s.WorldShadowRangeScale, ini ), 0.5f, 2.0f );
            s.ShadowCascadePCFLimit = s.GetEffectiveShadowCascadePCFLimit();
            const bool pointlightShadowsEnabled = GetPrivateProfileBoolA(
                "Shadows", "Advanced_PointlightEnabled",
                s.EnablePointlightShadows != GothicRendererSettings::PLS_DISABLED, ini );
            s.EnablePointlightShadows = pointlightShadowsEnabled
                ? GothicRendererSettings::PLS_UPDATE_DYNAMIC
                : GothicRendererSettings::PLS_DISABLED;
            s.PointlightShadowMapSize = GothicRendererSettings::SnapPointlightShadowMapSize(
                GetPrivateProfileIntStrictA( "Shadows", "Advanced_PointlightResolution", s.PointlightShadowMapSize, ini ) );
            s.PointlightShadowKernel = GothicRendererSettings::ShadowKernelQualityOrDefault(
                GetPrivateProfileIntStrictA( "Shadows", "Advanced_PointlightFilter", static_cast<int>(s.PointlightShadowKernel), ini ),
                s.PointlightShadowKernel );
            s.EnablePointlightDynamicCasters = GetPrivateProfileBoolA(
                "Shadows", "Advanced_PointlightDynamicShadows", s.EnablePointlightDynamicCasters, ini );
            s.EnablePointlightShadows = s.EnablePointlightShadows == GothicRendererSettings::PLS_DISABLED
                ? GothicRendererSettings::PLS_DISABLED
                : ( s.EnablePointlightDynamicCasters
                    ? GothicRendererSettings::PLS_UPDATE_DYNAMIC
                    : GothicRendererSettings::PLS_STATIC_ONLY );
            s.ShadowSoftness = std::clamp( GetPrivateProfileFloatA(
                "Shadows", "Advanced_CSMSoftness", s.ShadowSoftness, ini ), 0.0f, 2.0f );
            s.PointlightShadowSoftness = std::clamp( GetPrivateProfileFloatA(
                "Shadows", "Advanced_PointlightSoftness",
                GetPrivateProfileFloatA( "Shadows", "Advanced_PointlightShadowSoftness", s.PointlightShadowSoftness, ini ),
                ini ), 0.0f, 2.0f );
        }

        // [AO]
        const bool ambientOcclusionEnabled = GetPrivateProfileBoolA(
            "AO", "AmbientOcclusion", ds.AoMode == AOMode::AO_XEGTAO, ini );
        s.AoMode = ambientOcclusionEnabled ? AOMode::AO_XEGTAO : AOMode::AO_NONE;
        s.AOStrength = std::clamp( GetPrivateProfileFloatA( "AO", "AmbientOcclusionStrength", ds.AOStrength, ini ), 0.0f, 2.0f );
        if ( s.AoMode == AOMode::AO_NONE ) s.AOStrength = 0.0f;
        s.XegtaoSettings = ds.XegtaoSettings;
        if ( s.AdvancedPerformanceOptions ) {
            s.XegtaoSettings.QualityLevel = std::clamp<int>(
                GetPrivateProfileIntStrictA(
                    "AO", "Advanced_Quality", s.XegtaoSettings.QualityLevel, ini ), 0, 3 );
            s.XegtaoSettings.DenoisePasses = std::clamp<int>(
                GetPrivateProfileIntStrictA(
                    "AO", "Advanced_Denoise", s.XegtaoSettings.DenoisePasses, ini ), 1, 3 );
            s.XegtaoSettings.Radius = std::clamp(
                GetPrivateProfileFloatA( "AO", "Advanced_Radius", s.XegtaoSettings.Radius, ini ), 50.0f, 400.0f );
        }

        res.x = std::max<int>( res.x, 800 );
        res.y = std::max<int>( res.y, 600 );
        s.LoadedResolution = res;
    }

    // Rewrite the canonical menu-owned values after loading. Missing or
    // invalid values therefore become defaults in memory and in the INI;
    // obsolete keys are removed by SaveMenuSettings().
    s.FixupUpscalingSettings();
    if ( Engine::GraphicsEngine ) {
        SaveMenuSettings( file );
    }

    LogInfo() << "Applying Commandline-Overrides ...";
    // Override Settings from Commandline Parameters
    if ( Engine::GAPI->HasCommandlineParameter( "ZMAXFPS" ) ) {
        s.FpsLimit = std::stoi( zCOption::GetOptions()->ParameterValue( "ZMAXFPS" ) );
        if ( s.FpsLimit > 0 ) {
            s.FpsLimitLastEnabled = std::clamp( s.FpsLimit, 10, 300 );
        }
        LogInfo() << "-> FpsLimit: " << s.FpsLimit;
    }

    if ( Engine::GAPI->HasCommandlineParameter( "game" ) ) {
        auto gameIni = zCOption::GetOptions()->ParameterValue( "game" );
        auto nLastDot = gameIni.find_last_of( '.' );
        if ( gameIni != "GOTHICGAME.INI" && nLastDot != std::string::npos ) {
            Engine::GAPI->SetGameName( gameIni.substr( 0, nLastDot ) );
            LogInfo() << "-> Game: " << Engine::GAPI->GetGameName();
#ifdef BUILD_SPACER_NET
            if ( Engine::GAPI->GetGameName() == "SPACER_NET" ) {
                LogInfo() << "-> Running in Spacer.NET";
                s.RunInSpacerNet = true;
            }
#endif
        } else {
            Engine::GAPI->SetGameName( "Original" );
            LogInfo() << "-> Game: Original";
        }
    } else {
        Engine::GAPI->SetGameName( "Original" );
        LogInfo() << "-> Game: Original";
    }


    s.AtmosphericScattering = ds.AtmosphericScattering;
    s.EnableDebugLog = ds.EnableDebugLog;
    s.EnableAutoupdates = ds.EnableAutoupdates;
    s.DoFGaussBlur = ds.DoFGaussBlur;
    s.DoFFocusDistance = ds.DoFFocusDistance;
    s.DoFFocusRange = ds.DoFFocusRange;
    s.DoFMaxBlur = ds.DoFMaxBlur;
    s.DoFNearBlurDistance = ds.DoFNearBlurDistance;
    s.DoFNearBlurStrength = ds.DoFNearBlurStrength;
    s.ParallaxOcclusionStrength = ds.ParallaxOcclusionStrength;
    s.AllowNumpadKeys = ds.AllowNumpadKeys;
    s.EnableInactiveFpsLock = ds.EnableInactiveFpsLock;
    s.MTResoureceManager = ds.MTResoureceManager;
    s.CompressBackBuffer = ds.CompressBackBuffer;
    s.AnimateStaticVobs = ds.AnimateStaticVobs;
    s.DrawSectionIntersections = ds.DrawSectionIntersections;
    s.SunLightStrength = ds.SunLightStrength;
    s.DrawG1ForestPortals = ds.DrawG1ForestPortals;
    s.DrawRainThroughTransformFeedback = ds.DrawRainThroughTransformFeedback;
    s.WaterCubemapStrength = ds.WaterCubemapStrength;
    s.EnableParticleLighting = ds.EnableParticleLighting;
    s.ParticleLightingStrength = ds.ParticleLightingStrength;
    s.ShadowFrustumCullingMode = ds.ShadowFrustumCullingMode;
    s.EnableDynamicLighting = ds.EnableDynamicLighting;
    s.SmoothShadowCameraUpdate = ds.SmoothShadowCameraUpdate;
    s.SmoothShadowFrequency = ds.SmoothShadowFrequency;
    s.ShadowStrength = ds.ShadowStrength;
    s.ShadowAOStrength = ds.ShadowAOStrength;
    s.WorldAOStrength = ds.WorldAOStrength;
    s.HDR_Monitor = ds.HDR_Monitor;
    s.GothicUIScale = ds.GothicUIScale;
    s.EnableWaterAnimation = true;
    s.EnableSSS = true;
    s.SSSIntensity = 1.0f;
    s.NightRainMidColor = ds.NightRainMidColor;
    s.NightRainFarColor = ds.NightRainFarColor;
    s.NightRainSkyColor = ds.NightRainSkyColor;
    s.NightRainWorldHazeStrength = ds.NightRainWorldHazeStrength;
    s.NightRainSkyHazeStrength = ds.NightRainSkyHazeStrength;
    s.NightRainMidInfluence = ds.NightRainMidInfluence;
    s.NightRainVeryFarInfluence = ds.NightRainVeryFarInfluence;
    s.NightRainFarMaxLuma = ds.NightRainFarMaxLuma;
    s.NightRainVeryFarMaxLuma = ds.NightRainVeryFarMaxLuma;
    s.DayRainAtmosphereStrength = ds.DayRainAtmosphereStrength;
    s.DynamicCloudDensity = ds.DynamicCloudDensity;
    s.DynamicCloudScale = ds.DynamicCloudScale;
    s.DynamicCloudHeight = ds.DynamicCloudHeight;
    s.DynamicCloudDistance = ds.DynamicCloudDistance;
    s.DynamicCloudSpeed = ds.DynamicCloudSpeed;
    s.DynamicCloudSunLight = ds.DynamicCloudSunLight;
    if ( GetSky() ) {
        s.ApplySkyColorValues( GetSky()->GetDaySkyTexture() == ESkyTexture::ST_OldWorld );
    } else {
        s.DynamicCloudDayColor = ds.DynamicCloudDayColor;
    }
    s.DynamicCloudRainColor = ds.DynamicCloudRainColor;
    s.DynamicCloudNightColor = ds.DynamicCloudNightColor;
    s.OceanWaterColor = ds.OceanWaterColor;
    s.OceanWaterColorStrength = ds.OceanWaterColorStrength;
    s.NightNearBrightness = ds.NightNearBrightness;
    s.NightFogBrightness = ds.NightFogBrightness;
    if ( LoadedWorldInfo ) {
        s.ApplyWorldNightFogBrightness( LoadedWorldInfo->WorldName == "OLDWORLD" || LoadedWorldInfo->WorldName == "WORLD" );
    }
    s.NightDarkeningStart = ds.NightDarkeningStart;
    s.NightDarkeningRange = ds.NightDarkeningRange;
    s.NightDarkeningMax = ds.NightDarkeningMax;
    // XeGTAO fine-tuning is a global Advanced-menu override, not a world setting.
    // Keep the values loaded from Settings.ini while Advanced is enabled.
    if ( !s.AdvancedPerformanceOptions ) {
        s.XegtaoSettings = ds.XegtaoSettings;
    }
    s.EnableCustomFontRendering = ds.EnableCustomFontRendering;
    s.DebugSettings.FeatureSet = ds.DebugSettings.FeatureSet;
    s.SharpeningMode = ds.SharpeningMode;
    s.FixupUpscalingSettings();
    s.SharpenFactor = s.GetUsesTemporalReconstruction() ? 1.0f : 0.2f;

    return XR_SUCCESS;
}

/** Returns the main-thread id */
DWORD GothicAPI::GetMainThreadID() {
    return MainThreadID;
}

/** Returns the current cursor position, in pixels */
POINT GothicAPI::GetCursorPosition() {
    POINT p = {};
    if ( !OutputWindow || !IsWindow( OutputWindow ) || !GetCursorPos( &p )
        || !ScreenToClient( OutputWindow, &p ) ) {
        return {};
    }

    RECT r = {};
    if ( !GetClientRect( OutputWindow, &r ) || r.right <= 0 || r.bottom <= 0 ) {
        return {};
    }

    float x = static_cast<float>(p.x) / static_cast<float>(r.right);
    float y = static_cast<float>(p.y) / static_cast<float>(r.bottom);

    p.x = static_cast<long>(x * static_cast<float>(r.right));
    p.y = static_cast<long>(y * static_cast<float>(r.bottom));

    return p;
}

/** Adds a staging texture to the list of the staging textures for this frame */
void GothicAPI::AddStagingTexture( UINT mip, ID3D11Texture2D* stagingTexture, ID3D11Texture2D* texture ) {
    if ( !stagingTexture ) {
        return;
    }

    EnterResourceCriticalSection();
    if ( Engine::IsShuttingDown() || !texture ) {
        stagingTexture->Release();
        LeaveResourceCriticalSection();
        return;
    }

    // The upload can outlive the D3D11Texture wrapper which queued it.
    texture->AddRef();
    FrameStagingTextures.emplace_back( std::make_pair( mip, stagingTexture ), texture );
    LeaveResourceCriticalSection();
}

/** Adds a mip map generation deferred command */
void GothicAPI::AddMipMapGeneration( D3D11Texture* texture ) {
    if ( !texture ) {
        return;
    }

    EnterResourceCriticalSection();
    FrameMipMapGenerations.push_back( texture );
    LeaveResourceCriticalSection();
}

/** Removes any pending deferred commands referencing a destroyed texture */
void GothicAPI::RemovePendingTextureCommands( D3D11Texture* texture ) {
    if ( !texture ) {
        return;
    }

    EnterResourceCriticalSection();
    FrameMipMapGenerations.remove( texture );
    LeaveResourceCriticalSection();
}

/** Adds a texture to the list of the loaded textures for this frame */
void GothicAPI::AddFrameLoadedTexture( MyDirectDrawSurface7* srf ) {
    if ( !srf ) {
        return;
    }

    EnterResourceCriticalSection();
    if ( Engine::IsShuttingDown() ) {
        LeaveResourceCriticalSection();
        return;
    }

    srf->AddRef();
    FrameLoadedTextures.push_back( srf );
    LeaveResourceCriticalSection();
}

/** Sets loaded textures of this frame ready */
void GothicAPI::SetFrameProcessedTexturesReady() {
    for ( MyDirectDrawSurface7* srf : FrameLoadedTextures ) {
        srf->SetReady( true );
        srf->Release();
    }

    FrameLoadedTextures.clear();
}

/** Draws a morphmesh */
void GothicAPI::DrawMorphMesh( zCMorphMesh* msh, std::map<zCMaterial*, std::vector<MeshInfo*>>& meshes,
    float materialClassMarker, const zCVob* sourceVob ) {
    zCProgMeshProto* morphMesh = msh->GetMorphMesh();
    if ( !morphMesh )
        return;
        
    // Update the morph visual once per frame.

    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);

    const bool isZPrepass = g->GetRenderingStage() == DES_Z_PRE_PASS;
    const bool bindShader = g->GetRenderingStage() == DES_MAIN || isZPrepass;
    auto& graphicsState = RendererState.GraphicsState;
    const unsigned int oldSwitches = graphicsState.FF_GSwitches;
    if ( bindShader && !isZPrepass ) {
        graphicsState.FF_GSwitches |= GSWITCH_FSR3_REACTIVE;
        if ( RendererState.RendererSettings.AntiAliasingMode == GothicRendererSettings::AA_FSR3
            && RendererState.RendererSettings.Upscaler == GothicRendererSettings::UPSCALER_FSR_3
            && !Engine::GAPI->DialogFinished() ) {
            graphicsState.FF_GSwitches |= GSWITCH_FSR3_DIALOG_REACTIVE;
        }
    }
    auto bindFixedFunctionState = [&]() {
        if ( auto ps = g->GetActivePS() ) {
            ps->GetBuffer( "FFPipelineConstantBuffer" ).Update( &graphicsState ).Bind();
        }
    };
    bindFixedFunctionState();

    zCTexture* lastTex = nullptr;
    for ( int i = 0; i < morphMesh->GetNumSubmeshes(); i++ ) {
        zCSubMesh* s = morphMesh->GetSubmesh( i );
        if ( zCTexture* texture = s->Material->GetAniTexture() ) {
            if ( lastTex != texture ) {
                if ( texture->CacheIn( 0.6f ) != zRES_CACHED_IN ) {
                    continue;
                }
                lastTex = texture;
                if ( isZPrepass ) {
                    MyDirectDrawSurface7* surface = texture->GetSurface();
                    D3D11Texture* engineTex = surface ? surface->GetEngineTexture() : nullptr;
                    if ( engineTex ) {
                        engineTex->BindToPixelShader( 0 );
                    }
                } else {
                    if ( !g->BindTextureNRFX( texture, bindShader, true, materialClassMarker, sourceVob ) ) {
                        continue;
                    }
                    bindFixedFunctionState();
                }
            }
        }

        for ( auto const& it : meshes ) {
            for ( MeshInfo* mi : it.second ) {
                if ( mi->MeshIndex == i ) {
                    Engine::GraphicsEngine->DrawVertexBufferIndexed( mi->MeshVertexBuffer, mi->MeshIndexBuffer, mi->Indices.size() );
                    goto Out_Of_Nested_Loop;
                }
            }
        }
        Out_Of_Nested_Loop:;
    }
    graphicsState.FF_GSwitches = oldSwitches;
    bindFixedFunctionState();
}

void GothicAPI::DrawMorphMesh_Layered( zCMorphMesh* msh, std::map<zCMaterial*, std::vector<MeshInfo*>>& meshes ) {
    zCProgMeshProto* morphMesh = msh->GetMorphMesh();
    if ( !morphMesh )
        return;

    D3D11GraphicsEngine* g = reinterpret_cast<D3D11GraphicsEngine*>(Engine::GraphicsEngine);
    for ( int i = 0; i < morphMesh->GetNumSubmeshes(); i++ ) {
        zCSubMesh* s = morphMesh->GetSubmesh( i );
        if ( zCTexture* texture = s->Material->GetAniTexture() ) {
            if ( !g->BindTextureNRFX( texture, (g->GetRenderingStage() == DES_MAIN) ) )
                continue;
        }

        for ( auto const& it : meshes ) {
            for ( MeshInfo* mi : it.second ) {
                if ( mi->MeshIndex == i ) {
                    g->DrawVertexBufferInstancedIndexed(
                        mi->MeshVertexBuffer, mi->MeshIndexBuffer, mi->Indices.size(), 6 );
                    goto Out_Of_Nested_Loop;
                }
            }
        }
        Out_Of_Nested_Loop:;
    }
}
/** Add particle effect */
void GothicAPI::AddParticleEffect( zCVob* vob ) {
    if ( zCParticleFX* particle = reinterpret_cast<zCParticleFX*>(vob->GetVisual()) ) {
        if ( zCParticleEmitter* emitter = particle->GetEmitter() ) {
            if ( emitter->GetVisShpType() == 5 ) {
                if ( zCModel* model = emitter->GetVisShpModel() ) {
                    MeshVisualInfo* mi = new MeshVisualInfo;
                    WorldConverter::ExtractProgMeshProtoFromModel( model, mi );
                    ParticleEffectProgMeshes[vob] = mi;
                } else if ( zCProgMeshProto* progMesh = emitter->GetVisShpProgMesh() ) {
                    MeshVisualInfo* mi = new MeshVisualInfo;
                    WorldConverter::Extract3DSMeshFromVisual2( progMesh, mi );
                    ParticleEffectProgMeshes[vob] = mi;
                } else if ( zCMesh* mesh = emitter->GetVisShpMesh() ) {
                    MeshVisualInfo* mi = new MeshVisualInfo;
                    WorldConverter::ExtractProgMeshProtoFromMesh( mesh, mi );
                    ParticleEffectProgMeshes[vob] = mi;
                }
            }
        }
    }
}

/** Destroy particle effect */
void GothicAPI::DestroyParticleEffect( zCVob* vob ) {
    auto it = ParticleEffectProgMeshes.find(vob);
    if ( it != ParticleEffectProgMeshes.end() ) {
        delete it->second;
        ParticleEffectProgMeshes.erase( it );
    }
}

/** Removes the given quadmark */
void GothicAPI::RemoveQuadMark( zCQuadMark* mark ) {
    QuadMarks.erase( mark );
}

/** Returns the quadmark info for the given mark */
QuadMarkInfo* GothicAPI::GetQuadMarkInfo( zCQuadMark* mark ) {
    return &QuadMarks[mark];
}

/** Returns all quad marks */
const std::unordered_map<zCQuadMark*, QuadMarkInfo>& GothicAPI::GetQuadMarks() {
    return QuadMarks;
}

/** Add new zCFlash object */
void GothicAPI::AddFlash( zCFlash* flash, zCVob* vob ) {
    FlashVisuals[flash] = vob;
}

/** Remove zCFlash object */
void GothicAPI::RemoveFlash( zCFlash* flash ) {
    FlashVisuals.erase( flash );
}

/** Add this frame thunder poly strip */
void GothicAPI::AddThunderPolyStrip( zCPolyStrip* polyStrip ) {
    FrameThunderPolyStrips.emplace_back(polyStrip);
}

/** Returns wether the camera is underwater or not */
bool GothicAPI::IsUnderWater() {
    float waterY = 0.0f;
    return GetWaterSurfaceHeightAtCamera( waterY );
}

/** Returns true if the camera is underwater and writes the water surface Y above it. */
bool GothicAPI::GetWaterSurfaceHeightAtCamera( float& outWaterY ) {
    const OceanFFT::Surface& sea = OceanFFT::GetSurface();
    if ( const ShoreField* field = GetShoreField() ) {
        const XMFLOAT3 camPos = GetCameraPosition();
        const float baseWaterY = field->SampleSurfaceHeight( camPos.x, camPos.z );
        if ( baseWaterY > -1.0e8f ) {
            float waveHeight = 0.0f;
            if ( sea.Active() && GetRendererState().RendererSettings.GetEffectiveWaterAnimation() ) {
                float shoreDistance = 30000.0f;
                float fieldDepth = 5000.0f;
                field->Sample( camPos.x, camPos.z, shoreDistance, fieldDepth );
                if ( shoreDistance > 0.0f && fieldDepth > 0.0f ) {
                    float longWeight = 0.0f;
                    float detailWeight = 0.0f;
                    OceanFFT::WaveWeightsForShore( fieldDepth, shoreDistance, longWeight, detailWeight );
                    float stormBoost = 0.0f;
                    if ( SkyRenderer ) {
                        const auto& acb = SkyRenderer->GetAtmosphereCB();
                        const float liquidRain = std::clamp( acb.AC_Pad12, 0.0f, 1.0f );
                        const float snow = std::clamp( acb.AC_Pad13, 0.0f, 1.0f );
                        const float cloud = std::clamp( (acb.AC_Pad5.x - 0.30f) / 0.60f, 0.0f, 1.0f );
                        const float stormCloud = cloud * (1.0f - snow);
                        stormBoost = std::clamp( std::max( liquidRain, stormCloud * 0.45f ), 0.0f, 1.0f );
                    }
                    const float waveScale = 1.0f + 0.12f * stormBoost;
                    float rawWave = sea.HeightAt( camPos.x, camPos.z, longWeight, detailWeight ) * waveScale;
                    constexpr float crestRef = 60.0f;
                    if ( rawWave > 0.0f ) {
                        const float t = std::clamp( rawWave / crestRef, 0.0f, 1.0f );
                        rawWave = std::pow( t, 1.45f ) * crestRef + std::max( rawWave - crestRef, 0.0f );
                    } else {
                        rawWave *= 0.25f;
                    }
                    waveHeight = rawWave + field->SwellAt( camPos.x, camPos.z, GetTimeSeconds() );
                }
            }
            outWaterY = baseWaterY + waveHeight;
            return camPos.y < outWaterY;
        }
    }

    if ( oCGame* ogame = oCGame::GetGame() ) {
        if ( zCWorld* world = ogame->_zCSession_world ) {
            if ( zCSkyController_Outdoor* skyController = world->GetSkyControllerOutdoor() ) {
                if ( skyController->GetUnderwaterFX() != 0 ) {
                    const XMFLOAT3 camPos = GetCameraPosition();
                    // Verify there is actually a water surface above camPos.y so a stuck
                    // GetUnderwaterFX() never keeps underwater rendering active on dry land.
                    if ( !IsWorldRenderCacheReady() ) {
                        outWaterY = camPos.y + 400.0f;
                        return true;
                    }
                    const INT2 sec = WorldConverter::GetSectionOfPos( camPos );
                    auto itX = WorldSections.find( sec.x );
                    if ( itX != WorldSections.end() ) {
                        auto itY = itX->second.find( sec.y );
                        if ( itY != itX->second.end() ) {
                            const XMFLOAT3 rayOrigin( camPos.x, camPos.y + 50000.0f, camPos.z );
                            const XMFLOAT3 rayDir( 0.0f, -1.0f, 0.0f );
                            bool foundSurface = false;
                            float minHitY = FLT_MAX;
                            for ( const auto& meshPair : itY->second.WorldMeshes ) {
                                if ( !meshPair.first.Info
                                    || ( meshPair.first.Info->MaterialType != MaterialInfo::MT_Water
                                        && meshPair.first.Info->MaterialType != MaterialInfo::MT_Ocean ) ) {
                                    continue;
                                }
                                const WorldMeshInfo* mesh = meshPair.second;
                                if ( !mesh ) {
                                    continue;
                                }
                                for ( size_t i = 0; i + 2 < mesh->Indices.size(); i += 3 ) {
                                    float u = 0.0f, v = 0.0f, t = 0.0f;
                                    if ( Toolbox::IntersectTri(
                                        *mesh->Vertices[mesh->Indices[i]].Position.toXMFLOAT3(),
                                        *mesh->Vertices[mesh->Indices[i + 1]].Position.toXMFLOAT3(),
                                        *mesh->Vertices[mesh->Indices[i + 2]].Position.toXMFLOAT3(),
                                        rayOrigin, rayDir, u, v, t ) ) {
                                        const float hitY = rayOrigin.y - t;
                                        if ( hitY > camPos.y && hitY < minHitY ) {
                                            minHitY = hitY;
                                            foundSurface = true;
                                        }
                                    }
                                }
                            }
                            if ( foundSurface ) {
                                outWaterY = minHitY;
                                return true;
                            }
                        }
                    }
                    return false;
                }
            }
        }
    }

    return false;
}

/** Returns if the given vob is registered in the world */
SkeletalVobInfo* GothicAPI::GetSkeletalVobByVob( zCVob* vob ) {
    auto sit = SkeletalVobMap.find( vob );
    if ( sit != SkeletalVobMap.end() ) {
        return sit->second;
    }
    return nullptr;
}

/** Returns true if the given string can be found in the commandline */
bool GothicAPI::HasCommandlineParameter( const std::string& param ) {
    return zCOption::GetOptions()->IsParameter( param );
}

/** Reloads all textures */
void GothicAPI::ReloadTextures() {
    zCResourceManager* resman = zCResourceManager::GetResourceManager();

    LogInfo() << "Reloading textures...";

    // This throws all texture out of the cache
    if ( resman )
        resman->PurgeCaches( 0 );
}

/** Gets the int-param from the ini. String must be UPPERCASE. */
int GothicAPI::GetIntParamFromConfig( const std::string& param ) {
    return ConfigIntValues[param];
}

/** Sets the given int param into the internal ini-cache. That does not set the actual value for the game! */
void GothicAPI::SetIntParamFromConfig( const std::string& param, int value ) {
    ConfigIntValues[param] = value;
}

/** Returns the frame particle info collected from all DrawParticleFX-Calls */
std::map<ParticleBatchKey, ParticleRenderInfo>& GothicAPI::GetFrameParticleInfo() {
    return FrameParticleInfo;
}

/** Checks if the normalmaps are right */
bool GothicAPI::CheckNormalmapFilesOld() {
    /** If the directory is empty, FindFirstFile() will only find the entry for
        the directory itself (".") and FindNextFile() will fail with ERROR_FILE_NOT_FOUND. **/

    WIN32_FIND_DATAA data;
    HANDLE f = FindFirstFile( "system\\Remaster\\Textures\\Replacements\\*.dds", &data );
    if ( !FindNextFile( f, &data ) ) {
        return false;
    }

    FindClose( f );

    // Inform the user that Normalmaps are in another folder since X16. 
    // Also quickly copy them over to the new location so they don't have to redownload everything
    MessageBox( nullptr, "Normalmaps are now handled differently. They are now stored in 'Remaster\\Textures\\replacements\\Normalmaps_MODNAME' and "
        "will automatically be downloaded from our servers in the game.\n"
        "\n"
        "The old normalmaps will be moved to the new location. You should however go and delete everything in the replacements-folder"
        " if you have installed normalmaps for any Mod (Like L'Hiver) and let GD3D11 download them again for you.", "Something has changed...", MB_OK | MB_TOPMOST );

    system( "mkdir system\\Remaster\\Textures\\Replacements\\Normalmaps_Original" );
    system( "move /Y system\\Remaster\\Textures\\Replacements\\*.dds system\\Remaster\\Textures\\Replacements\\Normalmaps_Original" );

    return true;
}

/** Returns the gamma value from the ingame menu */
float GothicAPI::GetGammaValue() {
    return RendererState.RendererSettings.GammaValue;
}

/** Returns the brightness value from the ingame menu */
float GothicAPI::GetBrightnessValue() {
    return RendererState.RendererSettings.BrightnessValue;
}

/** Returns the saturation value from the ingame menu */
float GothicAPI::GetSaturationValue() {
    return RendererState.RendererSettings.SaturationValue;
}

/** Puts the custom-polygons into the bsp-tree */
void GothicAPI::PutCustomPolygonsIntoBspTree() {
    PutCustomPolygonsIntoBspTreeRec( &BspLeafVobLists[LoadedWorldInfo->BspTree->GetRootNode()] );
}

void GothicAPI::PutCustomPolygonsIntoBspTreeRec( BspInfo* base ) {
    if ( !base || !base->OriginalNode )
        return;

    if ( base->OriginalNode->IsLeaf() ) {
        // Get all sections this nodes intersects with
        std::vector<WorldMeshSectionInfo*> sections;
        GetIntersectingSections( base->OriginalNode->BBox3D.Min, base->OriginalNode->BBox3D.Max, sections );

        for ( size_t i = 0; i < sections.size(); i++ ) {
            for ( size_t p = 0; p < sections[i]->SectionPolygons.size(); p++ ) {
                zCPolygon* poly = sections[i]->SectionPolygons[p];

                if ( !poly->GetMaterial() || // Skip stuff with alpha-channel or not set material
                    poly->GetMaterial()->HasAlphaTest() )
                    continue;

                // Check all triangles
                for ( int v = 0; v < poly->GetNumPolyVertices(); v++ ) {
                    // Check if one vertex is inside the node // TODO: This will fail for very large triangles!
                    zCVertex** vx = poly->getVertices();

                    if ( Toolbox::PositionInsideBox( *vx[v]->Position.toXMFLOAT3(),
                        base->OriginalNode->BBox3D.Min,
                        base->OriginalNode->BBox3D.Max ) ) {
                        base->NodePolygons.push_back( poly );
                        break;
                    }
                }
            }
        }
    } else {
        PutCustomPolygonsIntoBspTreeRec( base->Front );
        PutCustomPolygonsIntoBspTreeRec( base->Back );
    }
}

/** Returns the sections intersecting the given boundingboxes */
void GothicAPI::GetIntersectingSections( const XMFLOAT3& min, const XMFLOAT3& max, std::vector<WorldMeshSectionInfo*>& sections ) {
    for ( std::map<int, std::map<int, WorldMeshSectionInfo>>::iterator itx = Engine::GAPI->GetWorldSections().begin(); itx != Engine::GAPI->GetWorldSections().end(); itx++ ) {
        for ( std::map<int, WorldMeshSectionInfo>::iterator ity = itx->second.begin(); ity != itx->second.end(); ity++ ) {
            WorldMeshSectionInfo& section = ity->second;

            if ( Toolbox::AABBsOverlapping( section.BoundingBox.Min, section.BoundingBox.Max, min, max ) ) {
                sections.push_back( &section );
            }
        }
    }
}

/** Generates zCPolygons for the loaded sections */
void GothicAPI::CreatezCPolygonsForSections() {
    for ( std::map<int, std::map<int, WorldMeshSectionInfo>>::iterator itx = Engine::GAPI->GetWorldSections().begin(); itx != Engine::GAPI->GetWorldSections().end(); itx++ ) {
        for ( std::map<int, WorldMeshSectionInfo>::iterator ity = itx->second.begin(); ity != itx->second.end(); ity++ ) {
            WorldMeshSectionInfo& section = ity->second;

            for ( auto it = section.WorldMeshes.begin(); it != section.WorldMeshes.end(); ++it ) {
                if ( !it->first.Material ||
                    it->first.Material->HasAlphaTest() )
                    continue;

                it->first.Material->SetAlphaFunc( zMAT_ALPHA_FUNC_NONE );

                WorldConverter::ConvertExVerticesTozCPolygons( it->second->Vertices, it->second->Indices, it->first.Material, section.SectionPolygons );
            }
        }
    }
}

/** Collects polygons in the given AABB */
void GothicAPI::CollectPolygonsInAABB( const zTBBox3D& bbox, zCPolygon**& polyList, int& numFound ) {
    static std::vector<zCPolygon*> list; // This function is defined to only temporary hold the found polygons in the game. 
                                         // This is ugly, but that's how they do it.
    list.clear();

    CollectPolygonsInAABBRec( &BspLeafVobLists[LoadedWorldInfo->BspTree->GetRootNode()], bbox, list );

    // Give out data to calling function
    polyList = &list[0];
    numFound = list.size();
}

/** Collects polygons in the given AABB */
void GothicAPI::CollectPolygonsInAABBRec( BspInfo* base, const zTBBox3D& bbox, std::vector<zCPolygon*>& list ) {
    zCBspNode* node = static_cast<zCBspNode*>(base->OriginalNode);

    while ( node ) {
        if ( node->IsLeaf() ) {
            zCBspLeaf* leaf = reinterpret_cast<zCBspLeaf*>(node);
            if ( leaf->NumPolys > 0 ) {
                // Cancel search in this subtree if this doesn't overlap with our AABB
                if ( !Toolbox::AABBsOverlapping( bbox.Min, bbox.Max, leaf->BBox3D.Min, leaf->BBox3D.Max ) )
                    return;

                // Insert all polygons we got here
                list.insert( list.end(), base->NodePolygons.begin(), base->NodePolygons.end() );
            }

            // Got all the polygons and this is a leaf, don't need to do tests for more searches
            return;
        }

        // Get next tree to look at
        int sides = bbox.ClassifyToPlane( node->Plane.Distance, node->PlaneSignbits );

        switch ( sides ) {
        case zTBBox3D::zPLANE_INFRONT:
            node = static_cast<zCBspNode*>(node->Front);
            base = base->Front;
            break;

        case zTBBox3D::zPLANE_BEHIND:
            node = static_cast<zCBspNode*>(node->Back);
            base = base->Back;
            break;

        case zTBBox3D::zPLANE_SPANNING:
            if ( base->Front )
                CollectPolygonsInAABBRec( base->Front, bbox, list );

            node = static_cast<zCBspNode*>(node->Back);
            base = base->Back;
            break;
        }
    }
}

/** Returns our bsp-root-node */
BspInfo* GothicAPI::GetNewRootNode() {
    if ( !LoadedWorldInfo || !LoadedWorldInfo->BspTree ) {
        return nullptr;
    }
    zCBspBase* root = LoadedWorldInfo->BspTree->GetRootNode();
    if ( !root ) {
        return nullptr;
    }
    return &BspLeafVobLists[root];
}

/** Prints a message to the screen for the given amount of time */
void GothicAPI::PrintMessageTimed( const INT2& position, const std::string& strMessage, float time, DWORD color ) {
    oCGame* game = oCGame::GetGame();
    zCView* view = game ? game->GetGameView() : nullptr;
    if ( view ) {
        zSTRING message( strMessage.c_str() );
        view->PrintTimed( position.x, position.y, message, time, &color );
        message.Delete();
    }
}

/** Returns whether the renderer UI uses German localization. */
bool GothicAPI::IsGermanMenuLanguage() {
    return RendererState.RendererSettings.D3D11Language
        == GothicRendererSettings::D3D11_LANGUAGE_GERMAN;
}

/** Prints information about the mod to the screen for a couple of seconds */
void GothicAPI::PrintModInfo() {
    const char* germanPrompt = "Dr\xFC" "cke F11 f\xFC" "r Grafikeinstellungen";
    PrintMessageTimed( INT2( 5, 5 ), IsGermanMenuLanguage()
        ? germanPrompt
        : "Press F11 for graphics settings", 8000.0f );
}

namespace {
zCSkyController_Outdoor* GetActiveOutdoorSkyController() {
    if ( oCGame* game = oCGame::GetGame() ) {
        if ( zCWorld* world = game->_zCSession_world ) {
            return world->GetSkyControllerOutdoor();
        }
    }
    return nullptr;
}

float MoveTowardWeight( float current, float target, float maxDelta ) {
    if ( current < target ) {
        return (std::min)( target, current + maxDelta );
    }
    return (std::max)( target, current - maxDelta );
}

float ComputeRainFXWeight( float rendererRainSceneWetness, bool includeSnow ) {
    auto sanitizeWeight = []( float value ) {
        return std::isfinite( value ) ? std::clamp( value, 0.0f, 1.0f ) : 0.0f;
    };

    const float rendererRainWeight = sanitizeWeight( rendererRainSceneWetness );
    float gothicRainWeight = 0.0f;

    if ( zCSkyController_Outdoor* skyController = GetActiveOutdoorSkyController() ) {
        const zTWeather weather = skyController->GetWeatherType();
        if ( weather == zTWeather::zTWEATHER_RAIN
            || (includeSnow && weather == zTWeather::zTWEATHER_SNOW) ) {
            gothicRainWeight = sanitizeWeight( skyController->GetRainFXWeight() / 0.85f );
        }
    }

    return (std::max)(rendererRainWeight, gothicRainWeight);
}
}

/** Returns whether Gothic's outdoor sky controller is currently set to snow weather. */
bool GothicAPI::IsSnowWeather() const {
    if ( !RendererState.RendererSettings.GetEffectiveRain() ) {
        return false;
    }
    if ( PrecipitationStateInitialized ) {
        return SnowFXWeight > SNOW_ACTIVE_THRESHOLD || SnowWeatherBlend > 0.5f;
    }
    zCSkyController_Outdoor* skyController = GetActiveOutdoorSkyController();
    if ( !skyController ) {
        return false;
    }
    if ( RendererState.RendererSettings.GetEffectiveWinterPrecipitation() && skyController->GetRainFXWeight() > 0.005f ) {
        return true;
    }
    return skyController->GetWeatherType() == zTWeather::zTWEATHER_SNOW;
}

/** Advances smooth rain/snow crossfade and progressive snow accumulation for the current frame. */
void GothicAPI::UpdatePrecipitationState() {
    auto sanitizeWeight = []( float value ) {
        return std::isfinite( value ) ? std::clamp( value, 0.0f, 1.0f ) : 0.0f;
    };

    const bool winterMode = RendererState.RendererSettings.GetEffectiveWinterPrecipitation();
    zCSkyController_Outdoor* skyController = GetActiveOutdoorSkyController();
    if ( !RendererState.RendererSettings.GetEffectiveRain() ) {
        if ( ForcedWinterSkyWeather && skyController && skyController->GetWeatherType() == zTWeather::zTWEATHER_SNOW ) {
            skyController->SetWeatherType( zTWeather::zTWEATHER_RAIN );
        }
        const bool hadActiveWeather = SmoothedPrecipitationWeight > 0.0f || SceneWetness > 0.0f
            || PuddleAccumulation > 0.0f || SnowAccumulation > 0.0f;
        SmoothedPrecipitationWeight = 0.0f;
        SnowWeatherBlend = 0.0f;
        LiquidRainFXWeight = 0.0f;
        SnowFXWeight = 0.0f;
        SnowAccumulation = 0.0f;
        SnowMeltDelayElapsed = 0.0f;
        SnowThawingActive = false;
        DynamicCloudRecoveryFade = 1.0f;
        ForcedWinterSkyWeather = false;
        SceneWetness = 0.0f;
        PuddleAccumulation = 0.0f;
        s_puddleClockInitialized = false;
        s_puddleWetnessReleasing = false;
        s_puddleReleaseElapsedDays = 0.0f;
        s_hasLastRainWindow = false;
        if ( hadActiveWeather ) {
            ++WeatherTimeJumpSerial;
        }
        ActorWeatherStates.clear();
        return;
    }

    const float rendererRainWeight = sanitizeWeight( RendererState.RendererSettings.RainSceneWettness );
    if ( winterMode ) {
        if ( skyController && skyController->GetWeatherType() == zTWeather::zTWEATHER_RAIN ) {
            skyController->SetWeatherType( zTWeather::zTWEATHER_SNOW );
            ForcedWinterSkyWeather = true;
        }
    } else if ( ForcedWinterSkyWeather && skyController && skyController->GetWeatherType() == zTWeather::zTWEATHER_SNOW ) {
        skyController->SetWeatherType( zTWeather::zTWEATHER_RAIN );
        ForcedWinterSkyWeather = false;
    }

    const zTWeather weather = skyController ? skyController->GetWeatherType() : zTWeather::zTWEATHER_RAIN;
    float gothicWeight = 0.0f;
    float startRain = 0.0f;
    float stopRain = 0.0f;
    if ( skyController ) {
#if !defined(BUILD_SPACER)
        startRain = skyController->GetTimeStartRain();
        stopRain = skyController->GetTimeStopRain();
#endif
        if ( weather == zTWeather::zTWEATHER_RAIN || weather == zTWeather::zTWEATHER_SNOW ) {
            gothicWeight = sanitizeWeight( skyController->GetRainFXWeight() / 0.85f );
        }
    }

    const WeatherClockStep clock = AdvanceWeatherClock( skyController );
    const float scheduledWeightAtCurr = skyController
        ? EvaluateScheduledPrecipitationWeight( clock.CurrMasterTime, startRain, stopRain )
        : 0.0f;
    const float enginePrecipWeight = (winterMode || weather == zTWeather::zTWEATHER_SNOW)
        ? scheduledWeightAtCurr
        : gothicWeight;
    const float rawPrecipWeight = (std::max)(rendererRainWeight, enginePrecipWeight);
    const float dt = IsGamePaused() ? 0.0f : std::clamp( GetDeltaTime(), 0.0f, 0.25f );

    if ( !PrecipitationStateInitialized ) {
        if ( skyController || rendererRainWeight > 0.0f ) {
            if ( winterMode ) {
                SnowWeatherBlend = (rawPrecipWeight > 0.005f || scheduledWeightAtCurr > 0.005f || weather == zTWeather::zTWEATHER_SNOW) ? 1.0f : 0.0f;
            } else {
                SnowWeatherBlend = (rendererRainWeight <= 0.01f && (gothicWeight > 0.005f || scheduledWeightAtCurr > 0.005f) && weather == zTWeather::zTWEATHER_SNOW) ? 1.0f : 0.0f;
            }
            SmoothedPrecipitationWeight = (std::max)( rawPrecipWeight, scheduledWeightAtCurr );
            LiquidRainFXWeight = SmoothedPrecipitationWeight * (1.0f - SnowWeatherBlend);
            SnowFXWeight = SmoothedPrecipitationWeight * SnowWeatherBlend;
            if ( SnowFXWeight > 0.25f ) {
                SnowAccumulation = std::clamp( SnowFXWeight * 0.12f, 0.0f, 1.0f );
            }
            // Avoid reading pre-load SkyRenderer->AC_Pad5.x on the first frame before RenderSky() refreshes it;
            // stepGroundWeather catches any scheduled overcast once RenderSky() runs.
            const bool blockingSnowCover = !RendererState.RendererSettings.GetEffectivePermanentSnowCover()
                && SnowAccumulation > 1e-6f;
            DynamicCloudRecoveryFade = (SceneWetness > 1e-6f || blockingSnowCover || SmoothedPrecipitationWeight >= 0.90f) ? 0.0f : 1.0f;
            if ( scheduledWeightAtCurr > 0.005f ) {
                s_hasLastRainWindow = true;
                s_lastRainStart = startRain;
                s_lastRainStop = stopRain;
            }
            PrecipitationStateInitialized = true;
        }
        return;
    }

    // Keep underlying snow & puddle accumulation synced to the weather clock even in WEATHER_SIMPLE
    // so switching Standard -> Simple -> Standard preserves existing snow cover and puddles.
    auto stepGroundWeather = [&]( float stepDays, float stepPrecip, float stepSnowBlend ) {
        if ( stepDays <= 0.0f ) {
            return;
        }
        const float stepSnowFX = stepPrecip * stepSnowBlend;
        const float stepLiquidRain = std::clamp( stepPrecip * (1.0f - stepSnowBlend), 0.0f, 1.0f );
        auto calcBuildWeight = []( float intensity ) {
            return 0.35f + 0.65f * intensity;
        };

        // Progressive snow cover accumulation and unified 1h hold + 1h fade matching puddles.
        // Keep the underlying simulation running even in Permanent mode so switching back to On
        // immediately reflects the true in-game snow state.
        if ( stepSnowFX > SNOW_ACTIVE_THRESHOLD ) {
            SnowMeltDelayElapsed = 0.0f;
            SnowThawingActive = false;
            const float buildWeight = calcBuildWeight( stepSnowFX );
            SnowAccumulation = std::clamp( SnowAccumulation + stepDays * buildWeight / SNOW_BUILD_DAYS, 0.0f, 1.0f );
        } else if ( SnowAccumulation > 0.0f ) {
            if ( stepLiquidRain > SNOW_ACTIVE_THRESHOLD ) {
                SnowMeltDelayElapsed = WEATHER_EFFECT_HOLD_DAYS;
                SnowThawingActive = true;
                const float rainMeltMultiplier = 1.5f + stepLiquidRain * 2.5f;
                SnowAccumulation = std::max( 0.0f, SnowAccumulation - stepDays * rainMeltMultiplier / WEATHER_EFFECT_FADE_DAYS );
            } else {
                SnowMeltDelayElapsed += stepDays;
                if ( SnowMeltDelayElapsed > WEATHER_EFFECT_HOLD_DAYS ) {
                    SnowThawingActive = true;
                    SnowAccumulation = std::max( 0.0f, SnowAccumulation - stepDays / WEATHER_EFFECT_FADE_DAYS );
                }
            }
        } else {
            SnowMeltDelayElapsed = 0.0f;
            SnowThawingActive = false;
        }

        // Persistent surface wetness and puddles driven by liquid rain (with gradual snow freeze & icy thaw runoff).
        if ( stepLiquidRain > PUDDLE_ACTIVE_RAIN_THRESHOLD ) {
            s_puddleWetnessReleasing = false;
            s_puddleReleaseElapsedDays = 0.0f;
            s_puddleReleaseStartWetness = 0.0f;
            s_puddleReleaseStartAccumulation = 0.0f;

            const float thawSlushWetness = (SnowAccumulation > 0.02f) ? std::min( 0.68f, SnowAccumulation * 0.85f ) : 0.0f;
            SceneWetness = (std::max)( SceneWetness, (std::max)( stepLiquidRain, thawSlushWetness ) );
            const float rainBuildWeight = calcBuildWeight( stepLiquidRain ) + (SnowAccumulation > 0.04f ? 0.35f : 0.0f);
            PuddleAccumulation = std::clamp(
                PuddleAccumulation + stepDays * rainBuildWeight / PUDDLE_BUILD_DAYS,
                0.0f,
                1.0f );
        } else {
            const bool snowFreezingPuddles = (SnowAccumulation > 0.04f && !SnowThawingActive && PuddleAccumulation > 0.02f);
            if ( snowFreezingPuddles ) {
                // Keep existing puddles frozen -> gradually drifted over by snow without abruptly vanishing.
                if ( SnowAccumulation > 0.28f ) {
                    PuddleAccumulation = std::max( 0.0f, PuddleAccumulation - stepDays / (PUDDLE_BUILD_DAYS * 1.85f) );
                }
                const float frozenWetCap = (SnowAccumulation < 0.90f)
                    ? std::min( 0.42f, PuddleAccumulation * 0.85f )
                    : 0.0f;
                SceneWetness = MoveTowardWeight( SceneWetness, frozenWetCap, stepDays * 2.0f / WEATHER_EFFECT_FADE_DAYS );
                s_puddleWetnessReleasing = false;
                s_puddleReleaseElapsedDays = 0.0f;
            } else if ( SnowAccumulation > 0.04f && !SnowThawingActive ) {
                // Freezing winter snow cover with no liquid puddles left: freeze residual wetness out directly.
                PuddleAccumulation = 0.0f;
                SceneWetness = std::max( 0.0f, SceneWetness - stepDays * 2.0f / WEATHER_EFFECT_FADE_DAYS );
                s_puddleWetnessReleasing = false;
                s_puddleReleaseElapsedDays = 0.0f;
            } else if ( SnowThawingActive && SnowAccumulation > 0.0f ) {
                // Active snowmelt produces meltwater sheen that tapers back to 0 right with snow cover,
                // without spawning new puddles unless actual rain occurred.
                const float thawWetnessCap = (std::min)( 0.58f, SnowAccumulation * 1.15f );
                SceneWetness = MoveTowardWeight( SceneWetness, thawWetnessCap, stepDays * 2.0f / WEATHER_EFFECT_FADE_DAYS );
                PuddleAccumulation = MoveTowardWeight( PuddleAccumulation, 0.0f, stepDays * 2.0f / WEATHER_EFFECT_FADE_DAYS );
                s_puddleWetnessReleasing = false;
                s_puddleReleaseElapsedDays = 0.0f;
            } else if ( SnowThawingActive ) {
                SceneWetness = 0.0f;
                PuddleAccumulation = 0.0f;
                s_puddleWetnessReleasing = false;
                s_puddleReleaseElapsedDays = 0.0f;
            } else {
                if ( !s_puddleWetnessReleasing ) {
                    if ( SceneWetness <= 0.0f && PuddleAccumulation <= 0.0f ) {
                        SceneWetness = 0.0f;
                        PuddleAccumulation = 0.0f;
                    } else {
                        s_puddleWetnessReleasing = true;
                        s_puddleReleaseElapsedDays = 0.0f;
                        s_puddleReleaseStartWetness = std::clamp( SceneWetness, 0.0f, 1.0f );
                        s_puddleReleaseStartAccumulation = std::clamp( PuddleAccumulation, 0.0f, 1.0f );
                    }
                }

                if ( s_puddleWetnessReleasing ) {
                    s_puddleReleaseElapsedDays += stepDays;
                    if ( s_puddleReleaseElapsedDays <= WEATHER_EFFECT_HOLD_DAYS ) {
                        SceneWetness = s_puddleReleaseStartWetness;
                        PuddleAccumulation = s_puddleReleaseStartAccumulation;
                    } else {
                        const float fadeProgress = std::clamp(
                            (s_puddleReleaseElapsedDays - WEATHER_EFFECT_HOLD_DAYS) / WEATHER_EFFECT_FADE_DAYS,
                            0.0f,
                            1.0f );
                        const float smoothFade = fadeProgress * fadeProgress * (3.0f - 2.0f * fadeProgress);
                        SceneWetness = s_puddleReleaseStartWetness * (1.0f - smoothFade);
                        PuddleAccumulation = s_puddleReleaseStartAccumulation * (1.0f - smoothFade);

                        if ( fadeProgress >= 1.0f ) {
                            SceneWetness = 0.0f;
                            PuddleAccumulation = 0.0f;
                            s_puddleWetnessReleasing = false;
                        }
                    }
                }
            }
        }

        // Keep dynamic low clouds disabled while rain clouds, puddles or snow remain active;
        // once completely cleared, slowly fade them back in over 0.5 ingame hour.
        const float skyOvercast = SkyRenderer ? SkyRenderer->GetAtmosphereCB().AC_Pad5.x : 0.0f;
        const float effectiveOvercast = (std::max)( stepPrecip, std::clamp( (skyOvercast - 0.30f) / 0.70f, 0.0f, 1.0f ) );
        const bool blockingSnowCover = !RendererState.RendererSettings.GetEffectivePermanentSnowCover()
            && SnowAccumulation > 1e-6f;
        if ( SceneWetness > 1e-6f || blockingSnowCover || effectiveOvercast >= 0.90f ) {
            DynamicCloudRecoveryFade = 0.0f;
        } else {
            DynamicCloudRecoveryFade = std::clamp( DynamicCloudRecoveryFade + stepDays / LOW_CLOUD_RECOVERY_DAYS, 0.0f, 1.0f );
        }
    };

    const float prevSnowBlend = SnowWeatherBlend;
    float targetSnowBlend = SnowWeatherBlend;
    if ( winterMode ) {
        if ( rawPrecipWeight > 0.005f || scheduledWeightAtCurr > 0.005f || weather == zTWeather::zTWEATHER_SNOW ) {
            targetSnowBlend = 1.0f;
        }
    } else if ( rendererRainWeight > 0.01f ) {
        targetSnowBlend = 0.0f;
    } else if ( gothicWeight > 0.005f || scheduledWeightAtCurr > 0.005f ) {
        targetSnowBlend = (weather == zTWeather::zTWEATHER_SNOW) ? 1.0f : 0.0f;
    }

    if ( clock.TimeJumped ) {
        ++WeatherTimeJumpSerial;
        const bool fullRecompute = clock.JumpedBackward || clock.DeltaDays >= 0.85f;
        const bool sameSnowWindowAtEnd = !fullRecompute && !winterMode && rendererRainWeight <= 0.01f
            && prevSnowBlend > 0.5f
            && ((s_hasLastRainWindow && EvaluateScheduledPrecipitationWeight( clock.CurrMasterTime, s_lastRainStart, s_lastRainStop ) > 0.005f)
                || scheduledWeightAtCurr <= 0.005f);
        const float jumpEndSnowBlend = sameSnowWindowAtEnd ? prevSnowBlend : targetSnowBlend;
        const float destPrecipWeight = sameSnowWindowAtEnd
            ? (std::max)( rendererRainWeight, scheduledWeightAtCurr )
            : (std::max)( rawPrecipWeight, scheduledWeightAtCurr );
        SnowWeatherBlend = jumpEndSnowBlend;
        SmoothedPrecipitationWeight = destPrecipWeight;
        LiquidRainFXWeight = SmoothedPrecipitationWeight * (1.0f - SnowWeatherBlend);
        SnowFXWeight = SmoothedPrecipitationWeight * SnowWeatherBlend;

        float actorJumpSeconds = 0.0f;
        if ( fullRecompute ) {
            SnowAccumulation = 0.0f;
            SnowMeltDelayElapsed = 0.0f;
            SnowThawingActive = false;
            DynamicCloudRecoveryFade = 1.0f;
            SceneWetness = 0.0f;
            PuddleAccumulation = 0.0f;
            s_puddleWetnessReleasing = false;
            s_puddleReleaseElapsedDays = 0.0f;
            s_hasLastRainWindow = false;
            ActorWeatherStates.clear();

            float rainPos = 0.0f;
            float rainLen = 0.0f;
            if ( skyController && ComputeWrappedRainWindowProgress( clock.CurrMasterTime, startRain, stopRain, rainPos, rainLen ) ) {
                const float replayDays = rainPos;
                constexpr int kJumpSubsteps = 48;
                const float stepDays = replayDays / static_cast<float>(kJumpSubsteps);
                for ( int i = 0; i < kJumpSubsteps; ++i ) {
                    const float tMid = fmodf( startRain + stepDays * (static_cast<float>(i) + 0.5f), 1.0f );
                    const float stepPrecip = (std::max)( rendererRainWeight, EvaluateScheduledPrecipitationWeight( tMid, startRain, stopRain ) );
                    stepGroundWeather( stepDays, stepPrecip, jumpEndSnowBlend );
                }
                actorJumpSeconds = replayDays * 24.0f * 100.0f;
            }
        } else if ( clock.DeltaDays > 0.0f ) {
            constexpr int kJumpSubsteps = 48;
            const float stepDays = clock.DeltaDays / static_cast<float>(kJumpSubsteps);
            for ( int i = 0; i < kJumpSubsteps; ++i ) {
                const float tMid = fmodf( clock.PrevMasterTime + stepDays * (static_cast<float>(i) + 0.5f), 1.0f );
                float schedW = skyController
                    ? EvaluateScheduledPrecipitationWeight( tMid, startRain, stopRain )
                    : 0.0f;
                float lastSchedW = 0.0f;
                if ( s_hasLastRainWindow ) {
                    lastSchedW = EvaluateScheduledPrecipitationWeight( tMid, s_lastRainStart, s_lastRainStop );
                    schedW = (std::max)( schedW, lastSchedW );
                }
                const float endGothicW = (i == kJumpSubsteps - 1 && !sameSnowWindowAtEnd) ? enginePrecipWeight : 0.0f;
                const float stepPrecip = (std::max)( rendererRainWeight, (std::max)( schedW, endGothicW ) );
                const float substepSnowBlend = (!winterMode && rendererRainWeight <= 0.01f && prevSnowBlend > 0.5f && lastSchedW > 0.005f)
                    ? prevSnowBlend
                    : jumpEndSnowBlend;
                stepGroundWeather( stepDays, stepPrecip, substepSnowBlend );
            }
            if ( scheduledWeightAtCurr > 0.005f ) {
                s_hasLastRainWindow = true;
                s_lastRainStart = startRain;
                s_lastRainStop = stopRain;
            } else if ( enginePrecipWeight <= 0.001f ) {
                s_hasLastRainWindow = false;
            }
            actorJumpSeconds = clock.DeltaDays * 24.0f * 100.0f;
        }

        UpdateActorWeatherStates( (std::max)( dt, actorJumpSeconds ), true );
        return;
    }

    if ( scheduledWeightAtCurr > 0.005f ) {
        s_hasLastRainWindow = true;
        s_lastRainStart = startRain;
        s_lastRainStop = stopRain;
    } else if ( enginePrecipWeight <= 0.001f ) {
        s_hasLastRainWindow = false;
    }

    const float deltaDays = clock.DeltaDays;
    const float effectiveSnowSeconds = std::max( dt, deltaDays * 24.0f * 100.0f );

    if ( effectiveSnowSeconds > 0.0f ) {
        SnowWeatherBlend = MoveTowardWeight( SnowWeatherBlend, targetSnowBlend, effectiveSnowSeconds / SNOW_CROSSFADE_SECONDS );

        const float precipRate = (rawPrecipWeight > SmoothedPrecipitationWeight)
            ? effectiveSnowSeconds / (rendererRainWeight > enginePrecipWeight ? 0.35f : SNOW_PRECIP_RISE_SECONDS)
            : effectiveSnowSeconds / (rendererRainWeight > 0.0f || enginePrecipWeight <= 0.0f ? SNOW_PRECIP_FALL_SECONDS : SNOW_PRECIP_RISE_SECONDS);
        SmoothedPrecipitationWeight = MoveTowardWeight( SmoothedPrecipitationWeight, rawPrecipWeight, precipRate );
    }

    LiquidRainFXWeight = SmoothedPrecipitationWeight * (1.0f - SnowWeatherBlend);
    SnowFXWeight = SmoothedPrecipitationWeight * SnowWeatherBlend;

    stepGroundWeather( deltaDays, SmoothedPrecipitationWeight, SnowWeatherBlend );
    UpdateActorWeatherStates( dt, false );
}

void GothicAPI::SubmitActorExposureResults( zCVob* const* vobs, const float* exposures, size_t count ) {
    if ( !vobs || !exposures || count == 0 ) {
        return;
    }
    for ( size_t i = 0; i < count; ++i ) {
        zCVob* vob = vobs[i];
        if ( !vob ) {
            continue;
        }
        auto& state = ActorWeatherStates[vob];
        state.GpuExposure = std::clamp( exposures[i], 0.0f, 1.0f );
        state.HasGpuExposure = true;
    }
}

void GothicAPI::CollectActorWeatherProbes( std::vector<zCVob*>& outVobs, std::vector<DirectX::XMFLOAT4>& outProbes, size_t maxCount ) {
    outVobs.clear();
    outProbes.clear();
    if ( maxCount == 0 ) {
        return;
    }

    struct Candidate {
        zCVob* Vob;
        DirectX::XMFLOAT4 Probe;
        float DistSq;
    };
    static thread_local std::vector<Candidate> candidates;
    static thread_local std::unordered_set<zCVob*> seenVobs;
    candidates.clear();
    candidates.reserve( SkeletalMeshVobs.size() + 1 );
    seenVobs.clear();

    const XMFLOAT3 camPos = GetCameraPosition();
    auto pushVob = [&]( zCVob* vob ) {
        if ( !vob || vob->GetVobType() != zVOB_TYPE_NSC ) {
            return;
        }
        if ( !seenVobs.insert( vob ).second ) {
            return;
        }
        const XMFLOAT3 pos = vob->GetPositionWorld();
        const float dx = pos.x - camPos.x;
        const float dy = pos.y - camPos.y;
        const float dz = pos.z - camPos.z;
        const float distSq = dx * dx + dy * dy + dz * dz;
        // Keep actor probes within the 16384 cm RainShadowmap (even up to 1000 cm before recenter).
        if ( distSq > 7000.0f * 7000.0f ) {
            return;
        }

        XMFLOAT3 probePos( pos.x, pos.y + 45.0f, pos.z );
        float spreadRadius = 24.0f;
#if !defined(BUILD_SPACER)
        const zTBBox3D box = vob->GetBBox();
        if ( box.Max.y > box.Min.y ) {
            probePos.x = (box.Min.x + box.Max.x) * 0.5f;
            probePos.z = (box.Min.z + box.Max.z) * 0.5f;
            probePos.y = box.Min.y + (box.Max.y - box.Min.y) * 0.72f;
            const float halfExtent = std::max( (box.Max.x - box.Min.x) * 0.5f, (box.Max.z - box.Min.z) * 0.5f );
            spreadRadius = std::clamp( halfExtent * 0.55f, 16.0f, 65.0f );
        }
#endif
        candidates.push_back( { vob, DirectX::XMFLOAT4( probePos.x, probePos.y, probePos.z, spreadRadius ), distSq } );
    };

    if ( oCNPC* player = oCGame::GetPlayer() ) {
        pushVob( player );
    }
    for ( const SkeletalVobInfo* svi : SkeletalMeshVobs ) {
        if ( svi && svi->Vob ) {
            pushVob( svi->Vob );
        }
    }

    if ( candidates.size() > maxCount ) {
        std::nth_element( candidates.begin(), candidates.begin() + maxCount, candidates.end(),
            []( const Candidate& a, const Candidate& b ) { return a.DistSq < b.DistSq; } );
        candidates.resize( maxCount );
    }

    outVobs.reserve( candidates.size() );
    outProbes.reserve( candidates.size() );
    for ( const auto& c : candidates ) {
        outVobs.push_back( c.Vob );
        outProbes.push_back( c.Probe );
    }
}

void GothicAPI::GetActorWeatherState( const zCVob* vob, float& outSnowCover, float& outWetness ) const {
    outSnowCover = 0.0f;
    outWetness = 0.0f;
    if ( !vob ) {
        return;
    }
    auto it = ActorWeatherStates.find( vob );
    if ( it != ActorWeatherStates.end() ) {
        outSnowCover = it->second.SnowCover;
        outWetness = it->second.Wetness;
    }
}

bool GothicAPI::HasActiveActorWeather() const {
    for ( const auto& [vob, state] : ActorWeatherStates ) {
        if ( state.SnowCover > 0.004f || state.Wetness > 0.004f ) {
            return true;
        }
    }
    return false;
}

void GothicAPI::UpdateActorWeatherStates( float dt, bool snapToTimeJump ) {
    if ( !RendererState.RendererSettings.GetEffectiveRain() ) {
        ActorWeatherStates.clear();
        return;
    }

    ++ActorWeatherUpdateSerial;
    const bool allowSnowCover = RendererState.RendererSettings.GetEffectiveSnowAccumulation();
    const float snowWeight = std::clamp( SnowFXWeight, 0.0f, 1.0f );
    const float liquidRain = std::clamp( LiquidRainFXWeight, 0.0f, 1.0f );
    const bool isSnowing = allowSnowCover && snowWeight > 0.02f;
    const bool isRaining = liquidRain > 0.02f;

    auto getActorMeltSeconds = []( bool raining, float actorExposure ) -> float {
        if ( raining && actorExposure > 0.25f ) {
            return ACTOR_SNOW_MELT_RAIN_SECONDS;
        }
        return actorExposure <= 0.25f
            ? ACTOR_SNOW_MELT_INDOOR_SECONDS
            : ACTOR_SNOW_MELT_OUTDOOR_SECONDS;
    };

    auto updateVob = [&]( zCVob* vob ) {
        if ( !vob || vob->GetVobType() != zVOB_TYPE_NSC ) {
            return;
        }
        auto& state = ActorWeatherStates[vob];
        state.LastSeenUpdate = ActorWeatherUpdateSerial;
        if ( !allowSnowCover ) {
            state.SnowCover = 0.0f;
        }
        if ( dt <= 0.0f && !snapToTimeJump ) {
            return;
        }

        const float exposure = state.HasGpuExposure
            ? (vob->IsIndoorVob() ? 0.0f : state.GpuExposure)
            : (vob->IsIndoorVob() ? 0.0f : 1.0f);

        int bodyState = -1;
#if !defined(BUILD_SPACER)
        if ( oCNPC* npc = reinterpret_cast<oCNPC*>(vob) ) {
            bodyState = npc->GetBodyState() & NPC_BODY_STATE_MASK;
        }
#endif
        const bool swimming = bodyState == NPC_BODY_SWIM;
        const bool diving = bodyState == NPC_BODY_DIVE;

        if ( snapToTimeJump ) {
            state.NeedsInitialWeatherSeed = false;
            if ( diving || swimming ) {
                state.SnowCover = 0.0f;
                state.Wetness = 1.0f;
                return;
            }
            if ( allowSnowCover && isSnowing && exposure > 0.25f ) {
                const float targetSnow = std::clamp( exposure * (0.35f + 0.65f * snowWeight) * SnowAccumulation, 0.0f, 1.0f );
                state.SnowCover = targetSnow;
                state.Wetness = std::clamp( std::max( state.Wetness, 0.20f * exposure ), 0.0f, 1.0f );
            } else if ( allowSnowCover && !isRaining && SnowAccumulation > 0.02f && !SnowThawingActive && exposure > 0.25f ) {
                const float coldFrostCap = std::clamp( exposure * SnowAccumulation * 0.60f, 0.0f, 1.0f );
                state.SnowCover = (state.SnowCover > 0.001f)
                    ? (std::min)( state.SnowCover, coldFrostCap )
                    : coldFrostCap * 0.65f;
            } else if ( allowSnowCover && state.SnowCover > 0.0f ) {
                const float meltSeconds = getActorMeltSeconds( isRaining, exposure );
                state.SnowCover = MoveTowardWeight( state.SnowCover, 0.0f, dt / meltSeconds );
            } else {
                state.SnowCover = 0.0f;
            }
            if ( isRaining && exposure > 0.25f ) {
                state.Wetness = std::clamp( exposure * liquidRain, 0.0f, 1.0f );
            } else if ( !isSnowing && state.SnowCover <= 0.02f ) {
                state.Wetness = std::clamp( SceneWetness * exposure, 0.0f, 1.0f );
            }
            return;
        }

        // Seed newly spawned / popped-in actors from ongoing weather as soon as their
        // first RainShadowmap exposure query resolves, so outdoor spawns match the snowstorm
        // immediately while sheltered/indoor spawns stay dry without a 1-frame flash.
        if ( state.NeedsInitialWeatherSeed ) {
            extern bool FeatureLevel10Compatibility;
            if ( vob->IsIndoorVob() ) {
                state.NeedsInitialWeatherSeed = false;
            } else if ( state.HasGpuExposure || FeatureLevel10Compatibility ) {
                state.NeedsInitialWeatherSeed = false;
                if ( allowSnowCover && isSnowing && exposure > 0.25f ) {
                    const float seedProgress = std::clamp( SnowAccumulation, 0.0f, 1.0f );
                    const float targetSnow = std::clamp( exposure * (0.35f + 0.65f * snowWeight) * seedProgress, 0.0f, 1.0f );
                    state.SnowCover = (std::max)( state.SnowCover, targetSnow );
                    state.Wetness = std::clamp( (std::max)( state.Wetness, 0.20f * exposure * seedProgress ), 0.0f, 1.0f );
                } else if ( isRaining && exposure > 0.25f ) {
                    state.Wetness = std::clamp( (std::max)( state.Wetness, exposure * liquidRain ), 0.0f, 1.0f );
                }
            } else {
                // Defer snow/wetness accumulation until the first RainShadowmap probe resolves
                // so out-of-range (>7000 cm) or queued (>64) actors do not creep up with exposure=1.0f.
                return;
            }
        }

        const float prevSnow = state.SnowCover;
        if ( diving ) {
            state.SnowCover = MoveTowardWeight( state.SnowCover, 0.0f, dt / 0.8f );
            state.Wetness = MoveTowardWeight( state.Wetness, 1.0f, dt / 0.8f );
        } else if ( swimming ) {
            state.SnowCover = MoveTowardWeight( state.SnowCover, 0.0f, dt / 1.8f );
            state.Wetness = MoveTowardWeight( state.Wetness, 1.0f, dt / 1.5f );
        } else if ( isSnowing && exposure > 0.25f ) {
            const float targetSnow = std::clamp( exposure * (0.35f + 0.65f * snowWeight) * SnowAccumulation, 0.0f, 1.0f );
            state.SnowCover = MoveTowardWeight( state.SnowCover, targetSnow, dt * (0.15f + 0.85f * snowWeight) / ACTOR_SNOW_BUILD_SECONDS );
            state.Wetness = MoveTowardWeight( state.Wetness, 0.20f * exposure, dt / 30.0f );
        } else if ( allowSnowCover ) {
            // Melt snow noticeably faster on warm NPC/monster bodies than on cold ground (and fastest in rain or indoors).
            const float meltSeconds = getActorMeltSeconds( isRaining, exposure );
            state.SnowCover = MoveTowardWeight( state.SnowCover, 0.0f, dt / meltSeconds );
        }

        const float snowMelted = std::max( 0.0f, prevSnow - state.SnowCover );
        if ( snowMelted > 0.0f ) {
            state.Wetness = std::clamp( std::max( state.Wetness, std::min( 0.58f, state.SnowCover * 0.70f ) ) + snowMelted * 0.85f, 0.0f, 1.0f );
        }

        if ( !diving && !swimming ) {
            if ( isRaining && exposure > 0.25f ) {
                const float targetWet = std::clamp( exposure * liquidRain, 0.0f, 1.0f );
                state.Wetness = MoveTowardWeight( state.Wetness, targetWet, dt / 5.5f );
            } else if ( !(isSnowing && exposure > 0.25f) && state.SnowCover <= 0.02f ) {
                // Dry off gradually once sheltered from the RainShadowmap and remaining snow has melted.
                state.Wetness = MoveTowardWeight( state.Wetness, 0.0f, dt / 22.0f );
            } else if ( exposure <= 0.25f && state.SnowCover > 0.02f ) {
                // While sheltered snow continues melting cleanly indoors, prevent moisture exceeding cap and bleed slowly.
                state.Wetness = MoveTowardWeight( state.Wetness, std::min( 0.50f, state.SnowCover * 0.65f ), dt / 18.0f );
            }
        }
    };

    if ( oCNPC* player = oCGame::GetPlayer() ) {
        updateVob( player );
    }
    for ( const SkeletalVobInfo* svi : SkeletalMeshVobs ) {
        if ( svi && svi->Vob ) {
            updateVob( svi->Vob );
        }
    }

    for ( auto it = ActorWeatherStates.begin(); it != ActorWeatherStates.end(); ) {
        if ( (ActorWeatherUpdateSerial - it->second.LastSeenUpdate) > 60 ) {
            it = ActorWeatherStates.erase( it );
        } else {
            ++it;
        }
    }
}

/** Returns the current precipitation weight of the rain-fx (including snow). The bigger value of ours and gothics is returned. */
float GothicAPI::GetRainFXWeight() {
    if ( PrecipitationStateInitialized ) {
        return SmoothedPrecipitationWeight;
    }
    return ComputeRainFXWeight( RendererState.RendererSettings.RainSceneWettness, true );
}

/** Returns only liquid rain intensity, smoothly crossfading during rain/snow transitions. */
float GothicAPI::GetLiquidRainFXWeight() {
    if ( PrecipitationStateInitialized ) {
        return LiquidRainFXWeight;
    }
    if ( RendererState.RendererSettings.GetEffectiveWinterPrecipitation() ) {
        return 0.0f;
    }
    return ComputeRainFXWeight( RendererState.RendererSettings.RainSceneWettness, false );
}

/** Returns only falling snow intensity, smoothly crossfading during rain/snow transitions. */
float GothicAPI::GetSnowFXWeight() {
    if ( PrecipitationStateInitialized ) {
        return SnowFXWeight;
    }
    return IsSnowWeather() ? ComputeRainFXWeight( RendererState.RendererSettings.RainSceneWettness, true ) : 0.0f;
}

/** Returns the wetness used only by persistent wet-ground and puddle rendering. */
float GothicAPI::GetSceneWetness() {
    if ( PrecipitationStateInitialized ) {
        return SceneWetness;
    }
    return GetLiquidRainFXWeight();
}

/** Reset gothic render states so the engine will set them anew */
void GothicAPI::ResetRenderStates() {
    if ( zCRndD3D* renderer = zCRndD3D::GetRenderer() ) {
        renderer->ResetRenderState();
    }
}

/** Get sky timescale variable */
float GothicAPI::GetSkyTimeScale() {
    return SkyRenderer->GetAtmosphereSettings().SkyTimeScale;
}

/** Processes vobs and lights in a single BSP leaf node that has already passed distance and frustum tests. */
static void CollectLeafVobs(
    BspInfo* base,
    float leafDistSq,
    const RndCullContext& ctx,
    DirectX::ContainmentType clipResult,
    BspTreeVobVisitor* visitor
) {
    const float vobIndoorDistSq = ctx.drawDistancesSq.IndoorVobs;
    const float vobOutdoorDistSq = ctx.drawDistancesSq.OutdoorVobs;
    const float vobOutdoorSmallDistSq = ctx.drawDistancesSq.OutdoorVobsSmall;
    const float visualFXDrawRadius = ctx.drawDistances.VisualFX;
    const float visualFXDrawRadiusSq = ctx.drawDistancesSq.VisualFX;
    const FXMVECTOR cameraPosition = XMLoadFloat3( &ctx.cameraPosition );
    const bool collectIndoorVobs = ctx.drawFlags.CollectIndoorVobs;
    const bool collectLargeVobs = ctx.drawFlags.CollectLargeVobs;
    const bool collectSmallVobs = ctx.drawFlags.CollectSmallVobs;
    const bool collectMobs = ctx.drawFlags.CollectMobs;
    const bool collectLights = ctx.drawFlags.CollectLights;
    const auto& rendererSettings = Engine::GAPI->GetRendererState().RendererSettings;
    auto& VobLightMap = Engine::GAPI->VobLightMap;

    zCBspLeaf* leaf = static_cast<zCBspLeaf*>(base->OriginalNode);
    std::vector<VobInfo*>& listA = base->IndoorVobs;
    std::vector<VobInfo*>& listB = base->SmallVobs;
    std::vector<VobInfo*>& listC = base->Vobs;
    std::vector<SkeletalVobInfo*>& listD = base->Mobs;

    if ( ctx.drawFlags.DrawVOBs ) {
        if ( collectIndoorVobs && leafDistSq < vobIndoorDistSq ) {
            if ( !ctx.portalCuller || ctx.portalCuller->IsLeafVisible( *base ) ) {
                CVVH_AddNotDrawnVobToList( listA, vobIndoorDistSq, ctx, clipResult, visitor,
                    ctx.portalCuller ? base : nullptr );
            }
        }

        if ( collectSmallVobs && leafDistSq < vobOutdoorSmallDistSq ) {
            CVVH_AddNotDrawnVobToList( listB, vobOutdoorSmallDistSq, ctx, clipResult, visitor );
        }

        if ( collectLargeVobs && leafDistSq < vobOutdoorDistSq ) {
            CVVH_AddNotDrawnVobToList( listC, vobOutdoorDistSq, ctx, clipResult, visitor );
        }
    }

    if ( collectMobs
        && ctx.drawFlags.DrawMobs && leafDistSq < vobOutdoorSmallDistSq ) {
        CVVH_AddNotDrawnVobToList( listD, vobOutdoorDistSq, ctx, clipResult, visitor );
    }

    if ( collectLights
            && ctx.drawFlags.EnableDynamicLighting && leafDistSq < visualFXDrawRadiusSq ) {

        const bool leafPortalVisible = !ctx.portalCuller || ctx.portalCuller->IsLeafVisible( *base );

        // Add dynamic lights
        for ( int i = 0; i < leaf->LightVobList.NumInArray; i++ ) {
            zCVobLight* vob = leaf->LightVobList.Array[i];

            if ( !leafPortalVisible && vob->IsStatic() ) continue;

            const float lightCameraDist = XMVectorGetX( XMVector3Length( cameraPosition - vob->GetPositionWorldXM() ) );
            if ( lightCameraDist + vob->GetLightRange() < visualFXDrawRadius ) {

                BoundingSphere lightSphere;
                lightSphere.Center = vob->GetPositionWorld();
                lightSphere.Radius = vob->GetLightRange();

                // Cull any lights that are not visible even though they are in range
                if ( clipResult != ContainmentType::CONTAINS && !ctx.frustum.Intersects( lightSphere ) ) {
                    continue;
                }

                // Check if we already have this light
                auto vit = VobLightMap.find( vob );
                if ( vit == VobLightMap.end() ) {
                    // Add if not. This light must have been added during gameplay
                    VobLightInfo* vi = new VobLightInfo;
                    vi->Vob = vob;
                    vi->IsDynamicVobLight = true;
                    Engine::GAPI->ConfigurePointlightShadowSource( vi );
                    vi->IgnoreIndoorOutdoorLimit = true;
                    vi->UpdateShadows = !vi->IsVisualFXLight && vi->AllowsPointlightShadows;
                    vit = VobLightMap.emplace( vob, vi ).first;

                    // Create shadow-buffers for these lights since it was dynamically added to the world
                    if ( !vi->IsVisualFXLight && vi->AllowsPointlightShadows && rendererSettings.EnablePointlightShadows >= GothicRendererSettings::PLS_STATIC_ONLY ) {
                        BaseShadowedPointLight* bpl;
                        Engine::GraphicsEngine->CreateShadowedPointLight( &bpl, vi, true ); // Also flag as dynamic
                        vi->LightShadowBuffers.reset(bpl);
                    }
                }
                VobLightInfo* vi = vit->second;
                auto hasVisualFXParent = []( zCVob* parent ) {
                    for ( zCVob* current = parent; current; current = current->GetVobParent() ) {
                        if ( current->As<oCVisualFX>() )
                            return true;
                    }
                    return false;
                };
                bool parentActorLight = false;
                if ( zCVob* parent = vob->GetVobParent() ) {
                    parentActorLight = parent->As<oCNPC>() != nullptr;
                }
                vi->IsVisualFXLight = vi->IsVisualFXLight || hasVisualFXParent( vob->GetVobParent() );
                if ( vi->IsVisualFXLight ) {
                    vi->AllowsPointlightShadows = true;
                }
                if ( vi->IsRendererLightSuppressed )
                    continue;
                vi->IgnoreIndoorOutdoorLimit = vi->IsDynamicVobLight || vi->IsVisualFXLight || parentActorLight;
                vi->IsIndoorVob = vob->IsIndoorVob();
                if ( !visitor->Visit( vi ) ) continue;
                ctx.queue->PushLightVob( vi );
            }
        }
    }

}

static void CollectVisibleVobsHelper( BspInfo* base,
    zTBBox3D boxCell,
    const RndCullContext& ctx,
    BspTreeVobVisitor* visitor,
    DirectX::ContainmentType inheritedContainment,
    float yMaxWorld
) {
    const float vobOutdoorDist = ctx.drawDistances.OutdoorVobs;
    const XMFLOAT3 camPos = ctx.cameraPosition;
    const FXMVECTOR cameraPosition = XMLoadFloat3( &camPos );
    while ( base->OriginalNode ) {

        zTBBox3D nodeBox = base->ExpandedBBox;
        float nodeYMax = std::min( yMaxWorld, camPos.y );
        nodeYMax = std::max( nodeYMax, nodeBox.Max.y );
        nodeBox.Max.y = nodeYMax;

        float dist = Toolbox::ComputePointAABBDistance( camPos, nodeBox.Min, nodeBox.Max );
        ContainmentType clipResult = inheritedContainment;
        if ( dist < vobOutdoorDist ) {
            if ( clipResult != ContainmentType::CONTAINS ) {
                clipResult = ctx.frustum.Contains( Frustum::BBoxFromzTBBox3D( nodeBox ) );
            }

            if ( clipResult == ContainmentType::DISJOINT ) {
                return; // Nothig to see here. Discard this node and the subtree}
            }
        } else {
            // Too far
            return;
        }

        if ( base->OriginalNode->IsLeaf() ) {
            CollectLeafVobs( base, dist * dist, ctx, clipResult, visitor );
            return;
        } else {
            zCBspNode* node = static_cast<zCBspNode*>(base->OriginalNode);

            int	planeAxis = node->PlaneSignbits;

            boxCell.Min.y = node->BBox3D.Min.y;
            boxCell.Max.y = node->BBox3D.Min.y;

            zTBBox3D tmpbox = boxCell;
            float plane_normal;
            XMStoreFloat( &plane_normal, XMVector3Dot( XMLoadFloat3( &node->Plane.Normal ), cameraPosition ) );
            if ( plane_normal > node->Plane.Distance ) {
                if ( node->Front ) {
                    reinterpret_cast<float*>(&tmpbox.Min)[planeAxis] = node->Plane.Distance;
                    CollectVisibleVobsHelper( base->Front, tmpbox, ctx,
                        visitor,
                        clipResult,
                        yMaxWorld );
                }

                reinterpret_cast<float*>(&boxCell.Max)[planeAxis] = node->Plane.Distance;
                base = base->Back;
                inheritedContainment = clipResult;
            } else {
                if ( node->Back ) {
                    reinterpret_cast<float*>(&tmpbox.Max)[planeAxis] = node->Plane.Distance;
                    CollectVisibleVobsHelper( base->Back, tmpbox, ctx,
                        visitor,
                        clipResult,
                        yMaxWorld );
                }

                reinterpret_cast<float*>(&boxCell.Min)[planeAxis] = node->Plane.Distance;
                base = base->Front;
                inheritedContainment = clipResult;
            }
        }
    }
}
    
#ifdef __AVX2__
/** Batch-tests all pre-indexed BSP leaf AABBs against the current frustum using 8-wide AVX2 SIMD.
 *  Uses the p-vertex (positive-vertex) method: for each plane, the corner of the AABB most
 *  aligned with the plane normal is tested. If that corner is outside the plane, the whole
 *  AABB is outside. All 8 leaves are tested in parallel; surviving leaves are processed
 *  with CollectLeafVobs.  Requires a perspective (plane-cached) Frustum - checked by the caller.
 */
static void CollectVisibleVobsWithLeafCache(
    const RndCullContext& ctx,
    BspTreeVobVisitor* visitor
) {
    const BspLeafLinearCache& cache = Engine::GAPI->LeafLinearCache;
    if ( cache.Count == 0 ) return;

    const auto& planes = ctx.frustum.GetPlanes();

    // Broadcast all 6 plane components across 8 AVX2 lanes
    __m256 pNX[6], pNY[6], pNZ[6], pD[6];
    for ( int p = 0; p < 6; ++p ) {
        pNX[p] = _mm256_set1_ps( planes[p].x );
        pNY[p] = _mm256_set1_ps( planes[p].y );
        pNZ[p] = _mm256_set1_ps( planes[p].z );
        pD[p]  = _mm256_set1_ps( planes[p].w );
    }

    const XMFLOAT3& cp = ctx.cameraPosition;
    const float cpX = cp.x;
    const float cpY = cp.y;
    const float cpZ = cp.z;
    const __m256 vCamX = _mm256_set1_ps( cp.x );
    const __m256 vCamY = _mm256_set1_ps( cp.y );
    const __m256 vCamZ = _mm256_set1_ps( cp.z );

    const __m256 vDistSqThresh = _mm256_set1_ps( ctx.drawDistancesSq.OutdoorVobs );
    const __m256 vZero = _mm256_setzero_ps();

    const float* pMinX = cache.MinX.data();
    const float* pMinY = cache.MinY.data();
    const float* pMinZ = cache.MinZ.data();
    const float* pMaxX = cache.MaxX.data();
    const float* pMaxY = cache.MaxY.data();
    const float* pMaxZ = cache.MaxZ.data();
    const uint32_t padded = (cache.Count + 7u) & ~7u;

    for ( uint32_t i = 0; i < padded; i += 8 ) {
        // Load 8 leaf AABBs from the 32-byte-aligned SoA arrays
        const __m256 vMinX = _mm256_load_ps( pMinX + i );
        const __m256 vMinY = _mm256_load_ps( pMinY + i );
        const __m256 vMinZ = _mm256_load_ps( pMinZ + i );
        const __m256 vMaxX = _mm256_load_ps( pMaxX + i );
        const __m256 vMaxY = _mm256_load_ps( pMaxY + i );
        const __m256 vMaxZ = _mm256_load_ps( pMaxZ + i );

        // Frustum cull: n-vertex test across all 6 planes.
        // DirectX cached planes have OUTWARD-facing normals (positive dot = outside frustum),
        // matching FastIntersectAxisAlignedBoxPlane: Outside = (Dist > Radius).
        // For each plane we pick the n-vertex (the AABB corner with the MINIMUM dot product).
        // If that corner's dot > 0, the ENTIRE AABB is on the outside (positive/outer) side.
        // blendv_ps(a, b, mask): MSB=0 -> a, MSB=1 (negative) -> b
        // So blendv(MinX, MaxX, pNX): pNX>=0 (MSB=0) -> MinX (min along positive normal), pNX<0 (MSB=1) -> MaxX.
        __m256 vOutside = vZero;
        __m256 vNotContained = vZero;
        for ( int p = 0; p < 6; ++p ) {
            const __m256 vPX = _mm256_blendv_ps( vMinX, vMaxX, pNX[p] );
            const __m256 vPY = _mm256_blendv_ps( vMinY, vMaxY, pNY[p] );
            const __m256 vPZ = _mm256_blendv_ps( vMinZ, vMaxZ, pNZ[p] );
            // dot(n, n_vertex) + d: positive means the entire AABB is outside this plane
            const __m256 vDot = _mm256_fmadd_ps( pNX[p], vPX,
                                _mm256_fmadd_ps( pNY[p], vPY,
                                _mm256_fmadd_ps( pNZ[p], vPZ, pD[p] ) ) );
            vOutside = _mm256_or_ps( vOutside, _mm256_cmp_ps( vDot, vZero, _CMP_GT_OQ ) );

            // p-vertex (corner with MAXIMUM dot): if dot > 0, at least part is outside -> not CONTAINS
            const __m256 vQX = _mm256_blendv_ps( vMaxX, vMinX, pNX[p] );
            const __m256 vQY = _mm256_blendv_ps( vMaxY, vMinY, pNY[p] );
            const __m256 vQZ = _mm256_blendv_ps( vMaxZ, vMinZ, pNZ[p] );
            const __m256 vDotMax = _mm256_fmadd_ps( pNX[p], vQX,
                                   _mm256_fmadd_ps( pNY[p], vQY,
                                   _mm256_fmadd_ps( pNZ[p], vQZ, pD[p] ) ) );
            vNotContained = _mm256_or_ps( vNotContained, _mm256_cmp_ps( vDotMax, vZero, _CMP_GT_OQ ) );
        }

        // Distance cull: squared AABB-to-point distance
        const __m256 vDX = _mm256_max_ps( vZero, _mm256_max_ps(
            _mm256_sub_ps( vMinX, vCamX ), _mm256_sub_ps( vCamX, vMaxX ) ) );
        const __m256 vDY = _mm256_max_ps( vZero, _mm256_max_ps(
            _mm256_sub_ps( vMinY, vCamY ), _mm256_sub_ps( vCamY, vMaxY ) ) );
        const __m256 vDZ = _mm256_max_ps( vZero, _mm256_max_ps(
            _mm256_sub_ps( vMinZ, vCamZ ), _mm256_sub_ps( vCamZ, vMaxZ ) ) );
        const __m256 vDistSq = _mm256_fmadd_ps( vDX, vDX,
                               _mm256_fmadd_ps( vDY, vDY,
                               _mm256_mul_ps(   vDZ, vDZ ) ) );
        vOutside = _mm256_or_ps( vOutside, _mm256_cmp_ps( vDistSq, vDistSqThresh, _CMP_GE_OQ ) );

        const int cullMask = _mm256_movemask_ps( vOutside );
        if ( cullMask == 0xFF ) continue; // All 8 culled - skip scalar work

        const int notContainedMask = _mm256_movemask_ps( vNotContained );

        if ( cullMask == 0 ) {
            for ( uint32_t lane = 0; lane < 8; ++lane ) {
                const uint32_t idx = i + lane;
                if ( idx >= cache.Count ) break;

                BspInfo* leaf = cache.Leaves[idx];
                if ( !leaf ) continue;

                const float dx = std::max( 0.0f, std::max( pMinX[idx] - cpX, cpX - pMaxX[idx] ) );
                const float dy = std::max( 0.0f, std::max( pMinY[idx] - cpY, cpY - pMaxY[idx] ) );
                const float dz = std::max( 0.0f, std::max( pMinZ[idx] - cpZ, cpZ - pMaxZ[idx] ) );
                const float leafDistSq = dx * dx + dy * dy + dz * dz;

                const ContainmentType leafContainment = (notContainedMask & (1 << lane))
                    ? ContainmentType::INTERSECTS
                    : ContainmentType::CONTAINS;
                CollectLeafVobs( leaf, leafDistSq, ctx, leafContainment, visitor );
            }
            continue;
        }

        // Process surviving lanes with full scalar logic
        for ( int lane = 0; lane < 8; ++lane ) {
            if ( cullMask & (1 << lane) ) continue;

            const uint32_t idx = i + static_cast<uint32_t>( lane );
            if ( idx >= cache.Count ) break; // past padding sentinel entries

            BspInfo* leaf = cache.Leaves[idx];
            if ( !leaf ) continue;

            // Recompute scalar distance^2 for per-category range checks inside CollectLeafVobs.
            const float dx = std::max( 0.0f, std::max( pMinX[idx] - cpX, cpX - pMaxX[idx] ) );
            const float dy = std::max( 0.0f, std::max( pMinY[idx] - cpY, cpY - pMaxY[idx] ) );
            const float dz = std::max( 0.0f, std::max( pMinZ[idx] - cpZ, cpZ - pMaxZ[idx] ) );
            const float leafDistSq = dx * dx + dy * dy + dz * dz;

            const ContainmentType leafContainment = (notContainedMask & (1 << lane))
                ? ContainmentType::INTERSECTS
                : ContainmentType::CONTAINS;
            CollectLeafVobs( leaf, leafDistSq, ctx, leafContainment, visitor );
        }
    }
}
#endif // __AVX2__

void GothicAPI::CollectVisibleVobs( const RndCullContext& ctx ) {
    if ( !IsWorldRenderCacheReady() || !LoadedWorldInfo || !LoadedWorldInfo->BspTree ) {
        return;
    }

    zCBspTree* tree = LoadedWorldInfo->BspTree;

    zCBspBase* rootBsp = tree->GetRootNode();
    if ( !rootBsp ) {
        return;
    }
    auto rootIt = BspLeafVobLists.find( rootBsp );
    if ( rootIt == BspLeafVobLists.end() ) {
        return;
    }
    BspInfo* root = &rootIt->second;
    if ( !root->OriginalNode ) {
        return;
    }

    thread_local BspTreeVobVisitor bspVobVisitor{};

    auto collectTree = [&]( const RndCullContext& collectCtx ) {
#ifdef __AVX2__
        if ( LeafLinearCache.Count > 0 && collectCtx.frustum.UsesPlaneFrustum() ) {
            ZoneScopedN( "GothicAPI::CollectVisibleVobsWithLeafCache" );
            CollectVisibleVobsWithLeafCache( collectCtx, &bspVobVisitor );
        } else
#endif
        {
            ZoneScopedN( "GothicAPI::CollectVisibleVobsHelper" );
            CollectVisibleVobsHelper( root, root->OriginalNode->BBox3D,
                collectCtx,
                &bspVobVisitor,
                ContainmentType::INTERSECTS,
                root->ExpandedBBox.Max.y
            );
        }
    };

    RndCullContext singlePassCtx = ctx;
    if ( !singlePassCtx.drawFlags.CollectLargeVobs && !singlePassCtx.drawFlags.CollectSmallVobs ) {
        singlePassCtx.drawFlags.CollectLargeVobs = true;
        singlePassCtx.drawFlags.CollectSmallVobs = true;
    }
    collectTree( singlePassCtx );

    // Renderer-owned lights have no BSP entry; add them after traversal.
    if ( ctx.drawFlags.CollectLights && ctx.drawFlags.EnableDynamicLighting ) {
        const FXMVECTOR cameraPosition = XMLoadFloat3( &ctx.cameraPosition );
        for ( const auto& rendererLightStorage : RendererPointLights ) {
            VobLightInfo* rendererLight = rendererLightStorage.get();
            if ( !rendererLight || !rendererLight->IsEffectivelyEnabled() )
                continue;

            const XMVECTOR lightPosition = rendererLight->GetEffectivePositionWorldXM();
            const float lightRange = rendererLight->GetEffectiveLightRange();
            const float lightCameraDist = XMVectorGetX(
                XMVector3Length( cameraPosition - lightPosition ) );
            if ( lightCameraDist + lightRange >= ctx.drawDistances.VisualFX )
                continue;

            BoundingSphere lightSphere;
            XMStoreFloat3( &lightSphere.Center, lightPosition );
            lightSphere.Radius = lightRange;
            if ( !ctx.frustum.Intersects( lightSphere ) )
                continue;

            if ( !bspVobVisitor.Visit( rendererLight ) )
                continue;
            rendererLight->IsIndoorVob = rendererLight->RendererLightAnchorVob
                && rendererLight->RendererLightAnchorVob->IsIndoorVob();
            ctx.queue->PushLightVob( rendererLight );
        }
    }

    ZoneText( "vobs", std::size( "vobs" ) - 1 );
    ZoneValue( bspVobVisitor.GetSeenVobs() );
    ZoneText( "mobs", std::size( "mobs" ) - 1 );
    ZoneValue( bspVobVisitor.GetSeenMobs() );
    ZoneText( "lights", std::size( "lights" ) - 1 );
    ZoneValue( bspVobVisitor.GetSeenLights() );

    FXMVECTOR camPos = XMLoadFloat3( &ctx.cameraPosition );
    const float vobIndoorDist = ctx.drawDistances.IndoorVobs;
    const float vobOutdoorDist = ctx.drawDistances.OutdoorVobs;
    const float vobOutdoorSmallDist = ctx.drawDistances.OutdoorVobsSmall;
    const float vobSmallSize = RendererState.RendererSettings.SmallVobSize;
    bool collectIndoor = ctx.stage != RenderStage::STAGE_DRAW_SHADOWS;
    auto cullingEnabled = RendererState.RendererSettings.DebugSettings.Culling.CullVobs;

    if ( RendererState.RendererSettings.DrawVOBs ) {
        float dist;
        for ( VobInfo* it : DynamicallyAddedVobs ) {
            if ( !bspVobVisitor.Visit( it ) ) continue;

            if ( ctx.minVobSize > 0.0f && it->VisualInfo && it->VisualInfo->MeshSize < ctx.minVobSize )
                continue;

            XMStoreFloat( &dist, XMVector3Length( camPos - it->Vob->GetPositionWorldXM() ) );
            if ( it->VisualInfo && (
                (dist < vobIndoorDist && it->IsIndoorVob && collectIndoor)
                || (!it->IsIndoorVob && (
                    (dist < vobOutdoorSmallDist && it->VisualInfo->MeshSize < vobSmallSize)
                    || (dist < vobOutdoorDist)
                    )
                    )
                ) ) {

                if ( !it->Vob->GetShowVisual() ) {
                    continue;
                }
                if ( !ctx.drawFlags.SkipVobFrustumCull
                    && cullingEnabled && !ctx.frustum.Intersects( it->LastRenderBBox ) ) {
                    continue;
                }

                if ( it->Vob->GetVisualAlpha() ) {
                    ctx.queue->PushTransparencyVob( TransparencyVobInfo{ dist, it->Vob->GetVobTransparency(), nullptr, it } );
                    continue;
                }

                ctx.queue->PushStaticVob( it );
            }
        }
    }

    bspVobVisitor.ClearForReuse();
}
