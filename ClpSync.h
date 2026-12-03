#pragma once

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <string>

static const wchar_t* const ClipboardStopEventName = L"Local\\ClpSyncStop";
static const wchar_t* const ClipboardWorkerMutexName = L"Local\\ClpSyncWorker";
static const wchar_t* const ClipboardInstallMutexName = L"Local\\ClpSyncInstall";

int RunClipboardWorker(const std::wstring& path, const wchar_t* readyEventName = NULL,
    bool autorunStartup = false);
bool IsAutorunRegistered(const std::wstring& path);
int InstallAutorun(const std::wstring& path);
int UninstallAutorun();
