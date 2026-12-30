#pragma once

#include "config.h"

#include <windows.h>

void ApplyKeyboardLayoutFix(HMODULE exeModule);
void ApplyMinimizedSleepFix(HMODULE exeModule, const Config& cfg);
void ApplyNetQueueRecoveryFix(HMODULE exeModule, const Config& cfg);
void ApplyCommandLineOverrides(HMODULE exeModule, const Config& cfg);
void ApplyStickyAltFix(HMODULE exeModule);
void ApplyMaxThreadsFix(HMODULE exeModule, const Config& cfg);
void ApplyPerformanceTweaks(const Config& cfg);
void ShutdownPatches();
