#include "ClpSync.h"
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static bool debugEnabled;
static std::wstring debugPath;

void InitDebug(bool enabled, const std::wstring& logPath)
{
    debugEnabled = enabled;
    debugPath = logPath;
}

void DebugLog(const char* format, ...)
{
    if (!debugEnabled)
        return;
    char message[768];
    va_list args;
    va_start(args, format);
    _vsnprintf_s(message, _countof(message), _TRUNCATE, format, args);
    va_end(args);

    static char previous[768] = {};
    if (strcmp(previous, message) == 0)
        return;
    strcpy_s(previous, message);

    SYSTEMTIME time;
    GetLocalTime(&time);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    char line[1024];
    int length = sprintf_s(line, _countof(line),
        "%04u-%02u-%02u %02u:%02u:%02u pid=%lu session=%lu %s\r\n",
        time.wYear, time.wMonth, time.wDay, time.wHour, time.wMinute, time.wSecond,
        GetCurrentProcessId(), session, message);
    if (length <= 0)
        return;
    if (debugPath.empty()) {
        HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
        DWORD written;
        if (output && output != INVALID_HANDLE_VALUE)
            WriteFile(output, line, static_cast<DWORD>(length), &written, NULL);
        return;
    }
    HANDLE file = CreateFileW(debugPath.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        fwprintf(stderr, L"Could not open debug log: %lu\n", GetLastError());
        return;
    }
    LARGE_INTEGER size;
    if (GetFileSizeEx(file, &size) && size.QuadPart < 4 * 1024 * 1024) {
        DWORD written;
        if (!WriteFile(file, line, static_cast<DWORD>(length), &written, NULL) ||
            written != static_cast<DWORD>(length))
            fwprintf(stderr, L"Could not write debug log.\n");
    }
    CloseHandle(file);
}
