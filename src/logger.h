#pragma once

#include <windows.h>

void InitLogger(HMODULE selfModule, bool enabled);
void LogInfo(const char* fmt, ...);
void LogWarn(const char* fmt, ...);
void LogError(const char* fmt, ...);
void CloseLogger();
