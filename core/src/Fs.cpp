#include "ddc/Fs.h"

#include <windows.h>
#include <shlobj.h>

#include "ddc/Text.h"

namespace ddc {

namespace {

uint64_t FtToU64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
}

bool HasWildcard(const std::wstring& s) { return s.find_first_of(L"*?") != std::wstring::npos; }

bool IsDots(const wchar_t* n) { return n[0] == L'.' && (n[1] == 0 || (n[1] == L'.' && n[2] == 0)); }

// Attributes of a single path through FindFirstFile: works for locked files like pagefile.sys.
bool StatPath(const std::wstring& path, WIN32_FIND_DATAW& fd) {
    if (path.size() <= 3) {  // "C:\" has no directory entry of its own
        DWORD a = GetFileAttributesW(path.c_str());
        if (a == INVALID_FILE_ATTRIBUTES) return false;
        ZeroMemory(&fd, sizeof(fd));
        fd.dwFileAttributes = a;
        return true;
    }
    HANDLE h = FindFirstFileExW(LongPath(path).c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr, 0);
    if (h == INVALID_HANDLE_VALUE) return false;
    FindClose(h);
    return true;
}

}  // namespace

int64_t FileTimeToUnix(uint64_t ft) {
    if (ft < 116444736000000000ull) return 0;
    return static_cast<int64_t>((ft - 116444736000000000ull) / 10000000ull);
}

std::wstring LongPath(const std::wstring& path) {
    if (path.rfind(L"\\\\", 0) == 0) return path;
    if (path.size() >= 2 && path[1] == L':') {
        std::wstring p = path;
        for (auto& c : p)
            if (c == L'/') c = L'\\';
        return L"\\\\?\\" + p;
    }
    return path;
}

bool ListDir(const std::wstring& dir, const std::function<void(const DirEntry&)>& cb) {
    WIN32_FIND_DATAW fd;
    std::wstring pattern = LongPath(dir);
    if (!pattern.empty() && pattern.back() != L'\\') pattern += L'\\';
    pattern += L'*';
    HANDLE h = FindFirstFileExW(pattern.c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch, nullptr,
                                FIND_FIRST_EX_LARGE_FETCH);
    if (h == INVALID_HANDLE_VALUE) return false;
    do {
        if (IsDots(fd.cFileName)) continue;
        DirEntry e;
        e.name = fd.cFileName;
        e.isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        e.isReparse = (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0;
        e.size = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        e.lastWrite = FileTimeToUnix(FtToU64(fd.ftLastWriteTime));
        cb(e);
    } while (FindNextFileW(h, &fd));
    FindClose(h);
    return true;
}

TreeSize MeasurePath(const std::wstring& path, const std::vector<std::wstring>& excludeLower,
                     const std::atomic<bool>* cancel) {
    TreeSize r;
    WIN32_FIND_DATAW fd;
    if (!StatPath(path, fd)) return r;
    r.exists = true;
    if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) return r;
    if (!(fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) {
        r.bytes = (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
        r.files = 1;
        r.lastWrite = FileTimeToUnix(FtToU64(fd.ftLastWriteTime));
        return r;
    }

    struct Item {
        std::wstring dir;
        bool top;
    };
    std::vector<Item> stack{{path, true}};
    uint64_t counter = 0;
    while (!stack.empty()) {
        if (cancel && (++counter & 63) == 0 && cancel->load()) break;
        Item it = std::move(stack.back());
        stack.pop_back();
        bool ok = ListDir(it.dir, [&](const DirEntry& e) {
            if (e.isReparse) return;
            if (e.isDir) {
                if (it.top && !excludeLower.empty()) {
                    std::wstring lower = ToLower(e.name);
                    for (const auto& x : excludeLower)
                        if (lower == x) return;
                }
                stack.push_back({it.dir + L"\\" + e.name, false});
            } else {
                r.bytes += e.size;
                ++r.files;
                if (e.lastWrite > r.lastWrite) r.lastWrite = e.lastWrite;
            }
        });
        if (!ok && GetLastError() == ERROR_ACCESS_DENIED) r.accessDenied = true;
    }
    return r;
}

std::vector<std::wstring> ExpandPattern(const std::wstring& pattern, Rule::Kind kind) {
    std::wstring p = pattern;
    for (auto& c : p)
        if (c == L'/') c = L'\\';
    auto segs = Split(p, L'\\');
    std::vector<std::wstring> current;
    if (segs.empty() || segs[0].size() != 2 || segs[0][1] != L':') return {};
    current.push_back(segs[0]);

    for (size_t i = 1; i < segs.size(); ++i) {
        const std::wstring& seg = segs[i];
        if (seg.empty()) continue;
        bool last = i + 1 == segs.size();
        std::vector<std::wstring> next;
        if (!HasWildcard(seg)) {
            for (auto& c : current) next.push_back(c + L"\\" + seg);
        } else {
            for (auto& c : current) {
                ListDir(c + L"\\", [&](const DirEntry& e) {
                    if (e.isReparse) return;
                    if (!last && !e.isDir) return;
                    if (WildcardMatch(seg, e.name)) next.push_back(c + L"\\" + e.name);
                });
            }
        }
        current.swap(next);
        if (current.empty()) break;
    }

    std::vector<std::wstring> result;
    for (auto& c : current) {
        WIN32_FIND_DATAW fd;
        if (!StatPath(c, fd)) continue;
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) continue;
        bool isDir = (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0;
        if (kind == Rule::Kind::Dir && !isDir) continue;
        if (kind == Rule::Kind::File && isDir) continue;
        result.push_back(c);
    }
    return result;
}

bool PathExists(const std::wstring& path) {
    WIN32_FIND_DATAW fd;
    return StatPath(path, fd);
}

bool IsDirectory(const std::wstring& path) {
    WIN32_FIND_DATAW fd;
    return StatPath(path, fd) && (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

int64_t LastWriteTime(const std::wstring& path) {
    WIN32_FIND_DATAW fd;
    if (!StatPath(path, fd)) return 0;
    return FileTimeToUnix(FtToU64(fd.ftLastWriteTime));
}

bool ReadFileText(const std::wstring& path, std::string& out, size_t maxBytes) {
    out.clear();
    HANDLE h = CreateFileW(LongPath(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                           nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(h, &size) || static_cast<uint64_t>(size.QuadPart) > maxBytes) {
        CloseHandle(h);
        return false;
    }
    std::string buf(static_cast<size_t>(size.QuadPart), '\0');
    DWORD read = 0;
    BOOL ok = buf.empty() ? TRUE : ReadFile(h, buf.data(), static_cast<DWORD>(buf.size()), &read, nullptr);
    CloseHandle(h);
    if (!ok) return false;
    buf.resize(read);

    if (buf.size() >= 2 && static_cast<unsigned char>(buf[0]) == 0xFF && static_cast<unsigned char>(buf[1]) == 0xFE) {
        std::wstring w(reinterpret_cast<const wchar_t*>(buf.data() + 2), (buf.size() - 2) / 2);
        out = WideToUtf8(w);
    } else if (buf.size() >= 3 && static_cast<unsigned char>(buf[0]) == 0xEF &&
               static_cast<unsigned char>(buf[1]) == 0xBB && static_cast<unsigned char>(buf[2]) == 0xBF) {
        out = buf.substr(3);
    } else {
        out = std::move(buf);
    }
    return true;
}

bool WriteFileText(const std::wstring& path, const std::string& utf8) {
    std::wstring tmp = path + L".tmp";
    HANDLE h = CreateFileW(LongPath(tmp).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    BOOL ok = utf8.empty() ? TRUE : WriteFile(h, utf8.data(), static_cast<DWORD>(utf8.size()), &written, nullptr);
    CloseHandle(h);
    if (!ok || written != utf8.size()) {
        DeleteFileW(LongPath(tmp).c_str());
        return false;
    }
    return MoveFileExW(LongPath(tmp).c_str(), LongPath(path).c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

bool EnsureDir(const std::wstring& dir) {
    int rc = SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
    return rc == ERROR_SUCCESS || rc == ERROR_ALREADY_EXISTS || rc == ERROR_FILE_EXISTS;
}

std::wstring ExeDir() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        DWORD n = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (n < buf.size()) {
            buf.resize(n);
            break;
        }
        buf.resize(buf.size() * 2);
    }
    size_t pos = buf.find_last_of(L'\\');
    return pos == std::wstring::npos ? buf : buf.substr(0, pos);
}

std::wstring AppDataDir() { return ExpandEnv(L"%LOCALAPPDATA%\\DevDiskCleaner"); }

std::vector<DiskInfo> GetDisks() {
    std::vector<DiskInfo> disks;
    DWORD mask = GetLogicalDrives();
    for (int i = 0; i < 26; ++i) {
        if (!(mask & (1u << i))) continue;
        std::wstring root = std::wstring(1, static_cast<wchar_t>(L'A' + i)) + L":\\";
        UINT type = GetDriveTypeW(root.c_str());
        if (type != DRIVE_FIXED && type != DRIVE_REMOVABLE) continue;
        ULARGE_INTEGER freeToCaller{}, total{}, freeTotal{};
        if (!GetDiskFreeSpaceExW(root.c_str(), &freeToCaller, &total, &freeTotal)) continue;
        disks.push_back({root, total.QuadPart, freeTotal.QuadPart});
    }
    return disks;
}

}  // namespace ddc
