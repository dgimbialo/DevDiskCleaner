#include "ddc/Discovery.h"

#include <algorithm>
#include <map>

#include "ddc/Fs.h"
#include "ddc/Text.h"

namespace ddc {

namespace {

constexpr int kMaxDepth = 8;

bool EndsWith(const std::wstring& lower, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return lower.size() >= n && lower.compare(lower.size() - n, n, suffix) == 0;
}

// Lower rank = stronger sign of a project. Git alone is the weakest.
struct MarkerScan {
    int rank = 100;
    std::wstring name;
    int64_t newest = 0;
    std::vector<std::wstring> subdirs;

    void Offer(int r, const wchar_t* n) {
        if (r < rank) {
            rank = r;
            name = n;
        }
    }

    void Look(const DirEntry& e) {
        std::wstring lower = ToLower(e.name);
        if (e.isDir) {
            if (lower == L"nbproject") Offer(6, L"MPLAB X");
            else if (lower == L".git") Offer(50, L"Git");
            else if (!e.isReparse) subdirs.push_back(e.name);
            return;
        }
        if (e.lastWrite > newest) newest = e.lastWrite;
        if (lower == L"cmakelists.txt") Offer(1, L"CMake");
        else if (EndsWith(lower, L".sln") || EndsWith(lower, L".slnx")) Offer(2, L"Visual Studio");
        else if (EndsWith(lower, L".vcxproj")) Offer(3, L"Visual Studio");
        else if (EndsWith(lower, L".ioc")) Offer(4, L"STM32CubeMX");
        else if (lower == L"platformio.ini") Offer(5, L"PlatformIO");
        else if (lower == L".cproject") Offer(7, L"STM32CubeIDE / Eclipse");
        else if (EndsWith(lower, L".pro")) Offer(8, L"Qt (qmake)");
        else if (EndsWith(lower, L".csproj")) Offer(9, L".NET");
        else if (lower == L"cargo.toml") Offer(10, L"Rust");
        else if (lower == L"go.mod") Offer(11, L"Go");
        else if (lower == L"pyproject.toml" || lower == L"setup.py") Offer(12, L"Python");
        else if (lower == L"build.gradle" || lower == L"build.gradle.kts" || lower == L"pom.xml") Offer(13, L"Java / Android");
        else if (lower == L"package.json") Offer(14, L"Node.js");
        else if (EndsWith(lower, L".ino")) Offer(15, L"Arduino");
    }
};

MarkerScan ScanDir(const std::wstring& dir) {
    MarkerScan s;
    ListDir(dir, [&](const DirEntry& e) { s.Look(e); });
    return s;
}

std::wstring Join(const std::wstring& dir, const std::wstring& name) {
    return (!dir.empty() && dir.back() == L'\\') ? dir + name : dir + L"\\" + name;
}

// Folders that never hold the user's own projects, or hold thousands of example projects
// (Qt examples, STM32Cube repository, Arduino libraries).
bool SkipFolder(const std::wstring& lower, const std::wstring& parentLower, int depth, const Settings& settings) {
    if (IsNeverProjectFolder(lower)) return true;
    for (const auto& s : settings.skipDirNames)
        if (lower == s) return true;
    // Tool installs at the top of a disk: C:\Qt, C:\ST, C:\Microchip, C:\msys64, C:\Python312...
    if (depth == 0) {
        static const wchar_t* const kTop[] = {L"qt", L"st", L"microchip", L"msys64", L"mingw64", L"cygwin64",
                                              L"android", L"xilinx", L"ti", L"keil_v5", L"espressif"};
        for (auto s : kTop)
            if (lower == s) return true;
        if (lower.rfind(L"python", 0) == 0) return true;
    }
    if (lower == L"libraries" && parentLower == L"arduino") return true;
    return false;
}

}  // namespace

bool IsNeverProjectFolder(const std::wstring& lower) {
    if (lower.empty() || lower[0] == L'.' || lower[0] == L'$') return true;
    static const wchar_t* const kNames[] = {
        L"windows", L"program files", L"program files (x86)", L"programdata", L"system volume information",
        L"recovery", L"perflogs", L"msocache", L"appdata", L"application data", L"windows.old", L"windowsapps",
        L"config.msi", L"intel", L"amd", L"nvidia", L"drivers", L"onedrivetemp", L"vcpkg", L"windows kits",
        L"microsoft visual studio", L"stm32cube", L"stm32cubeide", L"stm32cubeclt", L"build", L"out", L"bin",
        L"debug", L"release", L"cmake-build-debug", L"cmake-build-release", L"__macosx"};
    for (auto n : kNames)
        if (lower == n) return true;
    return lower.rfind(L"third party library for the", 0) == 0;
}

bool IsTooBroadForRoot(const std::wstring& path) {
    std::wstring norm = NormalizePath(path);
    if (norm.size() <= 3) return true;  // a whole disk
    std::wstring profile = NormalizePath(ExpandEnv(L"%USERPROFILE%"));
    std::wstring users = NormalizePath(ExpandEnv(L"%SystemDrive%\\Users"));
    return norm == profile || norm == users || PathIsUnder(profile, norm);
}

std::wstring ProjectMarker(const std::wstring& dir) { return ScanDir(dir).name; }

std::vector<FoundFolder> DiscoverProjects(const std::vector<std::wstring>& starts, const Settings& settings,
                                          const std::atomic<bool>& cancel, const DiscoverProgress& progress) {
    std::vector<std::wstring> rootsNorm;
    for (const auto& r : settings.projectRoots) rootsNorm.push_back(NormalizePath(r.path));

    std::map<std::wstring, FoundFolder> byFolder;  // key: normalized holder folder
    uint64_t visited = 0;
    struct Item {
        std::wstring dir;
        int depth;
    };
    for (const auto& start : starts) {
        std::vector<Item> stack{{start, 0}};
        while (!stack.empty() && !cancel.load()) {
            Item it = std::move(stack.back());
            stack.pop_back();
            ++visited;
            if (progress && visited % 200 == 0) progress(visited, it.dir);

            MarkerScan s = ScanDir(it.dir);
            if (!s.name.empty()) {
                FoundProject p;
                p.path = it.dir;
                p.marker = s.name;
                p.lastActivity = (std::max)(s.newest, LastWriteTime(Join(it.dir, L".git\\logs\\HEAD")));
                // A start folder that is a project itself is its own holder.
                std::wstring holder = it.depth == 0 ? it.dir : it.dir.substr(0, it.dir.find_last_of(L'\\'));
                if (holder.size() == 2 && holder[1] == L':') holder += L'\\';
                FoundFolder& f = byFolder[NormalizePath(holder)];
                if (f.path.empty()) f.path = holder;
                f.lastActivity = (std::max)(f.lastActivity, p.lastActivity);
                f.projects.push_back(std::move(p));
                continue;  // a project's own subfolders are part of it
            }
            if (it.depth >= kMaxDepth) continue;
            std::wstring parentLower = ToLower(LeafName(it.dir));
            for (const auto& name : s.subdirs) {
                std::wstring lower = ToLower(name);
                if (SkipFolder(lower, parentLower, it.depth, settings)) continue;
                stack.push_back({Join(it.dir, name), it.depth + 1});
            }
        }
    }
    if (progress) progress(visited, L"");

    std::vector<FoundFolder> out;
    for (auto& kv : byFolder) {
        FoundFolder f = std::move(kv.second);
        for (size_t i = 0; i < rootsNorm.size(); ++i)
            if (PathIsUnder(kv.first, rootsNorm[i])) f.coveredBy = settings.projectRoots[i].path;
        std::sort(f.projects.begin(), f.projects.end(),
                  [](const FoundProject& a, const FoundProject& b) { return a.lastActivity > b.lastActivity; });
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const FoundFolder& a, const FoundFolder& b) {
        if (a.projects.size() != b.projects.size()) return a.projects.size() > b.projects.size();
        return a.lastActivity > b.lastActivity;
    });
    return out;
}

}  // namespace ddc
