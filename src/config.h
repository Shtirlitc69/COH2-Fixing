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
    bool fixStickyAlt = true;

    // [Graphics] - injected into RelicCoH2 command line when enabled
    bool noReflections = true;
    uint32_t shadowSize = 1024;      // 0 = game default; otherwise clamped 256..4096
    uint32_t cubeShadowSize = 256;   // 0 = game default; otherwise clamped 64..1024
    bool noShadows = false;
    bool noDisplacement = true;
    bool disableAlienFX = true;
    bool oldRainSplashes = false;

    // [Performance]
    bool disablePowerThrottling = true;
    bool highResTimer = true;
    int processPriority = 1;  // 0 = normal, 1 = above_normal, 2 = high
    uint32_t maxThreads = 0;  // 0 = game default (8); > 8 clamped to 9..64

    // [General]
    bool enableLog = true;
};

// Loads coh2_fixing.ini from the directory containing selfModule.
// Falls back to defaults if the file does not exist.
Config LoadConfig(HMODULE selfModule);

// Builds a path to a sibling file located next to selfModule.
bool GetSiblingFilePath(HMODULE selfModule, const wchar_t* fileName, wchar_t* outPath, size_t outCount);
