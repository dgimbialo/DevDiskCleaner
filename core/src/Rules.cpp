#include "ddc/Rules.h"

#include <algorithm>

#include "ddc/Discovery.h"
#include "ddc/Fs.h"
#include "ddc/Json.h"
#include "ddc/Text.h"

namespace ddc {

namespace {

std::wstring W(const json::Value& v) { return Utf8ToWide(v.asString()); }

std::vector<std::wstring> StringList(const json::Value& v, bool lower) {
    std::vector<std::wstring> out;
    if (v.isString()) {
        out.push_back(lower ? ToLower(W(v)) : W(v));
        return out;
    }
    for (const auto& item : v.items())
        if (item.isString()) out.push_back(lower ? ToLower(W(item)) : W(item));
    return out;
}

}  // namespace

bool LoadRules(const std::wstring& file, std::vector<Rule>& out, std::wstring& error) {
    out.clear();
    std::string text;
    if (!ReadFileText(file, text)) {
        error = L"Не вдалося прочитати файл правил: " + file;
        return false;
    }
    json::Value root;
    try {
        root = json::Value::parse(text);
    } catch (const json::ParseError& e) {
        error = L"Помилка в " + file + L": " + Utf8ToWide(e.what());
        return false;
    }
    for (const auto& r : root["rules"].items()) {
        Rule rule;
        rule.id = W(r["id"]);
        rule.category = W(r["category"]);
        rule.name = W(r["name"]);
        rule.description = W(r["description"]);
        rule.hint = W(r["hint"]);
        rule.owner = W(r["owner"]);
        rule.nameTemplate = W(r["nameTemplate"]);
        rule.paths = StringList(r["paths"], false);
        rule.exclude = StringList(r["exclude"], true);
        rule.tokens = StringList(r["tokens"], true);
        rule.tokenTemplate = W(r["tokenTemplate"]);
        rule.dynamic = W(r["dynamic"]);
        rule.each = r["each"].asBool(true);
        rule.keepNewest = r["keepNewest"].asBool(false);
    rule.keepIfUsed = r["keepIfUsed"].asBool(false);
        rule.admin = r["admin"].asBool(false);
        rule.minAgeHours = static_cast<int>(r["minAgeHours"].asNumber(0));
        std::wstring kind = W(r["type"]);
        if (kind == L"dir") rule.kind = Rule::Kind::Dir;
        else if (kind == L"file") rule.kind = Rule::Kind::File;
        std::wstring action = W(r["action"]);
        if (!action.empty() && !ParseAction(action, rule.action)) {
            error = L"Правило " + rule.id + L": невідома дія '" + action + L"'";
            return false;
        }
        std::wstring risk = W(r["risk"]);
        if (!ParseRisk(risk, rule.risk)) {
            error = L"Правило " + rule.id + L": невідомий рівень ризику '" + risk + L"'";
            return false;
        }
        if (rule.id.empty() || (rule.paths.empty() && rule.dynamic.empty())) {
            error = L"Правило без id або без paths: " + rule.name;
            return false;
        }
        out.push_back(std::move(rule));
    }
    if (out.empty()) {
        error = L"У файлі правил немає жодного правила: " + file;
        return false;
    }
    return true;
}

Settings DefaultSettings() {
    Settings s;  // no project folders: the user picks them, or lets the app find them, on first run
    s.skipDirNames = {L"node_modules", L".git", L".svn", L".hg", L"vcpkg_installed", L"buildtrees",
                      L"packages", L"_deps", L".vs", L"ipch", L".pio", L".venv", L"venv", L"__pycache__",
                      L"target", L".claude", L".idea", L".gradle", L".next", L"obj", L"x64", L"win32"};
    return s;
}

Settings LoadOrCreateSettings(std::wstring& error) {
    Settings s = DefaultSettings();
    s.settingsFile = AppDataDir() + L"\\settings.json";
    std::string text;
    if (!ReadFileText(s.settingsFile, text)) {
        SaveSettings(s, error);
        return s;
    }
    try {
        json::Value root = json::Value::parse(text);
        if (root["projectRoots"].isArray()) {
            s.projectRoots.clear();
            for (const auto& r : root["projectRoots"].items()) {
                Settings::Root root2;
                root2.path = W(r["path"]);
                root2.label = W(r["label"]);
                root2.priority = static_cast<int>(r["priority"].asInt(1));
                if (!root2.path.empty()) s.projectRoots.push_back(root2);
            }
        }
        if (root["skipDirNames"].isArray()) s.skipDirNames = StringList(root["skipDirNames"], true);
        s.archivedProjects = StringList(root["archivedProjects"], true);
    } catch (const json::ParseError& e) {
        error = L"Помилка в " + s.settingsFile + L": " + Utf8ToWide(e.what()) + L". Використано типові налаштування.";
    }
    return s;
}

bool AddProjectRoot(Settings& s, const std::wstring& path, const std::wstring& label, std::wstring& reason) {
    std::wstring clean = Trim(path);
    while (clean.size() > 3 && (clean.back() == L'\\' || clean.back() == L'/')) clean.pop_back();
    if (clean.empty()) {
        reason = L"Порожній шлях.";
        return false;
    }
    if (!IsDirectory(clean)) {
        reason = L"Папка не існує: " + clean;
        return false;
    }
    if (IsTooBroadForRoot(clean)) {
        reason = L"Це цілий диск або профіль користувача: кожна його підпапка (AppData теж) стала б \"проєктом\". "
                 L"Вибери папку, де лежать саме проєкти, або скористайся пошуком проєктів.";
        return false;
    }
    std::wstring norm = NormalizePath(clean);
    int priority = 0;
    for (const auto& r : s.projectRoots) {
        std::wstring other = NormalizePath(r.path);
        if (other == norm) {
            reason = L"Ця папка вже є у списку.";
            return false;
        }
        if (PathIsUnder(norm, other)) {
            reason = L"Ця папка вже входить у " + r.path + L".";
            return false;
        }
        priority = (std::max)(priority, r.priority);
    }
    Settings::Root root;
    root.path = clean;
    root.label = label.empty() ? LeafName(clean) : label;
    root.priority = priority + 1;
    s.projectRoots.push_back(root);
    return true;
}

bool SaveSettings(const Settings& s, std::wstring& error) {
    json::Value root = json::Value::MakeObject();
    json::Value roots = json::Value::MakeArray();
    for (const auto& r : s.projectRoots) {
        json::Value o = json::Value::MakeObject();
        o.set("path", WideToUtf8(r.path));
        o.set("label", WideToUtf8(r.label));
        o.set("priority", r.priority);
        roots.push(std::move(o));
    }
    root.set("projectRoots", std::move(roots));
    json::Value skip = json::Value::MakeArray();
    for (const auto& n : s.skipDirNames) skip.push(WideToUtf8(n));
    root.set("skipDirNames", std::move(skip));
    json::Value archived = json::Value::MakeArray();
    for (const auto& n : s.archivedProjects) archived.push(WideToUtf8(n));
    root.set("archivedProjects", std::move(archived));

    std::wstring file = s.settingsFile.empty() ? AppDataDir() + L"\\settings.json" : s.settingsFile;
    if (!EnsureDir(AppDataDir()) || !WriteFileText(file, root.dump(2) + "\n")) {
        error = L"Не вдалося записати " + file;
        return false;
    }
    return true;
}

}  // namespace ddc
