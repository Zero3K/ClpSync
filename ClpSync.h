#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

int RunClipboardWorker(const std::wstring& path);
int InstallAutorun(const std::wstring& path);
int UninstallAutorun();
