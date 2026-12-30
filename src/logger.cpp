#include "logger.h"
#include "config.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace {

CRITICAL_SECTION g_logLock;
bool g_lockReady = false;
bool g_enabled = false;
HANDLE g_logFile = INVALID_HANDLE_VALUE;

void WriteLogLine(const char* level, const char* fmt, va_list args) {
    if (!g_enabled || !g_lockReady || g_logFile == INVALID_HANDLE_VALUE) {
        return;
    }

    char message[1024] = {};
    int msgLen = vsnprintf_s(message, sizeof(message), _TRUNCATE, fmt, args);
    if (msgLen < 0) {
        msgLen = static_cast<int>(strlen(message));
    }

    SYSTEMTIME st = {};
    GetLocalTime(&st);

    char line[1280] = {};
    int lineLen = _snprintf_s(
        line,
        sizeof(line),
        _TRUNCATE,
        "[%04u-%02u-%02u %02u:%02u:%02u.%03u] [%s] %s\r\n",
        st.wYear,
        st.wMonth,
        st.wDay,
        st.wHour,
        st.wMinute,
        st.wSecond,
        st.wMilliseconds,
        level,
        message
    );
    if (lineLen <= 0) {
        return;
    }

    EnterCriticalSection(&g_logLock);
    DWORD written = 0;
    WriteFile(g_logFile, line, static_cast<DWORD>(lineLen), &written, nullptr);
    LeaveCriticalSection(&g_logLock);
}

}  // namespace

void InitLogger(HMODULE selfModule, bool enabled) {
    if (!g_lockReady) {
        InitializeCriticalSection(&g_logLock);
        g_lockReady = true;
    }

    g_enabled = enabled;
    if (!g_enabled) {
        return;
    }

    wchar_t logPath[MAX_PATH] = {};
    if (!GetSiblingFilePath(selfModule, L"coh2_fixing.log", logPath, MAX_PATH)) {
        g_enabled = false;
        return;
    }

    HANDLE file = CreateFileW(
        logPath,
        GENERIC_WRITE,
        FILE_SHARE_READ | FILE_SHARE_WRITE,
        nullptr,
        CREATE_ALWAYS,
        FILE_ATTRIBUTE_NORMAL,
        nullptr
    );
    if (file == INVALID_HANDLE_VALUE) {
        g_enabled = false;
        return;
    }

    EnterCriticalSection(&g_logLock);
    g_logFile = file;
    LeaveCriticalSection(&g_logLock);
}

void LogInfo(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLogLine("INFO", fmt, args);
    va_end(args);
}

void LogWarn(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLogLine("WARN", fmt, args);
    va_end(args);
}

void LogError(const char* fmt, ...) {
    va_list args;
    va_start(args, fmt);
    WriteLogLine("ERROR", fmt, args);
    va_end(args);
}

void CloseLogger() {
    if (!g_lockReady) {
        return;
    }

    EnterCriticalSection(&g_logLock);
    if (g_logFile != INVALID_HANDLE_VALUE) {
        CloseHandle(g_logFile);
        g_logFile = INVALID_HANDLE_VALUE;
    }
    g_enabled = false;
    LeaveCriticalSection(&g_logLock);

    DeleteCriticalSection(&g_logLock);
    g_lockReady = false;
}
