#include "config.h"
#include "logger.h"
#include "patches.h"

#include <cwchar>
#include <windows.h>

namespace {

const wchar_t* GetExeBaseName(wchar_t* buffer, DWORD count) {
    DWORD len = GetModuleFileNameW(nullptr, buffer, count);
    if (len == 0 || len >= count) {
        return L"";
    }
    const wchar_t* slash = wcsrchr(buffer, L'\\');
    if (!slash) {
        slash = wcsrchr(buffer, L'/');
    }
    return slash ? (slash + 1) : buffer;
}

}  // namespace

BOOL APIENTRY DllMain(HMODULE hinstDLL, DWORD fdwReason, LPVOID) {
    if (fdwReason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(hinstDLL);

        Config cfg = LoadConfig(hinstDLL);
        InitLogger(hinstDLL, cfg.enableLog);

        wchar_t exePath[MAX_PATH] = {};
        const wchar_t* exeName = GetExeBaseName(exePath, MAX_PATH);
        HMODULE exeModule = GetModuleHandleW(nullptr);

        LogInfo("COH2-Fixing v1.0.0 loaded into \"%ls\" (PID=%lu)", exeName, GetCurrentProcessId());
        LogInfo(
            "Config: FixKeyboardLayout=%d FixMinimizedSleep=%d (%u ms) FixNetQueueRecovery=%d (%u s) "
            "DisablePowerThrottling=%d HighResTimer=%d ProcessPriority=%d EnableLog=%d",
            cfg.fixKeyboardLayout ? 1 : 0,
            cfg.fixMinimizedSleep ? 1 : 0,
            cfg.minimizedSleepMs,
            cfg.fixNetQueueRecovery ? 1 : 0,
            cfg.netQueueDecreaseTimeSec,
            cfg.disablePowerThrottling ? 1 : 0,
            cfg.highResTimer ? 1 : 0,
            cfg.processPriority,
            cfg.enableLog ? 1 : 0
        );

        if (cfg.fixKeyboardLayout) {
            ApplyKeyboardLayoutFix(exeModule);
        }

        if (_wcsicmp(exeName, L"RelicCoH2.exe") == 0) {
            ApplyMinimizedSleepFix(exeModule, cfg);
            ApplyNetQueueRecoveryFix(exeModule, cfg);
            ApplyPerformanceTweaks(cfg);
        } else {
            LogInfo("Host executable is not RelicCoH2.exe; skipping game-specific binary patches");
        }
    } else if (fdwReason == DLL_PROCESS_DETACH) {
        ShutdownPatches();
        CloseLogger();
    }

    return TRUE;
}
