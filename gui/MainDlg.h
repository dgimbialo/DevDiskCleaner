#pragma once

#include <atomic>
#include <memory>
#include <thread>
#include <vector>

#include "framework.h"
#include "resource.h"

#include <ddc/Cleaner.h>
#include <ddc/Engine.h>

class CMainDlg : public CDialogEx {
public:
    explicit CMainDlg(CWnd* parent = nullptr);
    ~CMainDlg() override;

    enum { IDD = IDD_MAIN };

protected:
    void DoDataExchange(CDataExchange* pDX) override;
    BOOL OnInitDialog() override;
    void OnOK() override {}  // Enter must not close the window
    void OnCancel() override;

    afx_msg void OnSize(UINT type, int cx, int cy);
    afx_msg void OnGetMinMaxInfo(MINMAXINFO* mmi);
    afx_msg void OnDestroy();
    afx_msg void OnScan();
    afx_msg void OnStop();
    afx_msg void OnFolders();
    afx_msg LRESULT OnCheckRoots(WPARAM wParam, LPARAM lParam);
    afx_msg void OnOpenFolder();
    afx_msg void OnFilterChange();
    afx_msg void OnListItemChanged(NMHDR* nm, LRESULT* result);
    afx_msg void OnListCustomDraw(NMHDR* nm, LRESULT* result);
    afx_msg void OnListColumnClick(NMHDR* nm, LRESULT* result);
    afx_msg void OnListDblClk(NMHDR* nm, LRESULT* result);
    afx_msg LRESULT OnScanProgress(WPARAM wParam, LPARAM lParam);
    afx_msg LRESULT OnScanDone(WPARAM wParam, LPARAM lParam);
    afx_msg void OnClean();
    afx_msg LRESULT OnCleanProgress(WPARAM wParam, LPARAM lParam);
    afx_msg LRESULT OnCleanDone(WPARAM wParam, LPARAM lParam);
    DECLARE_MESSAGE_MAP()

private:
    int S(int px) const;  // scale for the window's DPI
    void MoveCtrl(int id, int x, int y, int w, int h);
    void Layout(int cx, int cy);
    void UpdateDisks();
    void Populate();
    void UpdateSummary();
    void ShowDetails(size_t findingIndex);
    void ShowOverview();
    void SetScanning(bool on);
    bool PassesFilter(const ddc::Finding& f) const;
    // Checked findings, without those lying entirely inside another checked one.
    std::vector<size_t> EffectiveSelection() const;

    struct ToolTask {
        ddc::Action action;
        std::wstring path, name;
    };
    std::vector<ToolTask> m_pendingTools;  // opened after cleaning: installers and folders
    int SelectedFinding() const;

    CListCtrl m_list;
    CProgressCtrl m_progress;
    CComboBox m_filter;
    CEdit m_details;

    std::unique_ptr<ddc::ScanResult> m_result;
    std::vector<char> m_checked;  // per finding
    std::thread m_worker;
    std::atomic<bool> m_cancel{false};
    bool m_scanning = false;
    bool m_populating = false;
    int m_sortColumn = 3;
    bool m_sortAscending = false;
};
