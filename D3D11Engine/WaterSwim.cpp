#include "pch.h"
#include "WaterSwim.h"
#include "HookedFunctions.h"
#include "GothicAPI.h"
#include "OceanSpectrum.h"
#include "ShoreField.h"
#include "zCPolygon.h"
#include "zCMaterial.h"

#ifndef BUILD_SPACER
namespace {
    /** zCCollObjectCharacter::zTSpatialState; character movement reads water level from WaterY. */
    struct SpatialState {
        float FloorY;
        float WaterY;
        float CeilingY;
        float LastFloorY;
        zCPolygon* FloorPoly;
        zCPolygon* WaterPoly;
        zCPolygon* CeilingPoly;
    };

    // ZenGin compiles zCCollObjectCharacter::FindFloorWaterCeiling as __fastcall (ECX=self, EDX=testLocation, [esp+4]=state, ret 4) — no dummy edx!
    using FindFloorWaterCeilingFn = void( __fastcall* )(void* self, const XMFLOAT3* testLocation, SpatialState* state);
    FindFloorWaterCeilingFn s_Original = reinterpret_cast<FindFloorWaterCeilingFn>(GothicMemoryLocations::zCCollObjectCharacter::FindFloorWaterCeiling);

    void FollowOcean( const XMFLOAT3* testLocation, SpatialState* state, float depth ) {
        const OceanFFT::Surface& sea = OceanFFT::GetSurface();
        if ( !sea.Active() ) {
            return;
        }

        zCMaterial* material = state->WaterPoly->GetMaterial();
        // Use GetTextureSingle() (no animation side-effects inside collision) and match MT_Water + MT_Ocean
        // since WorldConverter classifies ocean polygons as MT_Water and ShoreField separates ocean from ponds.
        zCTexture* texture = material ? material->GetTextureSingle() : nullptr;
        const MaterialInfo* info = texture ? Engine::GAPI->GetMaterialInfoFrom( texture ) : nullptr;
        if ( !info || (info->MaterialType != MaterialInfo::MT_Ocean && info->MaterialType != MaterialInfo::MT_Water) ) {
            return;
        }

        const ShoreField* field = Engine::GAPI->GetShoreField();
        if ( !field ) {
            return;
        }
        float shoreDistance = 0.0f;
        float fieldDepth = 0.0f;
        field->Sample( testLocation->x, testLocation->z, shoreDistance, fieldDepth );
        if ( shoreDistance <= 0.0f || fieldDepth <= 0.0f ) {
            return;
        }

        float longWeight = 0.0f;
        float detailWeight = 0.0f;
        OceanFFT::WaveWeightsForShore( std::min( depth, fieldDepth ), shoreDistance, longWeight, detailWeight );
        float height = sea.HeightAt( testLocation->x, testLocation->z, longWeight, detailWeight );
        // Match OceanTess.hlsl crest/trough shaping so character swim height matches the rendered 3D waves.
        constexpr float crestRef = 60.0f;
        if ( height > 0.0f ) {
            const float t = std::clamp( height / crestRef, 0.0f, 1.0f );
            height = std::pow( t, 1.45f ) * crestRef + std::max( height - crestRef, 0.0f );
        } else {
            height *= 0.25f;
        }
        height += field->SwellAt( testLocation->x, testLocation->z, Engine::GAPI->GetTimeSeconds() );
        state->WaterY = std::max( state->WaterY + height, state->FloorY + 1.0f );
    }

    void __fastcall HookedFindFloorWaterCeiling( void* self, const XMFLOAT3* testLocation, SpatialState* state ) {
        s_Original( self, testLocation, state );

        if ( !state || !testLocation || !state->WaterPoly ) {
            return;
        }
        if ( !Engine::GAPI || !Engine::GAPI->GetRendererState().RendererSettings.GetEffectiveWaterAnimation() ) {
            return;
        }
        const float depth = state->WaterY - state->FloorY;
        if ( depth <= 0.0f ) {
            return;
        }

        FollowOcean( testLocation, state, depth );
    }
}
#endif

void WaterSwim::Hook() {
#ifndef BUILD_SPACER
    DetourAttachTyped( &s_Original, HookedFindFloorWaterCeiling );
#endif
}
