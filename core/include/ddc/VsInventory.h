// Installed Visual Studio instances, their MSVC versions and platform toolsets.
// Read from the installer's own state (C:\ProgramData\Microsoft\VisualStudio\Packages\_Instances).
#pragma once

#include <string>
#include <vector>

namespace ddc {

struct MsvcInstall {
    std::wstring version;  // "14.29.30133"
    std::wstring path;     // <vs>\VC\Tools\MSVC\14.29.30133
    std::wstring family;   // "v142"
    bool isDefault = false;               // newest of its family in this VS: what "v142" resolves to
    std::vector<std::wstring> toolsets;   // toolset names this version serves ("v141", "v141_xp")
};

struct VsInstance {
    std::wstring path, displayName, version, year, productDisplayVersion;
    int major = 0;
    std::vector<std::wstring> toolsets;  // PlatformToolsets folders, lowercase
    std::vector<MsvcInstall> msvc;
    std::vector<std::wstring> components;  // selected installer components
};

std::vector<VsInstance> FindVsInstances();

// "14.29.30133" -> "v142"; "14.44.x" -> "v143"; "14.52.x" -> "v145".
std::wstring MsvcFamily(const std::wstring& version);
std::wstring VsYear(int major);

}  // namespace ddc
