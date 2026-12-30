#pragma once
#include <wx/wx.h>

/* Open campus portal http://2.2.2.2/ in a Chromium-based browser with --no-proxy-server and a
 * dedicated profile directory so the system proxy (e.g. Clash) never intercepts it. Falls back to
 * wxLaunchDefaultBrowser when no supported Chromium browser is found. */
bool OpenPortalDirect(wxWindow *parent);

class AboutDialog : public wxDialog {
public:
    explicit AboutDialog(wxWindow *parent);

};
