#pragma once
#include "pch.h"
#include "HookedFunctions.h"
#include "Engine.h"
#include "GothicAPI.h"

extern bool CreatingThumbnail;

typedef void( __thiscall * CGameManagerWrite_Savegame)(void*, int);
CGameManagerWrite_Savegame original_CGameManagerWrite_Savegame;

class CGameManager {
public:

    static void Hook() {
        
#if BUILD_GOTHIC_2_6_fix && !defined(BUILD_SPACER)
        original_CGameManagerWrite_Savegame = reinterpret_cast<CGameManagerWrite_Savegame>(0x0042a2d0);
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_CGameManagerExitGame, hooked_ExitGame );
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_CGameManagerDone, hooked_Done );
#endif
    }

#if BUILD_GOTHIC_2_6_fix && !defined(BUILD_SPACER)
    static int __fastcall hooked_ExitGame( void* thisptr, void* ) {
        Engine::OnShutDown();
        // Fast-Exit: Background worker threads and file writes are completed.
        // Bypassing ZenGin's faulty world/VOB/sound teardown prevents Access Violations on exit.
        ExitProcess( 0 );
        return 0;
    }

    static void __fastcall hooked_Done( void* thisptr, void* ) {
        Engine::OnShutDown();
        // Fast-Exit: Invoked when the user exits via the game or main menu (CGameManager::Done).
        // Bypassing ZenGin's faulty world/VOB/sound teardown prevents Access Violations on exit.
        ExitProcess( 0 );
    }
#endif

    static void __fastcall hooked_Write_Savegame( void* thisptr, void* unknwn, int slot ) {
        original_CGameManagerWrite_Savegame( thisptr, slot );
    }
    
};
