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

bool IsAutorunRegistered(const std::wstring& path)
{
    HKEY key = NULL;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, RunKey, 0, KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    DWORD type = 0;
    DWORD size = 0;
    LONG result = RegQueryValueExW(key, RunValue, NULL, &type, NULL, &size);
    if (result != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t) ||
        size % sizeof(wchar_t)) {
        RegCloseKey(key);
        return false;
    }
    std::vector<wchar_t> value(size / sizeof(wchar_t) + 1, L'\0');
    result = RegQueryValueExW(key, RunValue, NULL, &type,
        reinterpret_cast<BYTE*>(&value[0]), &size);
    RegCloseKey(key);
    if (result != ERROR_SUCCESS || type != REG_SZ)
        return false;
    std::wstring executable;
    if (!ExecutablePath(executable))
        return false;
    std::wstring expected = L"\"" + executable + L"\" --run \"" + path +
        L"\" --no-window --autorun";
    return expected == &value[0];
}

static DWORD StopRunningWorker()
{
    HANDLE stopEvent = OpenEventW(EVENT_MODIFY_STATE, FALSE, ClipboardStopEventName);
    if (!stopEvent && GetLastError() == ERROR_FILE_NOT_FOUND)
        stopEvent = CreateEventW(NULL, TRUE, TRUE, ClipboardStopEventName);
    if (stopEvent) {
        BOOL stopped = SetEvent(stopEvent);
        DWORD error = stopped ? ERROR_SUCCESS : GetLastError();
        if (error != ERROR_SUCCESS) {
            CloseHandle(stopEvent);
            return error;
        }
    } else if (GetLastError() != ERROR_FILE_NOT_FOUND) {
        return GetLastError();
    }

    HANDLE workerMutex = OpenMutexW(SYNCHRONIZE | MUTEX_MODIFY_STATE, FALSE,
        ClipboardWorkerMutexName);
    if (!workerMutex) {
        DWORD error = GetLastError();
        if (stopEvent)
            CloseHandle(stopEvent);
        return error == ERROR_FILE_NOT_FOUND ? ERROR_SUCCESS : error;
    }
    DWORD wait = WaitForSingleObject(workerMutex, 10000);
    DWORD error = ERROR_SUCCESS;
    if (wait == WAIT_OBJECT_0 || wait == WAIT_ABANDONED) {
        if (!ReleaseMutex(workerMutex))
            error = GetLastError();
    } else {
        error = wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
    }
    CloseHandle(workerMutex);
    if (stopEvent)
        CloseHandle(stopEvent);
    return error;
}

static int InstallAutorunLocked(const std::wstring& path)
{
    std::wstring executable;
    if (!ExecutablePath(executable)) {
        fwprintf(stderr, L"Could not determine executable path.\n");
        return 1;
    }

    std::wstring command = L"\"" + executable + L"\" --run \"" + path +
        L"\" --no-window --autorun";
    std::wstring workerCommand = L"\"" + executable + L"\" --run \"" + path +
        L"\" --no-window";
    wchar_t readyNameBuffer[96];
    swprintf_s(readyNameBuffer, _countof(readyNameBuffer), L"Local\\ClpSyncReady_%lu_%lu",
        GetCurrentProcessId(), GetTickCount());
    std::wstring readyEventName = readyNameBuffer;
    workerCommand += L" --ready \"" + readyEventName + L"\"";
    DWORD stopError = StopRunningWorker();
    if (stopError != ERROR_SUCCESS) {
        fwprintf(stderr, L"Could not stop the existing clipboard worker: %lu\n", stopError);
        return 1;
    }
    HANDLE stopEvent = CreateEventW(NULL, TRUE, FALSE, ClipboardStopEventName);
    if (!stopEvent) {
        fwprintf(stderr, L"Could not prepare clipboard worker: %lu\n", GetLastError());
        return 1;
    }
    ResetEvent(stopEvent);
    HANDLE readyEvent = CreateEventW(NULL, TRUE, FALSE, readyEventName.c_str());
    if (!readyEvent) {
        CloseHandle(stopEvent);
        fwprintf(stderr, L"Could not prepare clipboard worker: %lu\n", GetLastError());
        return 1;
    }

    std::vector<wchar_t> commandLine(workerCommand.begin(), workerCommand.end());
    commandLine.push_back(L'\0');
    STARTUPINFOW startup = {};
    startup.cb = sizeof(startup);
    PROCESS_INFORMATION process = {};
    if (!CreateProcessW(executable.c_str(), &commandLine[0], NULL, NULL, FALSE,
        CREATE_NO_WINDOW, NULL, NULL, &startup, &process)) {
        DWORD error = GetLastError();
        CloseHandle(readyEvent);
        CloseHandle(stopEvent);
        fwprintf(stderr, L"Could not start clipboard worker: %lu\n", error);
        return 1;
    }
    HANDLE startupHandles[] = { readyEvent, process.hProcess };
    DWORD ready = WaitForMultipleObjects(_countof(startupHandles), startupHandles, FALSE, 10000);
    if (ready != WAIT_OBJECT_0) {
        DWORD error = ready == WAIT_OBJECT_0 + 1 ? ERROR_PROCESS_ABORTED :
            (ready == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError());
        if (WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT) {
            TerminateProcess(process.hProcess, error);
            WaitForSingleObject(process.hProcess, INFINITE);
        }
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        CloseHandle(readyEvent);
        CloseHandle(stopEvent);
        fwprintf(stderr, L"Clipboard worker did not start: %lu\n", error);
        return 1;
    }

    HKEY key = NULL;
    LONG result = RegCreateKeyExW(HKEY_CURRENT_USER, RunKey, 0, NULL,
        REG_OPTION_NON_VOLATILE, KEY_SET_VALUE, NULL, &key, NULL);
    if (result == ERROR_SUCCESS) {
        result = RegSetValueExW(key, RunValue, 0, REG_SZ,
            reinterpret_cast<const BYTE*>(command.c_str()),
            static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
        RegCloseKey(key);
    }
    if (result != ERROR_SUCCESS) {
        DWORD error = static_cast<DWORD>(result);
        StopRunningWorker();
        CloseHandle(readyEvent);
        CloseHandle(stopEvent);
        CloseHandle(process.hThread);
        CloseHandle(process.hProcess);
        fwprintf(stderr, L"Could not register automatic startup: %lu\n", error);
        return 1;
    }
    CloseHandle(readyEvent);
    CloseHandle(stopEvent);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    wprintf(L"Automatic startup registered and clipboard worker started.\n");
    return 0;
}

static HANDLE AcquireAutorunMutex(DWORD& error)
{
    HANDLE installMutex = CreateMutexW(NULL, FALSE, ClipboardInstallMutexName);
    if (!installMutex) {
        error = GetLastError();
        return NULL;
    }
    DWORD wait = WaitForSingleObject(installMutex, 10000);
    if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) {
        error = wait == WAIT_TIMEOUT ? ERROR_TIMEOUT : GetLastError();
        CloseHandle(installMutex);
        return NULL;
    }
    error = ERROR_SUCCESS;
    return installMutex;
}

static void ReleaseAutorunMutex(HANDLE installMutex)
{
    ReleaseMutex(installMutex);
    CloseHandle(installMutex);
}

int InstallAutorun(const std::wstring& path)
{
    DWORD error = ERROR_SUCCESS;
    HANDLE installMutex = AcquireAutorunMutex(error);
    if (!installMutex) {
        fwprintf(stderr, L"Could not coordinate automatic startup: %lu\n", error);
        return 1;
    }
    int result = InstallAutorunLocked(path);
    ReleaseAutorunMutex(installMutex);
    return result;
}

static int UninstallAutorunLocked()
{
    HKEY key = NULL;
    LONG result = RegOpenKeyExW(HKEY_CURRENT_USER, RunKey, 0, KEY_SET_VALUE, &key);
    if (result == ERROR_SUCCESS) {
        result = RegDeleteValueW(key, RunValue);
        RegCloseKey(key);
        if (result != ERROR_SUCCESS && result != ERROR_FILE_NOT_FOUND) {
            fwprintf(stderr, L"Could not remove automatic startup: %ld\n", result);
            return 1;
        }
    } else if (result != ERROR_FILE_NOT_FOUND && result != ERROR_PATH_NOT_FOUND) {
        fwprintf(stderr, L"Could not open autorun registry key: %ld\n", result);
        return 1;
    }
    DWORD stopError = StopRunningWorker();
    if (stopError != ERROR_SUCCESS) {
        fwprintf(stderr, L"Automatic startup removed, but the worker could not be stopped: %lu\n",
            stopError);
        return 1;
    }
    wprintf(L"Automatic startup removed and current worker stopped.\n");
    return 0;
}

int UninstallAutorun()
{
    DWORD error = ERROR_SUCCESS;
    HANDLE installMutex = AcquireAutorunMutex(error);
    if (!installMutex) {
        fwprintf(stderr, L"Could not coordinate automatic startup: %lu\n", error);
        return 1;
    }
    int result = UninstallAutorunLocked();
    ReleaseAutorunMutex(installMutex);
    return result;
}
