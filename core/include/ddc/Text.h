// String helpers: UTF-8/UTF-16, paths, versions, formatting.
#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ddc {

std::wstring Utf8ToWide(std::string_view s);
std::string WideToUtf8(std::wstring_view s);
std::wstring ToLower(std::wstring_view s);
std::wstring Trim(std::wstring_view s);
std::vector<std::wstring> Split(std::wstring_view s, wchar_t sep);
std::wstring ExpandEnv(const std::wstring& s);

// Lowercase, backslashes, no trailing backslash (except "c:\"), "." and ".." resolved.
// Used only for comparing paths, never for opening files.
std::wstring NormalizePath(std::wstring_view path);

// True when child == parent or child is inside parent. Both must be normalized.
bool PathIsUnder(const std::wstring& child, const std::wstring& parent);

// Case-insensitive match with '*' and '?'.
bool WildcardMatch(std::wstring_view pattern, std::wstring_view text);

// Natural version order: "14.29.30133" > "14.16.27023", "V1.12.1" > "V1.11.2".
int CompareVersions(std::wstring_view a, std::wstring_view b);

std::wstring LeafName(std::wstring_view path);
std::wstring ParentLeafName(std::wstring_view path);

std::wstring FormatBytes(uint64_t bytes);  // "12.34 ГБ", "512 МБ"
std::wstring FormatGB(uint64_t bytes);     // "12.34"
std::wstring FormatDate(int64_t unixSeconds);
int64_t UnixNow();

}  // namespace ddc
