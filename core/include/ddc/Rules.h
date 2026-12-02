// Loading rules.json and settings.json.
#pragma once

#include <string>
#include <vector>

#include "ddc/Model.h"

namespace ddc {

// Reads rules from a JSON file ({"rules": [...]}). Returns false and fills error on failure.
bool LoadRules(const std::wstring& file, std::vector<Rule>& out, std::wstring& error);

// %LOCALAPPDATA%\DevDiskCleaner\settings.json; written with defaults on first use.
Settings LoadOrCreateSettings(std::wstring& error);
Settings DefaultSettings();
bool SaveSettings(const Settings& s, std::wstring& error);

// Adds a project folder at the lowest priority. False (with the reason) when the folder does not
// exist, is already listed, or lies inside a listed folder.
bool AddProjectRoot(Settings& s, const std::wstring& path, const std::wstring& label, std::wstring& reason);

}  // namespace ddc
