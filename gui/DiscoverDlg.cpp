#include "DiscoverDlg.h"

#include <algorithm>
#include <memory>

#include <ddc/Fs.h>
#include <ddc/Text.h>

namespace {

constexpr UINT WM_FIND_PROGRESS = WM_APP + 20;
constexpr UINT WM_FIND_DONE = WM_APP + 21;
constexpr int64_t kRecentSeconds = 2 * 365 * 24 * 3600;

struct Progress {
    uint64_t visited = 0;
    std::wstring current;
};

int DlgWidth(CWnd& w) {
    CRect rc;
    w.GetClientRect(&rc);
    return rc.Width() - GetSystemMetrics(SM_CXVSCROLL) - 4;
}

}  // namespace

BEGIN_MESSAGE_MAP(CDiscoverDlg, CDialogEx)
    ON_WM_DESTROY()
    ON_BN_CLICKED(IDC_D_START, &CDiscoverDlg::OnStart)
    ON_BN_CLICKED(IDC_D_STOP, &CDiscoverDlg::OnStop)
    ON_NOTIFY(LVN_ITEMCHANGED, IDC_D_LIST, &CDiscoverDlg::OnListItemChanged)
    ON_MESSAGE(WM_FIND_PROGRESS, &CDiscoverDlg::OnProgress)
    ON_MESSAGE(WM_FIND_DONE, &CDiscoverDlg::OnDone)
END_MESSAGE_MAP()

CDiscoverDlg::CDiscoverDlg(const ddc::Settings& settings, CWnd* parent)
    : CDialogEx(IDD_DISCOVER, parent), m_settings(settings) {}

CDiscoverDlg::~CDiscoverDlg() { StopWorker(); }

void CDiscoverDlg::DoDataExchange(CDataExchange* pDX) {
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_D_DISKS, m_disks);
    DDX_Control(pDX, IDC_D_LIST, m_list);
    DDX_Control(pDX, IDC_D_DETAILS, m_details);
}

BOOL CDiscoverDlg::OnInitDialog() {
    CDialogEx::OnInitDialog();
    SetWindowText(L"Знайти проєкти на дисках");
    SetDlgItemText(IDC_D_INFO,
                   L"Програма пройде вибрані диски і знайде папки з проєктами (CMake, Visual Studio, STM32CubeMX, "
                   L"PlatformIO, MPLAB X, Qt, Arduino, Rust, Node.js, Git...). Windows, Program Files, AppData, SDK і "
                   L"build-папки пропускаються. Файли не відкриваються, читаються лише назви. Познач папки, які додати.");
    SetDlgItemText(IDC_D_START, L"Шукати");
    SetDlgItemText(IDC_D_STOP, L"Стоп");
    SetDlgItemText(IDOK, L"Додати позначені");
    SetDlgItemText(IDCANCEL, L"Скасувати");

    m_disks.SetExtendedStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
    int dw = DlgWidth(m_disks);
    m_disks.InsertColumn(0, L"Диск", LVCFMT_LEFT, dw * 30 / 100);
    m_disks.InsertColumn(1, L"Вільно / всього", LVCFMT_LEFT, dw * 70 / 100);
    int row = 0;
    for (const auto& d : ddc::GetDisks()) {
        int it = m_disks.InsertItem(row++, d.root.c_str());
        m_disks.SetItemText(it, 1, (ddc::FormatBytes(d.free) + L" / " + ddc::FormatBytes(d.total)).c_str());
        m_disks.SetCheck(it, TRUE);
    }

    m_list.SetExtendedStyle(LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_LABELTIP |
                            LVS_EX_DOUBLEBUFFER);
    int w = DlgWidth(m_list);
    m_list.InsertColumn(0, L"Папка з проєктами", LVCFMT_LEFT, w * 44 / 100);
    m_list.InsertColumn(1, L"Проєктів", LVCFMT_RIGHT, w * 9 / 100);
    m_list.InsertColumn(2, L"Активність", LVCFMT_LEFT, w * 12 / 100);
    m_list.InsertColumn(3, L"Що всередині", LVCFMT_LEFT, w * 35 / 100);

    m_details.SetWindowText(L"Вибери рядок, щоб побачити всі знайдені в ньому проєкти.");
    OnStart();  // start right away: the user opened this to search
    return TRUE;
}

void CDiscoverDlg::SetRunning(bool on) {
    m_running = on;
    GetDlgItem(IDC_D_START)->EnableWindow(!on);
    GetDlgItem(IDC_D_STOP)->EnableWindow(on);
    m_disks.EnableWindow(!on);
}

void CDiscoverDlg::OnStart() {
    if (m_running) return;
    StopWorker();
    std::vector<std::wstring> starts;
    for (int i = 0; i < m_disks.GetItemCount(); ++i)
        if (m_disks.GetCheck(i)) starts.push_back(std::wstring(m_disks.GetItemText(i, 0)));
    if (starts.empty()) {
        SetDlgItemText(IDC_D_STATUS, L"Познач хоча б один диск.");
        return;
    }
    m_cancel = false;
    m_found.clear();
    m_list.DeleteAllItems();
    SetRunning(true);
    m_startedAt = GetTickCount64();
    SetDlgItemText(IDC_D_STATUS, L"Пошук...");
    HWND hwnd = GetSafeHwnd();
    ddc::Settings settings = m_settings;
    m_worker = std::thread([this, hwnd, starts, settings]() {
        ULONGLONG lastPost = 0;
        auto found = std::make_unique<std::vector<ddc::FoundFolder>>(ddc::DiscoverProjects(
            starts, settings, m_cancel, [&](uint64_t visited, const std::wstring& current) {
                ULONGLONG now = GetTickCount64();
                if (now - lastPost < 150) return;
                lastPost = now;
                auto* p = new Progress{visited, current};
                if (!::PostMessageW(hwnd, WM_FIND_PROGRESS, 0, reinterpret_cast<LPARAM>(p))) delete p;
            }));
        if (::PostMessageW(hwnd, WM_FIND_DONE, 0, reinterpret_cast<LPARAM>(found.get()))) found.release();
    });
}

void CDiscoverDlg::OnStop() {
    m_cancel = true;
    SetDlgItemText(IDC_D_STATUS, L"Зупиняю...");
}

void CDiscoverDlg::StopWorker() {
    m_cancel = true;
    if (m_worker.joinable()) m_worker.join();
}

LRESULT CDiscoverDlg::OnProgress(WPARAM, LPARAM lParam) {
    std::unique_ptr<Progress> p(reinterpret_cast<Progress*>(lParam));
    std::wstring s = L"Переглянуто папок: " + std::to_wstring(p->visited) + L"\r\n" + p->current;
    SetDlgItemText(IDC_D_STATUS, s.c_str());
    return 0;
}

LRESULT CDiscoverDlg::OnDone(WPARAM, LPARAM lParam) {
    std::unique_ptr<std::vector<ddc::FoundFolder>> found(reinterpret_cast<std::vector<ddc::FoundFolder>*>(lParam));
    if (m_worker.joinable()) m_worker.join();
    bool stopped = m_cancel.load();
    SetRunning(false);
    m_covered = 0;
    m_found.clear();
    for (auto& f : *found) {
        if (f.coveredBy.empty()) m_found.push_back(std::move(f));
        else ++m_covered;
    }
    Fill();
    wchar_t buf[256];
    swprintf_s(buf, L"%s за %.0f с: %zu нових папок з проєктами.", stopped ? L"Зупинено" : L"Готово",
               (GetTickCount64() - m_startedAt) / 1000.0, m_found.size());
    std::wstring s = buf;
    if (m_covered)
        s += L"\r\nЩе " + std::to_wstring(m_covered) + L" вже входять у вибрані папки, їх не показано.";
    SetDlgItemText(IDC_D_STATUS, s.c_str());
    return 0;
}

void CDiscoverDlg::Fill() {
    m_list.SetRedraw(FALSE);
    m_list.DeleteAllItems();
    // Suggest folders with several projects that were worked on lately. A disk or the user
    // profile is never suggested as a whole, nor a folder inside one already suggested.
    int64_t recent = ddc::UnixNow() - kRecentSeconds;
    std::vector<size_t> byDepth(m_found.size());
    for (size_t i = 0; i < byDepth.size(); ++i) byDepth[i] = i;
    std::sort(byDepth.begin(), byDepth.end(),
              [&](size_t a, size_t b) { return m_found[a].path.size() < m_found[b].path.size(); });
    std::vector<char> suggestFlag(m_found.size(), 0);
    std::vector<std::wstring> suggested;
    for (size_t i : byDepth) {
        const auto& f = m_found[i];
        if (f.projects.size() < 2 || f.lastActivity < recent || ddc::IsTooBroadForRoot(f.path)) continue;
        std::wstring norm = ddc::NormalizePath(f.path);
        bool inside = false;
        for (const auto& s : suggested)
            if (ddc::PathIsUnder(norm, s)) inside = true;
        if (inside) continue;
        suggested.push_back(norm);
        suggestFlag[i] = 1;
    }
    for (size_t i = 0; i < m_found.size(); ++i) {
        const auto& f = m_found[i];
        int it = m_list.InsertItem(static_cast<int>(i), f.path.c_str());
        m_list.SetItemText(it, 1, std::to_wstring(f.projects.size()).c_str());
        m_list.SetItemText(it, 2, ddc::FormatDate(f.lastActivity).c_str());
        std::wstring what;
        for (size_t k = 0; k < f.projects.size() && k < 3; ++k) {
            if (!what.empty()) what += L", ";
            what += ddc::LeafName(f.projects[k].path) + L" [" + f.projects[k].marker + L"]";
        }
        if (f.projects.size() > 3) what += L", ...";
        m_list.SetItemText(it, 3, what.c_str());
        m_list.SetItemData(it, i);
        m_list.SetCheck(it, suggestFlag[i] != 0);
    }
    m_list.SetRedraw(TRUE);
    m_list.Invalidate();
}

void CDiscoverDlg::ShowFolder(size_t index) {
    if (index >= m_found.size()) return;
    const auto& f = m_found[index];
    std::wstring s = f.path + L"\r\n";
    if (ddc::IsTooBroadForRoot(f.path))
        s += L"Це диск або профіль користувача: цілою папкою його не додати (кожна підпапка, AppData теж, стала б "
             L"проєктом). Якщо познач цей рядок, буде додано кожен знайдений проєкт окремо.\r\n";
    s += L"Знайдені проєкти (" + std::to_wstring(f.projects.size()) + L"):\r\n";
    for (const auto& p : f.projects)
        s += L"  " + ddc::LeafName(p.path) + L"  [" + p.marker + L"]  активність " + ddc::FormatDate(p.lastActivity) +
             L"\r\n";
    m_details.SetWindowText(s.c_str());
}

void CDiscoverDlg::OnListItemChanged(NMHDR* nm, LRESULT* result) {
    *result = 0;
    auto* p = reinterpret_cast<NMLISTVIEW*>(nm);
    if (p->iItem < 0 || !(p->uChanged & LVIF_STATE)) return;
    if ((p->uNewState & LVIS_SELECTED) && !(p->uOldState & LVIS_SELECTED))
        ShowFolder(static_cast<size_t>(m_list.GetItemData(p->iItem)));
}

void CDiscoverDlg::OnOK() {
    StopWorker();
    chosen.clear();
    for (int i = 0; i < m_list.GetItemCount(); ++i) {
        if (!m_list.GetCheck(i)) continue;
        size_t idx = static_cast<size_t>(m_list.GetItemData(i));
        if (idx >= m_found.size()) continue;
        const auto& f = m_found[idx];
        if (ddc::IsTooBroadForRoot(f.path)) {
            for (const auto& p : f.projects) chosen.push_back(p.path);
        } else {
            chosen.push_back(f.path);
        }
    }
    // A folder inside another chosen one is already covered by it: drop it quietly.
    std::vector<std::wstring> norm;
    for (const auto& c : chosen) norm.push_back(ddc::NormalizePath(c));
    std::vector<std::wstring> kept;
    for (size_t i = 0; i < chosen.size(); ++i) {
        bool inside = false;
        for (size_t j = 0; j < chosen.size() && !inside; ++j)
            if (norm[j] != norm[i] && ddc::PathIsUnder(norm[i], norm[j])) inside = true;
        if (!inside) kept.push_back(chosen[i]);
    }
    chosen = std::move(kept);
    CDialogEx::OnOK();
}

void CDiscoverDlg::OnCancel() {
    StopWorker();
    CDialogEx::OnCancel();
}

void CDiscoverDlg::OnDestroy() {
    StopWorker();
    MSG msg;
    while (::PeekMessageW(&msg, m_hWnd, WM_FIND_PROGRESS, WM_FIND_DONE, PM_REMOVE)) {
        if (msg.message == WM_FIND_PROGRESS) delete reinterpret_cast<Progress*>(msg.lParam);
        else delete reinterpret_cast<std::vector<ddc::FoundFolder>*>(msg.lParam);
    }
    CDialogEx::OnDestroy();
}
