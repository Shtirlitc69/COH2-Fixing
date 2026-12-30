#pragma once

#include <windows.h>

// Replaces an IAT entry in `module` for `targetDll!targetFunc` with `hookFunc`.
// If successful, writes the previous target pointer to `*outOriginal` (when non-null).
bool HookModuleIAT(
    HMODULE module,
    const char* targetDll,
    const char* targetFunc,
    void* hookFunc,
    void** outOriginal
);
