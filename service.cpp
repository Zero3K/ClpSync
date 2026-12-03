#include "ClpSync.h"
#include <stdio.h>
#include <vector>

#pragma comment(lib, "advapi32.lib")

static const wchar_t* const RunKey =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static const wchar_t* const RunValue = L"ClpSync";

static bool ExecutablePath(std::wstring& path)
{
    wchar_t buffer[32768];
    DWORD length = GetModuleFileNameW(NULL, buffer, _countof(buffer));
    if (!length || length >= _countof(buffer))
        return false;
    path.assign(buffer, length);
    return true;
}

int InstallAutorun(const std::wstring& path)
{
    std::wstring executable;
    if (!ExecutablePath(executable)) {
        fwprintf(stderr, L"Could not determine executable path.\n");
        return 1;
    }

    std::wstring command = L"\"" + executable + L"\" --run \"" + path +
        L"\" --no-window";
    HKEY key = NULL;
    LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, RunKey, 0, NULL,
        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
    if (result != ERROR_SUCCESS) {
        fwprintf(stderr, L"Could not open autorun registry key: %ld\n", result);
        return 1;
    }
    result = RegSetValueExW(key, RunValue, 0, REG_SZ,
        reinterpret_cast<const BYTE*>(command.c_str()),
        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
    RegCloseKey(key);
    if (result != ERROR_SUCCESS) {
        fwprintf(stderr, L"Could not register automatic startup: %ld\n", result);
        return 1;
    }

    std::vector<wchar_t> commandLine(command.begin(), command.end());
    commandLine.push_back(L'\0');
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(executable.c_str(), &commandLine[0], NULL, NULL, FALSE,
        CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        DWORD error = GetLastError();
        HKEY cleanup = NULL;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, RunKey, 0, KEY_SET_VALUE, &cleanup) == ERROR_SUCCESS) {
            RegDeleteValueW(cleanup, RunValue);
            RegCloseKey(cleanup);
        }
        fwprintf(stderr, L"Could not start clipboard worker: %lu\n", error);
        return 1;
    }
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    wprintf(L"Automatic startup registered and clipboard worker started.\n");
    return 0;
}

int UninstallAutorun()
{
    HKEY key = NULL;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, RunKey, 0, KEY_SET_VALUE, &key);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) {
        wprintf(L"Automatic startup was not registered.\n");
        return 0;
    }
    if (result != ERROR_SUCCESS) {
        fwprintf(stderr, L"Could not open autorun registry key: %ld\n", result);
        return 1;
    }
    result = RegDeleteValueW(key, RunValue);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
        fwprintf(stderr, L"Could not remove automatic startup: %ld\n", result);
        return 1;
    }
    wprintf(L"Automatic startup removed.\n");
    return 0;
}
