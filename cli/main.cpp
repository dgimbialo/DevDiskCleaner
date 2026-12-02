// Console front end. Used for testing the core and by scripts / agents.
//   DevDiskCleanerCli scan [--root <folder>]... [--rules <file>] [--no-projects] [--min-mb <N>] [--json]
//   DevDiskCleanerCli discover [<folder>...]        find projects (default: every disk)
//   DevDiskCleanerCli roots [add <folder> [--label <text>] | remove <folder>]
#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

#include "ddc/Cleaner.h"
#include "ddc/Discovery.h"
#include "ddc/Engine.h"
#include "ddc/Fs.h"
#include "ddc/Rules.h"
#include "ddc/Text.h"

namespace {

void Print(const std::wstring& s) {
    HANDLE h = GetStdHandle(STD_OUTPUT_HANDLE);
    DWORD mode = 0;
    if (GetConsoleMode(h, &mode)) {
        DWORD written = 0;
        WriteConsoleW(h, s.c_str(), static_cast<DWORD>(s.size()), &written, nullptr);
    } else {
        std::string u = ddc::WideToUtf8(s);
        DWORD written = 0;
        WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &written, nullptr);
    }
}

void PrintErr(const std::wstring& s) {
    HANDLE h = GetStdHandle(STD_ERROR_HANDLE);
    DWORD mode = 0;
    DWORD written = 0;
    if (GetConsoleMode(h, &mode)) {
        WriteConsoleW(h, s.c_str(), static_cast<DWORD>(s.size()), &written, nullptr);
    } else {
        std::string u = ddc::WideToUtf8(s);
        WriteFile(h, u.data(), static_cast<DWORD>(u.size()), &written, nullptr);
    }
}

std::wstring Pad(std::wstring s, size_t width) {
    if (s.size() > width) return s.substr(0, width - 1) + L"~";
    s.append(width - s.size(), L' ');
    return s;
}

int Usage() {
    Print(L"DevDiskCleanerCli scan [--root <folder>]... [--rules <file>] [--no-projects] [--min-mb <N>] [--json]\n"
          L"DevDiskCleanerCli discover [<folder>...]\n"
          L"DevDiskCleanerCli roots [add <folder> [--label <text>] | remove <folder>]\n"
          L"DevDiskCleanerCli clean --plan <plan.json> [--result <result.json>]\n");
    return 2;
}

void PrintRoots(const ddc::Settings& s) {
    if (s.projectRoots.empty()) Print(L"Папки проєктів не вибрано.\n");
    for (const auto& r : s.projectRoots)
        Print(L"  " + std::to_wstring(r.priority) + L". " + r.path + L"  [" + r.label + L"]" +
              (ddc::IsDirectory(r.path) ? L"" : L"  (не знайдена)") + L"\n");
    Print(L"Файл: " + s.settingsFile + L"\n");
}

int Roots(int argc, wchar_t** argv) {
    std::wstring err;
    ddc::Settings s = ddc::LoadOrCreateSettings(err);
    if (!err.empty()) PrintErr(err + L"\n");
    if (argc == 2) {
        PrintRoots(s);
        return 0;
    }
    std::wstring cmd = argv[2];
    if (cmd == L"add" && argc >= 4) {
        std::wstring label;
        for (int i = 4; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--label") label = argv[++i];
        std::wstring reason;
        if (!ddc::AddProjectRoot(s, argv[3], label, reason)) {
            PrintErr(reason + L"\n");
            return 1;
        }
    } else if (cmd == L"remove" && argc == 4) {
        std::wstring norm = ddc::NormalizePath(argv[3]);
        size_t before = s.projectRoots.size();
        std::erase_if(s.projectRoots,
                      [&](const ddc::Settings::Root& r) { return ddc::NormalizePath(r.path) == norm; });
        if (s.projectRoots.size() == before) {
            PrintErr(L"Такої папки немає у списку.\n");
            return 1;
        }
    } else {
        return Usage();
    }
    if (!ddc::SaveSettings(s, err)) {
        PrintErr(err + L"\n");
        return 1;
    }
    PrintRoots(s);
    return 0;
}

int Discover(int argc, wchar_t** argv) {
    std::wstring err;
    ddc::Settings s = ddc::LoadOrCreateSettings(err);
    std::vector<std::wstring> starts;
    for (int i = 2; i < argc; ++i) starts.push_back(argv[i]);
    if (starts.empty())
        for (const auto& d : ddc::GetDisks()) starts.push_back(d.root);
    std::atomic<bool> cancel{false};
    ULONGLONG t0 = GetTickCount64();
    auto found = ddc::DiscoverProjects(starts, s, cancel, [](uint64_t n, const std::wstring& cur) {
        std::wstring line = L"\r" + std::to_wstring(n) + L" " + cur;
        if (line.size() > 110) line.resize(110);
        line.append(112 - line.size(), L' ');
        PrintErr(line);
    });
    PrintErr(L"\n");
    for (const auto& f : found) {
        Print(f.path + L"  (" + std::to_wstring(f.projects.size()) + L" проєктів, активність " +
              ddc::FormatDate(f.lastActivity) + L")" +
              (f.coveredBy.empty() ? L"" : L"  вже входить у " + f.coveredBy) + L"\n");
        size_t shown = 0;
        for (const auto& p : f.projects) {
            if (++shown > 5) {
                Print(L"    ... ще " + std::to_wstring(f.projects.size() - 5) + L"\n");
                break;
            }
            Print(L"    " + ddc::LeafName(p.path) + L"  [" + p.marker + L"]  " + ddc::FormatDate(p.lastActivity) +
                  L"\n");
        }
    }
    wchar_t buf[96];
    swprintf_s(buf, L"\nЗнайдено папок з проєктами: %zu за %.1f с\n", found.size(), (GetTickCount64() - t0) / 1000.0);
    Print(buf);
    return 0;
}

// Runs a cleaning plan written by the window (used for the items that need administrator rights:
// the window starts this command elevated and reads the result file).
int Clean(int argc, wchar_t** argv) {
    std::wstring planFile, resultFile;
    for (int i = 2; i + 1 < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--plan") planFile = argv[++i];
        else if (a == L"--result") resultFile = argv[++i];
    }
    if (planFile.empty()) return Usage();
    std::string text;
    if (!ddc::ReadFileText(planFile, text)) {
        PrintErr(L"Не вдалося прочитати план: " + planFile + L"\n");
        return 1;
    }
    ddc::CleanPlan plan;
    std::wstring err;
    try {
        if (!ddc::PlanFromJson(ddc::json::Value::parse(text), plan, err)) {
            PrintErr(err + L"\n");
            return 1;
        }
    } catch (const ddc::json::ParseError& e) {
        PrintErr(L"План пошкоджений: " + ddc::Utf8ToWide(e.what()) + L"\n");
        return 1;
    }
    std::atomic<bool> cancel{false};
    ddc::CleanResult r = ddc::RunClean(plan, cancel, [](const ddc::CleanProgress& p) {
        std::wstring line = L"\r[" + std::to_wstring(p.item) + L"/" + std::to_wstring(p.items) + L"] " +
                            ddc::FormatBytes(p.bytes) + L" " + p.current;
        if (line.size() > 110) line.resize(110);
        line.append(112 - line.size(), L' ');
        PrintErr(line);
    });
    PrintErr(L"\n");
    for (const auto& it : r.items) {
        Print((it.done ? L"[виконано] " : L"[пропущено] ") + it.name + L": " + ddc::FormatBytes(it.freedBytes) +
              (it.failedFiles ? L", не вдалося " + std::to_wstring(it.failedFiles) : L"") +
              (it.note.empty() ? L"" : L"  (" + it.note + L")") + L"\n");
    }
    Print(L"Звільнено: " + ddc::FormatBytes(r.freedBytes) + L"\nЖурнал: " + r.logFile + L"\n");
    if (!resultFile.empty() && !ddc::WriteFileText(resultFile, ddc::ResultToJson(r).dump(2) + "\n")) {
        PrintErr(L"Не вдалося записати " + resultFile + L"\n");
        return 1;
    }
    return 0;
}

}  // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc >= 2 && std::wstring(argv[1]) == L"clean") return Clean(argc, argv);
    if (argc >= 2 && std::wstring(argv[1]) == L"roots") return Roots(argc, argv);
    if (argc >= 2 && std::wstring(argv[1]) == L"discover") return Discover(argc, argv);
    if (argc < 2 || std::wstring(argv[1]) != L"scan") return Usage();

    ddc::ScanOptions opt;
    opt.rulesFile = ddc::ExeDir() + L"\\rules.json";
    uint64_t minBytes = 1ull << 20;
    bool asJson = false;
    std::vector<std::wstring> roots;
    for (int i = 2; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--root" && i + 1 < argc) roots.push_back(argv[++i]);
        else if (a == L"--rules" && i + 1 < argc) opt.rulesFile = argv[++i];
        else if (a == L"--no-projects") opt.indexProjects = false;
        else if (a == L"--min-mb" && i + 1 < argc) minBytes = static_cast<uint64_t>(_wtoi64(argv[++i])) << 20;
        else if (a == L"--json") asJson = true;
        else return Usage();
    }

    std::wstring err;
    ddc::Settings settings = ddc::LoadOrCreateSettings(err);
    if (!err.empty()) PrintErr(err + L"\n");
    if (!roots.empty()) {  // only for this run, settings.json is not changed
        settings.projectRoots.clear();
        for (const auto& r : roots) {
            std::wstring reason;
            if (!ddc::AddProjectRoot(settings, r, L"", reason)) PrintErr(r + L": " + reason + L"\n");
        }
    }

    std::atomic<bool> cancel{false};
    int lastPhase = 0;
    ddc::ScanResult r = ddc::RunScan(opt, settings, cancel, [&](const ddc::ScanProgress& p) {
        if (p.phase != lastPhase) {
            lastPhase = p.phase;
            PrintErr(L"\n");
        }
        wchar_t buf[64];
        swprintf_s(buf, L"\r[%d] %zu/%zu ", p.phase, p.done, p.total);
        std::wstring line = std::wstring(buf) + p.text;
        if (line.size() > 110) line.resize(110);
        line.append(112 - line.size(), L' ');
        PrintErr(line);
    });
    PrintErr(L"\n");
    ddc::SaveScan(r, err);

    if (asJson) {
        std::string out = ddc::ToJson(r).dump(2) + "\n";
        DWORD written = 0;
        WriteFile(GetStdHandle(STD_OUTPUT_HANDLE), out.data(), static_cast<DWORD>(out.size()), &written, nullptr);
        return 0;
    }

    for (const auto& w : r.warnings) Print(L"! " + w + L"\n");
    uint64_t total = 0;
    for (const auto& f : r.findings) {
        if (f.bytes < minBytes) continue;
        Print(Pad(ddc::RiskLabel(f.risk), 20) + Pad(ddc::FormatGB(f.bytes), 8) + Pad(f.category, 22) +
              Pad(f.name, 58) + ddc::UsedBySummary(r, f) + L"\n");
        if (f.risk != ddc::Risk::Used && f.risk != ddc::Risk::Forbidden) total += f.bytes;
    }
    wchar_t buf[256];
    swprintf_s(buf, L"\nПроєктів: %zu, посилань: %zu, знахідок: %zu, час: %.1f с\n", r.projects.size(),
               r.references.size(), r.findings.size(), r.durationMs / 1000.0);
    Print(buf);
    Print(L"Без червоних і заборонених (з перекриттями): " + ddc::FormatBytes(total) + L"\n");
    if (!r.savedTo.empty()) Print(L"Збережено: " + r.savedTo + L"\n");
    return 0;
}
