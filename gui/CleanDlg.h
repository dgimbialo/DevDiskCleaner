// Last check before cleaning: what will be done to each selected item, how, and what it may break.
#pragma once

#include <string>
#include <vector>

#include "framework.h"
#include "resource.h"

#include <ddc/Model.h>

struct CleanRow {
    std::wstring name, size, how, usedBy;
    ddc::Risk risk = ddc::Risk::Safe;
    bool admin = false;
};

class CCleanDlg : public CDialogEx {
public:
    CCleanDlg(std::vector<CleanRow> rows, std::wstring summary, CWnd* parent = nullptr);

    bool toRecycleBin = false;

protected:
    void DoDataExchange(CDataExchange* pDX) override;
    BOOL OnInitDialog() override;
    void OnOK() override;
    afx_msg void OnListCustomDraw(NMHDR* nm, LRESULT* result);
    DECLARE_MESSAGE_MAP()

private:
    std::vector<CleanRow> m_rows;
    std::wstring m_summary;
    CListCtrl m_list;
};
