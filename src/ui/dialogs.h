#pragma once
#include <wx/wx.h>
#include <memory>

class UiLabel;
struct AboutUpdateState;

/* Open http://2.2.2.2/ in the system default browser first; fall back to an isolated
 * direct-connection Chromium profile only if launching the default browser fails. */
bool OpenPortalDirect(wxWindow *parent);

class AboutDialog : public wxDialog {
public:
    explicit AboutDialog(wxWindow *parent);
    ~AboutDialog() override;

private:
    void StartUpdateCheck();
    void StartUpdateDownload();
    void OnUpdateButton(wxCommandEvent &evt);
    void OnUpdateTimer(wxTimerEvent &evt);
    void SetUpdateStatus(const wxString &text, const wxColour &fg);

    wxButton *update_btn_ = nullptr;
    UiLabel *update_status_ = nullptr;
    wxTimer *update_timer_ = nullptr;
    wxColour card_bg_;
    int last_shown_stage_ = -1;
    std::shared_ptr<AboutUpdateState> update_state_;
};
