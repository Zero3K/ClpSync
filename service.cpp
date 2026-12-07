#include "ClpSync.h"
#include <wtsapi32.h>
#include <userenv.h>
#include <stdio.h>
#include <vector>

#pragma comment(lib, "advapi32.lib")
#pragma comment(lib, "wtsapi32.lib")
#pragma comment(lib, "userenv.lib")

static const wchar_t* const ServiceName = L"ClpSync";
static std::wstring sharedPath;
static std::wstring debugLogPath;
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
    if (!WTSQueryUserToken(session, &token)) {
        DebugLog("WTSQueryUserToken session=%lu failed error=%lu", session, GetLastError());
        return NULL;
    }

    std::wstring executable;
    HANDLE process = NULL;
    if (ExecutablePath(executable)) {
        DebugLog("Launching worker session=%lu executable=%ls", session, executable.c_str());
        std::wstring workingDirectory;
        size_t separator = executable.find_last_of(L"\\/");
        if (separator != std::wstring::npos)
            workingDirectory.assign(executable, 0, separator);
        std::wstring command = L"\"" + executable + L"\" --run \"" + sharedPath + L"\"";
        if (!debugLogPath.empty())
            command += L" --debug \"" + debugLogPath + L"\"";
        std::vector<wchar_t> buffer(command.begin(), command.end());
        buffer.push_back(L'\0');
        STARTUPINFOW startup = {};
        startup.cb = sizeof(startup);
        startup.lpDesktop = const_cast<wchar_t*>(L"winsta0\\default");
        PROCESS_INFORMATION info = {};
        LPVOID environment = NULL;
        if (CreateEnvironmentBlock(&environment, token, FALSE)) {
            if (CreateProcessAsUserW(token, executable.c_str(), &buffer[0], NULL, NULL, FALSE,
                CREATE_UNICODE_ENVIRONMENT | CREATE_NO_WINDOW, environment,
                workingDirectory.empty() ? NULL : workingDirectory.c_str(), &startup, &info)) {
                CloseHandle(info.hThread);
                process = info.hProcess;
                DebugLog("Started worker session=%lu pid=%lu", session, info.dwProcessId);
            } else {
                DebugLog("CreateProcessAsUserW session=%lu failed error=%lu", session, GetLastError());
            }
            DestroyEnvironmentBlock(environment);
        } else {
            DebugLog("CreateEnvironmentBlock session=%lu failed error=%lu", session, GetLastError());
        }
    } else {
        DebugLog("GetModuleFileNameW failed or path too long error=%lu", GetLastError());
    }
    CloseHandle(token);
    return process;
}

static void WINAPI ServiceMain(DWORD, wchar_t**)
{
    statusHandle = RegisterServiceCtrlHandlerW(ServiceName, ControlHandler);
    if (!statusHandle) {
        DebugLog("RegisterServiceCtrlHandlerW failed error=%lu", GetLastError());
        return;
    }
    SetStatus(SERVICE_START_PENDING, NO_ERROR, 5000);
    stopEvent = CreateEventW(NULL, TRUE, FALSE, NULL);
    if (!stopEvent) {
        DWORD error = GetLastError();
        DebugLog("CreateEventW failed error=%lu", error);
        SetStatus(SERVICE_STOPPED, error, 0);
        return;
    }
    SetStatus(SERVICE_RUNNING, NO_ERROR, 0);
    DebugLog("Service running; checking active sessions");

    std::vector<Worker> workers;
    DWORD lastActiveCount = static_cast<DWORD>(-1);
    do {
        for (size_t i = 0; i < workers.size();) {
            if (WaitForSingleObject(workers[i].process, 0) == WAIT_OBJECT_0) {
                DWORD exitCode = 0;
                GetExitCodeProcess(workers[i].process, &exitCode);
                DebugLog("Worker exited session=%lu exit=%lu", workers[i].session, exitCode);
                CloseHandle(workers[i].process);
                workers.erase(workers.begin() + i);
            } else {
                ++i;
            }
        }

        WTS_SESSION_INFOW* sessions = NULL;
        DWORD count = 0;
        if (WTSEnumerateSessionsW(WTS_CURRENT_SERVER_HANDLE, 0, 1, &sessions, &count)) {
            DWORD activeCount = 0;
            for (DWORD i = 0; i < count; ++i)
                if (sessions[i].State == WTSActive)
                    ++activeCount;
            if (activeCount != lastActiveCount) {
                DebugLog("Active sessions=%lu", activeCount);
                lastActiveCount = activeCount;
            }
            for (size_t i = 0; i < workers.size();) {
                bool active = false;
                for (DWORD j = 0; j < count; ++j)
                    active = active || (sessions[j].SessionId == workers[i].session &&
                        sessions[j].State == WTSActive);
                if (!active) {
                    DebugLog("Stopping worker in inactive session=%lu", workers[i].session);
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
        } else {
            DebugLog("WTSEnumerateSessionsW failed error=%lu", GetLastError());
        }
    } while (WaitForSingleObject(stopEvent, 5000) == WAIT_TIMEOUT);

    for (size_t i = 0; i < workers.size(); ++i) {
        TerminateProcess(workers[i].process, 0);
        CloseHandle(workers[i].process);
    }
    CloseHandle(stopEvent);
    stopEvent = NULL;
    SetStatus(SERVICE_STOPPED, NO_ERROR, 0);
    DebugLog("Service stopped");
}

int RunService(const std::wstring& path, const std::wstring& logPath)
{
    sharedPath = path;
    debugLogPath = logPath;
    DebugLog("Starting service dispatcher");
    SERVICE_TABLE_ENTRYW table[] = {
        { const_cast<wchar_t*>(ServiceName), ServiceMain },
        { NULL, NULL }
    };
    if (!StartServiceCtrlDispatcherW(table)) {
        DWORD error = GetLastError();
        DebugLog("StartServiceCtrlDispatcherW failed error=%lu", error);
        fwprintf(stderr, L"Could not start service dispatcher: %lu\n", error);
        return 1;
    }
    return 0;
}

int InstallService(const std::wstring& path, const std::wstring& logPath)
{
    if (!logPath.empty()) {
        HANDLE log = CreateFileW(logPath.c_str(), FILE_APPEND_DATA | FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE,
            NULL, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
        if (log == INVALID_HANDLE_VALUE) {
            fwprintf(stderr, L"Could not open debug log: %lu\n", GetLastError());
            return 1;
        }
        CloseHandle(log);
    }
    std::wstring executable;
    if (!ExecutablePath(executable)) {
        fwprintf(stderr, L"Could not determine executable path.\n");
        return 1;
    }
    std::wstring command = L"\"" + executable + L"\" --service \"" + path + L"\"";
    if (!logPath.empty())
        command += L" --debug \"" + logPath + L"\"";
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
