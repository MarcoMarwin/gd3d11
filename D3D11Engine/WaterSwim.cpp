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
        zCTexture* texture = material ? material->GetTexture() : nullptr;
        const MaterialInfo* info = texture ? Engine::GAPI->GetMaterialInfoFrom( texture ) : nullptr;
        if ( !info || info->MaterialType != MaterialInfo::MT_Ocean ) {
            return;
        }

        float shoreDistance = 30000.0f;
        float fieldDepth = 5000.0f;
        float longWeight = 0.0f;
        float detailWeight = 0.0f;
        const ShoreField* field = Engine::GAPI->GetShoreField();
        if ( field ) {
            field->Sample( testLocation->x, testLocation->z, shoreDistance, fieldDepth );
        }
        OceanFFT::WaveWeightsForShore( depth, shoreDistance, longWeight, detailWeight );
        float height = sea.HeightAt( testLocation->x, testLocation->z, longWeight, detailWeight );
        if ( field ) {
            height += field->SwellAt( testLocation->x, testLocation->z, Engine::GAPI->GetTimeSeconds() );
        }
        state->WaterY = std::max( state->WaterY + height, state->FloorY + 1.0f );
    }

    void __fastcall HookedFindFloorWaterCeiling( void* self, const XMFLOAT3* testLocation, SpatialState* state ) {
        s_Original( self, testLocation, state );

        if ( !state || !testLocation || !state->WaterPoly ) {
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
