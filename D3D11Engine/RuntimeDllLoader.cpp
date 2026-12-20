#include "pch.h"
#include "RuntimeDllLoader.h"

#include <mutex>
#include <string>

#ifdef _MSC_VER
#pragma comment(lib, "delayimp.lib")
#endif

namespace {
    HINSTANCE g_rendererModule = nullptr;
    std::once_flag g_d3dCompilerOnce;
    std::once_flag g_fidelityFxOnce;
    bool g_d3dCompilerLoaded = false;
    bool g_fidelityFxLoaded = false;

    bool TryLoadFromDirectory( const std::wstring& dir, const wchar_t* dllName ) {
        if ( dir.empty() ) {
            return false;
        }
        std::wstring fullPath = dir;
        if ( fullPath.back() != L'\\' && fullPath.back() != L'/' ) {
            fullPath.push_back( L'\\' );
        }
        fullPath.append( dllName );
        return LoadLibraryExW( fullPath.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH ) != nullptr;
    }

    bool LoadSupportDll( const wchar_t* dllName ) {
        if ( GetModuleHandleW( dllName ) ) {
            return true;
        }

        if ( g_rendererModule ) {
            wchar_t modulePath[MAX_PATH] = {};
            const DWORD len = GetModuleFileNameW( g_rendererModule, modulePath, MAX_PATH );
            if ( len > 0 && len < MAX_PATH ) {
                std::wstring dir( modulePath, len );
                const size_t slash = dir.find_last_of( L"\\/" );
                if ( slash != std::wstring::npos ) {
                    dir.resize( slash + 1 );
                    if ( TryLoadFromDirectory( dir, dllName ) ) {
                        return true;
                    }
                    if ( TryLoadFromDirectory( dir + L"Remaster\\Bin", dllName ) ) {
                        return true;
                    }
                }
            }
        }

        wchar_t cwd[MAX_PATH] = {};
        const DWORD cwdLen = GetCurrentDirectoryW( MAX_PATH, cwd );
        if ( cwdLen > 0 && cwdLen < MAX_PATH ) {
            std::wstring baseDir( cwd, cwdLen );
            if ( TryLoadFromDirectory( baseDir + L"\\Remaster\\Bin", dllName ) ) {
                return true;
            }
        }

        return LoadLibraryW( dllName ) != nullptr;
    }
}

void SetRendererModuleHandle( HINSTANCE hInst ) {
    g_rendererModule = hInst;
}

bool EnsureD3DCompilerLoaded() {
    std::call_once( g_d3dCompilerOnce, []() {
        g_d3dCompilerLoaded = LoadSupportDll( L"d3dcompiler_47.dll" );
    } );
    return g_d3dCompilerLoaded;
}

bool EnsureFidelityFXLoaded() {
    std::call_once( g_fidelityFxOnce, []() {
        const bool backendLoaded = LoadSupportDll( L"ffx_backend_dx11_x86.dll" );
        const bool upscalerLoaded = LoadSupportDll( L"ffx_fsr3upscaler_x86.dll" );
        g_fidelityFxLoaded = backendLoaded && upscalerLoaded;
    } );
    return g_fidelityFxLoaded;
}
