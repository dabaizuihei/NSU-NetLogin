#pragma once
#include <wx/wx.h>
#include <memory>
#include "widgets.h"

class UiLabel;
class wxTimer;
struct AboutUpdateState;

enum { NSU_ID_ABOUT_BACK = wxID_HIGHEST + 511 };

/* Open http://2.2.2.2/ in the system default browser first; fall back to an isolated
 * direct-connection Chromium profile only if launching the default browser fails. */
bool OpenPortalDirect(wxWindow *parent);

class AboutPanel : public wxPanel {
public:
    explicit AboutPanel(wxWindow *parent);
    ~AboutPanel() override;

    void StartPageCheck();
    void SetPaletteColors(const UiPalette &pal);
    void Retranslate();

private:
    void StartUpdateCheck();
    void StartUpdateDownload();
    void OnUpdateButton(wxCommandEvent &evt);
    void OnUpdateTimer(wxTimerEvent &evt);
    void SetUpdateStatus(const wxString &text, const wxColour &fg);

    ModernButton *back_btn_ = nullptr;
    UiLabel *title_ = nullptr;
    UiLabel *k_ver_ = nullptr;
    UiLabel *k_rebuild_ = nullptr;
    UiLabel *k_repo_ = nullptr;
    UiLabel *k_update_ = nullptr;
    ModernButton *update_btn_ = nullptr;
    UiLabel *v_ver_ = nullptr;
    UiLabel *v_rebuild_ = nullptr;
    UiLabel *v_repo_ = nullptr;
    UiLabel *update_status_ = nullptr;
    wxPanel *dividers_[3] = {nullptr, nullptr, nullptr};
    CardPanel *card_ = nullptr;
    UiPalette pal_ = MakeUiPalette(false);
    wxTimer *update_timer_ = nullptr;
    wxColour last_status_fg_ = wxColour(90, 100, 120);
    int last_shown_stage_ = -1;
    std::shared_ptr<AboutUpdateState> update_state_;
};
