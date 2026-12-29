#pragma once
#include <wx/wx.h>
#include <wx/timer.h>

/* Bottom-right toast that never steals focus. Progress toasts stay until replaced by a result. */
class ToastWindow : public wxFrame {
public:
    enum Kind { KindSuccess = 0, KindError = 1, KindPhone = 3, KindProgress = 4 };

    explicit ToastWindow(wxWindow *owner);
    void ShowMessage(Kind kind, const wxString &text);

private:
    void OnTimer(wxTimerEvent &evt);
    void OnClose(wxCloseEvent &evt);
    void OnPortal(wxCommandEvent &evt);
    void PlaceBottomRight();

    wxPanel *panel_;
    wxStaticText *label_;
    wxButton *portal_btn_;
    wxTimer timer_;
    Kind kind_;
};
