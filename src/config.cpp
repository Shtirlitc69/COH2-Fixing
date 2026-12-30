#include "config.h"

#include <cwchar>

namespace {

uint32_t ClampU32(uint32_t value, uint32_t minVal, uint32_t maxVal) {
    if (value < minVal) {
        return minVal;
    }
    if (value > maxVal) {
        return maxVal;
    }
    return value;
}

int ParsePriority(const wchar_t* str) {
    if (!str || str[0] == L'\0') {
        return 1;
    }
    if (_wcsicmp(str, L"normal") == 0 || wcscmp(str, L"0") == 0) {
        return 0;
    }
    if (_wcsicmp(str, L"above_normal") == 0 || _wcsicmp(str, L"abovenormal") == 0 || wcscmp(str, L"1") == 0) {
        return 1;
    }
    if (_wcsicmp(str, L"high") == 0 || wcscmp(str, L"2") == 0) {
        return 2;
    }
    return 1;
}

}  // namespace

bool GetSiblingFilePath(HMODULE selfModule, const wchar_t* fileName, wchar_t* outPath, size_t outCount) {
    if (!fileName || !outPath || outCount == 0) {
        return false;
    }

    wchar_t modulePath[MAX_PATH] = {};
    DWORD len = GetModuleFileNameW(selfModule, modulePath, MAX_PATH);
    if (len == 0 || len >= MAX_PATH) {
        return false;
    }

    wchar_t* lastSlash = wcsrchr(modulePath, L'\\');
    if (!lastSlash) {
        lastSlash = wcsrchr(modulePath, L'/');
    }
    if (!lastSlash) {
        return false;
    }
    *(lastSlash + 1) = L'\0';

    if (wcscpy_s(outPath, outCount, modulePath) != 0) {
        return false;
    }
    if (wcscat_s(outPath, outCount, fileName) != 0) {
        return false;
    }
    return true;
}

Config LoadConfig(HMODULE selfModule) {
    Config cfg;

    wchar_t iniPath[MAX_PATH] = {};
    if (!GetSiblingFilePath(selfModule, L"coh2_fixing.ini", iniPath, MAX_PATH)) {
        return cfg;
    }

    DWORD attrs = GetFileAttributesW(iniPath);
    if (attrs == INVALID_FILE_ATTRIBUTES) {
        return cfg;
    }

    cfg.fixKeyboardLayout = GetPrivateProfileIntW(L"Fixes", L"FixKeyboardLayout", 1, iniPath) != 0;
    cfg.fixMinimizedSleep = GetPrivateProfileIntW(L"Fixes", L"FixMinimizedSleep", 1, iniPath) != 0;
    cfg.minimizedSleepMs = ClampU32(
        static_cast<uint32_t>(GetPrivateProfileIntW(L"Fixes", L"MinimizedSleepMs", 5, iniPath)),
        1,
        50
    );
    cfg.fixNetQueueRecovery = GetPrivateProfileIntW(L"Fixes", L"FixNetQueueRecovery", 1, iniPath) != 0;
    cfg.netQueueDecreaseTimeSec = ClampU32(
        static_cast<uint32_t>(GetPrivateProfileIntW(L"Fixes", L"NetQueueDecreaseTimeSec", 4, iniPath)),
        2,
        30
    );

    cfg.disablePowerThrottling = GetPrivateProfileIntW(L"Performance", L"DisablePowerThrottling", 1, iniPath) != 0;
    cfg.highResTimer = GetPrivateProfileIntW(L"Performance", L"HighResTimer", 1, iniPath) != 0;

    wchar_t prioBuf[64] = {};
    GetPrivateProfileStringW(L"Performance", L"ProcessPriority", L"above_normal", prioBuf, 64, iniPath);
    cfg.processPriority = ParsePriority(prioBuf);

    cfg.enableLog = GetPrivateProfileIntW(L"General", L"EnableLog", 1, iniPath) != 0;
    return cfg;
}
