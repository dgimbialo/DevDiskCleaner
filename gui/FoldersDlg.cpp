#include "FoldersDlg.h"

#include <algorithm>

#include <ddc/Discovery.h>
#include <ddc/Fs.h>
#include <ddc/Rules.h>
#include <ddc/Text.h>

#include "DiscoverDlg.h"

BEGIN_MESSAGE_MAP(CFoldersDlg, CDialogEx)
    ON_BN_CLICKED(IDC_F_ADD, &CFoldersDlg::OnAdd)
    ON_BN_CLICKED(IDC_F_DISCOVER, &CFoldersDlg::OnDiscover)
    ON_BN_CLICKED(IDC_F_REMOVE, &CFoldersDlg::OnRemove)
    ON_BN_CLICKED(IDC_F_UP, &CFoldersDlg::OnUp)
    ON_BN_CLICKED(IDC_F_DOWN, &CFoldersDlg::OnDown)
    ON_NOTIFY(LVN_ITEMCHANGED, IDC_F_LIST, &CFoldersDlg::OnListItemChanged)
    ON_NOTIFY(LVN_ENDLABELEDIT, IDC_F_LIST, &CFoldersDlg::OnListEndLabelEdit)
END_MESSAGE_MAP()

CFoldersDlg::CFoldersDlg(const ddc::Settings& settings, CWnd* parent)
    : CDialogEx(IDD_FOLDERS, parent), m_settings(settings) {
    // The list order is the priority: most important first.
    std::stable_sort(m_settings.projectRoots.begin(), m_settings.projectRoots.end(),
                     [](const auto& a, const auto& b) { return a.priority < b.priority; });
}

void CFoldersDlg::DoDataExchange(CDataExchange* pDX) {
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_F_LIST, m_list);
}

BOOL CFoldersDlg::OnInitDialog() {
    CDialogEx::OnInitDialog();
    SetWindowText(L"Папки з проєктами");
    SetDlgItemText(IDC_F_INFO,
                   L"Вкажи папки, де лежать твої проєкти. Програма прочитає їхні файли збірки (CMake, Visual Studio, "
                   L"STM32CubeMX, PlatformIO, MPLAB X, Qt, Arduino) і позначить, які SDK, компілятори, Qt, vcpkg та "
                   L"інші бібліотеки їм потрібні, щоб не запропонувати це видалити. Кожна підпапка вибраної папки "
                   L"рахується окремим проєктом; якщо сама папка є проєктом, вона рахується одним.");
    SetDlgItemText(IDC_F_HINT,
                   L"Вище у списку = важливіше (наприклад, робочі над особистими). Назву групи можна змінити: вибери "
                   L"рядок і натисни F2. Не знаєш, де все лежить? «Знайти на дисках» пройде диски і запропонує папки.");
    SetDlgItemText(IDC_F_ADD, L"Додати папку...");
    SetDlgItemText(IDC_F_DISCOVER, L"Знайти на дисках...");
    SetDlgItemText(IDC_F_REMOVE, L"Прибрати");
    SetDlgItemText(IDC_F_UP, L"Вище");
    SetDlgItemText(IDC_F_DOWN, L"Нижче");
    SetDlgItemText(IDOK, L"Зберегти");
    SetDlgItemText(IDCANCEL, L"Скасувати");

    m_list.SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    CRect rc;
    m_list.GetClientRect(&rc);
    int w = rc.Width() - GetSystemMetrics(SM_CXVSCROLL) - 4;
    m_list.InsertColumn(0, L"Група", LVCFMT_LEFT, w * 20 / 100);
    m_list.InsertColumn(1, L"Папка", LVCFMT_LEFT, w * 45 / 100);
    m_list.InsertColumn(2, L"Що всередині", LVCFMT_LEFT, w * 35 / 100);
    Fill(m_settings.projectRoots.empty() ? -1 : 0);
    return TRUE;
}

std::wstring CFoldersDlg::Describe(size_t index) const {
    const auto& roots = m_settings.projectRoots;
    const std::wstring& path = roots[index].path;
    if (!ddc::IsDirectory(path)) return L"папку не знайдено";
    std::wstring norm = ddc::NormalizePath(path);
    for (size_t i = 0; i < roots.size(); ++i) {
        std::wstring other = ddc::NormalizePath(roots[i].path);
        if (i != index && other != norm && ddc::PathIsUnder(norm, other))
            return L"входить у " + roots[i].path + L", окремо не рахується";
    }
    std::wstring marker = ddc::ProjectMarker(path);
    if (!marker.empty()) return L"сама є проєктом (" + marker + L")";
    size_t n = 0;
    ddc::ListDir(path, [&](const ddc::DirEntry& e) {
        if (e.isDir && !e.isReparse && !ddc::IsNeverProjectFolder(ddc::ToLower(e.name))) ++n;
    });
    return std::to_wstring(n) + L" підпапок = " + std::to_wstring(n) + L" проєктів";
}

void CFoldersDlg::Fill(int select) {
    m_list.SetRedraw(FALSE);
    m_list.DeleteAllItems();
    const auto& roots = m_settings.projectRoots;
    for (size_t i = 0; i < roots.size(); ++i) {
        int it = m_list.InsertItem(static_cast<int>(i), roots[i].label.c_str());
        m_list.SetItemText(it, 1, roots[i].path.c_str());
        m_list.SetItemText(it, 2, Describe(i).c_str());
    }
    if (select >= 0 && select < m_list.GetItemCount()) {
        m_list.SetItemState(select, LVIS_SELECTED | LVIS_FOCUSED, LVIS_SELECTED | LVIS_FOCUSED);
        m_list.EnsureVisible(select, FALSE);
    }
    m_list.SetRedraw(TRUE);
    m_list.Invalidate();
    UpdateButtons();
}

int CFoldersDlg::Selected() const {
    POSITION pos = m_list.GetFirstSelectedItemPosition();
    return pos ? m_list.GetNextSelectedItem(pos) : -1;
}

void CFoldersDlg::UpdateButtons() {
    int sel = Selected();
    int n = m_list.GetItemCount();
    GetDlgItem(IDC_F_REMOVE)->EnableWindow(sel >= 0);
    GetDlgItem(IDC_F_UP)->EnableWindow(sel > 0);
    GetDlgItem(IDC_F_DOWN)->EnableWindow(sel >= 0 && sel + 1 < n);
}

void CFoldersDlg::OnListItemChanged(NMHDR* nm, LRESULT* result) {
    *result = 0;
    auto* p = reinterpret_cast<NMLISTVIEW*>(nm);
    if (p->uChanged & LVIF_STATE) UpdateButtons();
}

void CFoldersDlg::OnListEndLabelEdit(NMHDR* nm, LRESULT* result) {
    auto* di = reinterpret_cast<NMLVDISPINFOW*>(nm);
    *result = FALSE;
    if (!di->item.pszText || di->item.iItem < 0) return;  // edit cancelled
    std::wstring label = ddc::Trim(di->item.pszText);
    if (label.empty()) return;
    m_settings.projectRoots[static_cast<size_t>(di->item.iItem)].label = label;
    m_changed = true;
    *result = TRUE;
}

void CFoldersDlg::OnAdd() {
    CFolderPickerDialog dlg(nullptr, 0, this);
    if (dlg.DoModal() != IDOK) return;
    std::wstring reason;
    if (!ddc::AddProjectRoot(m_settings, std::wstring(dlg.GetPathName()), L"", reason)) {
        MessageBox(reason.c_str(), L"Папку не додано", MB_OK | MB_ICONINFORMATION);
        return;
    }
    m_changed = true;
    Fill(static_cast<int>(m_settings.projectRoots.size()) - 1);
}

void CFoldersDlg::OnDiscover() {
    CDiscoverDlg dlg(m_settings, this);
    if (dlg.DoModal() != IDOK || dlg.chosen.empty()) return;
    size_t before = m_settings.projectRoots.size();
    std::wstring skipped;
    for (const auto& path : dlg.chosen) {
        std::wstring reason;
        if (!ddc::AddProjectRoot(m_settings, path, L"", reason)) skipped += L"\n" + path + L": " + reason;
    }
    size_t added = m_settings.projectRoots.size() - before;
    if (added) m_changed = true;
    Fill(added ? static_cast<int>(before) : Selected());
    if (!skipped.empty()) {
        std::wstring msg = L"Додано папок: " + std::to_wstring(added) + L".\n\nПропущено:" + skipped;
        MessageBox(msg.c_str(), L"Папки з проєктами", MB_OK | MB_ICONINFORMATION);
    }
}

void CFoldersDlg::OnRemove() {
    int sel = Selected();
    if (sel < 0) return;
    m_settings.projectRoots.erase(m_settings.projectRoots.begin() + sel);
    m_changed = true;
    Fill((std::min)(sel, static_cast<int>(m_settings.projectRoots.size()) - 1));
}

void CFoldersDlg::MoveSelected(int delta) {
    int sel = Selected();
    int to = sel + delta;
    if (sel < 0 || to < 0 || to >= static_cast<int>(m_settings.projectRoots.size())) return;
    std::swap(m_settings.projectRoots[static_cast<size_t>(sel)], m_settings.projectRoots[static_cast<size_t>(to)]);
    m_changed = true;
    Fill(to);
}

void CFoldersDlg::OnUp() { MoveSelected(-1); }
void CFoldersDlg::OnDown() { MoveSelected(1); }

void CFoldersDlg::OnOK() {
    if (m_list.GetEditControl()) {  // Enter while renaming a group: finish the rename, keep the dialog
        m_list.SetFocus();
        return;
    }
    if (m_settings.projectRoots.empty() &&
        MessageBox(L"Без папок з проєктами програма не знатиме, які SDK і бібліотеки потрібні твоїм проєктам, і "
                   L"нічого не позначить червоним. Все одно зберегти?",
                   L"Папки з проєктами", MB_YESNO | MB_ICONWARNING | MB_DEFBUTTON2) != IDYES)
        return;
    for (size_t i = 0; i < m_settings.projectRoots.size(); ++i)
        m_settings.projectRoots[i].priority = static_cast<int>(i) + 1;
    std::wstring err;
    if (!ddc::SaveSettings(m_settings, err)) {
        MessageBox(err.c_str(), L"Не вдалося зберегти", MB_OK | MB_ICONERROR);
        return;
    }
    CDialogEx::OnOK();
}
