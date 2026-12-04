// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "AreaMap.h"
#include <windows.h>
#include <shlobj.h>
#include <cstdio>
#include <optional>

struct Storage {
    std::wstring path, logPath;
    bool locate() {
        wchar_t docs[MAX_PATH];
        if (FAILED(SHGetFolderPathW(nullptr, CSIDL_PERSONAL, nullptr, SHGFP_TYPE_CURRENT, docs))) return false;
        const std::wstring root = std::wstring(docs) + L"\\My Games\\FalloutNV\\";
        path = root + L"TTWVR-RT-Areas.tsv";
        logPath = root + L"TTWVRRTAreaMap.log";
        return true;
    }
    void log(const char* line) const {
        if (FILE* f = _wfopen(logPath.c_str(), L"ab")) {
            SYSTEMTIME t; GetLocalTime(&t);
            std::fprintf(f, "%04u-%02u-%02u %02u:%02u:%02u %s\r\n", t.wYear,t.wMonth,t.wDay,t.wHour,t.wMinute,t.wSecond,line);
            std::fclose(f);
        }
    }
    bool read(Map& out) const {
        HANDLE f = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (f == INVALID_HANDLE_VALUE) {
            if (GetLastError() != ERROR_FILE_NOT_FOUND) return false;
            out.clear();
            return true;
        }
        LARGE_INTEGER size{};
        bool ok = GetFileSizeEx(f, &size) && size.QuadPart >= 0 && size.QuadPart <= 8 * 1024 * 1024;
        std::string bytes;
        if (ok) {
            bytes.resize(static_cast<size_t>(size.QuadPart));
            DWORD n = 0;
            ok = ReadFile(f, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) && n == bytes.size();
        }
        CloseHandle(f);
        return ok && decode(bytes, out);
    }
    bool save(const Area& area, std::optional<bool> enabled, Map& inMemory, int gain = 0) const {
        HANDLE mutex = CreateMutexW(nullptr, FALSE, L"Local\\TTWVRRTAreaMapWrite");
        if (!mutex) return false;
        DWORD wait = WaitForSingleObject(mutex, 100);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_ABANDONED) { CloseHandle(mutex); return false; }
        Map entries;
        bool ok = read(entries);
        const auto existing = entries.find(area.id);
        // A metadata-only upgrade retains the most recent explicit choice on disk.
        if (gain && (gain < 5 || gain > 150 || gain % 5 || existing == entries.end() || !existing->second.enabled)) ok = false;
        if (ok && (gain || enabled || (existing != entries.end() && existing->second.area.group.empty() && !area.group.empty()))) {
            bool value = enabled ? *enabled : existing->second.enabled;
            const int percent = gain ? gain : (existing != entries.end() ? existing->second.gain : 0);
            entries[area.id] = {area, value, percent};
            const std::string bytes = encode(entries);
            const auto temp = path + L".tmp";
            HANDLE f = CreateFileW(temp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            ok = f != INVALID_HANDLE_VALUE;
            if (ok) {
                DWORD n = 0;
                ok = WriteFile(f, bytes.data(), static_cast<DWORD>(bytes.size()), &n, nullptr) &&
                     n == bytes.size() && FlushFileBuffers(f);
                if (!CloseHandle(f)) ok = false;
                if (ok) ok = MoveFileExW(temp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH);
                if (!ok) DeleteFileW(temp.c_str());
            }
        }
        if (ok) inMemory.swap(entries);
        ReleaseMutex(mutex); CloseHandle(mutex);
        return ok;
    }
};
