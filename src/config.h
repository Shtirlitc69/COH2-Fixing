#pragma once

#include <cstdint>
#include <windows.h>

struct Config {
    // [Fixes]
    bool fixKeyboardLayout = true;
    bool fixMinimizedSleep = true;
    uint32_t minimizedSleepMs = 5;
    bool fixNetQueueRecovery = true;
    uint32_t netQueueDecreaseTimeSec = 4;

    // [Performance]
    bool disablePowerThrottling = true;
    bool highResTimer = true;
    int processPriority = 1;  // 0 = normal, 1 = above_normal, 2 = high

    // [General]
    bool enableLog = true;
};

// Loads coh2_fixing.ini from the directory containing selfModule.
// Falls back to defaults if the file does not exist.
Config LoadConfig(HMODULE selfModule);

// Builds a path to a sibling file located next to selfModule.
bool GetSiblingFilePath(HMODULE selfModule, const wchar_t* fileName, wchar_t* outPath, size_t outCount);
