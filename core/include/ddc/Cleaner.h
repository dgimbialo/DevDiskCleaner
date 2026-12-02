// Removing what the user selected. The only part of the core that deletes anything.
//
// Safety:
//  * every path is checked by WhyProtected() right before it is touched: disks, Windows (except its
//    temp and update caches), Program Files, the user profile itself, the project folders and the
//    app's own folders are refused;
//  * junctions and symlinks are never followed: the link itself is removed, never its target;
//  * files in use are skipped and reported, nothing is forced;
//  * forbidden findings and actions done by another program (installers) never delete files here;
//  * every run writes a log to %LOCALAPPDATA%\DevDiskCleaner\logs.
#pragma once

#include <atomic>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

#include "ddc/Json.h"
#include "ddc/Model.h"

namespace ddc {

struct CleanItem {
    std::wstring id;    // finding id
    std::wstring name;
    Action action = Action::Delete;
    Risk risk = Risk::Unused;
    std::vector<std::wstring> paths;
    std::vector<std::wstring> exclude;  // lowercase names of direct children that stay
    bool admin = false;
    int minAgeHours = 0;  // newer files stay
    uint64_t expectedBytes = 0;
};

struct CleanPlan {
    std::vector<CleanItem> items;
    bool toRecycleBin = false;                 // move files to the Recycle Bin instead of deleting
    std::vector<std::wstring> protectedRoots;  // project folders: never touched
};

struct CleanItemResult {
    std::wstring id, name;
    Action action = Action::Delete;
    uint64_t freedBytes = 0;
    uint64_t deletedFiles = 0;
    uint64_t failedFiles = 0;
    bool done = false;                 // the action ran (fully or partly)
    std::wstring note;                 // refusal reason or what was opened
    std::vector<std::wstring> errors;  // first few "path: reason"
};

struct CleanResult {
    std::vector<CleanItemResult> items;
    uint64_t freedBytes = 0;
    bool cancelled = false;
    std::wstring logFile;
};

struct CleanProgress {
    size_t item = 0, items = 0;
    uint64_t files = 0, bytes = 0;
    std::wstring current;
};
using CleanProgressFn = std::function<void(const CleanProgress&)>;

// Empty when the path may be deleted, otherwise why not.
std::wstring WhyProtected(const std::wstring& path, const std::vector<std::wstring>& protectedRoots);

// Runs the items whose action removes files (Delete, Contents, RecycleBin, HibernateOff). Items with
// another action get a note and are left to OpenTool(). Progress comes from the calling thread.
CleanResult RunClean(const CleanPlan& plan, const std::atomic<bool>& cancel, const CleanProgressFn& progress);

// Opens what removes a finding the app does not delete itself: the Visual Studio Installer, the Qt
// Maintenance Tool, Settings > Apps, or the folder (Manual). "what" says what was opened.
bool OpenTool(Action action, const std::wstring& path, std::wstring& what);

json::Value PlanToJson(const CleanPlan& plan);
bool PlanFromJson(const json::Value& v, CleanPlan& plan, std::wstring& error);
json::Value ResultToJson(const CleanResult& r);
CleanResult ResultFromJson(const json::Value& v);

bool IsElevated();

}  // namespace ddc
