#include "ddc/VsInventory.h"

#include <algorithm>
#include <cwctype>
#include <set>

#include "ddc/Fs.h"
#include "ddc/Json.h"
#include "ddc/Text.h"

namespace ddc {

std::wstring VsYear(int major) {
    switch (major) {
    case 14: return L"2015";
    case 15: return L"2017";
    case 16: return L"2019";
    case 17: return L"2022";
    case 18: return L"2026";
    default: return std::to_wstring(major);
    }
}

std::wstring MsvcFamily(const std::wstring& version) {
    auto parts = Split(version, L'.');
    if (parts.size() < 2 || parts[0] != L"14") return {};
    int minor = _wtoi(parts[1].c_str());
    if (minor < 10) return L"v140";
    if (minor < 20) return L"v141";
    if (minor < 30) return L"v142";
    if (minor < 50) return L"v143";
    return L"v145";
}

namespace {

std::wstring ToolsetFamily(const std::wstring& toolset) {
    // "v141_xp" -> "v141"; "clangcl" and driver toolsets have no MSVC family of their own.
    if (toolset.size() >= 4 && toolset[0] == L'v' && iswdigit(toolset[1])) return toolset.substr(0, 4);
    return {};
}

}  // namespace

std::vector<VsInstance> FindVsInstances() {
    std::vector<VsInstance> result;
    std::wstring base = ExpandEnv(L"%ProgramData%\\Microsoft\\VisualStudio\\Packages\\_Instances");
    ListDir(base, [&](const DirEntry& e) {
        if (!e.isDir) return;
        std::string text;
        if (!ReadFileText(base + L"\\" + e.name + L"\\state.json", text)) return;
        json::Value st;
        try {
            st = json::Value::parse(text);
        } catch (const json::ParseError&) {
            return;
        }
        VsInstance vs;
        vs.path = Utf8ToWide(st["installationPath"].asString());
        vs.version = Utf8ToWide(st["installationVersion"].asString());
        vs.productDisplayVersion = Utf8ToWide(st["catalogInfo"]["productDisplayVersion"].asString());
        vs.major = _wtoi(vs.version.c_str());
        vs.year = VsYear(vs.major);
        std::wstring product = Utf8ToWide(st["product"]["id"].asString());
        std::wstring edition = product.substr(product.find_last_of(L'.') + 1);
        vs.displayName = L"Visual Studio " + vs.year + (edition.empty() ? L"" : L" " + edition);
        for (const auto& p : st["selectedPackages"].items())
            vs.components.push_back(Utf8ToWide(p["id"].asString()));
        if (vs.path.empty() || !IsDirectory(vs.path)) return;

        // Platform toolsets this instance can build with.
        std::set<std::wstring> toolsets;
        std::wstring vcRoot = vs.path + L"\\MSBuild\\Microsoft\\VC";
        ListDir(vcRoot, [&](const DirEntry& ver) {
            if (!ver.isDir) return;
            for (const wchar_t* plat : {L"x64", L"Win32"}) {
                ListDir(vcRoot + L"\\" + ver.name + L"\\Platforms\\" + plat + L"\\PlatformToolsets",
                        [&](const DirEntry& ts) {
                            if (ts.isDir) toolsets.insert(ToLower(ts.name));
                        });
            }
        });
        vs.toolsets.assign(toolsets.begin(), toolsets.end());

        // MSVC compiler versions.
        std::wstring msvcRoot = vs.path + L"\\VC\\Tools\\MSVC";
        ListDir(msvcRoot, [&](const DirEntry& m) {
            if (!m.isDir) return;
            MsvcInstall mi;
            mi.version = m.name;
            mi.path = msvcRoot + L"\\" + m.name;
            mi.family = MsvcFamily(m.name);
            vs.msvc.push_back(std::move(mi));
        });
        // Newest version of each family is what the bare toolset name resolves to.
        for (auto& mi : vs.msvc) {
            bool newest = true;
            for (const auto& other : vs.msvc)
                if (other.family == mi.family && CompareVersions(other.version, mi.version) > 0) newest = false;
            mi.isDefault = newest && !mi.family.empty();
            if (!mi.isDefault) continue;
            for (const auto& ts : vs.toolsets)
                if (ToolsetFamily(ts) == mi.family) mi.toolsets.push_back(ts);
        }
        std::sort(vs.msvc.begin(), vs.msvc.end(),
                  [](const MsvcInstall& a, const MsvcInstall& b) { return CompareVersions(a.version, b.version) < 0; });
        result.push_back(std::move(vs));
    });
    std::sort(result.begin(), result.end(), [](const VsInstance& a, const VsInstance& b) { return a.major < b.major; });
    return result;
}

}  // namespace ddc
