#pragma once
#include "pch.h"
#include "HookedFunctions.h"
#include "Engine.h"
#include "GothicAPI.h"
#include "BaseGraphicsEngine.h"

extern bool CreatingThumbnail;

typedef void( __thiscall * CGameManagerWrite_Savegame)(void*, int);
CGameManagerWrite_Savegame original_CGameManagerWrite_Savegame;

#if (defined(BUILD_GOTHIC_2_6_fix) || (defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F))) && !defined(BUILD_SPACER)
typedef void( __cdecl* CGameManagerRunLoop_sysEvent_t )();
CGameManagerRunLoop_sysEvent_t original_CGameManagerRunLoop_sysEvent = nullptr;
DWORD g_CGameManagerRunLoop_ReturnAddr = 0;

/** Runs once per CGameManager::Run() loop iteration at the CALL sysEvent funnel. */
static void __cdecl CGameManagerRunLoop_PaceFrame() {
    ++g_MainLoopFrameTick;
    if ( Engine::GraphicsEngine ) {
        Engine::GraphicsEngine->FrameLimiterEndFrame();
        Engine::GraphicsEngine->WaitForFrameLatencyWaitable();
        Engine::GraphicsEngine->FrameLimiterBeginFrame();
        FrameMark;
    }
}

__declspec(naked) static void CGameManagerRunLoop_sysEvent_Trampoline() {
    __asm {
        push ebx
        push esi
        push edi
        call CGameManagerRunLoop_PaceFrame
        call dword ptr [original_CGameManagerRunLoop_sysEvent]
        pop edi
        pop esi
        pop ebx
        jmp dword ptr [g_CGameManagerRunLoop_ReturnAddr]
    }
}
#endif

class CGameManager {
public:

    static void Hook() {
        
#if BUILD_GOTHIC_2_6_fix && !defined(BUILD_SPACER)
        original_CGameManagerWrite_Savegame = reinterpret_cast<CGameManagerWrite_Savegame>(0x0042a2d0);
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_CGameManagerExitGame, hooked_ExitGame );
        DetourAttachTyped( &HookedFunctions::OriginalFunctions.original_CGameManagerDone, hooked_Done );
        HookRunLoopFramePacing();
#elif defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F) && !defined(BUILD_SPACER)
        HookRunLoopFramePacing();
#endif
    }

#if (defined(BUILD_GOTHIC_2_6_fix) || (defined(BUILD_GOTHIC_1_08k) && !defined(BUILD_1_12F))) && !defined(BUILD_SPACER)
    static void HookRunLoopFramePacing() {
        original_CGameManagerRunLoop_sysEvent = reinterpret_cast<CGameManagerRunLoop_sysEvent_t>(GothicMemoryLocations::GlobalObjects::sysEvents);
        g_CGameManagerRunLoop_ReturnAddr = GothicMemoryLocations::CGameManager::RunLoopSysEventCallSite + 5;
        PatchJMP( GothicMemoryLocations::CGameManager::RunLoopSysEventCallSite, reinterpret_cast<DWORD>(&CGameManagerRunLoop_sysEvent_Trampoline) );
        g_MainLoopFramePacingInstalled = true;
    }
#endif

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
