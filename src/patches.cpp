#include "patches.h"
#include "iat_hook.h"
#include "logger.h"
#include "pattern_scan.h"

#include <cstdint>
#include <mmsystem.h>

namespace {

using FnLoadKeyboardLayoutA = HKL(WINAPI*)(LPCSTR pwszKLID, UINT Flags);
using FnUnloadKeyboardLayout = BOOL(WINAPI*)(HKL hkl);
using FnSetProcessInformation = BOOL(WINAPI*)(HANDLE, int, LPVOID, DWORD);

constexpr size_t kMaxProtectedHkls = 64;

SRWLOCK g_hklLock = SRWLOCK_INIT;
HKL g_protectedHkls[kMaxProtectedHkls] = {};
size_t g_protectedHklCount = 0;

FnLoadKeyboardLayoutA g_origLoadKeyboardLayoutA = nullptr;
FnUnloadKeyboardLayout g_origUnloadKeyboardLayout = nullptr;

bool g_timerEnabled = false;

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
