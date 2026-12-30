#include "patches.h"
#include "iat_hook.h"
#include "logger.h"
#include "pattern_scan.h"

#include <cctype>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <cwctype>
#include <mmsystem.h>

namespace {

using FnLoadKeyboardLayoutA = HKL(WINAPI*)(LPCSTR pwszKLID, UINT Flags);
using FnUnloadKeyboardLayout = BOOL(WINAPI*)(HKL hkl);
using FnSetProcessInformation = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);
using FnGetCommandLineW = LPWSTR(WINAPI*)();
using FnGetCommandLineA = LPSTR(WINAPI*)();
using FnGetNarrowWinMainCmdLine = char*(__cdecl*)();
using FnCreateWindowExA = HWND(WINAPI*)(
    DWORD, LPCSTR, LPCSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID
);
using FnCreateWindowExW = HWND(WINAPI*)(
    DWORD, LPCWSTR, LPCWSTR, DWORD, int, int, int, int, HWND, HMENU, HINSTANCE, LPVOID
);
using FnGetAsyncKeyState = SHORT(WINAPI*)(int vKey);

constexpr size_t kMaxProtectedHkls = 64;
constexpr size_t kCmdLineBufLen = 4096;
constexpr LPARAM kSyntheticAltUpLParam = static_cast<LPARAM>(0xC0380001u);

SRWLOCK g_hklLock = SRWLOCK_INIT;
HKL g_protectedHkls[kMaxProtectedHkls] = {};
size_t g_protectedHklCount = 0;

FnLoadKeyboardLayoutA g_origLoadKeyboardLayoutA = nullptr;
FnUnloadKeyboardLayout g_origUnloadKeyboardLayout = nullptr;

// Command-line override state
SRWLOCK g_cmdLock = SRWLOCK_INIT;
FnGetCommandLineW g_origGetCommandLineW = nullptr;
FnGetCommandLineA g_origGetCommandLineA = nullptr;
FnGetNarrowWinMainCmdLine g_origGetNarrowWinMainCmdLine = nullptr;
Config g_cmdCfg;
bool g_cmdWBuilt = false;
bool g_cmdABuilt = false;
bool g_winMainCmdBuilt = false;
wchar_t g_cmdLineW[kCmdLineBufLen] = {};
char g_cmdLineA[kCmdLineBufLen] = {};
char g_winMainCmdLine[kCmdLineBufLen] = {};

// Sticky-Alt fix state
FnCreateWindowExA g_origCreateWindowExA = nullptr;
FnCreateWindowExW g_origCreateWindowExW = nullptr;
FnGetAsyncKeyState g_origGetAsyncKeyState = nullptr;
WNDPROC g_origGameWndProc = nullptr;
HWND g_gameHwnd = nullptr;
bool g_isUnicodeWindow = false;
volatile LONG g_inFocusActivation = 0;

bool g_timerEnabled = false;

bool ContainsIgnoreCaseA(const char* haystack, const char* needle) {
    if (!haystack || !needle || !needle[0]) {
        return false;
    }
    const size_t nlen = strlen(needle);
    for (const char* p = haystack; *p != '\0'; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] != '\0' &&
               tolower(static_cast<unsigned char>(p[i])) == tolower(static_cast<unsigned char>(needle[i]))) {
            ++i;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

bool ContainsIgnoreCaseW(const wchar_t* haystack, const wchar_t* needle) {
    if (!haystack || !needle || !needle[0]) {
        return false;
    }
    const size_t nlen = wcslen(needle);
    for (const wchar_t* p = haystack; *p != L'\0'; ++p) {
        size_t i = 0;
        while (i < nlen && p[i] != L'\0' &&
               towlower(static_cast<wint_t>(p[i])) == towlower(static_cast<wint_t>(needle[i]))) {
            ++i;
        }
        if (i == nlen) {
            return true;
        }
    }
    return false;
}

bool ContainsHklLocked(HKL hkl) {
    for (size_t i = 0; i < g_protectedHklCount; ++i) {
        if (g_protectedHkls[i] == hkl) {
            return true;
        }
    }
    return false;
}

void ProtectHkl(HKL hkl, const char* source) {
    if (!hkl) {
        return;
    }

    bool added = false;
    AcquireSRWLockExclusive(&g_hklLock);
    if (!ContainsHklLocked(hkl) && g_protectedHklCount < kMaxProtectedHkls) {
        g_protectedHkls[g_protectedHklCount++] = hkl;
        added = true;
    }
    ReleaseSRWLockExclusive(&g_hklLock);

    if (added) {
        LogInfo("Protected pre-existing keyboard layout HKL=0x%p (%s)", hkl, source);
    }
}

bool IsProtectedHkl(HKL hkl) {
    AcquireSRWLockShared(&g_hklLock);
    bool found = ContainsHklLocked(hkl);
    ReleaseSRWLockShared(&g_hklLock);
    return found;
}

void SnapshotCurrentLayouts(const char* source) {
    HKL layouts[kMaxProtectedHkls] = {};
    int count = GetKeyboardLayoutList(static_cast<int>(kMaxProtectedHkls), layouts);
    if (count > 0) {
        for (int i = 0; i < count; ++i) {
            ProtectHkl(layouts[i], source);
        }
    }
}

HKL WINAPI Hook_LoadKeyboardLayoutA(LPCSTR pwszKLID, UINT Flags) {
    HKL beforeList[kMaxProtectedHkls] = {};
    int beforeCount = GetKeyboardLayoutList(static_cast<int>(kMaxProtectedHkls), beforeList);

    HKL result = g_origLoadKeyboardLayoutA ? g_origLoadKeyboardLayoutA(pwszKLID, Flags) : nullptr;
    if (result && beforeCount > 0) {
        for (int i = 0; i < beforeCount; ++i) {
            if (beforeList[i] == result) {
                ProtectHkl(result, "present before LoadKeyboardLayoutA");
                break;
            }
        }
    }

    LogInfo(
        "LoadKeyboardLayoutA(\"%s\", 0x%X) -> HKL=0x%p",
        pwszKLID ? pwszKLID : "(null)",
        Flags,
        result
    );
    return result;
}

BOOL WINAPI Hook_UnloadKeyboardLayout(HKL hkl) {
    if (IsProtectedHkl(hkl)) {
        LogInfo("Blocked UnloadKeyboardLayout(0x%p) to preserve user keyboard layout", hkl);
        return TRUE;
    }

    LogInfo("Allowing UnloadKeyboardLayout(0x%p) for temporary layout", hkl);
    return g_origUnloadKeyboardLayout ? g_origUnloadKeyboardLayout(hkl) : TRUE;
}

void AppendFlagW(wchar_t* dst, size_t dstCount, const wchar_t* origCmd, const wchar_t* flagName, const wchar_t* flagText, wchar_t* injected, size_t injectedCount) {
    if (ContainsIgnoreCaseW(origCmd, flagName)) {
        return;
    }
    const size_t curLen = wcslen(dst);
    const size_t addLen = wcslen(flagText);
    const size_t needSep = (curLen > 0) ? 1 : 0;
    if (curLen + needSep + addLen >= dstCount) {
        return;
    }
    if (needSep) {
        wcscat_s(dst, dstCount, L" ");
    }
    wcscat_s(dst, dstCount, flagText);
    if (injected && injectedCount > 0) {
        const size_t injLen = wcslen(injected);
        if (injLen + (injLen ? 1 : 0) + addLen < injectedCount) {
            if (injLen > 0) {
                wcscat_s(injected, injectedCount, L" ");
            }
            wcscat_s(injected, injectedCount, flagText);
        }
    }
}

void AppendFlagA(char* dst, size_t dstCount, const char* origCmd, const char* flagName, const char* flagText, char* injected = nullptr, size_t injectedCount = 0) {
    if (ContainsIgnoreCaseA(origCmd, flagName)) {
        return;
    }
    const size_t curLen = strlen(dst);
    const size_t addLen = strlen(flagText);
    const size_t needSep = (curLen > 0) ? 1 : 0;
    if (curLen + needSep + addLen >= dstCount) {
        return;
    }
    if (needSep) {
        strcat_s(dst, dstCount, " ");
    }
    strcat_s(dst, dstCount, flagText);
    if (injected && injectedCount > 0) {
        const size_t injLen = strlen(injected);
        if (injLen + (injLen ? 1 : 0) + addLen < injectedCount) {
            if (injLen > 0) {
                strcat_s(injected, injectedCount, " ");
            }
            strcat_s(injected, injectedCount, flagText);
        }
    }
}

void BuildCmdOverridesA(char* dst, size_t dstCount, const char* orig, char* injected, size_t injectedCount) {
    if (g_cmdCfg.noReflections) {
        AppendFlagA(dst, dstCount, orig, "-noreflections", "-noreflections", injected, injectedCount);
    }
    if (g_cmdCfg.noShadows) {
        AppendFlagA(dst, dstCount, orig, "-noshadows", "-noshadows", injected, injectedCount);
    }
    if (g_cmdCfg.shadowSize > 0) {
        char buf[64] = {};
        _snprintf_s(buf, 64, _TRUNCATE, "-shadowSize %u", g_cmdCfg.shadowSize);
        AppendFlagA(dst, dstCount, orig, "-shadowSize", buf, injected, injectedCount);
    }
    if (g_cmdCfg.cubeShadowSize > 0) {
        char buf[64] = {};
        _snprintf_s(buf, 64, _TRUNCATE, "-cubeShadowSize %u", g_cmdCfg.cubeShadowSize);
        AppendFlagA(dst, dstCount, orig, "-cubeShadowSize", buf, injected, injectedCount);
    }
    if (g_cmdCfg.noDisplacement) {
        AppendFlagA(dst, dstCount, orig, "-nodisplacement", "-nodisplacement", injected, injectedCount);
    }
    if (g_cmdCfg.disableAlienFX) {
        AppendFlagA(dst, dstCount, orig, "-disableAlienFX", "-disableAlienFX", injected, injectedCount);
    }
    if (g_cmdCfg.oldRainSplashes) {
        AppendFlagA(dst, dstCount, orig, "-oldRainSplashes", "-oldRainSplashes", injected, injectedCount);
    }
}

bool HasAnyCmdOverride(const Config& cfg) {
    return cfg.noReflections || cfg.shadowSize > 0 || cfg.cubeShadowSize > 0 ||
           cfg.noShadows || cfg.noDisplacement || cfg.disableAlienFX || cfg.oldRainSplashes;
}

LPWSTR WINAPI Hook_GetCommandLineW() {
    LPWSTR orig = g_origGetCommandLineW ? g_origGetCommandLineW() : nullptr;
    if (!orig) {
        return orig;
    }

    AcquireSRWLockExclusive(&g_cmdLock);
    if (!g_cmdWBuilt) {
        if (wcslen(orig) >= kCmdLineBufLen) {
            ReleaseSRWLockExclusive(&g_cmdLock);
            LogWarn("CmdLineOverrides: original wide command line too long; skipping");
            return orig;
        }
        wcscpy_s(g_cmdLineW, kCmdLineBufLen, orig);
        wchar_t injected[512] = {};

        if (g_cmdCfg.noReflections) {
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-noreflections", L"-noreflections", injected, 512);
        }
        if (g_cmdCfg.noShadows) {
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-noshadows", L"-noshadows", injected, 512);
        }
        if (g_cmdCfg.shadowSize > 0) {
            wchar_t buf[64] = {};
            _snwprintf_s(buf, 64, _TRUNCATE, L"-shadowSize %u", g_cmdCfg.shadowSize);
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-shadowSize", buf, injected, 512);
        }
        if (g_cmdCfg.cubeShadowSize > 0) {
            wchar_t buf[64] = {};
            _snwprintf_s(buf, 64, _TRUNCATE, L"-cubeShadowSize %u", g_cmdCfg.cubeShadowSize);
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-cubeShadowSize", buf, injected, 512);
        }
        if (g_cmdCfg.noDisplacement) {
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-nodisplacement", L"-nodisplacement", injected, 512);
        }
        if (g_cmdCfg.disableAlienFX) {
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-disableAlienFX", L"-disableAlienFX", injected, 512);
        }
        if (g_cmdCfg.oldRainSplashes) {
            AppendFlagW(g_cmdLineW, kCmdLineBufLen, orig, L"-oldRainSplashes", L"-oldRainSplashes", injected, 512);
        }

        g_cmdWBuilt = true;
        if (injected[0] != L'\0') {
            LogInfo("CmdLineOverrides (W): injected [%ls]", injected);
        } else {
            LogInfo("CmdLineOverrides (W): all enabled flags already present in command line");
        }
    }
    ReleaseSRWLockExclusive(&g_cmdLock);
    return g_cmdLineW;
}

LPSTR WINAPI Hook_GetCommandLineA() {
    LPSTR orig = g_origGetCommandLineA ? g_origGetCommandLineA() : nullptr;
    if (!orig) {
        return orig;
    }

    AcquireSRWLockExclusive(&g_cmdLock);
    if (!g_cmdABuilt) {
        if (strlen(orig) >= kCmdLineBufLen) {
            ReleaseSRWLockExclusive(&g_cmdLock);
            LogWarn("CmdLineOverrides: original ANSI command line too long; skipping");
            return orig;
        }
        strcpy_s(g_cmdLineA, kCmdLineBufLen, orig);
        char injected[512] = {};
        BuildCmdOverridesA(g_cmdLineA, kCmdLineBufLen, orig, injected, sizeof(injected));
        g_cmdABuilt = true;
        if (injected[0] != '\0') {
            LogInfo("CmdLineOverrides (A): injected [%s]", injected);
        }
    }
    ReleaseSRWLockExclusive(&g_cmdLock);
    return g_cmdLineA;
}

char* __cdecl Hook_GetNarrowWinMainCommandLine() {
    char* orig = g_origGetNarrowWinMainCmdLine ? g_origGetNarrowWinMainCmdLine() : nullptr;
    const char* safeOrig = orig ? orig : "";

    AcquireSRWLockExclusive(&g_cmdLock);
    if (!g_winMainCmdBuilt) {
        if (strlen(safeOrig) >= kCmdLineBufLen) {
            ReleaseSRWLockExclusive(&g_cmdLock);
            LogWarn("CmdLineOverrides (WinMain): original command line too long; skipping");
            return orig;
        }
        strcpy_s(g_winMainCmdLine, kCmdLineBufLen, safeOrig);
        char injected[512] = {};
        BuildCmdOverridesA(g_winMainCmdLine, kCmdLineBufLen, safeOrig, injected, sizeof(injected));
        g_winMainCmdBuilt = true;
        if (injected[0] != '\0') {
            LogInfo("CmdLineOverrides (WinMain): injected [%s]", injected);
        } else {
            LogInfo("CmdLineOverrides (WinMain): all enabled flags already present in command line");
        }
    }
    ReleaseSRWLockExclusive(&g_cmdLock);
    return g_winMainCmdLine;
}

LRESULT CallOrigGameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (!g_origGameWndProc) {
        return g_isUnicodeWindow ? DefWindowProcW(hwnd, msg, wParam, lParam) : DefWindowProcA(hwnd, msg, wParam, lParam);
    }
    return g_isUnicodeWindow
        ? CallWindowProcW(g_origGameWndProc, hwnd, msg, wParam, lParam)
        : CallWindowProcA(g_origGameWndProc, hwnd, msg, wParam, lParam);
}

void SendSyntheticAltUp(HWND hwnd) {
    if (!g_origGameWndProc || !hwnd) {
        return;
    }
    CallOrigGameWndProc(hwnd, WM_KEYUP, VK_MENU, kSyntheticAltUpLParam);
    CallOrigGameWndProc(hwnd, WM_SYSKEYUP, VK_MENU, kSyntheticAltUpLParam);
}

LRESULT CALLBACK Hook_GameWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_NCDESTROY) {
        LRESULT res = CallOrigGameWndProc(hwnd, msg, wParam, lParam);
        if (hwnd == g_gameHwnd) {
            g_gameHwnd = nullptr;
            g_origGameWndProc = nullptr;
        }
        return res;
    }

    if (msg == WM_KILLFOCUS || (msg == WM_ACTIVATE && LOWORD(wParam) == WA_INACTIVE)) {
        SendSyntheticAltUp(hwnd);
        return CallOrigGameWndProc(hwnd, msg, wParam, lParam);
    }

    if (msg == WM_SETFOCUS || (msg == WM_ACTIVATE && LOWORD(wParam) != WA_INACTIVE)) {
        InterlockedIncrement(&g_inFocusActivation);
        LRESULT res = CallOrigGameWndProc(hwnd, msg, wParam, lParam);
        InterlockedDecrement(&g_inFocusActivation);

        if (g_origGetAsyncKeyState && (g_origGetAsyncKeyState(VK_MENU) & 0x8000) == 0) {
            SendSyntheticAltUp(hwnd);
        }
        return res;
    }

    return CallOrigGameWndProc(hwnd, msg, wParam, lParam);
}

void TrySubclassGameWindow(HWND hwnd, bool isPlatWindowClass) {
    if (!hwnd || !isPlatWindowClass || g_gameHwnd != nullptr) {
        return;
    }

    const bool isUni = IsWindowUnicode(hwnd) != FALSE;
    LONG_PTR prev = isUni
        ? SetWindowLongPtrW(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hook_GameWndProc))
        : SetWindowLongPtrA(hwnd, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&Hook_GameWndProc));
    if (prev != 0) {
        g_isUnicodeWindow = isUni;
        g_origGameWndProc = reinterpret_cast<WNDPROC>(prev);
        g_gameHwnd = hwnd;
        LogInfo("StickyAltFix: subclassed game window HWND=0x%p (%s)", hwnd, isUni ? "W" : "A");
    }
}

HWND WINAPI Hook_CreateWindowExA(
    DWORD dwExStyle,
    LPCSTR lpClassName,
    LPCSTR lpWindowName,
    DWORD dwStyle,
    int X,
    int Y,
    int nWidth,
    int nHeight,
    HWND hWndParent,
    HMENU hMenu,
    HINSTANCE hInstance,
    LPVOID lpParam
) {
    HWND hwnd = g_origCreateWindowExA
        ? g_origCreateWindowExA(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam)
        : nullptr;
    if (hwnd && lpClassName && !IS_INTRESOURCE(lpClassName) && ContainsIgnoreCaseA(lpClassName, "Plat::Window")) {
        TrySubclassGameWindow(hwnd, true);
    }
    return hwnd;
}

HWND WINAPI Hook_CreateWindowExW(
    DWORD dwExStyle,
    LPCWSTR lpClassName,
    LPCWSTR lpWindowName,
    DWORD dwStyle,
    int X,
    int Y,
    int nWidth,
    int nHeight,
    HWND hWndParent,
    HMENU hMenu,
    HINSTANCE hInstance,
    LPVOID lpParam
) {
    HWND hwnd = g_origCreateWindowExW
        ? g_origCreateWindowExW(dwExStyle, lpClassName, lpWindowName, dwStyle, X, Y, nWidth, nHeight, hWndParent, hMenu, hInstance, lpParam)
        : nullptr;
    if (hwnd && lpClassName && !IS_INTRESOURCE(lpClassName) && ContainsIgnoreCaseW(lpClassName, L"Plat::Window")) {
        TrySubclassGameWindow(hwnd, true);
    }
    return hwnd;
}

SHORT WINAPI Hook_GetAsyncKeyState(int vKey) {
    if (InterlockedCompareExchange(&g_inFocusActivation, 0, 0) != 0 &&
        (vKey == VK_MENU || vKey == VK_LMENU || vKey == VK_RMENU)) {
        return 0;
    }
    return g_origGetAsyncKeyState ? g_origGetAsyncKeyState(vKey) : 0;
}

bool PatchU32(uint8_t* address, uint32_t expectedOld, uint32_t newValue, const char* label, uintptr_t exeBase) {
    uint32_t current = *reinterpret_cast<const uint32_t*>(address);
    if (current != expectedOld) {
        LogWarn(
            "%s: unexpected value %u (expected %u) at RVA 0x%llX; skipping patch",
            label,
            current,
            expectedOld,
            static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address) - exeBase)
        );
        return false;
    }

    DWORD oldProtect = 0;
    if (!VirtualProtect(address, sizeof(uint32_t), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        LogError("%s: VirtualProtect failed (err=%lu)", label, GetLastError());
        return false;
    }

    *reinterpret_cast<uint32_t*>(address) = newValue;

    DWORD dummy = 0;
    VirtualProtect(address, sizeof(uint32_t), oldProtect, &dummy);
    FlushInstructionCache(GetCurrentProcess(), address, sizeof(uint32_t));

    LogInfo(
        "%s: patched RVA 0x%llX (%u -> %u)",
        label,
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(address) - exeBase),
        expectedOld,
        newValue
    );
    return true;
}

// Local definition matching Windows SDK PROCESS_POWER_THROTTLING_STATE
struct CoH2PowerThrottlingState {
    ULONG Version;
    ULONG ControlMask;
    ULONG StateMask;
};

constexpr int kProcessPowerThrottlingClass = 4;
constexpr ULONG kPowerThrottlingCurrentVersion = 1;
constexpr ULONG kPowerThrottlingExecutionSpeed = 0x1;
constexpr ULONG kPowerThrottlingIgnoreTimerResolution = 0x4;

}  // namespace

void ApplyKeyboardLayoutFix(HMODULE exeModule) {
    SnapshotCurrentLayouts("startup snapshot");

    void* origLoad = nullptr;
    bool hookedLoad = HookModuleIAT(
        exeModule,
        "USER32.dll",
        "LoadKeyboardLayoutA",
        reinterpret_cast<void*>(&Hook_LoadKeyboardLayoutA),
        &origLoad
    );
    if (hookedLoad) {
        g_origLoadKeyboardLayoutA = reinterpret_cast<FnLoadKeyboardLayoutA>(origLoad);
    } else {
        LogWarn("KeyboardLayoutFix: USER32.dll!LoadKeyboardLayoutA not found in IAT");
    }

    void* origUnload = nullptr;
    bool hookedUnload = HookModuleIAT(
        exeModule,
        "USER32.dll",
        "UnloadKeyboardLayout",
        reinterpret_cast<void*>(&Hook_UnloadKeyboardLayout),
        &origUnload
    );
    if (hookedUnload) {
        g_origUnloadKeyboardLayout = reinterpret_cast<FnUnloadKeyboardLayout>(origUnload);
    } else {
        LogWarn("KeyboardLayoutFix: USER32.dll!UnloadKeyboardLayout not found in IAT");
    }

    if (hookedUnload) {
        LogInfo("KeyboardLayoutFix: active (LoadHook=%d, UnloadHook=%d)", hookedLoad ? 1 : 0, hookedUnload ? 1 : 0);
    }
}

void ApplyMinimizedSleepFix(HMODULE exeModule, const Config& cfg) {
    if (!cfg.fixMinimizedSleep || cfg.minimizedSleepMs == 50) {
        LogInfo("MinimizedSleepFix: disabled or set to default 50 ms");
        return;
    }

    static const uint8_t kPattern[] = {
        0x80, 0xBF, 0x90, 0x05, 0x00, 0x00, 0x00,
        0x75, 0x10,
        0x80, 0x7F, 0x10, 0x00,
        0x75, 0x0A,
        0xB9, 0x32, 0x00, 0x00, 0x00,
        0xE8
    };
    static const char kMask[] = "xxxxxxxxxxxxxxxxxxxxx";

    size_t matchCount = 0;
    auto* match = static_cast<uint8_t*>(FindUniquePatternInTextSection(exeModule, kPattern, kMask, matchCount));
    if (!match) {
        LogWarn("MinimizedSleepFix: pattern match failed (count=%zu); skipping", matchCount);
        return;
    }

    PatchU32(match + 0x10, 50u, cfg.minimizedSleepMs, "MinimizedSleepFix", reinterpret_cast<uintptr_t>(exeModule));
}

void ApplyNetQueueRecoveryFix(HMODULE exeModule, const Config& cfg) {
    if (!cfg.fixNetQueueRecovery || cfg.netQueueDecreaseTimeSec == 10) {
        LogInfo("NetQueueRecoveryFix: disabled or set to default 10 s");
        return;
    }

    static const uint8_t kPattern[] = {
        0xC7, 0x43, 0x58, 0x28, 0x00, 0x00, 0x00,
        0xC7, 0x43, 0x5C, 0x02, 0x00, 0x00, 0x00,
        0xC7, 0x43, 0x60, 0x0A, 0x00, 0x00, 0x00
    };
    static const char kMask[] = "xxxxxxxxxxxxxxxxxxxxx";

    size_t matchCount = 0;
    auto* match = static_cast<uint8_t*>(FindUniquePatternInTextSection(exeModule, kPattern, kMask, matchCount));
    if (!match) {
        LogWarn("NetQueueRecoveryFix: pattern match failed (count=%zu); skipping", matchCount);
        return;
    }

    PatchU32(
        match + 0x11,
        10u,
        cfg.netQueueDecreaseTimeSec,
        "NetQueueRecoveryFix",
        reinterpret_cast<uintptr_t>(exeModule)
    );
}

void ApplyCommandLineOverrides(HMODULE exeModule, const Config& cfg) {
    if (!HasAnyCmdOverride(cfg)) {
        LogInfo("CmdLineOverrides: no [Graphics] overrides enabled");
        return;
    }

    g_cmdCfg = cfg;

    void* origW = nullptr;
    bool hookedW = HookModuleIAT(
        exeModule,
        "KERNEL32.dll",
        "GetCommandLineW",
        reinterpret_cast<void*>(&Hook_GetCommandLineW),
        &origW
    );
    if (hookedW) {
        g_origGetCommandLineW = reinterpret_cast<FnGetCommandLineW>(origW);
    } else {
        LogWarn("CmdLineOverrides: KERNEL32.dll!GetCommandLineW not found in IAT");
    }

    void* origA = nullptr;
    bool hookedA = HookModuleIAT(
        exeModule,
        "KERNEL32.dll",
        "GetCommandLineA",
        reinterpret_cast<void*>(&Hook_GetCommandLineA),
        &origA
    );
    if (hookedA) {
        g_origGetCommandLineA = reinterpret_cast<FnGetCommandLineA>(origA);
    } else {
        LogWarn("CmdLineOverrides: KERNEL32.dll!GetCommandLineA not found in IAT");
    }

    void* origWinMain = nullptr;
    bool hookedWinMain = HookModuleIAT(
        exeModule,
        "api-ms-win-crt-runtime-l1-1-0.dll",
        "_get_narrow_winmain_command_line",
        reinterpret_cast<void*>(&Hook_GetNarrowWinMainCommandLine),
        &origWinMain
    );
    if (hookedWinMain) {
        g_origGetNarrowWinMainCmdLine = reinterpret_cast<FnGetNarrowWinMainCmdLine>(origWinMain);
    } else {
        LogWarn("CmdLineOverrides: api-ms-win-crt-runtime-l1-1-0.dll!_get_narrow_winmain_command_line not found in IAT");
    }

    LogInfo(
        "CmdLineOverrides: active (WinMainCmd=%d, GetCommandLineW=%d, GetCommandLineA=%d)",
        hookedWinMain ? 1 : 0,
        hookedW ? 1 : 0,
        hookedA ? 1 : 0
    );
}

void ApplyStickyAltFix(HMODULE exeModule) {
    void* origCreateA = nullptr;
    bool hookedCreateA = HookModuleIAT(
        exeModule,
        "USER32.dll",
        "CreateWindowExA",
        reinterpret_cast<void*>(&Hook_CreateWindowExA),
        &origCreateA
    );
    if (hookedCreateA) {
        g_origCreateWindowExA = reinterpret_cast<FnCreateWindowExA>(origCreateA);
    }

    void* origCreateW = nullptr;
    bool hookedCreateW = HookModuleIAT(
        exeModule,
        "USER32.dll",
        "CreateWindowExW",
        reinterpret_cast<void*>(&Hook_CreateWindowExW),
        &origCreateW
    );
    if (hookedCreateW) {
        g_origCreateWindowExW = reinterpret_cast<FnCreateWindowExW>(origCreateW);
    }

    void* origAsyncKey = nullptr;
    bool hookedAsyncKey = HookModuleIAT(
        exeModule,
        "USER32.dll",
        "GetAsyncKeyState",
        reinterpret_cast<void*>(&Hook_GetAsyncKeyState),
        &origAsyncKey
    );
    if (hookedAsyncKey) {
        g_origGetAsyncKeyState = reinterpret_cast<FnGetAsyncKeyState>(origAsyncKey);
    }

    LogInfo(
        "StickyAltFix: active (CreateWindowExA=%d, CreateWindowExW=%d, GetAsyncKeyState=%d)",
        hookedCreateA ? 1 : 0,
        hookedCreateW ? 1 : 0,
        hookedAsyncKey ? 1 : 0
    );
}

void ApplyMaxThreadsFix(HMODULE exeModule, const Config& cfg) {
    if (cfg.maxThreads <= 8) {
        LogInfo("MaxThreadsFix: disabled (keeping default engine cap of 8)");
        return;
    }

    static const uint8_t kPattern[] = {
        0x3B, 0xC3,
        0x0F, 0x4F, 0xC3,
        0x83, 0xF8, 0x08,
        0x7E, 0x0B,
        0xB8, 0x08, 0x00, 0x00, 0x00,
        0x48, 0x83, 0xC4, 0x20,
        0x5B,
        0xC3
    };
    static const char kMask[] = "xxxxxxxxxxxxxxxxxxxxx";

    size_t matchCount = 0;
    auto* match = static_cast<uint8_t*>(FindUniquePatternInTextSection(exeModule, kPattern, kMask, matchCount));
    if (!match) {
        LogWarn("MaxThreadsFix: pattern match failed (count=%zu); skipping", matchCount);
        return;
    }

    uint8_t* cmpImm = match + 0x07;
    uint8_t* movImm = match + 0x0B;
    if (*cmpImm != 0x08 || *reinterpret_cast<const uint32_t*>(movImm) != 8u) {
        LogWarn("MaxThreadsFix: unexpected cap bytes (cmp=%u, mov=%u); skipping", *cmpImm, *reinterpret_cast<const uint32_t*>(movImm));
        return;
    }

    DWORD oldProtect = 0;
    if (!VirtualProtect(match, sizeof(kPattern), PAGE_EXECUTE_READWRITE, &oldProtect)) {
        LogError("MaxThreadsFix: VirtualProtect failed (err=%lu)", GetLastError());
        return;
    }

    *cmpImm = static_cast<uint8_t>(cfg.maxThreads);
    *reinterpret_cast<uint32_t*>(movImm) = cfg.maxThreads;

    DWORD dummy = 0;
    VirtualProtect(match, sizeof(kPattern), oldProtect, &dummy);
    FlushInstructionCache(GetCurrentProcess(), match, sizeof(kPattern));

    LogInfo(
        "MaxThreadsFix: patched RVA 0x%llX (8 -> %u)",
        static_cast<unsigned long long>(reinterpret_cast<uintptr_t>(match) - reinterpret_cast<uintptr_t>(exeModule)),
        cfg.maxThreads
    );
}

void ApplyPerformanceTweaks(const Config& cfg) {
    if (cfg.disablePowerThrottling) {
        HMODULE kernel32 = GetModuleHandleW(L"kernel32.dll");
        auto pSetProcessInformation = kernel32
            ? reinterpret_cast<FnSetProcessInformation>(GetProcAddress(kernel32, "SetProcessInformation"))
            : nullptr;

        if (!pSetProcessInformation) {
            LogWarn("PowerThrottling: SetProcessInformation unavailable on this OS");
        } else {
            CoH2PowerThrottlingState state = {};
            state.Version = kPowerThrottlingCurrentVersion;
            state.ControlMask = kPowerThrottlingExecutionSpeed | kPowerThrottlingIgnoreTimerResolution;
            state.StateMask = 0;

            if (pSetProcessInformation(GetCurrentProcess(), kProcessPowerThrottlingClass, &state, sizeof(state))) {
                LogInfo("PowerThrottling: disabled EXECUTION_SPEED and IGNORE_TIMER_RESOLUTION throttling");
            } else {
                DWORD firstErr = GetLastError();
                state.ControlMask = kPowerThrottlingExecutionSpeed;
                state.StateMask = 0;
                if (pSetProcessInformation(GetCurrentProcess(), kProcessPowerThrottlingClass, &state, sizeof(state))) {
                    LogInfo("PowerThrottling: disabled EXECUTION_SPEED throttling (fallback after err=%lu)", firstErr);
                } else {
                    LogWarn(
                        "PowerThrottling: SetProcessInformation failed (err1=%lu, err2=%lu)",
                        firstErr,
                        GetLastError()
                    );
                }
            }
        }
    }

    if (cfg.highResTimer) {
        if (timeBeginPeriod(1) == TIMERR_NOERROR) {
            g_timerEnabled = true;
            LogInfo("HighResTimer: enabled timeBeginPeriod(1)");
        } else {
            LogWarn("HighResTimer: timeBeginPeriod(1) failed");
        }
    }

    if (cfg.processPriority != 0) {
        DWORD prioClass = (cfg.processPriority >= 2) ? HIGH_PRIORITY_CLASS : ABOVE_NORMAL_PRIORITY_CLASS;
        const char* prioName = (cfg.processPriority >= 2) ? "HIGH" : "ABOVE_NORMAL";
        if (SetPriorityClass(GetCurrentProcess(), prioClass)) {
            LogInfo("ProcessPriority: set to %s", prioName);
        } else {
            LogWarn("ProcessPriority: SetPriorityClass(%s) failed (err=%lu)", prioName, GetLastError());
        }
    }
}

void ShutdownPatches() {
    if (g_timerEnabled) {
        timeEndPeriod(1);
        g_timerEnabled = false;
    }
}
