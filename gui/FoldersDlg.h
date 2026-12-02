// "Project folders": which folders hold the user's projects, in order of importance.
// The projects in them are read to learn which SDKs, compilers and libraries must not be removed.
#pragma once

#include <string>

#include "framework.h"
#include "resource.h"

#include <ddc/Model.h>

class CFoldersDlg : public CDialogEx {
public:
    CFoldersDlg(const ddc::Settings& settings, CWnd* parent = nullptr);

    const ddc::Settings& Result() const { return m_settings; }
    bool Changed() const { return m_changed; }

protected:
    void DoDataExchange(CDataExchange* pDX) override;
    BOOL OnInitDialog() override;
    void OnOK() override;

    afx_msg void OnAdd();
    afx_msg void OnDiscover();
    afx_msg void OnRemove();
    afx_msg void OnUp();
    afx_msg void OnDown();
    afx_msg void OnListItemChanged(NMHDR* nm, LRESULT* result);
    afx_msg void OnListEndLabelEdit(NMHDR* nm, LRESULT* result);
    DECLARE_MESSAGE_MAP()

private:
    void Fill(int select);
    void UpdateButtons();
    void MoveSelected(int delta);
    int Selected() const;
    std::wstring Describe(size_t index) const;

    ddc::Settings m_settings;
    bool m_changed = false;
    CListCtrl m_list;
};
