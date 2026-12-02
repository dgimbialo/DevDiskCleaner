// Finding the user's projects on the disks, so the project folders do not have to be typed in.
// Read-only: only lists folders, never opens files.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ddc/Model.h"

namespace ddc {

// What makes a folder a project: a readable name of its build system ("CMake", "Visual Studio",
// "STM32CubeMX", "Git", ...), or empty when the folder is not a project.
std::wstring ProjectMarker(const std::wstring& dir);

// Folder names that are never a project of the user's: Windows, Program Files, AppData, vcpkg,
// build output, hidden tool folders (".vscode") and "$Recycle.Bin". Takes a lowercase name.
bool IsNeverProjectFolder(const std::wstring& lowerName);

// A disk, the Users folder or the user profile: every subfolder (AppData too) would count as a project.
bool IsTooBroadForRoot(const std::wstring& path);

struct FoundProject {
    std::wstring path;
    std::wstring marker;
    int64_t lastActivity = 0;  // newest file in the project folder itself, or git HEAD
};

// A folder that holds projects: a candidate for Settings::projectRoots.
struct FoundFolder {
    std::wstring path;
    std::vector<FoundProject> projects;
    int64_t lastActivity = 0;
    std::wstring coveredBy;  // an existing project root that already includes this folder
};

using DiscoverProgress = std::function<void(uint64_t foldersVisited, const std::wstring& current)>;

// Walks the start folders (usually whole disks) and finds projects. Skips Windows, Program Files,
// AppData, hidden tool folders (.vscode, .platformio...), SDK repositories and build output.
// A project's own subfolders are not searched. Results are grouped by the folder holding the
// projects, most projects first.
std::vector<FoundFolder> DiscoverProjects(const std::vector<std::wstring>& starts, const Settings& settings,
                                          const std::atomic<bool>& cancel, const DiscoverProgress& progress);

}  // namespace ddc
