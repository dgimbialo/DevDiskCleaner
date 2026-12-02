// "Find projects on the disks": walks the chosen disks in the background and offers the folders
// that hold projects, so the user does not have to know or type them.
#pragma once

#include <atomic>
#include <string>
#include <thread>
#include <vector>

#include "framework.h"
#include "resource.h"

#include <ddc/Discovery.h>

class CDiscoverDlg : public CDialogEx {
public:
    CDiscoverDlg(const ddc::Settings& settings, CWnd* parent = nullptr);
    ~CDiscoverDlg() override;

    // Folders to add as project roots (a too broad folder, like the user profile, is replaced by
    // its projects one by one).
    std::vector<std::wstring> chosen;

protected:
    void DoDataExchange(CDataExchange* pDX) override;
    BOOL OnInitDialog() override;
    void OnOK() override;
    void OnCancel() override;

    afx_msg void OnStart();
    afx_msg void OnStop();
    afx_msg void OnDestroy();
    afx_msg void OnListItemChanged(NMHDR* nm, LRESULT* result);
    afx_msg LRESULT OnProgress(WPARAM wParam, LPARAM lParam);
    afx_msg LRESULT OnDone(WPARAM wParam, LPARAM lParam);
    DECLARE_MESSAGE_MAP()

private:
    void StopWorker();
    void SetRunning(bool on);
    void Fill();
    void ShowFolder(size_t index);

    ddc::Settings m_settings;
    CListCtrl m_disks;
    CListCtrl m_list;
    CEdit m_details;
    std::thread m_worker;
    std::atomic<bool> m_cancel{false};
    bool m_running = false;
    ULONGLONG m_startedAt = 0;
    std::vector<ddc::FoundFolder> m_found;  // only folders not covered by the current roots
    size_t m_covered = 0;
};
