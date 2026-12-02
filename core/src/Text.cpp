#include "ddc/Text.h"

#include <windows.h>

#include <ctime>
#include <cwctype>

namespace ddc {

std::wstring Utf8ToWide(std::string_view s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring w(static_cast<size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), w.data(), n);
    return w;
}

std::string WideToUtf8(std::wstring_view s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0, nullptr, nullptr);
    std::string out(static_cast<size_t>(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n, nullptr, nullptr);
    return out;
}

std::wstring ToLower(std::wstring_view s) {
    std::wstring r(s);
    if (!r.empty()) CharLowerBuffW(r.data(), static_cast<DWORD>(r.size()));
    return r;
}

std::wstring Trim(std::wstring_view s) {
    size_t b = 0, e = s.size();
    while (b < e && iswspace(s[b])) ++b;
    while (e > b && iswspace(s[e - 1])) --e;
    return std::wstring(s.substr(b, e - b));
}

std::vector<std::wstring> Split(std::wstring_view s, wchar_t sep) {
    std::vector<std::wstring> parts;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == sep) {
            parts.emplace_back(s.substr(start, i - start));
            start = i + 1;
        }
    }
    return parts;
}

std::wstring ExpandEnv(const std::wstring& s) {
    DWORD n = ExpandEnvironmentStringsW(s.c_str(), nullptr, 0);
    if (n == 0) return s;
    std::wstring r(n, L'\0');
    ExpandEnvironmentStringsW(s.c_str(), r.data(), n);
    r.resize(n - 1);
    return r;
}

std::wstring NormalizePath(std::wstring_view in) {
    std::wstring s = Trim(in);
    while (!s.empty() && (s.front() == L'"' || s.front() == L'\'')) s.erase(0, 1);
    while (!s.empty() && (s.back() == L'"' || s.back() == L'\'')) s.pop_back();
    for (auto& c : s)
        if (c == L'/') c = L'\\';
    if (s.rfind(L"\\\\?\\", 0) == 0) s.erase(0, 4);
    bool unc = s.rfind(L"\\\\", 0) == 0;

    std::vector<std::wstring> out;
    for (auto& part : Split(s, L'\\')) {
        if (part.empty() || part == L".") continue;
        if (part == L"..") {
            if (out.size() > 1) out.pop_back();
            continue;
        }
        out.push_back(part);
    }
    std::wstring r = unc ? L"\\\\" : L"";
    for (size_t i = 0; i < out.size(); ++i) {
        if (i) r += L'\\';
        r += out[i];
    }
    if (r.size() == 2 && r[1] == L':') r += L'\\';
    return ToLower(r);
}

bool PathIsUnder(const std::wstring& child, const std::wstring& parent) {
    if (parent.empty() || child.size() < parent.size()) return false;
    if (child.compare(0, parent.size(), parent) != 0) return false;
    if (child.size() == parent.size()) return true;
    return parent.back() == L'\\' || child[parent.size()] == L'\\';
}

bool WildcardMatch(std::wstring_view pattern, std::wstring_view text) {
    std::wstring p = ToLower(pattern), t = ToLower(text);
    size_t pi = 0, ti = 0, star = std::wstring::npos, mark = 0;
    while (ti < t.size()) {
        if (pi < p.size() && (p[pi] == L'?' || p[pi] == t[ti])) {
            ++pi;
            ++ti;
        } else if (pi < p.size() && p[pi] == L'*') {
            star = pi++;
            mark = ti;
        } else if (star != std::wstring::npos) {
            pi = star + 1;
            ti = ++mark;
        } else {
            return false;
        }
    }
    while (pi < p.size() && p[pi] == L'*') ++pi;
    return pi == p.size();
}

int CompareVersions(std::wstring_view a, std::wstring_view b) {
    size_t i = 0, j = 0;
    while (i < a.size() && j < b.size()) {
        if (iswdigit(a[i]) && iswdigit(b[j])) {
            size_t si = i, sj = j;
            while (i < a.size() && iswdigit(a[i])) ++i;
            while (j < b.size() && iswdigit(b[j])) ++j;
            std::wstring_view na = a.substr(si, i - si), nb = b.substr(sj, j - sj);
            while (na.size() > 1 && na[0] == L'0') na.remove_prefix(1);
            while (nb.size() > 1 && nb[0] == L'0') nb.remove_prefix(1);
            if (na.size() != nb.size()) return na.size() < nb.size() ? -1 : 1;
            int c = na.compare(nb);
            if (c) return c < 0 ? -1 : 1;
        } else {
            wchar_t ca = static_cast<wchar_t>(towlower(a[i])), cb = static_cast<wchar_t>(towlower(b[j]));
            if (ca != cb) return ca < cb ? -1 : 1;
            ++i;
            ++j;
        }
    }
    if (i < a.size()) return 1;
    if (j < b.size()) return -1;
    return 0;
}

std::wstring LeafName(std::wstring_view path) {
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.remove_suffix(1);
    size_t pos = path.find_last_of(L"\\/");
    return std::wstring(pos == std::wstring_view::npos ? path : path.substr(pos + 1));
}

std::wstring ParentLeafName(std::wstring_view path) {
    while (!path.empty() && (path.back() == L'\\' || path.back() == L'/')) path.remove_suffix(1);
    size_t pos = path.find_last_of(L"\\/");
    if (pos == std::wstring_view::npos) return {};
    return LeafName(path.substr(0, pos));
}

std::wstring FormatBytes(uint64_t b) {
    wchar_t buf[64];
    if (b >= 1073741824ull)
        swprintf_s(buf, L"%.2f ГБ", static_cast<double>(b) / 1073741824.0);
    else if (b >= 1048576ull)
        swprintf_s(buf, L"%.0f МБ", static_cast<double>(b) / 1048576.0);
    else if (b >= 1024ull)
        swprintf_s(buf, L"%.0f КБ", static_cast<double>(b) / 1024.0);
    else
        swprintf_s(buf, L"%llu Б", static_cast<unsigned long long>(b));
    return buf;
}

std::wstring FormatGB(uint64_t b) {
    wchar_t buf[32];
    swprintf_s(buf, L"%.2f", static_cast<double>(b) / 1073741824.0);
    return buf;
}

std::wstring FormatDate(int64_t t) {
    if (t <= 0) return {};
    tm lt{};
    __time64_t tt = t;
    if (_localtime64_s(&lt, &tt) != 0) return {};
    wchar_t buf[32];
    wcsftime(buf, 32, L"%Y-%m-%d", &lt);
    return buf;
}

int64_t UnixNow() { return static_cast<int64_t>(_time64(nullptr)); }

}  // namespace ddc
