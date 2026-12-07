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
    static DWORD lastLogged = 0;
    DWORD now = GetTickCount();
    if (strcmp(previous, message) == 0 && now - lastLogged < 30000)
        return;

    SYSTEMTIME time;
    GetLocalTime(&time);
    DWORD session = 0;
    ProcessIdToSessionId(GetCurrentProcessId(), &session);
    char line[1024];
    int length = sprintf_s(line, _countof(line),
        "%04u-%02u-%02u %02u:%02u:%02u pid=%lu session=%lu %s\r\n",
        static_cast<unsigned int>(time.wYear), static_cast<unsigned int>(time.wMonth),
        static_cast<unsigned int>(time.wDay), static_cast<unsigned int>(time.wHour),
        static_cast<unsigned int>(time.wMinute), static_cast<unsigned int>(time.wSecond),
        GetCurrentProcessId(), session, message);
    if (length <= 0)
        return;
    if (debugPath.empty()) {
        HANDLE output = GetStdHandle(STD_ERROR_HANDLE);
        DWORD written;
        if (output && output != INVALID_HANDLE_VALUE &&
            WriteFile(output, line, static_cast<DWORD>(length), &written, NULL) &&
            written == static_cast<DWORD>(length)) {
            strcpy_s(previous, message);
            lastLogged = now;
        }
        return;
    }
    HANDLE file = CreateFileW(debugPath.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
        NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        fwprintf(stderr, L"Could not open debug log: %lu\n", GetLastError());
        return;
    }
    LARGE_INTEGER size;
    if (!GetFileSizeEx(file, &size)) {
        fwprintf(stderr, L"Could not query debug log size: %lu\n", GetLastError());
    } else if (size.QuadPart < 4 * 1024 * 1024) {
        DWORD written;
        if (!WriteFile(file, line, static_cast<DWORD>(length), &written, NULL) ||
            written != static_cast<DWORD>(length))
            fwprintf(stderr, L"Could not write debug log.\n");
        else {
            strcpy_s(previous, message);
            lastLogged = now;
        }
    }
    CloseHandle(file);
}
