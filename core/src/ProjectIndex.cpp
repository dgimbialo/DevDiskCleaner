#include "ddc/ProjectIndex.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

#include "ddc/Discovery.h"
#include "ddc/Fs.h"
#include "ddc/Text.h"

namespace ddc {

namespace {

constexpr int kMaxDepth = 14;

const wchar_t* const kSourceExt[] = {L".c",  L".cpp", L".cc", L".cxx", L".h",   L".hpp", L".hxx", L".cs",
                                     L".py", L".js",  L".ts", L".tsx", L".ino", L".ui",  L".qml", L".rc",
                                     L".rs", L".go",  L".java", L".kt"};

bool EndsWithI(const std::wstring& lowerName, const wchar_t* suffix) {
    size_t n = wcslen(suffix);
    return lowerName.size() >= n && lowerName.compare(lowerName.size() - n, n, suffix) == 0;
}

bool IsSourceFile(const std::wstring& lowerName) {
    for (auto ext : kSourceExt)
        if (EndsWithI(lowerName, ext)) return true;
    return false;
}

// Qt VS Tools keeps "QtInstall" names in the registry: name -> install folder.
std::wstring LookupQtVsToolsInstall(const std::wstring& name) {
    static std::mutex mu;
    static std::map<std::wstring, std::wstring> cache;
    std::lock_guard<std::mutex> lock(mu);
    auto it = cache.find(name);
    if (it != cache.end()) return it->second;
    std::wstring result;
    const wchar_t* bases[] = {L"Software\\QtProject\\QtVsTools\\Versions\\", L"Software\\Digia\\Versions\\"};
    for (auto base : bases) {
        std::wstring key = std::wstring(base) + name;
        wchar_t buf[1024];
        DWORD size = sizeof(buf);
        if (RegGetValueW(HKEY_CURRENT_USER, key.c_str(), L"InstallDir", RRF_RT_REG_SZ, nullptr, buf, &size) ==
            ERROR_SUCCESS) {
            result = buf;
            break;
        }
    }
    cache[name] = result;
    return result;
}

class ProjectScanner {
public:
    ProjectScanner(size_t projectIndex, const std::wstring& projectPath, const Settings& settings,
                   const std::vector<std::wstring>& rootsNorm, const std::atomic<bool>& cancel)
        : index_(projectIndex), path_(projectPath), settings_(settings), rootsNorm_(rootsNorm), cancel_(cancel) {}

    void Run() {
        struct Item {
            std::wstring dir;
            int depth;
        };
        std::vector<Item> stack{{path_, 0}};
        while (!stack.empty() && !cancel_.load()) {
            Item it = std::move(stack.back());
            stack.pop_back();
            ListDir(it.dir, [&](const DirEntry& e) {
                if (e.isReparse) return;
                std::wstring lower = ToLower(e.name);
                std::wstring full = it.dir + L"\\" + e.name;
                if (e.isDir) {
                    if (it.depth >= kMaxDepth) return;
                    for (const auto& skip : settings_.skipDirNames)
                        if (lower == skip) return;
                    stack.push_back({full, it.depth + 1});
                    return;
                }
                if (IsSourceFile(lower) && e.lastWrite > lastSource_) lastSource_ = e.lastWrite;
                Dispatch(lower, full, it.dir);
            });
        }
        int64_t git = LastWriteTime(path_ + L"\\.git\\logs\\HEAD");
        lastActivity_ = std::max(lastSource_, git);
    }

    std::vector<Reference> refs;
    int64_t lastActivity() const { return lastActivity_; }

private:
    void Dispatch(const std::wstring& lowerName, const std::wstring& full, const std::wstring& dir) {
        if (lowerName == L"cmakecache.txt") return ParseCMakeCache(full);
        if (lowerName == L"cmakepresets.json" || lowerName == L"cmakeuserpresets.json") return ParseGeneric(full, true);
        if (EndsWithI(lowerName, L".vcxproj") || EndsWithI(lowerName, L".props")) return ParseVcxproj(full);
        if (EndsWithI(lowerName, L".ioc")) return ParseIoc(full);
        if (lowerName == L"platformio.ini") return ParsePlatformIo(full);
        if (lowerName == L"configurations.xml" && ToLower(LeafName(dir)) == L"nbproject") return ParseMplab(full);
        if (EndsWithI(lowerName, L".pro") || EndsWithI(lowerName, L".pri")) return ParseGeneric(full, false);
        if (lowerName == L".cproject") return ParseCProject(full);
        if (lowerName == L"stdafx.h" || lowerName == L"pch.h" || lowerName == L"framework.h") return ParseIncludes(full);
    }

    // STM32CubeIDE (Eclipse CDT) project.
    void ParseCProject(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        if (text.find("com.st.stm32cube") != std::string::npos || text.find("stm32") != std::string::npos)
            AddToken(L"ide:stm32cubeide", L"STM32CubeIDE", L".cproject", file);
        ExtractPaths(text, L"шлях у проєкті", file);
    }

    // Libraries wired in globally (VC++ Directories) show up only as #include in the precompiled header.
    void ParseIncludes(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        size_t pos = 0;
        while ((pos = text.find("#include", pos)) != std::string::npos) {
            pos += 8;
            size_t open = text.find_first_of("\"<\n", pos);
            if (open == std::string::npos || text[open] == '\n') continue;
            char close = text[open] == '<' ? '>' : '"';
            size_t end = text.find_first_of(std::string(1, close) + "\n", open + 1);
            if (end == std::string::npos || text[end] != close) continue;
            std::wstring name = ToLower(LeafName(Utf8ToWide(text.substr(open + 1, end - open - 1))));
            AddToken(L"include:" + name, L"#include " + name, L"#include", file);
            pos = end;
        }
    }

    void AddPath(std::string_view raw, const std::wstring& key, const std::wstring& file) {
        std::wstring display = Utf8ToWide(raw);
        std::wstring norm = NormalizePath(display);
        if (norm.size() < 4) return;
        if (norm.find(L"-notfound") != std::wstring::npos) return;
        for (const auto& r : rootsNorm_)
            if (PathIsUnder(norm, r)) return;  // inside the projects themselves: not our business
        Add(RefKind::Path, norm, display, key, file);
    }

    void AddToken(const std::wstring& token, const std::wstring& display, const std::wstring& key,
                  const std::wstring& file) {
        if (token.empty()) return;
        Add(RefKind::Token, ToLower(token), display, key, file);
    }

    void Add(RefKind kind, const std::wstring& value, const std::wstring& display, const std::wstring& key,
             const std::wstring& file) {
        auto sig = std::make_tuple(static_cast<int>(kind), value, key);
        if (!seen_.insert(sig).second) return;  // one reference per project is enough
        Reference r;
        r.kind = kind;
        r.value = value;
        r.display = display;
        r.key = key;
        r.sourceFile = file;
        r.project = index_;
        refs.push_back(std::move(r));
    }

    // Every "X:\..." or "X:/..." in the text.
    void ExtractPaths(const std::string& text, const std::wstring& key, const std::wstring& file) {
        for (size_t i = 1; i + 1 < text.size(); ++i) {
            if (text[i] != ':') continue;
            char next = text[i + 1];
            if (next != '\\' && next != '/') continue;
            unsigned char drive = static_cast<unsigned char>(text[i - 1]);
            if (!std::isalpha(drive)) continue;
            if (i >= 2) {
                unsigned char before = static_cast<unsigned char>(text[i - 2]);
                if (std::isalnum(before) || before == '_') continue;
            }
            size_t end = i + 1;
            while (end < text.size() && end - i < 400) {
                char c = text[end];
                if (c == '"' || c == '<' || c == '>' || c == ';' || c == '|' || c == '\r' || c == '\n' || c == '\t' ||
                    c == '*' || c == '?' || c == '\'' || c == '$' || c == ',' || c == '=')
                    break;
                // A command line: "C:\x\cmake.exe -E ..." or "C:\a.exe D:/b": the path ends at the space.
                if (c == ' ' && end + 2 < text.size() &&
                    (text[end + 1] == '-' || text[end + 1] == '/' ||
                     (std::isalpha(static_cast<unsigned char>(text[end + 1])) && text[end + 2] == ':')))
                    break;
                ++end;
            }
            std::string_view path(text.data() + i - 1, end - (i - 1));
            for (const char* ext : {".exe ", ".EXE ", ".cmd ", ".bat "}) {
                size_t e = path.find(ext);
                if (e != std::string_view::npos) path = path.substr(0, e + 4);
            }
            while (!path.empty() && (path.back() == ' ' || path.back() == '.')) path.remove_suffix(1);
            if (path.size() > 3) AddPath(path, key, file);
            i = end;
        }
    }

    void FindVsGenerators(const std::string& text, const std::wstring& file) {
        static const std::string marker = "Visual Studio ";
        size_t pos = 0;
        while ((pos = text.find(marker, pos)) != std::string::npos) {
            size_t p = pos + marker.size();
            size_t q = p;
            while (q < text.size() && std::isdigit(static_cast<unsigned char>(text[q]))) ++q;
            if (q > p && q - p <= 2 && q + 5 <= text.size() && text[q] == ' ' &&
                std::isdigit(static_cast<unsigned char>(text[q + 1]))) {
                std::string major = text.substr(p, q - p);
                std::string whole = text.substr(pos, q + 5 - pos);
                AddToken(L"vsver:" + Utf8ToWide(major), Utf8ToWide(whole), L"CMake generator", file);
            }
            pos = p;
        }
    }

    void ParseCMakeCache(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::string line = text.substr(start, end - start);
            start = end + 1;
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.empty() || line[0] == '#' || line.rfind("//", 0) == 0) continue;
            size_t colon = line.find(':'), eq = line.find('=');
            if (colon == std::string::npos || eq == std::string::npos || colon > eq) continue;
            std::string key = line.substr(0, colon);
            std::string value = line.substr(eq + 1);
            bool interesting = key.size() > 4 && key.compare(key.size() - 4, 4, "_DIR") == 0;
            static const char* keys[] = {"CMAKE_TOOLCHAIN_FILE", "VCPKG_ROOT", "CMAKE_C_COMPILER",
                                         "CMAKE_CXX_COMPILER",   "CMAKE_MAKE_PROGRAM", "CMAKE_GENERATOR_INSTANCE",
                                         "CMAKE_RC_COMPILER",    "CMAKE_LINKER",       "CMAKE_MT",
                                         "QT_QMAKE_EXECUTABLE",  "CMAKE_PREFIX_PATH"};
            for (auto k : keys)
                if (key == k) interesting = true;
            if (key == "CMAKE_GENERATOR") FindVsGenerators(value, file);
            if (key == "CMAKE_GENERATOR_TOOLSET" && !value.empty())
                AddToken(L"toolset:" + ToLower(Utf8ToWide(value)), Utf8ToWide(value), L"CMAKE_GENERATOR_TOOLSET", file);
            if (interesting) ExtractPaths(value, Utf8ToWide(key), file);
        }
    }

    template <class F>
    static void ForEachTag(const std::string& text, const char* tag, F&& f) {
        std::string open = std::string("<") + tag;
        size_t pos = 0;
        while ((pos = text.find(open, pos)) != std::string::npos) {
            size_t after = pos + open.size();
            if (after < text.size() && text[after] != '>' && text[after] != ' ') {
                pos = after;
                continue;
            }
            size_t gt = text.find('>', after);
            if (gt == std::string::npos) break;
            size_t lt = text.find('<', gt + 1);
            if (lt == std::string::npos) break;
            std::string value = text.substr(gt + 1, lt - gt - 1);
            if (!value.empty()) f(value);
            pos = lt;
        }
    }

    void ParseVcxproj(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        ForEachTag(text, "PlatformToolset", [&](const std::string& v) {
            if (v.find('$') == std::string::npos)
                AddToken(L"toolset:" + ToLower(Utf8ToWide(v)), Utf8ToWide(v), L"PlatformToolset", file);
        });
        ForEachTag(text, "WindowsTargetPlatformVersion", [&](const std::string& v) {
            if (v.find('$') == std::string::npos)
                AddToken(L"sdk:" + ToLower(Utf8ToWide(v)), Utf8ToWide(v), L"WindowsTargetPlatformVersion", file);
        });
        ForEachTag(text, "VCToolsVersion", [&](const std::string& v) {
            if (v.find('$') == std::string::npos)
                AddToken(L"msvc:" + ToLower(Utf8ToWide(v)), Utf8ToWide(v), L"VCToolsVersion", file);
        });
        ForEachTag(text, "QtInstall", [&](const std::string& v) {
            std::wstring name = Utf8ToWide(v);
            std::wstring dir = (v.size() > 2 && v[1] == ':') ? name : LookupQtVsToolsInstall(name);
            if (!dir.empty()) AddPath(WideToUtf8(dir), L"QtInstall (" + name + L")", file);
            else AddToken(L"qtinstall:" + ToLower(name), name, L"QtInstall", file);
        });
        ExtractPaths(text, L"шлях у проєкті", file);
    }

    void ParseIoc(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        static const std::string key = "ProjectManager.FirmwarePackage=";
        size_t pos = text.find(key);
        if (pos == std::string::npos) return;
        size_t end = text.find_first_of("\r\n", pos);
        std::wstring value = Trim(Utf8ToWide(text.substr(pos + key.size(), end - pos - key.size())));
        std::wstring token = ToLower(value);
        std::replace(token.begin(), token.end(), L' ', L'_');
        AddToken(L"stm32fw:" + token, value, L"FirmwarePackage", file);
    }

    void ParsePlatformIo(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::wstring line = Trim(Utf8ToWide(text.substr(start, end - start)));
            start = end + 1;
            if (line.rfind(L"platform", 0) != 0) continue;
            size_t eq = line.find(L'=');
            if (eq == std::wstring::npos || Trim(line.substr(0, eq)) != L"platform") continue;
            std::wstring value = Trim(line.substr(eq + 1));
            size_t semi = value.find(L';');
            if (semi != std::wstring::npos) value = Trim(value.substr(0, semi));
            std::wstring name = ToLower(LeafName(value));
            if (name.size() > 4 && name.compare(name.size() - 4, 4, L".git") == 0) name.resize(name.size() - 4);
            if (name.rfind(L"platform-", 0) == 0) name.erase(0, 9);
            size_t at = name.find(L'@');
            if (at != std::wstring::npos) name.resize(at);
            AddToken(L"pio:" + name, value, L"platform", file);
        }
    }

    void ParseMplab(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        size_t pos = 0;
        while ((pos = text.find("<pack ", pos)) != std::string::npos) {
            size_t end = text.find('>', pos);
            if (end == std::string::npos) break;
            std::string tag = text.substr(pos, end - pos);
            auto attr = [&](const char* name) {
                std::string k = std::string(name) + "=\"";
                size_t a = tag.find(k);
                if (a == std::string::npos) return std::string();
                size_t b = tag.find('"', a + k.size());
                return b == std::string::npos ? std::string() : tag.substr(a + k.size(), b - a - k.size());
            };
            std::wstring name = Utf8ToWide(attr("name")), version = Utf8ToWide(attr("version"));
            if (!name.empty() && !version.empty())
                AddToken(L"mchppack:" + ToLower(name) + L":" + ToLower(version), name + L" " + version, L"pack", file);
            pos = end;
        }
        ExtractPaths(text, L"шлях у проєкті MPLAB", file);
    }

    void ParseGeneric(const std::wstring& file, bool generators) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        if (generators) FindVsGenerators(text, file);
        ExtractPaths(text, L"шлях у проєкті", file);
    }

    size_t index_;
    std::wstring path_;
    const Settings& settings_;
    const std::vector<std::wstring>& rootsNorm_;
    const std::atomic<bool>& cancel_;
    int64_t lastSource_ = 0;
    int64_t lastActivity_ = 0;
    std::set<std::tuple<int, std::wstring, std::wstring>> seen_;
};

}  // namespace

void BuildProjectIndex(const Settings& settings, std::vector<ProjectInfo>& projects, std::vector<Reference>& refs,
                       std::vector<std::wstring>& warnings, const std::atomic<bool>& cancel,
                       const IndexProgress& progress) {
    if (settings.projectRoots.empty())
        warnings.push_back(L"Папки проєктів не вибрано, тому програма не знає, що потрібно твоїм проєктам.");

    std::vector<std::wstring> rootsNorm;
    for (const auto& root : settings.projectRoots) {
        if (!IsDirectory(root.path)) {
            warnings.push_back(L"Папка проєктів не знайдена: " + root.path);
            continue;
        }
        std::wstring norm = NormalizePath(root.path);
        // A root inside another root is already covered by it.
        bool nested = false;
        for (const auto& other : settings.projectRoots) {
            std::wstring o = NormalizePath(other.path);
            if (o != norm && PathIsUnder(norm, o) && IsDirectory(other.path)) nested = true;
        }
        if (nested || std::find(rootsNorm.begin(), rootsNorm.end(), norm) != rootsNorm.end()) continue;
        rootsNorm.push_back(norm);

        std::wstring rootPath = root.path;
        while (rootPath.size() > 3 && rootPath.back() == L'\\') rootPath.pop_back();
        auto isArchived = [&](const std::wstring& lowerName) {
            for (const auto& a : settings.archivedProjects)
                if (a == lowerName) return true;
            return false;
        };
        // The root is a project itself (the user picked one project's folder).
        if (!ProjectMarker(rootPath).empty()) {
            ProjectInfo p;
            p.name = LeafName(rootPath);
            p.path = rootPath;
            p.rootLabel = root.label;
            p.priority = root.priority;
            p.archived = isArchived(ToLower(p.name));
            projects.push_back(std::move(p));
            continue;
        }
        // Otherwise every subfolder is a project.
        ListDir(rootPath, [&](const DirEntry& e) {
            if (!e.isDir || e.isReparse) return;
            std::wstring lower = ToLower(e.name);
            if (IsNeverProjectFolder(lower)) return;
            for (const auto& skip : settings.skipDirNames)
                if (lower == skip) return;
            ProjectInfo p;
            p.name = e.name;
            p.path = (rootPath.back() == L'\\' ? rootPath : rootPath + L"\\") + e.name;
            p.rootLabel = root.label;
            p.priority = root.priority;
            p.archived = isArchived(lower);
            projects.push_back(std::move(p));
        });
    }
    // Per-user VC++ Directories (Microsoft.Cpp.*.user.props) apply to every C++ project in VS.
    std::wstring userProps = ExpandEnv(L"%LOCALAPPDATA%\\Microsoft\\MSBuild\\v4.0");
    if (IsDirectory(userProps)) {
        ProjectInfo p;
        p.name = L"Глобальні налаштування VS (Microsoft.Cpp.*.user.props)";
        p.path = userProps;
        p.rootLabel = L"усі C++ проєкти";
        p.priority = 3;
        projects.push_back(std::move(p));
    }

    std::atomic<size_t> next{0}, done{0};
    std::mutex mu;
    std::wstring current;
    unsigned threads = std::max(2u, std::min(8u, std::thread::hardware_concurrency()));
    std::vector<std::thread> pool;
    for (unsigned t = 0; t < threads; ++t) {
        pool.emplace_back([&]() {
            for (;;) {
                size_t i = next.fetch_add(1);
                if (i >= projects.size() || cancel.load()) return;
                {
                    std::lock_guard<std::mutex> lock(mu);
                    current = projects[i].name;
                }
                ProjectScanner scanner(i, projects[i].path, settings, rootsNorm, cancel);
                scanner.Run();
                {
                    std::lock_guard<std::mutex> lock(mu);
                    projects[i].lastActivity = scanner.lastActivity();
                    for (auto& r : scanner.refs) refs.push_back(std::move(r));
                }
                done.fetch_add(1);
            }
        });
    }
    // Report progress from this thread only.
    for (;;) {
        size_t d = done.load();
        std::wstring cur;
        {
            std::lock_guard<std::mutex> lock(mu);
            cur = current;
        }
        if (progress) progress(d, projects.size(), cur);
        if (d >= projects.size() || cancel.load()) break;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    for (auto& th : pool) th.join();
    std::sort(refs.begin(), refs.end(), [](const Reference& a, const Reference& b) {
        return std::tie(a.project, a.value) < std::tie(b.project, b.value);
    });
}

std::wstring DescribeToken(const std::wstring& token) {
    size_t colon = token.find(L':');
    if (colon == std::wstring::npos) return token;
    std::wstring kind = token.substr(0, colon), value = token.substr(colon + 1);
    if (kind == L"toolset") return L"тулсет " + value;
    if (kind == L"sdk") return L"Windows SDK " + value;
    if (kind == L"msvc") return L"MSVC " + value;
    if (kind == L"vsver") return L"генератор Visual Studio " + value;
    if (kind == L"stm32fw") return L"STM32 firmware " + value;
    if (kind == L"pio") return L"PlatformIO platform " + value;
    if (kind == L"mchppack") return L"Microchip pack " + value;
    if (kind == L"qtinstall") return L"Qt VS Tools " + value;
    return token;
}

}  // namespace ddc
