// Walks the project roots and collects what each project refers to outside itself:
// absolute paths (Qt, vcpkg, compilers, SDK folders) and version tokens
// (PlatformToolset, Windows SDK, STM32 firmware packs, Microchip packs, PlatformIO platforms).
#pragma once

#include <atomic>
#include <functional>
#include <string>
#include <vector>

#include "ddc/Model.h"

namespace ddc {

using IndexProgress = std::function<void(size_t done, size_t total, const std::wstring& current)>;

void BuildProjectIndex(const Settings& settings, std::vector<ProjectInfo>& projects,
                       std::vector<Reference>& refs, std::vector<std::wstring>& warnings,
                       const std::atomic<bool>& cancel, const IndexProgress& progress);

// Maps "toolset:v142" style tokens to a readable form for the UI.
std::wstring DescribeToken(const std::wstring& token);

}  // namespace ddc
