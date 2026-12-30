#include "version_proxy.h"

#include <cwchar>

extern "C" {
FARPROC g_pfn_GetFileVersionInfoA = nullptr;
FARPROC g_pfn_GetFileVersionInfoByHandle = nullptr;
FARPROC g_pfn_GetFileVersionInfoExA = nullptr;
FARPROC g_pfn_GetFileVersionInfoExW = nullptr;
FARPROC g_pfn_GetFileVersionInfoSizeA = nullptr;
FARPROC g_pfn_GetFileVersionInfoSizeExA = nullptr;
FARPROC g_pfn_GetFileVersionInfoSizeExW = nullptr;
FARPROC g_pfn_GetFileVersionInfoSizeW = nullptr;
FARPROC g_pfn_GetFileVersionInfoW = nullptr;
FARPROC g_pfn_VerFindFileA = nullptr;
FARPROC g_pfn_VerFindFileW = nullptr;
FARPROC g_pfn_VerInstallFileA = nullptr;
FARPROC g_pfn_VerInstallFileW = nullptr;
FARPROC g_pfn_VerLanguageNameA = nullptr;
FARPROC g_pfn_VerLanguageNameW = nullptr;
FARPROC g_pfn_VerQueryValueA = nullptr;
FARPROC g_pfn_VerQueryValueW = nullptr;
}

namespace {

INIT_ONCE g_initOnce = INIT_ONCE_STATIC_INIT;
HMODULE g_realVersionDll = nullptr;

BOOL CALLBACK InitVersionDllCallback(PINIT_ONCE, PVOID, PVOID*) {
    wchar_t sysDir[MAX_PATH] = {};
    UINT len = GetSystemDirectoryW(sysDir, MAX_PATH);
    if (len == 0 || len >= MAX_PATH - 16) {
        return FALSE;
    }

    if (wcscat_s(sysDir, MAX_PATH, L"\\version.dll") != 0) {
        return FALSE;
    }

    HMODULE mod = LoadLibraryW(sysDir);
    if (!mod) {
        return FALSE;
    }

    g_realVersionDll = mod;

#define RESOLVE_EXPORT(name) g_pfn_##name = GetProcAddress(mod, #name)
    RESOLVE_EXPORT(GetFileVersionInfoA);
    RESOLVE_EXPORT(GetFileVersionInfoByHandle);
    RESOLVE_EXPORT(GetFileVersionInfoExA);
    RESOLVE_EXPORT(GetFileVersionInfoExW);
    RESOLVE_EXPORT(GetFileVersionInfoSizeA);
    RESOLVE_EXPORT(GetFileVersionInfoSizeExA);
    RESOLVE_EXPORT(GetFileVersionInfoSizeExW);
    RESOLVE_EXPORT(GetFileVersionInfoSizeW);
    RESOLVE_EXPORT(GetFileVersionInfoW);
    RESOLVE_EXPORT(VerFindFileA);
    RESOLVE_EXPORT(VerFindFileW);
    RESOLVE_EXPORT(VerInstallFileA);
    RESOLVE_EXPORT(VerInstallFileW);
    RESOLVE_EXPORT(VerLanguageNameA);
    RESOLVE_EXPORT(VerLanguageNameW);
    RESOLVE_EXPORT(VerQueryValueA);
    RESOLVE_EXPORT(VerQueryValueW);
#undef RESOLVE_EXPORT

    return TRUE;
}

}  // namespace

extern "C" void LoadRealVersionDll() {
    InitOnceExecuteOnce(&g_initOnce, InitVersionDllCallback, nullptr, nullptr);
}
