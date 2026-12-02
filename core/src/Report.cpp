#include <algorithm>
#include <map>
#include <set>

#include "ddc/Engine.h"
#include "ddc/Fs.h"
#include "ddc/ProjectIndex.h"
#include "ddc/Text.h"

namespace ddc {

namespace {

// Projects behind a list of references, most important first (work before personal, recent first).
std::vector<size_t> ProjectsOf(const ScanResult& r, const std::vector<size_t>& refs) {
    std::vector<size_t> projects;
    std::set<size_t> seen;
    for (size_t k : refs) {
        size_t p = r.references[k].project;
        if (p < r.projects.size() && seen.insert(p).second) projects.push_back(p);
    }
    std::sort(projects.begin(), projects.end(), [&](size_t a, size_t b) {
        const auto& pa = r.projects[a];
        const auto& pb = r.projects[b];
        if (pa.priority != pb.priority) return pa.priority < pb.priority;
        return pa.lastActivity > pb.lastActivity;
    });
    return projects;
}

std::wstring RelativeTo(const std::wstring& file, const std::wstring& base) {
    if (file.size() > base.size() + 1 && _wcsnicmp(file.c_str(), base.c_str(), base.size()) == 0)
        return file.substr(base.size() + 1);
    return file;
}

std::string U(const std::wstring& s) { return WideToUtf8(s); }

}  // namespace

std::wstring UsedBySummary(const ScanResult& r, const Finding& f) {
    auto projects = ProjectsOf(r, f.usedBy);
    if (!projects.empty()) {
        std::wstring s = r.projects[projects[0]].name;
        if (projects.size() > 1) s += L" +" + std::to_wstring(projects.size() - 1);
        return s;
    }
    if (f.newestOfTool) return L"сама програма (найновіша версія)";
    auto archived = ProjectsOf(r, f.usedByArchived);
    if (!archived.empty()) return L"лише архівним: " + r.projects[archived[0]].name;
    if (!f.owner.empty()) return f.owner;
    if (f.risk == Risk::Forbidden) return L"система / особисте";
    return L"нікому";
}

std::wstring DescribeFinding(const ScanResult& r, const Finding& f) {
    std::wstring s;
    auto line = [&](const std::wstring& t) { s += t + L"\r\n"; };
    line(f.name);
    line(L"Категорія: " + f.category + L"    Рівень: " + RiskLabel(f.risk));
    line(L"Розмір: " + FormatBytes(f.bytes) + L" (" + std::to_wstring(f.files) + L" файлів)" +
         (f.lastWrite ? L"    Остання зміна: " + FormatDate(f.lastWrite) : L""));
    for (const auto& p : f.paths) line(L"Шлях: " + p);
    line(std::wstring(L"Як прибрати: ") + ActionLabel(f.action) +
         (f.minAgeHours ? L" (лише файли, старші за " + std::to_wstring(f.minAgeHours) + L" год)" : L""));
    if (f.admin) line(L"Для очищення потрібні права адміністратора (Windows спитає дозвіл).");
    if (!f.description.empty()) {
        line(L"");
        line(L"Що це: " + f.description);
    }
    if (!f.hint.empty()) line(L"Як чистити правильно: " + f.hint);
    if (!f.note.empty()) line(L"Примітка: " + f.note);
    line(L"");

    auto describeRefs = [&](const std::vector<size_t>& refs, const wchar_t* title) {
        auto projects = ProjectsOf(r, refs);
        line(std::wstring(title) + L" (" + std::to_wstring(projects.size()) + L"):");
        for (size_t p : projects) {
            const auto& pi = r.projects[p];
            line(L"  * " + pi.name + L" [" + pi.rootLabel + L"], активність " + FormatDate(pi.lastActivity) +
                 (pi.archived ? L", архівний" : L""));
            int shown = 0, total = 0;
            for (size_t k : refs) {
                const auto& ref = r.references[k];
                if (ref.project != p) continue;
                ++total;
                if (shown >= 3) continue;
                ++shown;
                std::wstring what = ref.kind == RefKind::Token ? DescribeToken(ref.value) : ref.display;
                line(L"      " + RelativeTo(ref.sourceFile, pi.path) + L": " + ref.key + L" = " + what);
            }
            if (total > shown) line(L"      ... ще " + std::to_wstring(total - shown));
        }
    };
    if (!f.usedBy.empty()) describeRefs(f.usedBy, L"Кому потрібно");
    if (!f.usedByArchived.empty()) describeRefs(f.usedByArchived, L"Архівні проєкти, яким потрібно");
    if (f.usedBy.empty() && f.usedByArchived.empty()) {
        if (r.projects.empty())
            line(L"Папки проєктів не вибрано: натисни «Папки проєктів...», щоб програма знала, що потрібно твоїм проєктам.");
        else
            line(L"Жоден із " + std::to_wstring(r.projects.size()) + L" проєктів на це не посилається.");
    }
    return s;
}

json::Value ToJson(const ScanResult& r) {
    json::Value root = json::Value::MakeObject();
    root.set("id", U(r.id));
    root.set("startedAt", r.startedAt);
    root.set("durationMs", r.durationMs);
    root.set("cancelled", r.cancelled);

    json::Value disks = json::Value::MakeArray();
    for (const auto& d : r.disks) {
        json::Value o = json::Value::MakeObject();
        o.set("root", U(d.root));
        o.set("totalBytes", d.total);
        o.set("freeBytes", d.free);
        disks.push(std::move(o));
    }
    root.set("disks", std::move(disks));

    json::Value projects = json::Value::MakeArray();
    for (const auto& p : r.projects) {
        json::Value o = json::Value::MakeObject();
        o.set("name", U(p.name));
        o.set("path", U(p.path));
        o.set("root", U(p.rootLabel));
        o.set("priority", p.priority);
        o.set("lastActivity", U(FormatDate(p.lastActivity)));
        o.set("archived", p.archived);
        projects.push(std::move(o));
    }
    root.set("projects", std::move(projects));
    root.set("referenceCount", static_cast<uint64_t>(r.references.size()));

    auto refsJson = [&](const std::vector<size_t>& refs) {
        json::Value arr = json::Value::MakeArray();
        for (size_t k : refs) {
            const auto& ref = r.references[k];
            json::Value o = json::Value::MakeObject();
            o.set("project", U(r.projects[ref.project].name));
            o.set("file", U(ref.sourceFile));
            o.set("key", U(ref.key));
            o.set("value", U(ref.display));
            arr.push(std::move(o));
        }
        return arr;
    };

    json::Value findings = json::Value::MakeArray();
    for (const auto& f : r.findings) {
        json::Value o = json::Value::MakeObject();
        o.set("id", U(f.id));
        o.set("rule", U(f.ruleId));
        o.set("category", U(f.category));
        o.set("name", U(f.name));
        o.set("risk", U(RiskId(f.risk)));
        o.set("baseRisk", U(RiskId(f.baseRisk)));
        o.set("action", U(ActionId(f.action)));
        o.set("bytes", f.bytes);
        o.set("files", f.files);
        o.set("lastWrite", U(FormatDate(f.lastWrite)));
        json::Value paths = json::Value::MakeArray();
        for (const auto& p : f.paths) paths.push(U(p));
        o.set("paths", std::move(paths));
        o.set("usedBySummary", U(UsedBySummary(r, f)));
        o.set("usedBy", refsJson(f.usedBy));
        o.set("usedByArchived", refsJson(f.usedByArchived));
        if (!f.note.empty()) o.set("note", U(f.note));
        if (!f.description.empty()) o.set("description", U(f.description));
        if (!f.hint.empty()) o.set("hint", U(f.hint));
        o.set("admin", f.admin);
        o.set("accessDenied", f.accessDenied);
        findings.push(std::move(o));
    }
    root.set("findings", std::move(findings));

    json::Value warnings = json::Value::MakeArray();
    for (const auto& w : r.warnings) warnings.push(U(w));
    root.set("warnings", std::move(warnings));
    return root;
}

bool SaveScan(ScanResult& r, std::wstring& error) {
    std::wstring dir = AppDataDir() + L"\\scans";
    if (!EnsureDir(dir)) {
        error = L"Не вдалося створити " + dir;
        return false;
    }
    std::wstring file = dir + L"\\" + r.id + L".json";
    if (!WriteFileText(file, ToJson(r).dump(2) + "\n")) {
        error = L"Не вдалося записати " + file;
        return false;
    }
    r.savedTo = file;
    return true;
}

}  // namespace ddc
