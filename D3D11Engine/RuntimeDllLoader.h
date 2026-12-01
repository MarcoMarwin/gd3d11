#pragma once
#include <Windows.h>

void SetRendererModuleHandle( HINSTANCE hInst );
bool EnsureD3DCompilerLoaded();
bool EnsureFidelityFXLoaded();
