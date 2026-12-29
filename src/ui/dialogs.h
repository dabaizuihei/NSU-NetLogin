#pragma once
#include <wx/wx.h>
#include <wx/timer.h>

/* Open campus portal http://2.2.2.2/ in a Chromium-based browser with --no-proxy-server and a
 * dedicated profile directory so the system proxy (e.g. Clash) never intercepts it. Falls back to
 * wxLaunchDefaultBrowser when no supported Chromium browser is found. */
bool OpenPortalDirect(wxWindow *parent);

class ChooseDialog : public wxDialog {
public:
    ChooseDialog(wxWindow *parent, const wxString &wired_mac, const wxString &wifi_mac);

private:
    void OnTick(wxTimerEvent &evt);
    void OnClose(wxCloseEvent &evt);
    wxTimer timer_;
    wxStaticText *countdown_;
    int remaining_ = 10;
};

class AboutDialog : public wxDialog {
public:
    explicit AboutDialog(wxWindow *parent);

private:
    void OnCopy(wxCommandEvent &evt);
    void OnOpen(wxCommandEvent &evt);
};
