// The scan: rules + project index + VS inventory -> findings with sizes and "who needs it".
#pragma once

#include <atomic>
#include <functional>
#include <string>

#include "ddc/Json.h"
#include "ddc/Model.h"

namespace ddc {

struct ScanProgress {
    enum Phase { Projects = 1, Rules = 2, Measure = 3, Analyze = 4 };
    int phase = Projects;
    size_t done = 0, total = 0;
    std::wstring text;
};
using ProgressFn = std::function<void(const ScanProgress&)>;

struct ScanOptions {
    std::wstring rulesFile;
    bool indexProjects = true;
};

// Read-only. Progress is reported from the calling thread only.
ScanResult RunScan(const ScanOptions& options, const Settings& settings, const std::atomic<bool>& cancel,
                   const ProgressFn& progress);

// Report helpers shared by the GUI, the CLI and the MCP server.
std::wstring UsedBySummary(const ScanResult& r, const Finding& f);
std::wstring DescribeFinding(const ScanResult& r, const Finding& f);  // multi-line, CRLF
json::Value ToJson(const ScanResult& r);
bool SaveScan(ScanResult& r, std::wstring& error);  // %LOCALAPPDATA%\DevDiskCleaner\scans\<id>.json

}  // namespace ddc
