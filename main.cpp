#include "ClpSync.h"
#include <stdio.h>

static bool IsAbsolutePath(const wchar_t* path)
{
    return (path[0] && path[1] == L':' && path[2] == L'\\') ||
        (path[0] == L'\\' && path[1] == L'\\');
}

int wmain(int argc, wchar_t** argv)
{
    bool debug = argc >= 4 && wcscmp(argv[3], L"--debug") == 0;
    std::wstring logPath;
    if (debug && argc == 5 && IsAbsolutePath(argv[4]) && argv[4][1] == L':' && !wcschr(argv[4], L'"'))
        logPath = argv[4];
    if (argc >= 3 && argc <= 5 && IsAbsolutePath(argv[2]) && !wcschr(argv[2], L'"') &&
        (argc == 3 || (debug && (argc == 4 || !logPath.empty()))) &&
        (logPath.empty() || _wcsicmp(logPath.c_str(), argv[2]) != 0)) {
        InitDebug(debug, logPath);
        if (wcscmp(argv[1], L"--install") == 0)
            if (!debug || !logPath.empty())
                return InstallService(argv[2], logPath);
        if (wcscmp(argv[1], L"--service") == 0)
            if (!debug || !logPath.empty())
                return RunService(argv[2], logPath);
        if (wcscmp(argv[1], L"--run") == 0)
            return RunClipboardWorker(argv[2]);
    }
    if (argc == 2 && wcscmp(argv[1], L"--uninstall") == 0)
        return UninstallService();

    fwprintf(stderr, L"Usage: ClpSync --install <absolute .clp path> [--debug <absolute log path>]\n"
        L"       ClpSync --uninstall\n"
        L"       ClpSync --run <absolute .clp path> [--debug [absolute log path]]\n");
    return 1;
}
