#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

int RunClipboardWorker(const std::wstring& path);
int RunService(const std::wstring& path);
int InstallService(const std::wstring& path);
int UninstallService();
