#include "ddc/ProjectIndex.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstring>
#include <iterator>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <tuple>

#include "ddc/Discovery.h"
#include "ddc/Fs.h"
#include "ddc/Json.h"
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

// ---- PlatformIO: which installed packages a project's platform pulls in ----
//
// platformio.ini names only the platform ("atmelavr") and the framework ("arduino"). The platform's own
// platform.json lists its packages (toolchain, framework per framework name, uploaders, debuggers) with the
// version each one needs; ~/.platformio/packages holds them as "name" or "name@version" folders.

std::wstring EnvVar(const wchar_t* name) {
    wchar_t buf[1024];
    DWORD n = GetEnvironmentVariableW(name, buf, static_cast<DWORD>(std::size(buf)));
    return (n > 0 && n < std::size(buf)) ? std::wstring(buf, n) : std::wstring();
}

std::wstring PioCoreDir() {
    std::wstring dir = EnvVar(L"PLATFORMIO_CORE_DIR");
    if (dir.empty()) dir = EnvVar(L"USERPROFILE") + L"\\.platformio";
    return dir;
}

std::vector<long long> VersionNumbers(std::string_view v) {
    std::vector<long long> out;
    size_t i = 0;
    while (i < v.size() && out.size() < 4) {
        if (!std::isdigit(static_cast<unsigned char>(v[i]))) break;
        long long n = 0;
        while (i < v.size() && std::isdigit(static_cast<unsigned char>(v[i]))) n = n * 10 + (v[i++] - '0');
        out.push_back(n);
        if (i < v.size() && v[i] == '.') ++i;
        else break;
    }
    return out;
}

// Semantic-version requirement as PlatformIO writes it: "~1.70300.0", "^3.2.0", "1.2.3", ">=2.0".
// Anything else (a URL, a range with spaces, "*") is taken as "any version": better kept than lost.
bool VersionSatisfies(std::string spec, const std::string& version) {
    while (!spec.empty() && spec.front() == ' ') spec.erase(0, 1);
    while (!spec.empty() && spec.back() == ' ') spec.pop_back();
    if (spec.empty() || spec == "*" || spec.find("://") != std::string::npos || spec.find(' ') != std::string::npos ||
        spec.find('<') != std::string::npos || spec.find('/') != std::string::npos)
        return true;
    std::string op;
    if (spec.rfind(">=", 0) == 0) op = ">=";
    else if (spec[0] == '~' || spec[0] == '^' || spec[0] == '=' || spec[0] == '>') op = spec.substr(0, 1);
    auto want = VersionNumbers(std::string_view(spec).substr(op.size()));
    auto have = VersionNumbers(version);
    if (want.empty() || have.empty()) return true;
    auto at = [](const std::vector<long long>& v, size_t i) { return i < v.size() ? v[i] : 0; };
    int cmp = 0;
    for (size_t i = 0; i < 3 && cmp == 0; ++i) cmp = at(have, i) < at(want, i) ? -1 : (at(have, i) > at(want, i) ? 1 : 0);
    if (op == ">=") return cmp >= 0;
    if (op == ">") return cmp > 0;
    if (op == "~") return cmp >= 0 && at(have, 0) == at(want, 0) && (want.size() < 2 || at(have, 1) == at(want, 1));
    if (op == "^") {
        if (at(have, 0) != at(want, 0)) return false;
        if (at(want, 0) == 0 && at(have, 1) != at(want, 1)) return false;
        return cmp >= 0;
    }
    for (size_t i = 0; i < want.size(); ++i)  // exact: every part that is written must match
        if (at(have, i) != want[i]) return false;
    return true;
}

struct PioPackageSpec {
    std::wstring name, type;  // lowercase
    std::string version;      // requirement from platform.json
};

struct PioPlatform {
    std::wstring dir;
    std::map<std::wstring, std::wstring> frameworkPackage;  // "arduino" -> "framework-arduino-avr"
    std::vector<PioPackageSpec> packages;
};

class PioInstall {
public:
    static PioInstall& Get() {
        static PioInstall instance;
        return instance;
    }

    // Installed folders of a package that satisfy the requirement; all of them when none does
    // (a requirement this code reads wrongly must not make a needed toolchain look unused).
    std::vector<std::wstring> PackageDirs(const std::wstring& name, const std::string& spec) {
        std::lock_guard<std::mutex> lock(mu_);
        LoadPackages();
        auto it = packages_.find(ToLower(name));
        if (it == packages_.end()) return {};
        std::vector<std::wstring> match, all;
        for (const auto& [dir, version] : it->second) {
            all.push_back(dir);
            if (VersionSatisfies(spec, version)) match.push_back(dir);
        }
        return match.empty() ? all : match;
    }

    // The installed platform "name" (or "name@version"), or nullptr.
    const PioPlatform* Platform(const std::wstring& name) {
        std::lock_guard<std::mutex> lock(mu_);
        auto key = ToLower(name);
        auto it = platforms_.find(key);
        if (it == platforms_.end()) it = platforms_.emplace(key, LoadPlatform(key)).first;
        return it->second.dir.empty() ? nullptr : &it->second;
    }

    // Read the disk again on the next scan (packages may have been removed or installed since).
    void Reset() {
        std::lock_guard<std::mutex> lock(mu_);
        loaded_ = false;
        packages_.clear();
        platforms_.clear();
    }

private:
    void LoadPackages() {
        if (loaded_) return;
        loaded_ = true;
        std::wstring base = PioCoreDir() + L"\\packages";
        ListDir(base, [&](const DirEntry& e) {
            if (!e.isDir || e.name.empty() || e.name[0] == L'.') return;
            std::wstring dir = base + L"\\" + e.name;
            size_t at = e.name.find(L'@');
            std::wstring name = ToLower(e.name.substr(0, at));
            std::string version = at == std::wstring::npos ? std::string() : WideToUtf8(e.name.substr(at + 1));
            std::string text;
            if (ReadFileText(dir + L"\\package.json", text, 1u << 20)) {
                try {
                    auto v = json::Value::parse(text);
                    if (v["version"].isString()) version = v["version"].asString();
                } catch (...) {
                }
            }
            packages_[name].push_back({dir, version});
        });
    }

    PioPlatform LoadPlatform(const std::wstring& name) {
        PioPlatform p;
        std::wstring base = PioCoreDir() + L"\\platforms";
        std::wstring dir = base + L"\\" + name;
        if (!IsDirectory(dir)) {
            dir.clear();
            ListDir(base, [&](const DirEntry& e) {
                if (e.isDir && dir.empty() && ToLower(e.name).rfind(name + L"@", 0) == 0) dir = base + L"\\" + e.name;
            });
        }
        std::string text;
        if (dir.empty() || !ReadFileText(dir + L"\\platform.json", text, 4u << 20)) return p;
        try {
            auto v = json::Value::parse(text);
            for (const auto& [fw, info] : v["frameworks"].members())
                if (info["package"].isString())
                    p.frameworkPackage[ToLower(Utf8ToWide(fw))] = ToLower(Utf8ToWide(info["package"].asString()));
            for (const auto& [pkg, info] : v["packages"].members())
                p.packages.push_back({ToLower(Utf8ToWide(pkg)), ToLower(Utf8ToWide(info["type"].asString())),
                                      info["version"].asString()});
        } catch (...) {
            return p;
        }
        p.dir = dir;
        return p;
    }

    std::mutex mu_;
    bool loaded_ = false;
    std::map<std::wstring, std::vector<std::pair<std::wstring, std::string>>> packages_;
    std::map<std::wstring, PioPlatform> platforms_;
};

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
        if (lowerName == L"sketch.yaml" || (lowerName == L"arduino.json" && ToLower(LeafName(dir)) == L".vscode"))
            return ParseArduinoBoard(full);
        // Hand-written makefiles name the compiler and SDK folders directly (XC16, MPLAB IPE, packs...).
        if (lowerName == L"makefile" || lowerName == L"gnumakefile" || EndsWithI(lowerName, L".mk") ||
            EndsWithI(lowerName, L".mak"))
            return ParseGeneric(full, false);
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

    // "owner/name @ ~1.2.3" or "name@1.2" or "name @ https://..." -> lowercase name and the requirement.
    static std::pair<std::wstring, std::string> SplitPioPackage(std::wstring item) {
        item = Trim(item);
        std::string spec;
        size_t at = item.find(L'@');
        if (at != std::wstring::npos) {
            spec = WideToUtf8(Trim(item.substr(at + 1)));
            item = Trim(item.substr(0, at));
        }
        if (item.find(L"://") != std::wstring::npos) return {};  // a bare URL: the name is unknown
        size_t slash = item.find_last_of(L"/\\");
        if (slash != std::wstring::npos) item = item.substr(slash + 1);
        return {ToLower(item), spec};
    }

    void ParsePlatformIo(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        // Every [env] together: a package one environment needs is needed.
        std::set<std::wstring> platforms, frameworks;
        std::vector<std::wstring> extraPackages;
        std::wstring key;
        size_t start = 0;
        while (start < text.size()) {
            size_t end = text.find('\n', start);
            if (end == std::string::npos) end = text.size();
            std::wstring raw = Utf8ToWide(text.substr(start, end - start));
            start = end + 1;
            std::wstring line = Trim(raw);
            if (line.empty() || line[0] == L';' || line[0] == L'#') continue;
            if (line[0] == L'[') {
                key.clear();
                continue;
            }
            std::wstring value;
            bool continuation = !raw.empty() && (raw[0] == L' ' || raw[0] == L'\t') && !key.empty();
            if (continuation) {
                value = line;
            } else {
                size_t eq = line.find(L'=');
                if (eq == std::wstring::npos) {
                    key.clear();
                    continue;
                }
                key = ToLower(Trim(line.substr(0, eq)));
                value = Trim(line.substr(eq + 1));
            }
            size_t semi = value.find(L" ;");
            if (semi != std::wstring::npos) value = Trim(value.substr(0, semi));
            if (value.empty()) continue;
            if (key == L"platform") {
                AddPioPlatformToken(value, file, platforms);
            } else if (key == L"framework") {
                for (auto& fw : Split(value, L',')) {
                    fw = ToLower(Trim(fw));
                    if (!fw.empty()) frameworks.insert(fw);
                }
            } else if (key == L"platform_packages") {
                for (auto& item : Split(value, L',')) extraPackages.push_back(item);
            }
        }

        auto& pio = PioInstall::Get();
        auto addPackage = [&](const std::wstring& name, const std::string& spec, const std::wstring& why) {
            for (const auto& dir : pio.PackageDirs(name, spec)) AddPath(WideToUtf8(dir), why, file);
        };
        for (const auto& name : platforms) {
            const PioPlatform* p = pio.Platform(name);
            if (!p) continue;
            AddPath(WideToUtf8(p->dir), L"PlatformIO: платформа " + name, file);
            std::set<std::wstring> wantedFrameworks;
            for (const auto& fw : frameworks) {
                auto it = p->frameworkPackage.find(fw);
                if (it != p->frameworkPackage.end()) wantedFrameworks.insert(it->second);
            }
            for (const auto& pkg : p->packages) {
                // Frameworks only for the frameworks the project uses; toolchains, uploaders and debuggers always.
                if (pkg.type == L"framework" && !wantedFrameworks.count(pkg.name)) continue;
                addPackage(pkg.name, pkg.version, L"PlatformIO: пакет платформи " + name);
            }
        }
        for (const auto& item : extraPackages) {
            auto [name, spec] = SplitPioPackage(item);
            if (!name.empty()) addPackage(name, spec, L"platform_packages");
        }
        // PlatformIO's own build tools, needed by every build.
        if (!platforms.empty())
            for (const wchar_t* core : {L"tool-scons", L"contrib-pysite"}) addPackage(core, "", L"PlatformIO: збірка");
    }

    void AddPioPlatformToken(const std::wstring& value, const std::wstring& file, std::set<std::wstring>& platforms) {
        std::wstring name = ToLower(LeafName(value));
        if (name.size() > 4 && name.compare(name.size() - 4, 4, L".git") == 0) name.resize(name.size() - 4);
        if (name.rfind(L"platform-", 0) == 0) name.erase(0, 9);
        size_t at = name.find(L'@');
        if (at != std::wstring::npos) name.resize(at);
        name = Trim(name);
        if (name.empty()) return;
        AddToken(L"pio:" + name, value, L"platform", file);
        platforms.insert(name);
    }

    // Arduino CLI sketch.yaml ("default_fqbn: vendor:arch:board") or the VS Code Arduino extension's
    // .vscode/arduino.json ("board": "vendor:arch:board"): the vendor's folder in Arduino15\packages.
    void ParseArduinoBoard(const std::wstring& file) {
        std::string text;
        if (!ReadFileText(file, text)) return;
        std::wstring packages = EnvVar(L"LOCALAPPDATA") + L"\\Arduino15\\packages";
        for (const char* key : {"fqbn", "\"board\""}) {
            size_t pos = 0;
            while ((pos = text.find(key, pos)) != std::string::npos) {
                pos += strlen(key);
                size_t colon = text.find(':', pos);
                if (colon == std::string::npos || colon - pos > 4) continue;
                size_t b = text.find_first_not_of(" \t\"", colon + 1);
                if (b == std::string::npos) break;
                size_t e = text.find_first_of("\"\r\n ,}", b);
                std::string fqbn = text.substr(b, (e == std::string::npos ? text.size() : e) - b);
                size_t sep = fqbn.find(':');
                if (sep == std::string::npos || sep == 0) continue;
                std::wstring vendor = Utf8ToWide(fqbn.substr(0, sep));
                AddPath(WideToUtf8(packages + L"\\" + vendor), L"плата Arduino " + Utf8ToWide(fqbn), file);
            }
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
    PioInstall::Get().Reset();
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
