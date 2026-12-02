#include "ddc/Cleaner.h"

#include <windows.h>
#include <shellapi.h>

#include <algorithm>

#include "ddc/Fs.h"
#include "ddc/Text.h"

namespace ddc {

namespace {

constexpr size_t kMaxErrors = 5;

std::wstring ErrorText(DWORD code) {
    switch (code) {
    case ERROR_SHARING_VIOLATION:
    case ERROR_LOCK_VIOLATION: return L"файл зайнятий іншою програмою";
    case ERROR_ACCESS_DENIED: return L"немає доступу";
    case ERROR_DIR_NOT_EMPTY: return L"у папці лишилися зайняті файли";
    default: break;
    }
    wchar_t* buf = nullptr;
    FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, nullptr,
                   code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring s = buf ? Trim(buf) : L"помилка " + std::to_wstring(code);
    if (buf) LocalFree(buf);
    return s;
}

std::wstring EnvPath(const wchar_t* pattern) {
    std::wstring s = ExpandEnv(pattern);
    return s.find(L'%') == std::wstring::npos ? NormalizePath(s) : std::wstring();
}

uint64_t SizeOf(const WIN32_FIND_DATAW& fd) {
    return (static_cast<uint64_t>(fd.nFileSizeHigh) << 32) | fd.nFileSizeLow;
}

// Deletes files and folders for one item, counting what was freed and what failed.
class Deleter {
public:
    Deleter(CleanItemResult& result, const std::atomic<bool>& cancel,
            const std::function<void(const std::wstring&)>& tick, int minAgeHours)
        : r_(result), cancel_(cancel), tick_(tick) {
        if (minAgeHours > 0) {
            FILETIME now;
            GetSystemTimeAsFileTime(&now);
            uint64_t t = (static_cast<uint64_t>(now.dwHighDateTime) << 32) | now.dwLowDateTime;
            cutoff_ = t - static_cast<uint64_t>(minAgeHours) * 3600ull * 10000000ull;
        }
    }

    uint64_t keptNew() const { return keptNew_; }

    // keepTop: a folder is emptied but stays. exclude: lowercase names of top-level children that stay.
    void Remove(const std::wstring& path, bool keepTop, const std::vector<std::wstring>& exclude) {
        WIN32_FILE_ATTRIBUTE_DATA d{};
        if (!GetFileAttributesExW(LongPath(path).c_str(), GetFileExInfoStandard, &d)) {
            DWORD e = GetLastError();
            if (e != ERROR_FILE_NOT_FOUND && e != ERROR_PATH_NOT_FOUND) Fail(path, e);
            return;
        }
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
            if (d.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) {
                // A junction / symlink: remove the link only, never what it points to.
                if (!keepTop && !RemoveDirectoryW(LongPath(path).c_str())) Fail(path, GetLastError());
                return;
            }
            RemoveDir(path, keepTop, d.dwFileAttributes, &exclude);
            return;
        }
        uint64_t size = (static_cast<uint64_t>(d.nFileSizeHigh) << 32) | d.nFileSizeLow;
        RemoveFile(path, size, d.dwFileAttributes, Ticks(d.ftLastWriteTime));
    }

private:
    void RemoveDir(const std::wstring& dir, bool keepSelf, DWORD attrs, const std::vector<std::wstring>* exclude) {
        struct Child {
            std::wstring name;
            DWORD attrs;
            uint64_t size;
            uint64_t lastWrite;
        };
        std::vector<Child> children;
        WIN32_FIND_DATAW fd;
        HANDLE h = FindFirstFileExW(LongPath(dir + L"\\*").c_str(), FindExInfoBasic, &fd, FindExSearchNameMatch,
                                    nullptr, FIND_FIRST_EX_LARGE_FETCH);
        if (h == INVALID_HANDLE_VALUE) {
            Fail(dir, GetLastError());
            return;
        }
        do {
            if (wcscmp(fd.cFileName, L".") == 0 || wcscmp(fd.cFileName, L"..") == 0) continue;
            children.push_back({fd.cFileName, fd.dwFileAttributes, SizeOf(fd), Ticks(fd.ftLastWriteTime)});
        } while (FindNextFileW(h, &fd));
        FindClose(h);

        for (const auto& c : children) {
            if (cancel_.load()) return;
            if (exclude && std::find(exclude->begin(), exclude->end(), ToLower(c.name)) != exclude->end()) continue;
            std::wstring full = dir + L"\\" + c.name;
            if (c.attrs & FILE_ATTRIBUTE_DIRECTORY) {
                if (c.attrs & FILE_ATTRIBUTE_REPARSE_POINT) {
                    if (!RemoveDirectoryW(LongPath(full).c_str())) Fail(full, GetLastError());
                } else {
                    RemoveDir(full, false, c.attrs, nullptr);
                }
            } else {
                RemoveFile(full, c.size, c.attrs, c.lastWrite);
            }
        }
        if (keepSelf || cancel_.load()) return;
        std::wstring lp = LongPath(dir);
        if (attrs & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(lp.c_str(), attrs & ~FILE_ATTRIBUTE_READONLY);
        if (!RemoveDirectoryW(lp.c_str())) {
            DWORD e = GetLastError();
            // Not empty: something inside was in use (already counted) or deliberately kept.
            if (e != ERROR_DIR_NOT_EMPTY) Fail(dir, e);
        }
    }

    static uint64_t Ticks(const FILETIME& ft) {
        return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | ft.dwLowDateTime;
    }

    void RemoveFile(const std::wstring& path, uint64_t size, DWORD attrs, uint64_t lastWrite) {
        if (cutoff_ && lastWrite > cutoff_) {  // fresh: a running program may still need it
            ++keptNew_;
            return;
        }
        std::wstring lp = LongPath(path);
        if (attrs & FILE_ATTRIBUTE_READONLY) SetFileAttributesW(lp.c_str(), FILE_ATTRIBUTE_NORMAL);
        if (DeleteFileW(lp.c_str())) {
            r_.freedBytes += size;
            ++r_.deletedFiles;
            if (r_.deletedFiles % 128 == 0 && tick_) tick_(path);
        } else {
            Fail(path, GetLastError());
        }
    }

    void Fail(const std::wstring& path, DWORD code) {
        ++r_.failedFiles;
        if (r_.errors.size() < kMaxErrors) r_.errors.push_back(path + L": " + ErrorText(code));
    }

    CleanItemResult& r_;
    const std::atomic<bool>& cancel_;
    const std::function<void(const std::wstring&)>& tick_;
    uint64_t cutoff_ = 0;
    uint64_t keptNew_ = 0;
};

// Moves paths to the Recycle Bin. Paths must be plain ("C:\..."), not "\\?\".
void ToRecycleBin(const std::vector<std::wstring>& paths, CleanItemResult& r) {
    if (paths.empty()) return;
    std::wstring list;
    for (const auto& p : paths) {
        list += p;
        list.push_back(L'\0');
    }
    list.push_back(L'\0');
    SHFILEOPSTRUCTW op{};
    op.wFunc = FO_DELETE;
    op.pFrom = list.c_str();
    op.fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_SILENT | FOF_NOERRORUI | FOF_NOCONFIRMMKDIR;
    int rc = SHFileOperationW(&op);
    if (rc != 0 || op.fAnyOperationsAborted) {
        ++r.failedFiles;
        r.errors.push_back(L"Кошик: частину не перенесено (код " + std::to_wstring(rc) + L"), можливо файли зайняті");
    }
}

void EmptyRecycleBin(const std::wstring& path, CleanItemResult& r) {
    std::wstring drive = path.size() >= 3 ? path.substr(0, 3) : L"C:\\";
    SHQUERYRBINFO qi{};
    qi.cbSize = sizeof(qi);
    SHQueryRecycleBinW(drive.c_str(), &qi);
    HRESULT hr = SHEmptyRecycleBinW(nullptr, drive.c_str(), SHERB_NOCONFIRMATION | SHERB_NOPROGRESSUI | SHERB_NOSOUND);
    if (SUCCEEDED(hr) || qi.i64NumItems == 0) {
        r.freedBytes = static_cast<uint64_t>(qi.i64Size);
        r.deletedFiles = static_cast<uint64_t>(qi.i64NumItems);
        r.done = true;
    } else {
        r.note = L"Кошик не очищено (код " + std::to_wstring(static_cast<long>(hr)) + L")";
    }
}

void HibernateOff(const CleanItem& item, CleanItemResult& r) {
    wchar_t cmd[] = L"powercfg.exe /hibernate off";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    if (!CreateProcessW(nullptr, cmd, nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        r.note = L"не вдалося запустити powercfg: " + ErrorText(GetLastError());
        return;
    }
    WaitForSingleObject(pi.hProcess, 60000);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    if (code != 0) {
        r.note = L"powercfg завершився з кодом " + std::to_wstring(code);
        return;
    }
    r.done = true;
    bool gone = item.paths.empty() || !PathExists(item.paths[0]);
    r.freedBytes = gone ? item.expectedBytes : 0;
    r.note = L"гібернацію і швидкий запуск вимкнено (увімкнути знову: powercfg /h on)";
}

std::wstring Stamp(const wchar_t* prefix) {
    SYSTEMTIME st;
    GetLocalTime(&st);
    wchar_t buf[64];
    swprintf_s(buf, L"%s%04u%02u%02u-%02u%02u%02u", prefix, st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
               st.wSecond);
    return buf;
}

std::string U(const std::wstring& s) { return WideToUtf8(s); }
std::wstring W(const json::Value& v) { return Utf8ToWide(v.asString()); }

}  // namespace

bool IsElevated() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token)) return false;
    TOKEN_ELEVATION e{};
    DWORD size = 0;
    bool elevated = GetTokenInformation(token, TokenElevation, &e, sizeof(e), &size) && e.TokenIsElevated;
    CloseHandle(token);
    return elevated;
}

std::wstring WhyProtected(const std::wstring& path, const std::vector<std::wstring>& protectedRoots) {
    if (path.size() < 4 || path[1] != L':' || path[2] != L'\\') return L"неповний шлях";
    std::wstring n = NormalizePath(path);
    if (n.size() <= 3) return L"це цілий диск";
    static const wchar_t* const kExact[] = {
        L"%SystemRoot%",          L"%SystemRoot%\\System32",   L"%SystemRoot%\\SysWOW64", L"%ProgramFiles%",
        L"%ProgramFiles(x86)%",   L"%ProgramW6432%",           L"%ProgramData%",          L"%SystemDrive%\\Users",
        L"%USERPROFILE%",         L"%USERPROFILE%\\AppData",   L"%APPDATA%",              L"%LOCALAPPDATA%",
        L"%USERPROFILE%\\Documents", L"%USERPROFILE%\\Desktop", L"%USERPROFILE%\\Downloads", L"%PUBLIC%"};
    for (auto p : kExact)
        if (n == EnvPath(p)) return L"системна або особиста папка";

    // Inside Windows only its temp folder, update caches and crash dumps.
    std::wstring win = EnvPath(L"%SystemRoot%");
    if (!win.empty() && PathIsUnder(n, win)) {
        static const wchar_t* const kAllowed[] = {
            L"\\temp", L"\\softwaredistribution\\download", L"\\minidump", L"\\memory.dmp",
            L"\\serviceprofiles\\networkservice\\appdata\\local\\microsoft\\windows\\deliveryoptimization\\cache"};
        bool ok = false;
        for (auto a : kAllowed)
            if (PathIsUnder(n, win + a)) ok = true;
        if (!ok) return L"системна папка Windows";
    }
    // The Visual Studio Installer package cache also holds the packages of extensions installed as VS
    // components; Microsoft's catalog does not have them, and without them VS can be neither updated nor
    // modified. Only the installer itself may thin this folder out.
    std::wstring vsCache = EnvPath(L"%ProgramData%\\Microsoft\\VisualStudio\\Packages");
    if (!vsCache.empty() && (PathIsUnder(n, vsCache) || PathIsUnder(vsCache, n)))
        return L"кеш інсталятора Visual Studio (лише через Visual Studio Installer)";
    for (const auto& root : protectedRoots) {
        std::wstring r = NormalizePath(root);
        if (!r.empty() && (PathIsUnder(n, r) || PathIsUnder(r, n))) return L"тут лежать проєкти (" + root + L")";
    }
    for (const auto& own : {AppDataDir(), ExeDir()}) {
        std::wstring o = NormalizePath(own);
        if (!o.empty() && (PathIsUnder(n, o) || PathIsUnder(o, n))) return L"папка самої програми";
    }
    return L"";
}

CleanResult RunClean(const CleanPlan& plan, const std::atomic<bool>& cancel, const CleanProgressFn& progress) {
    CleanResult out;
    bool elevated = IsElevated();
    std::wstring log = L"DevDiskCleaner: очищення " + Stamp(L"") + L", адміністратор: " + (elevated ? L"так" : L"ні") +
                       L", через Кошик: " + (plan.toRecycleBin ? L"так" : L"ні") + L"\r\n\r\n";

    for (size_t i = 0; i < plan.items.size(); ++i) {
        const CleanItem& item = plan.items[i];
        CleanItemResult r;
        r.id = item.id;
        r.name = item.name;
        r.action = item.action;
        CleanProgress p{i, plan.items.size(), 0, 0, item.name};
        if (progress) progress(p);

        auto tick = std::function<void(const std::wstring&)>([&](const std::wstring& current) {
            if (!progress) return;
            CleanProgress q{i, plan.items.size(), r.deletedFiles, out.freedBytes + r.freedBytes, current};
            progress(q);
        });

        std::wstring refused;
        for (const auto& path : item.paths) {
            std::wstring why = WhyProtected(path, plan.protectedRoots);
            if (!why.empty()) refused += (refused.empty() ? L"" : L"; ") + path + L": " + why;
        }

        if (cancel.load()) {
            out.cancelled = true;
            r.note = L"скасовано";
        } else if (item.risk == Risk::Forbidden) {
            r.note = L"заборонено: програма такого не видаляє";
        } else if (!ActionRemovesFiles(item.action)) {
            r.note = std::wstring(L"видаляється не тут: ") + ActionLabel(item.action);
        } else if (!refused.empty()) {
            r.note = L"відмовлено: " + refused;
        } else if (item.admin && !elevated) {
            r.note = L"потрібні права адміністратора";
        } else if (item.action == Action::RecycleBin) {
            if (!item.paths.empty()) EmptyRecycleBin(item.paths[0], r);
        } else if (item.action == Action::HibernateOff) {
            HibernateOff(item, r);
        } else if (plan.toRecycleBin && item.minAgeHours == 0) {
            std::vector<std::wstring> targets;
            for (const auto& path : item.paths) {
                if (!PathExists(path)) continue;
                bool children = item.action == Action::Contents || !item.exclude.empty();
                if (children && IsDirectory(path)) {
                    ListDir(path, [&](const DirEntry& e) {
                        std::wstring lower = ToLower(e.name);
                        if (std::find(item.exclude.begin(), item.exclude.end(), lower) == item.exclude.end())
                            targets.push_back(path + L"\\" + e.name);
                    });
                } else {
                    targets.push_back(path);
                }
            }
            uint64_t moved = 0;
            for (const auto& t : targets) moved += MeasurePath(t, {}, &cancel).bytes;
            ToRecycleBin(targets, r);
            r.done = true;
            r.note = L"перенесено в Кошик " + FormatBytes(moved) + L": місце звільниться, коли очистиш Кошик";
        } else {
            Deleter del(r, cancel, tick, item.minAgeHours);
            for (const auto& path : item.paths) {
                if (cancel.load()) break;
                del.Remove(path, item.action == Action::Contents, item.exclude);
            }
            r.done = true;
            if (del.keptNew())
                r.note = L"лишено " + std::to_wstring(del.keptNew()) + L" свіжих файлів (новіші за " +
                         std::to_wstring(item.minAgeHours) + L" год): ними можуть користуватися запущені програми";
            if (cancel.load()) {
                out.cancelled = true;
                r.note = L"зупинено посередині";
            }
        }
        out.freedBytes += r.freedBytes;

        log += std::wstring(r.done ? L"[виконано] " : L"[пропущено] ") + item.name + L" (" + ActionLabel(item.action) +
               L"): звільнено " + FormatBytes(r.freedBytes) + L", файлів " + std::to_wstring(r.deletedFiles) +
               L", не вдалося " + std::to_wstring(r.failedFiles) + L"\r\n";
        for (const auto& path : item.paths) log += L"    шлях: " + path + L"\r\n";
        if (!r.note.empty()) log += L"    " + r.note + L"\r\n";
        for (const auto& e : r.errors) log += L"    помилка: " + e + L"\r\n";
        out.items.push_back(std::move(r));
    }
    log += L"\r\nЗвільнено всього: " + FormatBytes(out.freedBytes) + (out.cancelled ? L" (зупинено)" : L"") + L"\r\n";

    std::wstring dir = AppDataDir() + L"\\logs";
    if (EnsureDir(dir)) {
        std::wstring file = dir + L"\\" + Stamp(elevated ? L"clean-admin-" : L"clean-") + L".log";
        if (WriteFileText(file, WideToUtf8(log))) out.logFile = file;
    }
    if (progress) progress(CleanProgress{plan.items.size(), plan.items.size(), 0, out.freedBytes, L""});
    return out;
}

bool OpenTool(Action action, const std::wstring& path, std::wstring& what) {
    auto open = [](const std::wstring& file, const wchar_t* params) {
        return reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"open", file.c_str(), params, nullptr, SW_SHOWNORMAL)) > 32;
    };
    auto apps = [&]() {
        what = L"Параметри > Програми > Встановлені програми";
        return open(L"ms-settings:appsfeatures", nullptr);
    };
    switch (action) {
    case Action::VsInstaller: {
        std::wstring exe = ExpandEnv(L"%ProgramFiles(x86)%\\Microsoft Visual Studio\\Installer\\setup.exe");
        if (!PathExists(exe)) return apps();
        what = L"Visual Studio Installer";
        return open(exe, nullptr);
    }
    case Action::QtMaintenance: {
        std::wstring dir = path;
        while (dir.size() > 3) {
            std::wstring exe = dir + L"\\MaintenanceTool.exe";
            if (PathExists(exe)) {
                what = L"Qt Maintenance Tool (" + exe + L")";
                return open(exe, nullptr);
            }
            size_t slash = dir.find_last_of(L'\\');
            if (slash == std::wstring::npos) break;
            dir.resize(slash);
        }
        return apps();
    }
    case Action::AppsSettings: return apps();
    default: {
        what = L"папку " + path;
        if (IsDirectory(path)) return open(path, nullptr);
        std::wstring params = L"/select,\"" + path + L"\"";
        return open(L"explorer.exe", params.c_str());
    }
    }
}

json::Value PlanToJson(const CleanPlan& plan) {
    json::Value root = json::Value::MakeObject();
    root.set("toRecycleBin", plan.toRecycleBin);
    json::Value roots = json::Value::MakeArray();
    for (const auto& r : plan.protectedRoots) roots.push(U(r));
    root.set("protectedRoots", std::move(roots));
    json::Value items = json::Value::MakeArray();
    for (const auto& it : plan.items) {
        json::Value o = json::Value::MakeObject();
        o.set("id", U(it.id));
        o.set("name", U(it.name));
        o.set("action", U(ActionId(it.action)));
        o.set("risk", U(RiskId(it.risk)));
        json::Value paths = json::Value::MakeArray();
        for (const auto& p : it.paths) paths.push(U(p));
        o.set("paths", std::move(paths));
        json::Value ex = json::Value::MakeArray();
        for (const auto& e : it.exclude) ex.push(U(e));
        o.set("exclude", std::move(ex));
        o.set("admin", it.admin);
        o.set("minAgeHours", it.minAgeHours);
        o.set("expectedBytes", it.expectedBytes);
        items.push(std::move(o));
    }
    root.set("items", std::move(items));
    return root;
}

bool PlanFromJson(const json::Value& v, CleanPlan& plan, std::wstring& error) {
    plan = CleanPlan{};
    plan.toRecycleBin = v["toRecycleBin"].asBool(false);
    for (const auto& r : v["protectedRoots"].items()) plan.protectedRoots.push_back(W(r));
    for (const auto& o : v["items"].items()) {
        CleanItem it;
        it.id = W(o["id"]);
        it.name = W(o["name"]);
        if (!ParseAction(W(o["action"]), it.action) || !ParseRisk(W(o["risk"]), it.risk)) {
            error = L"Невідома дія або рівень у плані: " + it.id;
            return false;
        }
        for (const auto& p : o["paths"].items()) it.paths.push_back(W(p));
        for (const auto& e : o["exclude"].items()) it.exclude.push_back(ToLower(W(e)));
        it.admin = o["admin"].asBool(false);
        it.minAgeHours = static_cast<int>(o["minAgeHours"].asNumber(0));
        it.expectedBytes = static_cast<uint64_t>(o["expectedBytes"].asNumber(0));
        plan.items.push_back(std::move(it));
    }
    return true;
}

json::Value ResultToJson(const CleanResult& r) {
    json::Value root = json::Value::MakeObject();
    root.set("freedBytes", r.freedBytes);
    root.set("cancelled", r.cancelled);
    root.set("logFile", U(r.logFile));
    json::Value items = json::Value::MakeArray();
    for (const auto& it : r.items) {
        json::Value o = json::Value::MakeObject();
        o.set("id", U(it.id));
        o.set("name", U(it.name));
        o.set("action", U(ActionId(it.action)));
        o.set("freedBytes", it.freedBytes);
        o.set("deletedFiles", it.deletedFiles);
        o.set("failedFiles", it.failedFiles);
        o.set("done", it.done);
        o.set("note", U(it.note));
        json::Value errors = json::Value::MakeArray();
        for (const auto& e : it.errors) errors.push(U(e));
        o.set("errors", std::move(errors));
        items.push(std::move(o));
    }
    root.set("items", std::move(items));
    return root;
}

CleanResult ResultFromJson(const json::Value& v) {
    CleanResult r;
    r.freedBytes = static_cast<uint64_t>(v["freedBytes"].asNumber(0));
    r.cancelled = v["cancelled"].asBool(false);
    r.logFile = W(v["logFile"]);
    for (const auto& o : v["items"].items()) {
        CleanItemResult it;
        it.id = W(o["id"]);
        it.name = W(o["name"]);
        ParseAction(W(o["action"]), it.action);
        it.freedBytes = static_cast<uint64_t>(o["freedBytes"].asNumber(0));
        it.deletedFiles = static_cast<uint64_t>(o["deletedFiles"].asNumber(0));
        it.failedFiles = static_cast<uint64_t>(o["failedFiles"].asNumber(0));
        it.done = o["done"].asBool(false);
        it.note = W(o["note"]);
        for (const auto& e : o["errors"].items()) it.errors.push_back(W(e));
        r.items.push_back(std::move(it));
    }
    return r;
}

}  // namespace ddc
