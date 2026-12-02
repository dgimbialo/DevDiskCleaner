// File system helpers. Everything here only reads, except WriteFileText / EnsureDir
// (used for the app's own settings and scan results under %LOCALAPPDATA%).
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ddc/Model.h"

namespace ddc {

struct TreeSize {
    uint64_t bytes = 0;
    uint64_t files = 0;
    int64_t lastWrite = 0;
    bool exists = false;
    bool accessDenied = false;
};

// Size of a file or a whole folder tree. Does not follow junctions / symlinks.
// excludeLower: names of direct children to leave out.
TreeSize MeasurePath(const std::wstring& path, const std::vector<std::wstring>& excludeLower,
                     const std::atomic<bool>* cancel);

// Expands wildcards in any path segment ("C:\Users\me\.jxbrowser-*"). Env vars must be
// expanded already. Returns existing paths only, never reparse points.
std::vector<std::wstring> ExpandPattern(const std::wstring& pattern, Rule::Kind kind);

struct DirEntry {
    std::wstring name;
    bool isDir = false;
    bool isReparse = false;
    uint64_t size = 0;
    int64_t lastWrite = 0;
};
// Lists a folder (no recursion). Returns false when it cannot be opened.
bool ListDir(const std::wstring& dir, const std::function<void(const DirEntry&)>& cb);

bool PathExists(const std::wstring& path);
bool IsDirectory(const std::wstring& path);
int64_t LastWriteTime(const std::wstring& path);

// Reads a text file as UTF-8 (UTF-8 BOM stripped, UTF-16 converted). Fails over maxBytes.
bool ReadFileText(const std::wstring& path, std::string& out, size_t maxBytes = 16u << 20);
bool WriteFileText(const std::wstring& path, const std::string& utf8);
bool EnsureDir(const std::wstring& dir);

std::wstring LongPath(const std::wstring& path);
int64_t FileTimeToUnix(uint64_t fileTime);
std::wstring ExeDir();
std::wstring AppDataDir();  // %LOCALAPPDATA%\DevDiskCleaner
std::vector<DiskInfo> GetDisks();

}  // namespace ddc
