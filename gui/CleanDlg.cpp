#include "CleanDlg.h"

#include "Colors.h"

BEGIN_MESSAGE_MAP(CCleanDlg, CDialogEx)
    ON_NOTIFY(NM_CUSTOMDRAW, IDC_C_LIST, &CCleanDlg::OnListCustomDraw)
END_MESSAGE_MAP()

CCleanDlg::CCleanDlg(std::vector<CleanRow> rows, std::wstring summary, CWnd* parent)
    : CDialogEx(IDD_CLEAN, parent), m_rows(std::move(rows)), m_summary(std::move(summary)) {}

void CCleanDlg::DoDataExchange(CDataExchange* pDX) {
    CDialogEx::DoDataExchange(pDX);
    DDX_Control(pDX, IDC_C_LIST, m_list);
}

BOOL CCleanDlg::OnInitDialog() {
    CDialogEx::OnInitDialog();
    SetWindowText(L"Очистити вибране?");
    SetDlgItemText(IDC_C_INFO, m_summary.c_str());
    SetDlgItemText(IDC_C_RECYCLE,
                   L"Переносити в Кошик замість видалення (можна відновити, але місце на диску звільниться лише "
                   L"після очищення Кошика; не діє на тимчасові файли)");
    SetDlgItemText(IDOK, L"Очистити");
    SetDlgItemText(IDCANCEL, L"Скасувати");

    m_list.SetExtendedStyle(LVS_EX_FULLROWSELECT | LVS_EX_GRIDLINES | LVS_EX_LABELTIP | LVS_EX_DOUBLEBUFFER);
    CRect rc;
    m_list.GetClientRect(&rc);
    int w = rc.Width() - GetSystemMetrics(SM_CXVSCROLL) - 4;
    m_list.InsertColumn(0, L"Що", LVCFMT_LEFT, w * 34 / 100);
    m_list.InsertColumn(1, L"Розмір", LVCFMT_RIGHT, w * 10 / 100);
    m_list.InsertColumn(2, L"Як", LVCFMT_LEFT, w * 28 / 100);
    m_list.InsertColumn(3, L"Кому потрібно", LVCFMT_LEFT, w * 28 / 100);
    for (size_t i = 0; i < m_rows.size(); ++i) {
        const auto& r = m_rows[i];
        int it = m_list.InsertItem(static_cast<int>(i), r.name.c_str());
        m_list.SetItemText(it, 1, r.size.c_str());
        m_list.SetItemText(it, 2, (r.how + (r.admin ? L" (адмін)" : L"")).c_str());
        m_list.SetItemText(it, 3, r.usedBy.c_str());
        m_list.SetItemData(it, i);
    }
    GetDlgItem(IDCANCEL)->SetFocus();  // a destructive dialog: Enter must not clean
    return FALSE;
}

void CCleanDlg::OnListCustomDraw(NMHDR* nm, LRESULT* result) {
    auto* cd = reinterpret_cast<NMLVCUSTOMDRAW*>(nm);
    *result = CDRF_DODEFAULT;
    if (cd->nmcd.dwDrawStage == CDDS_PREPAINT) {
        *result = CDRF_NOTIFYITEMDRAW;
        return;
    }
    if (cd->nmcd.dwDrawStage == CDDS_ITEMPREPAINT) {
        size_t i = static_cast<size_t>(cd->nmcd.lItemlParam);
        if (i < m_rows.size()) {
            cd->clrTextBk = RiskColor(m_rows[i].risk);
            cd->clrText = RGB(0, 0, 0);
        }
    }
}

void CCleanDlg::OnOK() {
    toRecycleBin = IsDlgButtonChecked(IDC_C_RECYCLE) == BST_CHECKED;
    CDialogEx::OnOK();
}
