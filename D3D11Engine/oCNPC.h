#pragma once
#include "pch.h"
#include "HookedFunctions.h"
#include "zCPolygon.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "zCVob.h"
#include "zViewTypes.h"

enum oCNPCFlags : int
{
    NPC_FLAG_FRIEND = (1 << 0),
    NPC_FLAG_IMMORTAL = (1 << 1),
    NPC_FLAG_GHOST = (1 << 2)
};

// The lower five bits are the native locomotion/body-state value. The upper
// bits are modifiers, so callers must mask before comparing these values.
enum oCNPCBodyState : int
{
    NPC_BODY_WALK = 1,
    NPC_BODY_SNEAK = 2,
    NPC_BODY_RUN = 3,
    NPC_BODY_SPRINT = 4,
    NPC_BODY_SWIM = 5,
    NPC_BODY_DIVE = 7,
    NPC_BODY_STATE_MASK = 0x1F
};

class oCNPC : public zCVob {
public:
    static const zCClassDef* GetStaticClassDef() {
        return reinterpret_cast<const zCClassDef*>(GothicMemoryLocations::zCClassDef::oCNpc);
    }

    /** Hooks the functions of this Class */
    static void Hook() {
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_oCNPCEnable, hooked_oCNPCEnable  );
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_oCNPCDisable, hooked_oCNPCDisable  );
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_oCNPCInitModel, hooked_oCNPCInitModel  );
    }

    static void __fastcall hooked_oCNPCInitModel( zCVob* thisptr, void* unknwn ) {
        HookedFunctions::OriginalFunctions.original_oCNPCInitModel( thisptr );

        if ( !Engine::GAPI || Engine::IsShuttingDown() )
            return;

        hook_infunc

            if ( /*((zCVob *)thisptr)->GetVisual() || */Engine::GAPI->GetSkeletalVobByVob( thisptr ) ) {
                // This may causes the vob to be added and removed multiple times, but makes sure we get all changes of armor
                Engine::GAPI->OnRemovedVob( thisptr, thisptr->GetHomeWorld() );
                Engine::GAPI->OnAddVob( thisptr, thisptr->GetHomeWorld() );
            }

        hook_outfunc
    }

    /** Reads config stuff */
    static void __fastcall hooked_oCNPCEnable( zCVob* thisptr, void* unknwn, XMFLOAT3& position ) {
        HookedFunctions::OriginalFunctions.original_oCNPCEnable( thisptr, position );

        if ( !Engine::GAPI || Engine::IsShuttingDown() )
            return;

        hook_infunc

            // Re-Add if needed
            Engine::GAPI->OnRemovedVob( thisptr, thisptr->GetHomeWorld() );
            Engine::GAPI->OnAddVob( thisptr, thisptr->GetHomeWorld() );

        hook_outfunc
    }

    static void __fastcall hooked_oCNPCDisable( oCNPC* thisptr, void* unknwn ) {
        if ( !Engine::GAPI || Engine::IsShuttingDown() ) {
            HookedFunctions::OriginalFunctions.original_oCNPCDisable( thisptr );
            return;
        }

        hook_infunc

            // Remove vob from world
            if ( !thisptr->IsAPlayer() ) // Never disable the player vob
                Engine::GAPI->OnRemovedVob( thisptr, thisptr->GetHomeWorld() );

        hook_outfunc

        HookedFunctions::OriginalFunctions.original_oCNPCDisable( thisptr );
    }

    void ResetPos( const XMFLOAT3& pos ) {
        reinterpret_cast<void( __fastcall* )( oCNPC*, int, const XMFLOAT3& )>( GothicMemoryLocations::oCNPC::ResetPos )( this, 0, pos );
    }

    int IsAPlayer() {
        return (this == *reinterpret_cast<oCNPC**>(GothicMemoryLocations::oCGame::Var_Player));
    }

#if defined(BUILD_GOTHIC_2_6_fix) && !defined(BUILD_SPACER)
    int GetBodyState() {
        const auto* bitfields = reinterpret_cast<const unsigned int*>(
            THISPTR_OFFSET( GothicMemoryLocations::oCNPC::Offset_Bitfield ) );
        // MSVC starts bodyState in the fifth 32-bit allocation unit after
        // the preceding NPC bitfields. Only the lower five bits are the
        // locomotion state; higher bits contain body-state modifiers.
        return static_cast<int>( bitfields[4] & NPC_BODY_STATE_MASK );
    }
#else
    int GetBodyState() {
        return -1;
    }
#endif

    zSTRING GetName( int i = 0 ) {
        zSTRING str;
        reinterpret_cast<void( __fastcall* )( oCNPC*, int, zSTRING&, int )>( GothicMemoryLocations::oCNPC::GetName )( this, 0, str, i );
        return str;
    }
#ifndef BUILD_SPACER
    bool HasFlag( oCNPCFlags flag ) {
        return reinterpret_cast<bool( __fastcall* )( oCNPC*, int, oCNPCFlags )>( GothicMemoryLocations::oCNPC::HasFlag )( this, 0, flag );
    }
#else
    bool HasFlag( oCNPCFlags ) {
        return false;
    }
#endif
};

