#include "ClpSync.h"
#include <wtsapi32.h>
#include <userenv.h>
#include <winnetwk.h>
#include <stdio.h>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "userenv.lib")
#pragma comment(lib, "mpr.lib")

static const wchar_t* const ServiceName = L"ClpSync";
static std::wstring sharedPath;
static SERVICE_STATUS_HANDLE statusHandle;
static SERVICE_STATUS status;
static HANDLE stopEvent;

struct Worker {
    DWORD session;
    HANDLE process;
};

static bool ExecutablePath(std::wstring& path)
{
    wchar_t buffer[32768];
    DWORD length = GetModuleFileNameW(NULL, buffer, _countof(buffer));
    if (!length || length >= _countof(buffer))
        return false;
    path.assign(buffer, length);
    return true;
}

static void SetStatus(DWORD state, DWORD error, DWORD hint)
{
    status.dwServiceType = SERVICE_WIN32_OWN_PROCESS;
    status.dwCurrentState = state;
    status.dwControlsAccepted = state == SERVICE_RUNNING ? SERVICE_ACCEPT_STOP | SERVICE_ACCEPT_SHUTDOWN : 0;
    status.dwWin32ExitCode = error;
    status.dwWaitHint = hint;
    SetServiceStatus(statusHandle, &status);
}

static void WINAPI ControlHandler(DWORD control)
{
    if ((control == SERVICE_CONTROL_STOP || control == SERVICE_CONTROL_SHUTDOWN) && stopEvent) {
        SetStatus(SERVICE_STOP_PENDING, NO_ERROR, 5000);
        SetEvent(stopEvent);
    }
}

static HANDLE StartWorker(DWORD session)
{
    HANDLE token = NULL;
    if (!WTSQueryUserToken(session, &token))
        return NULL;

    std::wstring executable;
    HANDLE process = NULL;
    if (ExecutablePath(executable)) {
        std::wstring command = L"\"" + executable + L"\" --run \"" + sharedPath + L"\"";
        std::vector<wchar_t> buffer(command.begin(), command.end());
        buffer.push_back(L'\0');
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        startup.lpDesktop = const_cast<wchar_t*>(L"winsta0\\default");
        PROCESS_INFORMATION info = {};
        LPVOID environment = NULL;
        if (CreateEnvironmentBlock(&environment, token, FALSE)) {
            if (CreateProcessAsUserW(token, executable.c_str(), &buffer[0], NULL, NULL, FALSE,
                CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, environment, NULL, &startup, &info)) {
                CloseHandle(info.hThread);
                process = info.hProcess;
            }
            DestroyEnvironmentBlock(environment);
        }
    }
    CloseHandle(token);
    return process;
}

static void WINAPI ServiceMain(DWORD, wchar_t**)
{
    statusHandle = RegisterServiceCtrlHandlerW(ServiceName, ControlHandler);
    if (!statusHandle)
        return;
    SetStatus(SERVICE_START_PENDING, NO_ERROR, 5000);
    stopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!stopEvent) {
        SetStatus(SERVICE_STOPPED, GetLastError(), 0);
        return;
    }
    SetStatus(SERVICE_RUNNING, NO_ERROR, 0);

    std::vector<Worker> workers;
    do {
        for (size_t i = 0; i < workers.size();) {
            if (WaitForSingleObject(workers[i].process, 0) == WAIT_OBJECT_0) {
                CloseHandle(workers[i].process);
                workers.erase(workers.begin() + i);
            } else {
                ++i;
            }
        }

        WTS_SESSION_INFOW* sessions = NULL;
        DWORD count = 0;
        if (WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) {
            for (size_t i = 0; i < workers.size();) {
                bool active = false;
                for (DWORD j = 0; j < count; ++j)
                    active = active || (sessions[j].SessionId == workers[i].session &&
                        sessions[j].State == WTSActive);
                if (!active) {
                    TerminateProcess(workers[i].process, 0);
                    CloseHandle(workers[i].process);
                    workers.erase(workers.begin() + i);
                } else {
                    ++i;
                }
            }
            for (DWORD i = 0; i < count; ++i) {
                if (sessions[i].State != WTSActive)
                    continue;
                bool found = false;
                for (size_t j = 0; j < workers.size(); ++j)
                    found = found || workers[j].session == sessions[i].SessionId;
                if (!found) {
                    HANDLE process = StartWorker(sessions[i].SessionId);
                    if (process) {
                        Worker worker = { sessions[i].SessionId, process };
                        workers.push_back(worker);
                    }
                }
            }
            WTSFreeMemory(sessions);
        }
    } while (WaitForSingleObject(stopEvent, 5000) == WAIT_TIMEOUT);

    for (size_t i = 0; i < workers.size(); ++i) {
        TerminateProcess(workers[i].process, 0);
        CloseHandle(workers[i].process);
    }
    CloseHandle(stopEvent);
    stopEvent = NULL;
    SetStatus(SERVICE_STOPPED, NO_ERROR, 0);
}

int RunService(const std::wstring& path)
{
    sharedPath = path;
    SERVICE_TABLE_ENTRYW table[] = {
        { const_cast<wchar_t*>(ServiceName), ServiceMain },
        { NULL, NULL }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        fwprintf(stderr, L"Could not start service dispatcher: %lu\n", GetLastError());
        return 1;
    }
    return 0;
}

int InstallService(const std::wstring& path)
{
    std::wstring executable;
    if (!ExecutablePath(executable)) {
        fwprintf(stderr, L"Could not determine executable path.\n");
        return 1;
    }
    size_t drive = executable.compare(0, 4, L"\\\\?\\") == 0 ? 4 : 0;
    if (executable.size() >= drive + 3 && executable[drive + 1] == L':' &&
        executable[drive + 2] == L'\\') {
        std::wstring root = executable.substr(drive, 3);
        UINT type = GetDriveTypeW(root.c_str());
        if (type == DRIVE_UNKNOWN || type == DRIVE_NO_ROOT_DIR) {
            fwprintf(stderr, L"Could not determine executable drive type.\n");
            return 1;
        }
        if (type == DRIVE_REMOTE) {
            std::wstring mappedPath = executable.substr(drive);
            DWORD size = 0;
            DWORD error = WNetGetUniversalNameW(mappedPath.c_str(), UNIVERSAL_NAME_INFO_LEVEL,
                NULL, &size);
            if (error == ERROR_MORE_DATA && size) {
                std::vector<wchar_t> buffer((static_cast<size_t>(size) + sizeof(wchar_t) - 1) /
                    sizeof(wchar_t));
                error = WNetGetUniversalNameW(mappedPath.c_str(), UNIVERSAL_NAME_INFO_LEVEL,
                    &buffer[0], &size);
                if (error == NO_ERROR)
                    executable = reinterpret_cast<UNIVERSAL_NAME_INFOW*>(&buffer[0])->lpUniversalName;
            }
            if (error != NO_ERROR) {
                fwprintf(stderr, L"Could not resolve executable network path: %lu\n", error);
                return 1;
            }
        }
    }
    std::wstring command = L"\"" + executable + L"\" --service \"" + path + L"\"";
    SC_HANDLE manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CREATE_SERVICE);
    if (!manager) {
        fwprintf(stderr, L"OpenSCManager failed: %lu\n", GetLastError());
        return 1;
    }
    SC_HANDLE service = CreateServiceW(manager, ServiceName, L"Clipboard Synchronization",
        SERVICE_START | DELETE, SERVICE_WIN32_OWN_PROCESS, SERVICE_AUTO_START,
        SERVICE_ERROR_NORMAL, command.c_str(), NULL, NULL, NULL, NULL, NULL);
    if (!service) {
        fwprintf(stderr, L"CreateService failed: %lu\n", GetLastError());
        CloseServiceHandle(manager);
        return 1;
    }
    if (!StartServiceW(service, 0, NULL)) {
        fwprintf(stderr, L"Service installed, but could not be started: %lu\n", GetLastError());
        CloseServiceHandle(service);
        CloseServiceHandle(manager);
        return 1;
    }
    wprintf(L"Service installed and start requested.\n");
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return 0;
}

int UninstallService()
{
    SC_HANDLE manager = OpenSCManagerW(NULL, NULL, SC_MANAGER_CONNECT);
    if (!manager) {
        fwprintf(stderr, L"OpenSCManager failed: %lu\n", GetLastError());
        return 1;
    }
    SC_HANDLE service = OpenServiceW(manager, ServiceName, SERVICE_STOP | DELETE | SERVICE_QUERY_STATUS);
    if (!service) {
        fwprintf(stderr, L"OpenService failed: %lu\n", GetLastError());
        CloseServiceHandle(manager);
        return 1;
    }
    SERVICE_STATUS current;
    ControlService(service, SERVICE_CONTROL_STOP, &current);
    BOOL deleted = DeleteService(service);
    if (!deleted)
        fwprintf(stderr, L"DeleteService failed: %lu\n", GetLastError());
    else
        wprintf(L"Service removed.\n");
    CloseServiceHandle(service);
    CloseServiceHandle(manager);
    return deleted ? 0 : 1;
}
