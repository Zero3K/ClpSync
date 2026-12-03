#include "ClpSync.h"
#include <stdio.h>

static bool IsAbsolutePath(const wchar_t* path)
{
    return (path[0] && path[1] == L':' && path[2] == L'\\') ||
        (path[0] == L'\\' && path[1] == L'\\');
}

int wmain(int argc, wchar_t** argv)
{
    if (argc == 3 && IsAbsolutePath(argv[2])) {
        if (wcscmp(argv[1], L"--install") == 0)
            return InstallAutorun(argv[2]);
        if (wcscmp(argv[1], L"--run") == 0)
            return RunClipboardWorker(argv[2]);
    }
    if (argc == 2 && wcscmp(argv[1], L"--uninstall") == 0)
        return UninstallAutorun();
    if (argc == 5 && IsAbsolutePath(argv[2]) &&
        wcscmp(argv[1], L"--run") == 0 && wcscmp(argv[3], L"--no-window") == 0 &&
        wcscmp(argv[4], L"--autorun") == 0) {
        FreeConsole();
        return RunClipboardWorker(argv[2], NULL, true);
    }
    if ((argc == 4 || argc == 6) && IsAbsolutePath(argv[2]) &&
        wcscmp(argv[1], L"--run") == 0 && wcscmp(argv[3], L"--no-window") == 0 &&
        (argc == 4 || wcscmp(argv[4], L"--ready") == 0)) {
        FreeConsole();
        return RunClipboardWorker(argv[2], argc == 6 ? argv[5] : NULL, false);
    }

    fwprintf(stderr, L"Usage: ClpSync --install <absolute .clp path>\n"
        L"       ClpSync --uninstall\n"
        L"       ClpSync --run <absolute .clp path> [--no-window]\n");
    return 1;
}
