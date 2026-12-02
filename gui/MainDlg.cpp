#include "MainDlg.h"

#include "CleanDlg.h"
#include "Colors.h"
#include "FoldersDlg.h"

#include <shellapi.h>

#include <algorithm>
#include <map>
#include <set>

#include <ddc/Fs.h>
#include <ddc/Rules.h>
#include <ddc/Text.h>

namespace {

constexpr UINT WM_SCAN_PROGRESS = WM_APP + 1;
constexpr UINT WM_SCAN_DONE = WM_APP + 2;
constexpr UINT WM_CHECK_ROOTS = WM_APP + 3;
constexpr UINT WM_CLEAN_PROGRESS = WM_APP + 4;
constexpr UINT WM_CLEAN_DONE = WM_APP + 5;
constexpr uint64_t kMinBytesShown = 1ull << 20;

struct CleanOutcome {
    ddc::CleanResult result;
    std::map<std::wstring, uint64_t> newSizes;  // finding id -> size after cleaning
};

// Runs the items that need administrator rights: the console tool, started elevated (one UAC
// prompt), reads the plan file and writes a result file.
void RunElevated(const ddc::CleanPlan& plan, const std::wstring& cli, HWND hwnd, ddc::CleanResult& result) {
    auto fail = [&](const std::wstring& why) {
        for (const auto& it : plan.items) {
            ddc::CleanItemResult r;
            r.id = it.id;
            r.name = it.name;
            r.action = it.action;
            r.note = why;
            result.items.push_back(std::move(r));
        }
    };
    std::wstring dir = ddc::AppDataDir() + L"\\plans";
    if (!ddc::EnsureDir(dir)) return fail(L"не вдалося створити " + dir);
    std::wstring stamp = std::to_wstring(GetTickCount64());
    std::wstring planFile = dir + L"\\plan-" + stamp + L".json";
    std::wstring resultFile = dir + L"\\result-" + stamp + L".json";
    if (!ddc::PathExists(cli)) return fail(L"не знайдено " + cli);
    if (!ddc::WriteFileText(planFile, ddc::PlanToJson(plan).dump(2) + "\n")) return fail(L"не вдалося записати план");

    std::wstring params = L"clean --plan \"" + planFile + L"\" --result \"" + resultFile + L"\"";
    SHELLEXECUTEINFOW sei{};
    sei.cbSize = sizeof(sei);
    sei.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
    sei.hwnd = hwnd;
    sei.lpVerb = L"runas";
    sei.lpFile = cli.c_str();
    sei.lpParameters = params.c_str();
    sei.nShow = SW_HIDE;
    if (!ShellExecuteExW(&sei) || !sei.hProcess) {
        DWORD e = GetLastError();
        DeleteFileW(planFile.c_str());
        return fail(e == ERROR_CANCELLED ? L"не виконано: дозвіл адміністратора не надано"
                                         : L"не вдалося запустити від імені адміністратора");
    }
    WaitForSingleObject(sei.hProcess, INFINITE);
    CloseHandle(sei.hProcess);
    std::string text;
    if (!ddc::ReadFileText(resultFile, text)) {
        fail(L"частина з правами адміністратора не повернула результат");
    } else {
        try {
            ddc::CleanResult r = ddc::ResultFromJson(ddc::json::Value::parse(text));
            for (auto& it : r.items) result.items.push_back(std::move(it));
            result.freedBytes += r.freedBytes;
            if (!r.logFile.empty()) result.logFile += (result.logFile.empty() ? L"" : L"; ") + r.logFile;
        } catch (const ddc::json::ParseError&) {
            fail(L"результат частини з правами адміністратора пошкоджений");
        }
    }
    DeleteFileW(planFile.c_str());
    DeleteFileW(resultFile.c_str());
}

enum Column { ColRisk, ColCategory, ColName, ColSize, ColUsedBy, ColPath, ColDate };

struct FilterItem {
    const wchar_t* label;
    int mode;  // -1 all, -2 everything except used/forbidden, otherwise a Risk value
};
const FilterItem kFilters[] = {
    {L"Усі знахідки", -1},
    {L"Можна чистити (без червоних і сірих)", -2},
    {L"Безпечно", static_cast<int>(ddc::Risk::Safe)},
    {L"Кеш пакетів", static_cast<int>(ddc::Risk::PackageCache)},
    {L"Не використовується", static_cast<int>(ddc::Risk::Unused)},
    {L"Використовується проєктами", static_cast<int>(ddc::Risk::Used)},
    {L"Заборонено", static_cast<int>(ddc::Risk::Forbidden)},
};

int Cmp(uint64_t a, uint64_t b) { return a < b ? -1 : (a > b ? 1 : 0); }

}  // namespace

BEGIN_MESSAGE_MAP(CMainDlg, CDialogEx)
    ON_WM_SIZE()
    ON_WM_GETMINMAXINFO()
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_SCAN, &CMainDlg::OnScan)
    ON_BN_CLICKED(IDC_STOP, &CMainDlg::OnStop)
    ON_BN_CLICKED(IDC_FOLDERS, &CMainDlg::OnFolders)
    ON_MESSAGE(WM_CHECK_ROOTS, &CMainDlg::OnCheckRoots)
    ON_BN_CLICKED(IDC_OPENFOLDER, &CMainDlg::OnOpenFolder)
    ON_CBN_SELCHANGE(IDC_FILTER, &CMainDlg::OnFilterChange)
    ON_NOTIFY(LVN_ITEMCHANGED, IDC_LIST, &CMainDlg::OnListItemChanged)
    ON_NOTIFY(NM_CUSTOMDRAW, IDC_LIST, &CMainDlg::OnListCustomDraw)
    ON_NOTIFY(LVN_COLUMNCLICK, IDC_LIST, &CMainDlg::OnListColumnClick)
    ON_NOTIFY(NM_DBLCLK, IDC_LIST, &CMainDlg::OnListDblClk)
    ON_MESSAGE(WM_SCAN_PROGRESS, &CMainDlg::OnScanProgress)
    ON_MESSAGE(WM_SCAN_DONE, &CMainDlg::OnScanDone)
    ON_BN_CLICKED(IDC_CLEAN, &CMainDlg::OnClean)
    ON_MESSAGE(WM_CLEAN_PROGRESS, &CMainDlg::OnCleanProgress)
    ON_MESSAGE(WM_CLEAN_DONE, &CMainDlg::OnCleanDone)
END_MESSAGE_MAP()

CMainDlg::CMainDlg(CWnd* parent) : CDialogEx(IDD_MAIN, parent) {}

CMainDlg::~CMainDlg() {
    m_cancel = true;
    if (m_worker.joinable()) m_worker.join();
}

void CMainDlg::DoDataExchange(CDataExchange* pDX) {
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_LIST, m_list);
    DDX_Control(pDX, IDC_PROGRESS, m_progress);
    DDX_Control(pDX, IDC_FILTER, m_filter);
    DDX_Control(pDX, IDC_DETAILS, m_details);
}

int CMainDlg::S(int px) const {
    UINT dpi = m_hWnd ? GetDpiForWindow(m_hWnd) : 96;
    return MulDiv(px, static_cast<int>(dpi ? dpi : 96), 96);
}

BOOL CMainDlg::OnInitDialog() {
    CDialogEx::OnInitDialog();

    // Window and taskbar icon, in the sizes this screen uses (kept for the life of the process).
    HINSTANCE res = AfxGetResourceHandle();
    static HICON bigIcon = static_cast<HICON>(LoadImageW(res, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
    static HICON smallIcon = static_cast<HICON>(LoadImageW(res, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
    SetIcon(bigIcon, TRUE);
    SetIcon(smallIcon, FALSE);

    SetWindowText(L"DevDiskCleaner 0.2: чистильник диска C для розробника");
    SetDlgItemText(IDC_SCAN, L"Scan");
    SetDlgItemText(IDC_STOP, L"Стоп");
    SetDlgItemText(IDC_FOLDERS, L"Папки проєктів...");
    SetDlgItemText(IDC_OPENFOLDER, L"Відкрити папку");
    SetDlgItemText(IDC_CLEAN, L"Очистити вибране...");
    GetDlgItem(IDC_STOP)->EnableWindow(FALSE);

    m_list.SetExtendedStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_DOUBLEBUFFER |
                            LVS_EX_LABELTIP);
    m_list.InsertColumn(ColRisk, L"Рівень", LVCFMT_LEFT, S(150));
    m_list.InsertColumn(ColCategory, L"Категорія", LVCFMT_LEFT, S(140));
    m_list.InsertColumn(ColName, L"Назва", LVCFMT_LEFT, S(340));
    m_list.InsertColumn(ColSize, L"ГБ", LVCFMT_RIGHT, S(70));
    m_list.InsertColumn(ColUsedBy, L"Кому потрібно", LVCFMT_LEFT, S(190));
    m_list.InsertColumn(ColPath, L"Шлях", LVCFMT_LEFT, S(420));
    m_list.InsertColumn(ColDate, L"Змінено", LVCFMT_LEFT, S(90));

    for (const auto& f : kFilters) m_filter.AddString(f.label);
    m_filter.SetCurSel(0);
    m_progress.SetRange32(0, 1000);

    UpdateDisks();
    SetDlgItemText(IDC_STATUS, L"Натисни Scan. Сканування лише читає диск; видаляє тільки «Очистити вибране» "
                               L"після підтвердження.");
    ShowOverview();

    // Start at a comfortable size, centred.
    CRect work;
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0);
    int w = (std::min)(S(1400), work.Width() - S(40)), h = (std::min)(S(860), work.Height() - S(40));
    SetWindowPos(nullptr, work.left + (work.Width() - w) / 2, work.top + (work.Height() - h) / 2, w, h, SWP_NOZORDER);
    CRect rc;
    GetClientRect(&rc);
    Layout(rc.Width(), rc.Height());
    GetDlgItem(IDC_SCAN)->SetFocus();
    PostMessage(WM_CHECK_ROOTS);  // after the window is shown
    return FALSE;  // focus set explicitly
}

void CMainDlg::MoveCtrl(int id, int x, int y, int w, int h) {
    if (CWnd* c = GetDlgItem(id)) c->MoveWindow(x, y, (std::max)(w, 1), (std::max)(h, 1), FALSE);
}

void CMainDlg::Layout(int cx, int cy) {
    if (!m_list.GetSafeHwnd()) return;
    const int m = S(10), gap = S(6), bh = S(30);
    int x = m, y = m;
    MoveCtrl(IDC_SCAN, x, y, S(110), bh);
    x += S(110) + gap;
    MoveCtrl(IDC_STOP, x, y, S(80), bh);
    x += S(80) + gap;
    MoveCtrl(IDC_FOLDERS, x, y, S(150), bh);
    x += S(150) + gap;
    MoveCtrl(IDC_FILTER, x, y + S(3), S(300), S(300));
    x += S(300) + gap * 2;
    MoveCtrl(IDC_DISKS, x, y + S(7), cx - x - m, S(22));
    y += bh + gap;
    MoveCtrl(IDC_PROGRESS, m, y, cx - 2 * m, S(12));
    y += S(12) + gap;
    MoveCtrl(IDC_STATUS, m, y, cx - 2 * m, S(22));
    y += S(22) + gap / 2;

    int bottomY = cy - m - bh;
    int detailsH = (std::max)(S(170), cy / 4);
    int detailsY = bottomY - gap - detailsH;
    MoveCtrl(IDC_LIST, m, y, cx - 2 * m, detailsY - gap - y);
    MoveCtrl(IDC_DETAILS, m, detailsY, cx - 2 * m, detailsH);
    MoveCtrl(IDC_SUMMARY, m, bottomY + S(7), cx - 2 * m - S(440), S(22));
    MoveCtrl(IDC_OPENFOLDER, cx - m - S(430), bottomY, S(160), bh);
    MoveCtrl(IDC_CLEAN, cx - m - S(260), bottomY, S(260), bh);
    Invalidate();
}

void CMainDlg::OnSize(UINT type, int cx, int cy) {
    CDialogEx::OnSize(type, cx, cy);
    if (type != SIZE_MINIMIZED) Layout(cx, cy);
}

void CMainDlg::OnGetMinMaxInfo(MINMAXINFO* mmi) {
    mmi->ptMinTrackSize = CPoint(S(900), S(600));
    CDialogEx::OnGetMinMaxInfo(mmi);
}

void CMainDlg::UpdateDisks() {
    std::wstring text;
    for (const auto& d : ddc::GetDisks()) {
        if (!text.empty()) text += L"      ";
        text += d.root.substr(0, 2) + L" вільно " + ddc::FormatBytes(d.free) + L" з " + ddc::FormatBytes(d.total);
    }
    SetDlgItemText(IDC_DISKS, text.c_str());
}

void CMainDlg::SetScanning(bool on) {
    m_scanning = on;
    GetDlgItem(IDC_SCAN)->EnableWindow(!on);
    GetDlgItem(IDC_STOP)->EnableWindow(on);
    GetDlgItem(IDC_FOLDERS)->EnableWindow(!on);
    GetDlgItem(IDC_CLEAN)->EnableWindow(!on && m_result && !EffectiveSelection().empty());
    if (on) m_progress.SetPos(0);
}

void CMainDlg::OnScan() {
    if (m_scanning) return;
    if (m_worker.joinable()) m_worker.join();
    m_cancel = false;
    SetScanning(true);
    SetDlgItemText(IDC_STATUS, L"Сканування...");

    std::wstring err;
    ddc::Settings settings = ddc::LoadOrCreateSettings(err);
    ddc::ScanOptions options;
    options.rulesFile = ddc::ExeDir() + L"\\rules.json";
    HWND hwnd = GetSafeHwnd();

    m_worker = std::thread([this, hwnd, options, settings]() {
        int lastPhase = 0;
        ULONGLONG lastPost = 0;
        auto onProgress = [&](const ddc::ScanProgress& p) {
            ULONGLONG now = GetTickCount64();
            if (p.phase == lastPhase && now - lastPost < 100) return;
            lastPhase = p.phase;
            lastPost = now;
            auto* copy = new ddc::ScanProgress(p);
            if (!::PostMessageW(hwnd, WM_SCAN_PROGRESS, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
        };
        auto result = std::make_unique<ddc::ScanResult>(ddc::RunScan(options, settings, m_cancel, onProgress));
        std::wstring saveErr;
        if (!result->cancelled && !ddc::SaveScan(*result, saveErr)) result->warnings.push_back(saveErr);
        if (::PostMessageW(hwnd, WM_SCAN_DONE, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
    });
}

LRESULT CMainDlg::OnCheckRoots(WPARAM, LPARAM) {
    std::wstring err;
    ddc::Settings settings = ddc::LoadOrCreateSettings(err);
    if (!settings.projectRoots.empty()) return 0;
    // A modal dialog becomes visible only when its queue first goes idle: show it before asking.
    ShowWindow(SW_SHOW);
    UpdateWindow();
    if (MessageBox(L"Щоб програма знала, які SDK, компілятори і бібліотеки потрібні твоїм проєктам (і не "
                   L"запропонувала їх видалити), вкажи папки, де лежать проєкти. Можна вибрати вручну або дати "
                   L"програмі знайти їх на дисках.\n\nВибрати папки зараз?",
                   L"Папки з проєктами", MB_YESNO | MB_ICONQUESTION) == IDYES)
        OnFolders();
    return 0;
}

void CMainDlg::OnFolders() {
    if (m_scanning) return;
    std::wstring err;
    CFoldersDlg dlg(ddc::LoadOrCreateSettings(err), this);
    if (dlg.DoModal() != IDOK) return;
    if (dlg.Changed()) {
        OnScan();  // other projects: other things they need
    } else if (!m_result) {
        ShowOverview();
    }
}

void CMainDlg::OnStop() {
    m_cancel = true;
    SetDlgItemText(IDC_STATUS, L"Зупиняю...");
}

LRESULT CMainDlg::OnScanProgress(WPARAM, LPARAM lParam) {
    std::unique_ptr<ddc::ScanProgress> p(reinterpret_cast<ddc::ScanProgress*>(lParam));
    // Phase weights on the bar: projects 35%, rules 5%, sizes 58%, analysis 2%.
    static const int base[] = {0, 0, 350, 400, 980};
    static const int span[] = {0, 350, 50, 580, 20};
    int phase = std::clamp(p->phase, 1, 4);
    double frac = p->total ? static_cast<double>(p->done) / static_cast<double>(p->total) : 0.0;
    m_progress.SetPos(base[phase] + static_cast<int>(span[phase] * (std::min)(frac, 1.0)));
    wchar_t buf[64];
    swprintf_s(buf, L"Етап %d з 4 (%zu/%zu): ", phase, p->done, p->total);
    SetDlgItemText(IDC_STATUS, (buf + p->text).c_str());
    return 0;
}

LRESULT CMainDlg::OnScanDone(WPARAM, LPARAM lParam) {
    std::unique_ptr<ddc::ScanResult> r(reinterpret_cast<ddc::ScanResult*>(lParam));
    if (m_worker.joinable()) m_worker.join();
    SetScanning(false);
    UpdateDisks();

    if (r->cancelled) {
        m_progress.SetPos(0);
        SetDlgItemText(IDC_STATUS, L"Сканування зупинено.");
        return 0;
    }
    m_result = std::move(r);
    m_checked.assign(m_result->findings.size(), 0);
    for (size_t i = 0; i < m_result->findings.size(); ++i)
        m_checked[i] = m_result->findings[i].risk == ddc::Risk::Safe ? 1 : 0;
    m_progress.SetPos(1000);

    wchar_t buf[256];
    swprintf_s(buf, L"Готово за %.0f с. Знахідок: %zu, проєктів: %zu, посилань у проєктах: %zu.",
               m_result->durationMs / 1000.0, m_result->findings.size(), m_result->projects.size(),
               m_result->references.size());
    std::wstring status = buf;
    if (!m_result->savedTo.empty()) status += L" Збережено: " + m_result->savedTo;
    for (const auto& w : m_result->warnings) status += L"  Увага: " + w;
    SetDlgItemText(IDC_STATUS, status.c_str());
    Populate();
    ShowOverview();
    return 0;
}

bool CMainDlg::PassesFilter(const ddc::Finding& f) const {
    if (f.bytes < kMinBytesShown && !f.accessDenied) return false;
    int sel = m_filter.GetCurSel();
    int mode = sel >= 0 && sel < static_cast<int>(std::size(kFilters)) ? kFilters[sel].mode : -1;
    if (mode == -1) return true;
    if (mode == -2) return f.risk != ddc::Risk::Used && f.risk != ddc::Risk::Forbidden;
    return static_cast<int>(f.risk) == mode;
}

void CMainDlg::Populate() {
    m_populating = true;
    m_list.SetRedraw(FALSE);
    m_list.DeleteAllItems();
    if (m_result) {
        const auto& fs = m_result->findings;
        std::vector<size_t> rows;
        for (size_t i = 0; i < fs.size(); ++i)
            if (PassesFilter(fs[i])) rows.push_back(i);

        auto key = [&](size_t a, size_t b) -> int {
            const auto& fa = fs[a];
            const auto& fb = fs[b];
            switch (m_sortColumn) {
            case ColRisk: return static_cast<int>(fa.risk) - static_cast<int>(fb.risk);
            case ColCategory: return _wcsicmp(fa.category.c_str(), fb.category.c_str());
            case ColName: return _wcsicmp(fa.name.c_str(), fb.name.c_str());
            case ColUsedBy:
                return _wcsicmp(ddc::UsedBySummary(*m_result, fa).c_str(), ddc::UsedBySummary(*m_result, fb).c_str());
            case ColPath: return _wcsicmp(fa.paths.empty() ? L"" : fa.paths[0].c_str(), fb.paths.empty() ? L"" : fb.paths[0].c_str());
            case ColDate: return Cmp(static_cast<uint64_t>(fa.lastWrite), static_cast<uint64_t>(fb.lastWrite));
            default: return Cmp(fa.bytes, fb.bytes);
            }
        };
        std::stable_sort(rows.begin(), rows.end(), [&](size_t a, size_t b) {
            int c = key(a, b);
            if (c == 0) return fs[a].bytes > fs[b].bytes;
            return m_sortAscending ? c < 0 : c > 0;
        });

        int row = 0;
        for (size_t idx : rows) {
            const auto& f = fs[idx];
            int it = m_list.InsertItem(row++, ddc::RiskLabel(f.risk));
            m_list.SetItemText(it, ColCategory, f.category.c_str());
            m_list.SetItemText(it, ColName, f.name.c_str());
            m_list.SetItemText(it, ColSize, ddc::FormatGB(f.bytes).c_str());
            m_list.SetItemText(it, ColUsedBy, ddc::UsedBySummary(*m_result, f).c_str());
            std::wstring path = f.paths.empty() ? L"" : f.paths[0];
            if (f.paths.size() > 1) path += L"  (+" + std::to_wstring(f.paths.size() - 1) + L")";
            m_list.SetItemText(it, ColPath, path.c_str());
            m_list.SetItemText(it, ColDate, ddc::FormatDate(f.lastWrite).c_str());
            m_list.SetItemData(it, static_cast<DWORD_PTR>(idx));
            m_list.SetCheck(it, m_checked[idx] != 0);
        }
    }
    m_list.SetRedraw(TRUE);
    m_list.Invalidate();
    m_populating = false;
    UpdateSummary();
}

std::vector<size_t> CMainDlg::EffectiveSelection() const {
    std::vector<size_t> out;
    if (!m_result) return out;
    const auto& fs = m_result->findings;
    std::vector<size_t> sel;
    for (size_t i = 0; i < fs.size() && i < m_checked.size(); ++i)
        if (m_checked[i]) sel.push_back(i);
    std::vector<std::vector<std::wstring>> norm(sel.size());
    for (size_t k = 0; k < sel.size(); ++k)
        for (const auto& p : fs[sel[k]].paths) norm[k].push_back(ddc::NormalizePath(p));
    for (size_t k = 0; k < sel.size(); ++k) {
        // Leave out a finding that lies entirely inside another selected one (MSVC inside its VS).
        bool inside = !norm[k].empty();
        for (const auto& p : norm[k]) {
            bool covered = false;
            for (size_t j = 0; j < sel.size() && !covered; ++j) {
                if (j == k) continue;
                for (const auto& q : norm[j])
                    if (p != q && ddc::PathIsUnder(p, q)) covered = true;
            }
            if (!covered) inside = false;
        }
        if (!inside) out.push_back(sel[k]);
    }
    return out;
}

void CMainDlg::UpdateSummary() {
    if (!m_result) {
        SetDlgItemText(IDC_SUMMARY, L"");
        GetDlgItem(IDC_CLEAN)->EnableWindow(FALSE);
        return;
    }
    auto sel = EffectiveSelection();
    uint64_t total = 0;
    for (size_t i : sel) total += m_result->findings[i].bytes;
    size_t checked = 0;
    for (char c : m_checked) checked += c ? 1 : 0;
    std::wstring s = L"Вибрано: " + std::to_wstring(checked) + L" пунктів, " + ddc::FormatBytes(total) + L".";
    SetDlgItemText(IDC_SUMMARY, s.c_str());
    GetDlgItem(IDC_CLEAN)->EnableWindow(!m_scanning && !sel.empty());
}

void CMainDlg::OnClean() {
    if (m_scanning || !m_result) return;
    std::vector<size_t> items;
    for (size_t i : EffectiveSelection())
        if (m_result->findings[i].risk != ddc::Risk::Forbidden) items.push_back(i);
    if (items.empty()) return;

    const bool elevated = ddc::IsElevated();
    std::vector<CleanRow> rows;
    uint64_t direct = 0;
    size_t directCount = 0, tools = 0, used = 0, admin = 0;
    for (size_t i : items) {
        const auto& f = m_result->findings[i];
        bool removes = ddc::ActionRemovesFiles(f.action);
        CleanRow r;
        r.name = f.name;
        r.size = ddc::FormatBytes(f.bytes);
        r.how = ddc::ActionLabel(f.action);
        r.usedBy = ddc::UsedBySummary(*m_result, f);
        r.risk = f.risk;
        r.admin = removes && f.admin;
        rows.push_back(r);
        if (removes) {
            direct += f.bytes;
            ++directCount;
        } else {
            ++tools;
        }
        if (f.risk == ddc::Risk::Used) ++used;
        if (r.admin && !elevated) ++admin;
    }
    std::wstring summary = L"Програма сама очистить " + std::to_wstring(directCount) + L" пунктів, це до " +
                           ddc::FormatBytes(direct) + L".";
    if (tools)
        summary += L"\r\nЩе " + std::to_wstring(tools) +
                   L" видаляються через свої інсталятори: програма відкриє Visual Studio Installer, Qt Maintenance "
                   L"Tool, «Програми та засоби» або папку, а видалиш ти там.";
    if (used)
        summary += L"\r\nУвага: " + std::to_wstring(used) +
                   L" пунктів (червоні) використовуються твоїми проєктами, їх видалення може зламати збірку.";
    if (admin)
        summary += L"\r\n" + std::to_wstring(admin) +
                   L" пунктів потребують прав адміністратора: Windows один раз спитає дозвіл.";
    summary += L"\r\nВидалене напряму не відновити (хіба що через Кошик нижче). Журнал усіх дій зберігається.";

    CCleanDlg dlg(std::move(rows), summary, this);
    if (dlg.DoModal() != IDOK) return;

    ddc::CleanPlan local, elevatedPlan;
    local.toRecycleBin = elevatedPlan.toRecycleBin = dlg.toRecycleBin;
    std::wstring err;
    for (const auto& r : ddc::LoadOrCreateSettings(err).projectRoots) {
        local.protectedRoots.push_back(r.path);
        elevatedPlan.protectedRoots.push_back(r.path);
    }
    m_pendingTools.clear();
    for (size_t i : items) {
        const auto& f = m_result->findings[i];
        if (!ddc::ActionRemovesFiles(f.action)) {
            m_pendingTools.push_back({f.action, f.paths.empty() ? std::wstring() : f.paths[0], f.name});
            continue;
        }
        ddc::CleanItem it;
        it.id = f.id;
        it.name = f.name;
        it.action = f.action;
        it.risk = f.risk;
        it.paths = f.paths;
        it.exclude = f.exclude;
        it.admin = f.admin;
        it.minAgeHours = f.minAgeHours;
        it.expectedBytes = f.bytes;
        (f.admin && !elevated ? elevatedPlan : local).items.push_back(std::move(it));
    }

    if (m_worker.joinable()) m_worker.join();
    m_cancel = false;
    SetScanning(true);
    SetDlgItemText(IDC_STATUS, L"Очищення...");
    HWND hwnd = GetSafeHwnd();
    std::wstring cli = ddc::ExeDir() + L"\\DevDiskCleanerCli.exe";
    m_worker = std::thread([this, hwnd, local, elevatedPlan, cli]() {
        HRESULT co = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
        auto out = std::make_unique<CleanOutcome>();
        ULONGLONG lastPost = 0;
        size_t lastItem = SIZE_MAX;
        out->result = ddc::RunClean(local, m_cancel, [&](const ddc::CleanProgress& p) {
            ULONGLONG now = GetTickCount64();
            if (p.item == lastItem && now - lastPost < 150) return;
            lastItem = p.item;
            lastPost = now;
            auto* copy = new ddc::CleanProgress(p);
            if (!::PostMessageW(hwnd, WM_CLEAN_PROGRESS, 0, reinterpret_cast<LPARAM>(copy))) delete copy;
        });
        if (!elevatedPlan.items.empty() && !m_cancel.load()) {
            auto* note = new ddc::CleanProgress{0, 0, 0, out->result.freedBytes,
                                                L"чекаю дозволу адміністратора (вікно Windows)..."};
            if (!::PostMessageW(hwnd, WM_CLEAN_PROGRESS, 0, reinterpret_cast<LPARAM>(note))) delete note;
            RunElevated(elevatedPlan, cli, hwnd, out->result);
        }
        for (const auto* plan : {&local, &elevatedPlan})
            for (const auto& it : plan->items) {
                uint64_t bytes = 0;
                for (const auto& p : it.paths) bytes += ddc::MeasurePath(p, it.exclude, nullptr).bytes;
                out->newSizes[it.id] = bytes;
            }
        if (SUCCEEDED(co)) CoUninitialize();
        if (::PostMessageW(hwnd, WM_CLEAN_DONE, 0, reinterpret_cast<LPARAM>(out.get()))) out.release();
    });
}

LRESULT CMainDlg::OnCleanProgress(WPARAM, LPARAM lParam) {
    std::unique_ptr<ddc::CleanProgress> p(reinterpret_cast<ddc::CleanProgress*>(lParam));
    if (p->items) m_progress.SetPos(static_cast<int>(p->item * 1000 / p->items));
    std::wstring s = L"Очищення";
    if (p->items) s += L": пункт " + std::to_wstring((std::min)(p->item + 1, p->items)) + L" з " + std::to_wstring(p->items);
    s += L", звільнено " + ddc::FormatBytes(p->bytes) + L". " + p->current;
    SetDlgItemText(IDC_STATUS, s.c_str());
    return 0;
}

LRESULT CMainDlg::OnCleanDone(WPARAM, LPARAM lParam) {
    std::unique_ptr<CleanOutcome> out(reinterpret_cast<CleanOutcome*>(lParam));
    if (m_worker.joinable()) m_worker.join();
    const ddc::CleanResult& r = out->result;

    if (m_result) {
        std::map<std::wstring, size_t> byId;
        for (size_t i = 0; i < m_result->findings.size(); ++i) byId[m_result->findings[i].id] = i;
        for (const auto& it : r.items) {
            auto f = byId.find(it.id);
            if (f == byId.end()) continue;
            auto size = out->newSizes.find(it.id);
            if (size != out->newSizes.end()) m_result->findings[f->second].bytes = size->second;
            if (it.done) m_checked[f->second] = 0;
        }
    }

    // What the app does not delete itself: open the right tool once per tool.
    std::wstring opened;
    std::set<std::wstring> seen;
    int folders = 0;
    for (const auto& t : m_pendingTools) {
        std::wstring key = ddc::ActionId(t.action);
        if (t.action == ddc::Action::Manual) key += L":" + t.path;
        if (!seen.insert(key).second) continue;
        if (t.action == ddc::Action::Manual && ++folders > 5) continue;
        std::wstring what;
        if (ddc::OpenTool(t.action, t.path, what)) opened += L"\r\n  * " + what + L"  (для: " + t.name + L")";
    }
    m_pendingTools.clear();

    std::wstring s = std::wstring(L"Очищення ") + (r.cancelled ? L"зупинено" : L"завершено") + L": звільнено " +
                     ddc::FormatBytes(r.freedBytes) + L".\r\n\r\n";
    for (const auto& it : r.items) {
        s += std::wstring(it.done ? L"[OK] " : L"[--] ") + it.name + L": " + ddc::FormatBytes(it.freedBytes);
        if (it.failedFiles) s += L", не вдалося видалити: " + std::to_wstring(it.failedFiles);
        if (!it.note.empty()) s += L"  (" + it.note + L")";
        s += L"\r\n";
        for (size_t e = 0; e < it.errors.size() && e < 2; ++e) s += L"      " + it.errors[e] + L"\r\n";
    }
    if (!opened.empty()) s += L"\r\nВідкрито, щоб видалити там:" + opened + L"\r\n";
    if (!r.logFile.empty()) s += L"\r\nЖурнал: " + r.logFile;

    SetScanning(false);
    m_progress.SetPos(1000);
    UpdateDisks();
    Populate();
    m_details.SetWindowText(s.c_str());
    SetDlgItemText(IDC_STATUS, (std::wstring(r.cancelled ? L"Очищення зупинено" : L"Очищення завершено") +
                                L": звільнено " + ddc::FormatBytes(r.freedBytes) + L". Подробиці внизу.")
                                   .c_str());
    return 0;
}

int CMainDlg::SelectedFinding() const {
    POSITION pos = m_list.GetFirstSelectedItemPosition();
    if (!pos || !m_result) return -1;
    int item = m_list.GetNextSelectedItem(pos);
    return static_cast<int>(m_list.GetItemData(item));
}

void CMainDlg::ShowDetails(size_t idx) {
    if (!m_result || idx >= m_result->findings.size()) return;
    m_details.SetWindowText(ddc::DescribeFinding(*m_result, m_result->findings[idx]).c_str());
}

void CMainDlg::ShowOverview() {
    std::wstring s;
    if (m_result) {
        uint64_t byRisk[5] = {};
        for (const auto& f : m_result->findings) byRisk[static_cast<int>(f.risk)] += f.bytes;
        s += L"Підсумок за рівнями (розміри можуть перекриватися, наприклад VS і її компілятори):\r\n";
        for (int r = 0; r < 5; ++r)
            s += L"  " + std::wstring(ddc::RiskLabel(static_cast<ddc::Risk>(r))) + L": " + ddc::FormatBytes(byRisk[r]) + L"\r\n";
        s += L"\r\nВибери рядок, щоб побачити, що це і яким проєктам потрібно.\r\n\r\n";
    }
    s += L"Кольори: зелений = безпечно (відтворюється само); жовтий = кеш пакетів (скачається знову); "
         L"помаранчевий = жоден проєкт не використовує; червоний = використовується проєктом, видалення може його зламати; "
         L"сірий = заборонено (система або особисті файли).\r\n";
    std::wstring err;
    ddc::Settings settings = ddc::LoadOrCreateSettings(err);
    if (settings.projectRoots.empty()) {
        s += L"Папки проєктів не вибрано: натисни «Папки проєктів...».\r\n";
    } else {
        s += L"Папки проєктів (змінити: «Папки проєктів...»): ";
        for (size_t i = 0; i < settings.projectRoots.size(); ++i)
            s += (i ? L";  " : L"") + settings.projectRoots[i].path + L" [" + settings.projectRoots[i].label + L"]";
        s += L"\r\n";
    }
    s += L"Налаштування й архівні проєкти: " + settings.settingsFile + L"\r\n";
    s += L"Правила: " + ddc::ExeDir() + L"\\rules.json";
    m_details.SetWindowText(s.c_str());
}

void CMainDlg::OnFilterChange() { Populate(); }

void CMainDlg::OnListItemChanged(NMHDR* nm, LRESULT* result) {
    *result = 0;
    auto* p = reinterpret_cast<NMLISTVIEW*>(nm);
    if (m_populating || !m_result || p->iItem < 0 || !(p->uChanged & LVIF_STATE)) return;
    size_t idx = static_cast<size_t>(m_list.GetItemData(p->iItem));
    if (idx >= m_result->findings.size()) return;

    if ((p->uNewState & LVIS_SELECTED) && !(p->uOldState & LVIS_SELECTED)) ShowDetails(idx);

    UINT oldImg = p->uOldState & LVIS_STATEIMAGEMASK, newImg = p->uNewState & LVIS_STATEIMAGEMASK;
    if (oldImg == 0 || oldImg == newImg) return;
    bool checked = m_list.GetCheck(p->iItem) != FALSE;
    const auto& f = m_result->findings[idx];
    auto revert = [&]() {
        m_populating = true;
        m_list.SetCheck(p->iItem, FALSE);
        m_populating = false;
    };
    if (checked && f.risk == ddc::Risk::Forbidden) {
        revert();
        MessageBox(L"Це системні або особисті дані. Програма не пропонує їх видаляти.", L"Заборонено",
                   MB_OK | MB_ICONINFORMATION);
        return;
    }
    if (checked && f.risk == ddc::Risk::Used) {
        std::wstring msg = L"Це використовує: " + ddc::UsedBySummary(*m_result, f) +
                           L".\n\nВидалення може зламати збірку цих проєктів. Деталі внизу вікна.\n\nВсе одно вибрати?";
        if (MessageBox(msg.c_str(), L"Використовується проєктами", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES) {
            revert();
            return;
        }
    }
    m_checked[idx] = checked ? 1 : 0;
    UpdateSummary();
}

void CMainDlg::OnListCustomDraw(NMHDR* nm, LRESULT* result) {
    auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(nm);
    *result = CDRF_DODEFAULT;
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
        *result = CDRF_NOTIFYITEMDRAW;
        return;
    }
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT && m_result) {
        int item = static_cast<int>(cd->nmcd.dwItemSpec);
        if (m_list.GetItemState(item, LVIS_SELECTED)) {
            // Keep the selection visible even when focus moves to the details box: the default
            // unfocused selection is light gray, which looks the same as a "forbidden" row.
            cd->nmcd.uItemState &= ~(CDIS_SELECTED | CDIS_FOCUS);
            cd->clrTextBk = ::GetSysColor(COLOR_HIGHLIGHT);
            cd->clrText = ::GetSysColor(COLOR_HIGHLIGHTTEXT);
            return;
        }
        size_t idx = static_cast<size_t>(cd->nmcd.lItemlParam);
        if (idx < m_result->findings.size()) {
            cd->clrTextBk = RiskColor(m_result->findings[idx].risk);
            cd->clrText = RGB(0, 0, 0);
        }
    }
}

void CMainDlg::OnListColumnClick(NMHDR* nm, LRESULT* result) {
    *result = 0;
    int col = reinterpret_cast<NMLISTVIEW*>(nm)->iSubItem;
    if (col == m_sortColumn) {
        m_sortAscending = !m_sortAscending;
    } else {
        m_sortColumn = col;
        m_sortAscending = !(col == ColSize || col == ColDate);
    }
    Populate();
}

void CMainDlg::OnListDblClk(NMHDR*, LRESULT* result) {
    *result = 0;
    OnOpenFolder();
}

void CMainDlg::OnOpenFolder() {
    int idx = SelectedFinding();
    if (idx < 0 || m_result->findings[idx].paths.empty()) return;
    const std::wstring& path = m_result->findings[idx].paths[0];
    std::wstring args = ddc::IsDirectory(path) ? L"\"" + path + L"\"" : L"/select,\"" + path + L"\"";
    ShellExecuteW(m_hWnd, L"open", L"explorer.exe", args.c_str(), nullptr, SW_SHOWNORMAL);
}

void CMainDlg::OnCancel() {
    m_cancel = true;
    CDialogEx::OnCancel();
}

void CMainDlg::OnDestroy() {
    m_cancel = true;
    if (m_worker.joinable()) m_worker.join();
    MSG msg;
    while (::PeekMessageW(&msg, m_hWnd, WM_SCAN_PROGRESS, WM_SCAN_DONE, PM_REMOVE)) {
        if (msg.message == WM_SCAN_PROGRESS) delete reinterpret_cast<ddc::ScanProgress*>(msg.lParam);
        else delete reinterpret_cast<ddc::ScanResult*>(msg.lParam);
    }
    while (::PeekMessageW(&msg, m_hWnd, WM_CLEAN_PROGRESS, WM_CLEAN_DONE, PM_REMOVE)) {
        if (msg.message == WM_CLEAN_PROGRESS) delete reinterpret_cast<ddc::CleanProgress*>(msg.lParam);
        else delete reinterpret_cast<CleanOutcome*>(msg.lParam);
    }
    CDialogEx::OnDestroy();
}
