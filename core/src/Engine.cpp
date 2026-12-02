#include "ddc/Engine.h"

#include <windows.h>

#include <algorithm>
#include <chrono>
#include <map>
#include <mutex>
#include <set>
#include <thread>
#include <unordered_map>

#include "ddc/Fs.h"
#include "ddc/ProjectIndex.h"
#include "ddc/Rules.h"
#include "ddc/Text.h"
#include "ddc/VsInventory.h"

namespace ddc {

namespace {

void ReplaceAll(std::wstring& s, const std::wstring& from, const std::wstring& to) {
    for (size_t pos = 0; (pos = s.find(from, pos)) != std::wstring::npos; pos += to.size()) s.replace(pos, from.size(), to);
}

std::wstring ApplyTemplate(const std::wstring& tpl, const std::wstring& path, bool lower = true) {
    if (tpl.empty()) return {};
    std::wstring name = LeafName(path);
    std::wstring bare = name.substr(0, name.find(L'@'));
    std::wstring out = tpl;
    ReplaceAll(out, L"{name}", name);
    ReplaceAll(out, L"{bareName}", bare);
    ReplaceAll(out, L"{parent}", ParentLeafName(path));
    return lower ? ToLower(out) : out;
}

bool HasWildcard(const std::wstring& s) { return s.find_first_of(L"*?") != std::wstring::npos; }

Finding FromRule(const Rule& rule) {
    Finding f;
    f.ruleId = rule.id;
    f.category = rule.category;
    f.name = rule.name;
    f.description = rule.description;
    f.hint = rule.hint;
    f.owner = rule.owner;
    f.baseRisk = rule.risk;
    f.risk = rule.risk;
    f.admin = rule.admin;
    f.minAgeHours = rule.minAgeHours;
    f.keepIfUsed = rule.keepIfUsed;
    f.action = rule.action;
    f.tokens = rule.tokens;
    f.exclude = rule.exclude;
    return f;
}

std::wstring Join(const std::vector<std::wstring>& items, const wchar_t* sep) {
    std::wstring out;
    for (const auto& s : items) {
        if (!out.empty()) out += sep;
        out += s;
    }
    return out;
}

void AddVsFindings(const Rule& rule, const std::vector<VsInstance>& instances, std::vector<Finding>& out) {
    if (rule.dynamic == L"vsInstances") {
        std::map<std::wstring, int> providers;
        for (const auto& vs : instances)
            for (const auto& ts : vs.toolsets) ++providers[ts];
        for (const auto& vs : instances) {
            Finding f = FromRule(rule);
            f.name = vs.displayName + L" " + vs.productDisplayVersion;
            f.paths = {vs.path};
            f.tokens.push_back(L"vsver:" + std::to_wstring(vs.major));
            std::vector<std::wstring> unique;
            for (const auto& ts : vs.toolsets) {
                if (providers[ts] == 1) {
                    unique.push_back(ts);
                    f.tokens.push_back(L"toolset:" + ts);
                }
            }
            f.note = L"Тулсети: " + Join(vs.toolsets, L", ") + L". Лише в цій VS: " +
                     (unique.empty() ? L"нічого" : Join(unique, L", ")) + L".";
            out.push_back(std::move(f));
        }
    } else if (rule.dynamic == L"msvc") {
        for (const auto& vs : instances) {
            for (const auto& mi : vs.msvc) {
                Finding f = FromRule(rule);
                f.name = L"MSVC " + mi.version + L" (" + (mi.family.empty() ? L"?" : mi.family) + L") у VS " + vs.year;
                f.paths = {mi.path};
                f.tokens.push_back(L"msvc:" + ToLower(mi.version));
                for (const auto& ts : mi.toolsets) f.tokens.push_back(L"toolset:" + ts);
                f.groupKey = L"msvc:" + mi.version;
                f.groupLabel = L"VS " + vs.year;
                if (!mi.isDefault)
                    f.note = L"Не основна версія свого тулсета у VS " + vs.year +
                             L": збірка бере її лише тоді, коли проєкт явно вказує цю версію (VCToolsVersion або шлях до cl.exe).";
                else if (!mi.toolsets.empty())
                    f.note = L"Основна версія для тулсетів " + Join(mi.toolsets, L", ") + L" у VS " + vs.year + L".";
                out.push_back(std::move(f));
            }
        }
    }
}

void Analyze(ScanResult& r) {
    std::vector<std::vector<std::wstring>> norm(r.findings.size());
    std::unordered_map<std::wstring, std::vector<size_t>> byToken;
    for (size_t i = 0; i < r.findings.size(); ++i) {
        for (const auto& p : r.findings[i].paths) norm[i].push_back(NormalizePath(p));
        for (const auto& t : r.findings[i].tokens) byToken[t].push_back(i);
    }
    auto link = [&](size_t findingIndex, size_t refIndex) {
        Finding& f = r.findings[findingIndex];
        const Reference& ref = r.references[refIndex];
        bool archived = ref.project < r.projects.size() && r.projects[ref.project].archived;
        (archived ? f.usedByArchived : f.usedBy).push_back(refIndex);
    };
    for (size_t k = 0; k < r.references.size(); ++k) {
        const Reference& ref = r.references[k];
        if (ref.kind == RefKind::Token) {
            auto it = byToken.find(ref.value);
            if (it != byToken.end())
                for (size_t i : it->second) link(i, k);
            continue;
        }
        for (size_t i = 0; i < r.findings.size(); ++i) {
            for (const auto& np : norm[i]) {
                if (PathIsUnder(ref.value, np)) {
                    link(i, k);
                    break;
                }
            }
        }
    }

    std::map<std::wstring, std::vector<size_t>> groups;
    for (size_t i = 0; i < r.findings.size(); ++i)
        if (!r.findings[i].groupKey.empty()) groups[r.findings[i].groupKey].push_back(i);

    for (size_t i = 0; i < r.findings.size(); ++i) {
        Finding& f = r.findings[i];
        auto addNote = [&](const std::wstring& n) { f.note += (f.note.empty() ? L"" : L" ") + n; };
        bool regenerable = (f.baseRisk == Risk::Safe || f.baseRisk == Risk::PackageCache) && !f.keepIfUsed;
        if (f.baseRisk == Risk::Forbidden) f.risk = Risk::Forbidden;
        else if (f.newestOfTool || (!f.usedBy.empty() && !regenerable)) f.risk = Risk::Used;
        else f.risk = f.baseRisk;
        // A cache that a project points into is still a cache: it comes back, the build just has to fetch it.
        if (regenerable && !f.usedBy.empty() && !f.newestOfTool)
            addNote(L"Проєкти посилаються сюди: після очищення інструмент скачає або збере це знову, можливо треба буде переконфігурувати проєкт.");
        if (f.keepIfUsed && !f.usedBy.empty())
            addNote(L"Потрібно проєктам: після видалення збірка скачає це знову, але лише з Інтернетом, і саме "
                    L"цієї версії вже може не бути.");
        if (f.usedBy.empty() && !f.usedByArchived.empty()) addNote(L"Потрібно лише архівним проєктам.");
        if (f.newestOfTool) addNote(L"Найновіша версія: нею користується сама програма.");
        if (f.accessDenied) addNote(L"До частини файлів немає доступу (потрібні права адміністратора), розмір може бути більшим.");
        if (!f.groupKey.empty()) {
            std::vector<std::wstring> others;
            for (size_t j : groups[f.groupKey])
                if (j != i) others.push_back(r.findings[j].groupLabel);
            if (!others.empty()) addNote(L"Дублікат: така сама версія є також у " + Join(others, L", ") + L".");
        }
    }
}

}  // namespace

ScanResult RunScan(const ScanOptions& options, const Settings& settings, const std::atomic<bool>& cancel,
                   const ProgressFn& progress) {
    using clock = std::chrono::steady_clock;
    auto t0 = clock::now();
    auto report = [&](int phase, size_t done, size_t total, const std::wstring& text) {
        if (progress) progress(ScanProgress{phase, done, total, text});
    };

    ScanResult r;
    r.startedAt = UnixNow();
    {
        SYSTEMTIME st;
        GetLocalTime(&st);
        wchar_t buf[64];
        swprintf_s(buf, L"scan-%04u%02u%02u-%02u%02u%02u", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                   st.wSecond);
        r.id = buf;
    }
    r.disks = GetDisks();

    std::vector<Rule> rules;
    std::wstring err;
    if (!LoadRules(options.rulesFile, rules, err)) {
        r.warnings.push_back(err);
        return r;
    }

    // 1. What do the projects refer to?
    if (options.indexProjects) {
        BuildProjectIndex(settings, r.projects, r.references, r.warnings, cancel,
                          [&](size_t d, size_t t, const std::wstring& cur) {
                              report(ScanProgress::Projects, d, t, L"Аналіз проєктів: " + cur);
                          });
    }
    if (cancel.load()) {
        r.cancelled = true;
        return r;
    }

    // 2. Rules -> candidate findings.
    std::vector<VsInstance> instances = FindVsInstances();
    std::set<std::wstring> seen;
    for (size_t ri = 0; ri < rules.size() && !cancel.load(); ++ri) {
        const Rule& rule = rules[ri];
        report(ScanProgress::Rules, ri, rules.size(), L"Пошук: " + rule.name);
        std::vector<Finding> made;
        if (!rule.dynamic.empty()) {
            AddVsFindings(rule, instances, made);
        } else {
            Finding grouped = FromRule(rule);
            for (const auto& pattern : rule.paths) {
                bool wild = HasWildcard(pattern);
                for (const auto& match : ExpandPattern(ExpandEnv(pattern), rule.kind)) {
                    if (!seen.insert(NormalizePath(match)).second) continue;  // first rule wins
                    if (!rule.each) {
                        grouped.paths.push_back(match);
                        continue;
                    }
                    Finding f = FromRule(rule);
                    f.paths = {match};
                    if (wild)
                        f.name = rule.name + L": " +
                                 (rule.nameTemplate.empty() ? LeafName(match) : ApplyTemplate(rule.nameTemplate, match, false));
                    std::wstring tok = ApplyTemplate(rule.tokenTemplate, match);
                    if (!tok.empty()) f.tokens.push_back(tok);
                    made.push_back(std::move(f));
                }
            }
            if (!rule.each && !grouped.paths.empty()) {
                if (grouped.paths.size() > 1) grouped.name += L" (" + std::to_wstring(grouped.paths.size()) + L")";
                made.push_back(std::move(grouped));
            }
            if (rule.keepNewest) {
                // Newest version within each parent folder (each Microchip pack, each MPLAB X install...).
                std::map<std::wstring, size_t> best;
                for (size_t i = 0; i < made.size(); ++i) {
                    if (made[i].paths.empty()) continue;
                    const std::wstring& p = made[i].paths[0];
                    std::wstring parent = NormalizePath(p.substr(0, p.find_last_of(L'\\')));
                    auto it = best.find(parent);
                    if (it == best.end()) best[parent] = i;
                    else if (CompareVersions(LeafName(p), LeafName(made[it->second].paths[0])) > 0) it->second = i;
                }
                for (const auto& kv : best) made[kv.second].newestOfTool = true;
            }
        }
        for (size_t i = 0; i < made.size(); ++i) {
            made[i].id = rule.id + L"#" + std::to_wstring(i);
            r.findings.push_back(std::move(made[i]));
        }
    }

    // 3. Sizes, in parallel. Progress is reported from this thread.
    {
        std::atomic<size_t> next{0}, done{0};
        std::mutex mu;
        std::wstring current;
        unsigned threads = std::max(2u, std::min(8u, std::thread::hardware_concurrency()));
        std::vector<std::thread> pool;
        for (unsigned t = 0; t < threads; ++t) {
            pool.emplace_back([&]() {
                for (;;) {
                    size_t i = next.fetch_add(1);
                    if (i >= r.findings.size() || cancel.load()) return;
                    Finding& f = r.findings[i];
                    {
                        std::lock_guard<std::mutex> lock(mu);
                        current = f.name;
                    }
                    for (const auto& p : f.paths) {
                        TreeSize ts = MeasurePath(p, f.exclude, &cancel);
                        f.bytes += ts.bytes;
                        f.files += ts.files;
                        f.lastWrite = std::max(f.lastWrite, ts.lastWrite);
                        f.accessDenied = f.accessDenied || ts.accessDenied;
                    }
                    done.fetch_add(1);
                }
            });
        }
        for (;;) {
            size_t d = done.load();
            std::wstring cur;
            {
                std::lock_guard<std::mutex> lock(mu);
                cur = current;
            }
            report(ScanProgress::Measure, d, r.findings.size(), L"Розмір: " + cur);
            if (d >= r.findings.size() || cancel.load()) break;
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        }
        for (auto& th : pool) th.join();
    }
    if (cancel.load()) {
        r.cancelled = true;
        return r;
    }

    // 4. Who needs what.
    report(ScanProgress::Analyze, 0, 1, L"Зіставлення з проєктами");
    r.findings.erase(std::remove_if(r.findings.begin(), r.findings.end(),
                                    [](const Finding& f) { return f.bytes == 0 && !f.accessDenied; }),
                     r.findings.end());
    Analyze(r);
    std::stable_sort(r.findings.begin(), r.findings.end(),
                     [](const Finding& a, const Finding& b) { return a.bytes > b.bytes; });
    report(ScanProgress::Analyze, 1, 1, L"Готово");
    r.durationMs = std::chrono::duration_cast<std::chrono::milliseconds>(clock::now() - t0).count();
    return r;
}

}  // namespace ddc
