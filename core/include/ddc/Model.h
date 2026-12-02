// Data model shared by the GUI, the CLI and (later) the MCP server.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace ddc {

// How dangerous it is to remove something.
enum class Risk {
    Safe,          // rebuilt automatically, nothing to download
    PackageCache,  // rebuilt, but has to be downloaded again
    Unused,        // a version / tool no project refers to
    Used,          // a project refers to it: removing may break that project
    Forbidden,     // system or personal data: never offered for removal
};

const wchar_t* RiskId(Risk r);     // "safe", "packageCache", ...
const wchar_t* RiskLabel(Risk r);  // Ukrainian label for the UI
bool ParseRisk(const std::wstring& id, Risk& out);

// How a finding is removed. Only Delete and Contents remove files directly: an installed product
// is removed through its own installer, so that the installer's records stay right.
enum class Action {
    Delete,         // remove the files and folders
    Contents,       // empty the folder but keep it (temp folders, caches)
    RecycleBin,     // empty the Recycle Bin through the shell
    HibernateOff,   // "powercfg /hibernate off" removes hiberfil.sys (needs administrator)
    VsInstaller,    // part of Visual Studio: remove it in the Visual Studio Installer
    QtMaintenance,  // a Qt version or tool: remove it in the Qt Maintenance Tool
    AppsSettings,   // an installed program or SDK: remove it in Settings > Apps
    Manual,         // personal files or another program's data: only the folder is opened
};

const wchar_t* ActionId(Action a);     // "delete", "contents", ...
const wchar_t* ActionLabel(Action a);  // what will happen, Ukrainian
bool ParseAction(const std::wstring& id, Action& out);
bool ActionRemovesFiles(Action a);     // done by the app itself (no other program, no folder to open)

struct Rule {
    enum class Kind { Any, Dir, File };

    std::wstring id, category, name, description, hint;
    std::wstring owner;         // shown as "who needs it" when no project refers to it
    std::wstring nameTemplate;  // display name for wildcard matches, "{parent} {name}"
    std::vector<std::wstring> paths;    // %ENV% and wildcards allowed in any segment
    std::vector<std::wstring> exclude;  // lowercase child names left out of the size
    std::vector<std::wstring> tokens;   // lowercase tokens that projects may refer to
    std::wstring tokenTemplate;         // "{name}" / "{parent}" from the matched path
    std::wstring dynamic;               // "vsInstances", "msvc"
    Risk risk = Risk::Unused;
    Action action = Action::Delete;
    Kind kind = Kind::Any;
    bool each = true;        // every match is its own finding (false: one finding for all)
    bool keepNewest = false; // the newest match is in use by the tool itself
    // An installed toolchain / board package kept in a download folder (PlatformIO, Arduino):
    // it comes back by itself, but a project that needs it is marked "used", not "package cache".
    bool keepIfUsed = false;
    bool admin = false;      // removing needs administrator rights
    int minAgeHours = 0;     // only files older than this are removed (temp folders of running programs)
};

enum class RefKind { Path, Token };

// Something a project file points at: an absolute path or a version token.
struct Reference {
    RefKind kind = RefKind::Path;
    std::wstring value;       // normalized path or lowercase token ("toolset:v142")
    std::wstring display;     // as written in the file
    std::wstring key;         // "Qt5_DIR", "PlatformToolset", ...
    std::wstring sourceFile;  // full path of the project file
    size_t project = 0;       // index into ScanResult::projects
};

struct ProjectInfo {
    std::wstring name, path, rootLabel;
    int priority = 1;          // 1 = most important (work)
    int64_t lastActivity = 0;  // unix seconds: newest source file or git HEAD
    bool archived = false;
};

struct Finding {
    std::wstring id, ruleId, category, name, description, hint, note, owner;
    std::vector<std::wstring> paths;
    std::vector<std::wstring> tokens;
    std::vector<std::wstring> exclude;
    std::wstring groupKey;    // same key in several findings = duplicates ("msvc:14.29.30133")
    std::wstring groupLabel;  // where this copy lives ("VS 2022")
    Risk baseRisk = Risk::Unused;
    Risk risk = Risk::Unused;
    Action action = Action::Delete;
    bool admin = false;
    int minAgeHours = 0;
    bool newestOfTool = false;  // kept because the tool itself uses the newest version
    bool keepIfUsed = false;    // from the rule: red, not yellow, when a project needs it
    bool accessDenied = false;
    uint64_t bytes = 0;
    uint64_t files = 0;
    int64_t lastWrite = 0;
    std::vector<size_t> usedBy;          // references from active projects
    std::vector<size_t> usedByArchived;  // references from archived projects
};

struct DiskInfo {
    std::wstring root;
    uint64_t total = 0, free = 0;
};

struct ScanResult {
    std::wstring id;
    std::wstring savedTo;
    int64_t startedAt = 0;
    int64_t durationMs = 0;
    bool cancelled = false;
    std::vector<DiskInfo> disks;
    std::vector<ProjectInfo> projects;
    std::vector<Reference> references;
    std::vector<Finding> findings;
    std::vector<std::wstring> warnings;
};

struct Settings {
    struct Root {
        std::wstring path, label;
        int priority = 1;
    };
    std::vector<Root> projectRoots;
    std::vector<std::wstring> skipDirNames;      // lowercase
    std::vector<std::wstring> archivedProjects;  // lowercase project names
    std::wstring settingsFile;
};

}  // namespace ddc
