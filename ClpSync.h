#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

void InitDebug(bool enabled, const std::wstring& logPath);
void DebugLog(const char* format, ...);
int RunClipboardWorker(const std::wstring& path);
int RunService(const std::wstring& path, const std::wstring& logPath);
int InstallService(const std::wstring& path, const std::wstring& logPath);
int UninstallService();
