#include "ClpSync.h"
#include <vector>
#include <string.h>

static const DWORD MaxFileSize = 16 * 1024 * 1024;
static const WORD NtClpSignature = 0xc351;

struct FileHeader {
    WORD signature;
    WORD count;
};

struct FormatHeader {
    DWORD format;
    DWORD size;
    DWORD offset;
    WCHAR name[79];
};

struct FormatData {
    UINT format;
    std::wstring name;
    std::vector<BYTE> bytes;
};

static bool SupportedFormat(UINT format, std::wstring& name)
{
    if (format == CF_TEXT || format == CF_OEMTEXT || format == CF_UNICODETEXT ||
        format == CF_LOCALE || format == CF_DIB || format == CF_DIBV5)
        return true;
    if (format >= 0xc000) {
        wchar_t buffer[79] = {};
        if (GetClipboardFormatNameW(format, buffer, _countof(buffer))) {
            name = buffer;
            return name == L"HTML Format" || name == L"Rich Text Format";
        }
    }
    return false;
}

enum ClipboardReadResult { ClipboardBusy, ClipboardUnsupported, ClipboardRead };

static ClipboardReadResult ReadClipboard(HWND window, std::vector<BYTE>& file, DWORD& sequence)
{
    if (!OpenClipboard(window)) {
        DebugLog("OpenClipboard for reading failed error=%lu", GetLastError());
        return ClipboardBusy;
    }
    std::vector<FormatData> formats;
    UINT format = 0;
    size_t total = sizeof(FileHeader);
    while ((format = EnumClipboardFormats(format)) != 0) {
        FormatData item;
        item.format = format;
        if (!SupportedFormat(format, item.name))
            continue;
        HANDLE data = GetClipboardData(format);
        SIZE_T size = data ? GlobalSize(data) : 0;
        if (!size || size > MaxFileSize || total + sizeof(FormatHeader) + size > MaxFileSize) {
            DebugLog("Skipping clipboard format=%u size=%lu", format, static_cast<unsigned long>(size));
            continue;
        }
        const BYTE* bytes = static_cast<const BYTE*>(GlobalLock(data));
        if (!bytes) {
            DebugLog("GlobalLock for clipboard format=%u failed error=%lu", format, GetLastError());
            continue;
        }
        item.bytes.assign(bytes, bytes + size);
        GlobalUnlock(data);
        total += sizeof(FormatHeader) + size;
        formats.push_back(item);
    }
    sequence = GetClipboardSequenceNumber();
    CloseClipboard();
    if (formats.empty()) {
        DebugLog("Clipboard has no readable supported formats");
        return ClipboardUnsupported;
    }
    DebugLog("Read clipboard formats=%u bytes=%lu sequence=%lu",
        static_cast<unsigned int>(formats.size()), static_cast<unsigned long>(total), sequence);

    file.assign(total, 0);
    FileHeader header = { NtClpSignature, static_cast<WORD>(formats.size()) };
    memcpy(&file[0], &header, sizeof(header));
    DWORD offset = static_cast<DWORD>(sizeof(header) + formats.size() * sizeof(FormatHeader));
    for (size_t i = 0; i < formats.size(); ++i) {
        FormatHeader entry = {};
        entry.format = formats[i].format;
        entry.size = static_cast<DWORD>(formats[i].bytes.size());
        entry.offset = offset;
        if (!formats[i].name.empty())
            memcpy(entry.name, formats[i].name.c_str(), (formats[i].name.size() + 1) * sizeof(WCHAR));
        memcpy(&file[sizeof(header) + i * sizeof(entry)], &entry, sizeof(entry));
        memcpy(&file[offset], &formats[i].bytes[0], entry.size);
        offset += entry.size;
    }
    return ClipboardRead;
}

static bool DecodeFile(const std::vector<BYTE>& file, std::vector<FormatData>& formats)
{
    if (file.size() < sizeof(FileHeader) || file.size() > MaxFileSize)
        return false;
    FileHeader header;
    memcpy(&header, &file[0], sizeof(header));
    if (header.signature != NtClpSignature || !header.count || header.count > 16 ||
        sizeof(header) + header.count * sizeof(FormatHeader) > file.size())
        return false;
    const size_t dataStart = sizeof(header) + header.count * sizeof(FormatHeader);
    for (WORD i = 0; i < header.count; ++i) {
        FormatHeader entry;
        memcpy(&entry, &file[sizeof(header) + i * sizeof(entry)], sizeof(entry));
        if (!entry.size || entry.offset < dataStart || entry.offset > file.size() ||
            entry.size > file.size() - entry.offset)
            return false;
        FormatData item;
        item.format = entry.format;
        if (entry.format >= 0xc000 && entry.format <= 0xffff) {
            size_t length = 0;
            while (length < _countof(entry.name) && entry.name[length])
                ++length;
            if (length == _countof(entry.name))
                return false;
            item.name.assign(entry.name, length);
            if (item.name != L"HTML Format" && item.name != L"Rich Text Format")
                continue;
            item.format = RegisterClipboardFormatW(item.name.c_str());
            if (!item.format)
                return false;
        } else {
            std::wstring unused;
            if (!SupportedFormat(item.format, unused))
                continue;
        }
        for (size_t j = 0; j < formats.size(); ++j)
            if (formats[j].format == item.format)
                return false;
        item.bytes.assign(file.begin() + entry.offset, file.begin() + entry.offset + entry.size);
        if (item.format == CF_TEXT || item.format == CF_OEMTEXT) {
            if (!memchr(&item.bytes[0], 0, item.bytes.size()))
                return false;
        } else if (item.format == CF_UNICODETEXT) {
            bool terminated = false;
            for (size_t j = 0; j + 1 < item.bytes.size(); j += 2)
                if (!item.bytes[j] && !item.bytes[j + 1]) {
                    terminated = true;
                    break;
                }
            if (!terminated || item.bytes.size() % 2)
                return false;
        }
        formats.push_back(item);
    }
    return !formats.empty();
}

static bool ApplyClipboard(HWND window, const std::vector<BYTE>& file, DWORD expected, DWORD& sequence)
{
    std::vector<FormatData> formats;
    if (!DecodeFile(file, formats)) {
        DebugLog("Clipboard file invalid or contains no supported formats");
        return false;
    }
    std::vector<HGLOBAL> handles(formats.size(), NULL);
    bool ok = true;
    for (size_t i = 0; i < formats.size(); ++i) {
        handles[i] = GlobalAlloc(GMEM_MOVEABLE, formats[i].bytes.size());
        void* data = handles[i] ? GlobalLock(handles[i]) : NULL;
        if (!data) {
            DebugLog("Clipboard memory allocation/lock failed format=%u error=%lu",
                formats[i].format, GetLastError());
            ok = false;
            break;
        }
        memcpy(data, &formats[i].bytes[0], formats[i].bytes.size());
        GlobalUnlock(handles[i]);
    }
    if (ok && OpenClipboard(window)) {
        DWORD current = GetClipboardSequenceNumber();
        ok = current == expected;
        if (!ok)
            DebugLog("Clipboard changed during file read expected=%lu current=%lu", expected, current);
        if (ok && !EmptyClipboard()) {
            DebugLog("EmptyClipboard failed error=%lu", GetLastError());
            ok = false;
        }
        if (ok) {
            for (size_t i = 0; i < formats.size(); ++i) {
                if (SetClipboardData(formats[i].format, handles[i]))
                    handles[i] = NULL;
                else {
                    DebugLog("SetClipboardData failed format=%u error=%lu", formats[i].format, GetLastError());
                    ok = false;
                }
            }
        }
        if (ok) {
            sequence = GetClipboardSequenceNumber();
            DebugLog("Applied clipboard formats=%u sequence=%lu",
                static_cast<unsigned int>(formats.size()), sequence);
        }
        CloseClipboard();
    } else {
        if (ok)
            DebugLog("OpenClipboard for applying failed error=%lu", GetLastError());
        ok = false;
    }
    for (size_t i = 0; i < handles.size(); ++i)
        if (handles[i])
            GlobalFree(handles[i]);
    return ok;
}

static bool ReadFileBytes(const std::wstring& path, std::vector<BYTE>& file, DWORD& error)
{
    HANDLE handle = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, NULL, OPEN_EXISTING, 0, NULL);
    if (handle == INVALID_HANDLE_VALUE) {
        error = GetLastError();
        DebugLog("Open clipboard file failed error=%lu", error);
        return false;
    }
    LARGE_INTEGER size;
    DWORD read = 0;
    bool ok = GetFileSizeEx(handle, &size) != FALSE;
    if (!ok)
        DebugLog("GetFileSizeEx failed error=%lu", GetLastError());
    if (ok && size.QuadPart == 0) {
        DebugLog("Clipboard file is empty; initializing from local clipboard");
        error = ERROR_FILE_NOT_FOUND;
        CloseHandle(handle);
        return false;
    }
    if (ok && size.QuadPart > MaxFileSize) {
        DebugLog("Clipboard file size invalid high=%lu low=%lu",
            static_cast<unsigned long>(size.HighPart), size.LowPart);
        ok = false;
    }
    if (ok) {
        file.resize(static_cast<size_t>(size.QuadPart));
        if (!ReadFile(handle, &file[0], static_cast<DWORD>(file.size()), &read, NULL)) {
            DebugLog("ReadFile failed error=%lu", GetLastError());
            ok = false;
        } else if (read != file.size()) {
            DebugLog("Clipboard file read was incomplete");
            ok = false;
        }
    }
    CloseHandle(handle);
    error = ok ? ERROR_SUCCESS : ERROR_INVALID_DATA;
    return ok;
}

static bool WriteFileBytes(const std::wstring& path, const std::vector<BYTE>& file)
{
    wchar_t suffix[80];
    HANDLE handle = INVALID_HANDLE_VALUE;
    std::wstring temporary;
    for (unsigned int attempt = 0; attempt < 10 && handle == INVALID_HANDLE_VALUE; ++attempt) {
        swprintf_s(suffix, _countof(suffix), L".%lu.%lu.%u.tmp",
            GetCurrentProcessId(), GetTickCount(), attempt);
        temporary = path + suffix;
        handle = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, NULL, CREATE_NEW,
            FILE_ATTRIBUTE_TEMPORARY, NULL);
        if (handle == INVALID_HANDLE_VALUE && GetLastError() != ERROR_FILE_EXISTS) {
            DebugLog("Create temporary clipboard file failed error=%lu", GetLastError());
            return false;
        }
    }
    if (handle == INVALID_HANDLE_VALUE) {
        DebugLog("Could not create a unique temporary clipboard file");
        return false;
    }
    DWORD written = 0;
    bool ok = WriteFile(handle, &file[0], static_cast<DWORD>(file.size()), &written, NULL) &&
        written == file.size() && FlushFileBuffers(handle);
    if (!ok)
        DebugLog("Write or flush clipboard file failed error=%lu", GetLastError());
    CloseHandle(handle);
    if (ok && !MoveFileExW(temporary.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DWORD moveError = GetLastError();
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            DWORD attributesError = GetLastError();
            DebugLog("MoveFileExW failed error=%lu destination attributes unavailable error=%lu",
                moveError, attributesError);
        } else {
            DebugLog("MoveFileExW failed error=%lu destinationAttributes=%lu destinationReadOnly=%u",
                moveError, attributes,
                static_cast<unsigned int>((attributes & FILE_ATTRIBUTE_READONLY) != 0));
        }
        ok = false;
    }
    if (!ok) {
        DeleteFileW(temporary.c_str());
    }
    return ok;
}

static volatile LONG stopRequested = 0;

static BOOL WINAPI ConsoleControlHandler(DWORD)
{
    InterlockedExchange(&stopRequested, 1);
    return TRUE;
}

int RunClipboardWorker(const std::wstring& path)
{
    DebugLog("Worker starting");
    if (!SetConsoleCtrlHandler(ConsoleControlHandler, TRUE))
        DebugLog("SetConsoleCtrlHandler failed error=%lu", GetLastError());
    HWND window = CreateWindowExW(0, L"STATIC", L"ClpSync", 0, 0, 0, 0, 0,
        NULL, NULL, GetModuleHandleW(NULL), NULL);
    if (!window) {
        DebugLog("CreateWindowExW failed error=%lu", GetLastError());
        return 1;
    }
    std::vector<BYTE> seen;
    DWORD sequence = GetClipboardSequenceNumber();
    bool initialized = false;
    while (!stopRequested) {
        MSG message;
        while (PeekMessageW(&message, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&message);
            DispatchMessageW(&message);
        }
        DWORD current = GetClipboardSequenceNumber();
        if (initialized && current != sequence) {
            std::vector<BYTE> local;
            DWORD captured = sequence;
            ClipboardReadResult result = ReadClipboard(window, local, captured);
            if (result == ClipboardRead) {
                if (WriteFileBytes(path, local)) {
                    DebugLog("Published local clipboard");
                    seen.swap(local);
                    sequence = captured;
                }
            } else if (result == ClipboardUnsupported) {
                sequence = captured;
            }
        } else {
            std::vector<BYTE> remote;
            DWORD error = ERROR_SUCCESS;
            if (ReadFileBytes(path, remote, error)) {
                if (remote != seen && ApplyClipboard(window, remote, current, sequence))
                    seen.swap(remote);
                initialized = true;
            } else if (error == ERROR_FILE_NOT_FOUND) {
                std::vector<BYTE> local;
                DWORD captured = sequence;
                if (ReadClipboard(window, local, captured) == ClipboardRead && WriteFileBytes(path, local)) {
                    DebugLog("Created shared clipboard file from local clipboard");
                    seen.swap(local);
                    sequence = captured;
                    initialized = true;
                }
            }
        }
        for (int i = 0; i < 5 && !stopRequested; ++i)
            Sleep(100);
    }
    DestroyWindow(window);
    DebugLog("Worker stopped");
    return 0;
}
