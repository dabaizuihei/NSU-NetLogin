#include "i18n.h"
#include "widgets.h"
#include "nsu_xpm.h"
#include <wx/bmpbndl.h>
#include <wx/settings.h>
#include "dialogs.h"
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include "nsu.h"


static bool LaunchChromiumDirect(const wxString &exe, const wxString &profile_dir) {
    if (exe.empty() || !wxFileName::FileExists(exe)) return false;
    wxString cmd = wxString::Format("\"%s\" --no-proxy-server --user-data-dir=\"%s\" \"%s\"",
                                   exe, profile_dir, wxString::FromUTF8(NSU_PORTAL_URL));
    return wxExecute(cmd, wxEXEC_ASYNC) != 0;
}

bool OpenPortalDirect(wxWindow *parent) {
    (void)parent;
#ifdef _WIN32
    wxString pf, pf86, local;
    wxGetEnv("ProgramFiles", &pf);
    wxGetEnv("ProgramFiles(x86)", &pf86);
    wxGetEnv("LOCALAPPDATA", &local);
    wxString temp_dir = wxStandardPaths::Get().GetTempDir();
    wxString profile = temp_dir + wxFILE_SEP_PATH + "NSU-NetLogin-Portal-Profile";
    const wxString candidates[] = {
        pf + wxFILE_SEP_PATH + "Google\\Chrome\\Application\\chrome.exe",
        local + wxFILE_SEP_PATH + "Google\\Chrome\\Application\\chrome.exe",
        pf86 + wxFILE_SEP_PATH + "Google\\Chrome\\Application\\chrome.exe",
        pf86 + wxFILE_SEP_PATH + "Microsoft\\Edge\\Application\\msedge.exe",
        pf + wxFILE_SEP_PATH + "Microsoft\\Edge\\Application\\msedge.exe"
    };
    for (const wxString &c : candidates) {
        if (LaunchChromiumDirect(c, profile)) return true;
    }
#elif defined(__APPLE__)
    wxString profile = wxStandardPaths::Get().GetTempDir() + "/nsu-portal-browser-profile";
    const wxString apps[] = {
        "/Applications/Google Chrome.app/Contents/MacOS/Google Chrome",
        "/Applications/Microsoft Edge.app/Contents/MacOS/Microsoft Edge",
        "/Applications/Chromium.app/Contents/MacOS/Chromium"
    };
    for (const wxString &bin : apps) {
        if (wxFileName::FileExists(bin) && LaunchChromiumDirect(bin, profile)) return true;
    }
#else
    wxString cache = wxStandardPaths::Get().GetUserDir(wxStandardPaths::Dir_Cache);
    wxString profile = cache + "/nsu-portal-browser-profile";
    const wxString bins[] = {"google-chrome", "chromium", "chromium-browser", "microsoft-edge"};
    for (const wxString &name : bins) {
        wxArrayString out_lines;
        const wxString find_cmd = wxString::FromUTF8("sh -c 'command -v ") + name + wxString::FromUTF8("'");
        if (wxExecute(find_cmd, out_lines, wxEXEC_SYNC) <= 0 || out_lines.IsEmpty()) continue;
        wxString path = out_lines[0];
        path.Trim(true).Trim(false);
        if (!path.IsEmpty() && LaunchChromiumDirect(path, profile)) return true;
    }
#endif
    return wxLaunchDefaultBrowser(wxString::FromUTF8(NSU_PORTAL_URL));
}


static wxFont AboutLabelFont(wxWindow *w, int delta = 0, bool bold = false) {
    wxFont f = w->GetFont();
    if (delta != 0) f.SetPointSize(f.GetPointSize() + delta);
    f.SetWeight(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    return f;
}

AboutDialog::AboutDialog(wxWindow *parent)
    : wxDialog(parent, wxID_ANY, Tr("关于", "About"),
               wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
    const UiPalette pal = MakeUiPalette(wxSystemSettings::GetAppearance().IsDark());
    SetBackgroundColour(pal.window);

    auto *outer = new wxBoxSizer(wxVERTICAL);

    // 头部：与主页一致的 Logo + 大标题 + 副标题
    auto *header = new wxBoxSizer(wxHORIZONTAL);
    wxVector<wxBitmap> logo_bmps;
    wxBitmap logo_b1(nsu_logo_xpm); logo_b1.SetScaleFactor(1.0); logo_bmps.push_back(logo_b1);
    wxBitmap logo_b2(nsu_logo_xpm_2x); logo_b2.SetScaleFactor(2.0); logo_bmps.push_back(logo_b2);
    wxBitmap logo_b3(nsu_logo_xpm_3x); logo_b3.SetScaleFactor(3.0); logo_bmps.push_back(logo_b3);
    auto *logo = new wxStaticBitmap(this, wxID_ANY, wxBitmapBundle::FromBitmaps(logo_bmps),
                                    wxDefaultPosition, FromDIP(wxSize(48, 48)));
    header->Add(logo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));

    auto *titles = new wxBoxSizer(wxVERTICAL);
    auto *title = new UiLabel(this, wxID_ANY, wxString::FromUTF8("NSU-NetLogin"));
    title->SetFont(AboutLabelFont(this, 7, true));
    title->SetTextColors(pal.text, pal.window);
    title->SetBackgroundColour(pal.window);
    titles->Add(title, 0);
    auto *subtitle = new UiLabel(this, wxID_ANY, Tr("校园网入网认证客户端", "Campus Network"));
    subtitle->SetFont(AboutLabelFont(this, -1));
    subtitle->SetTextColors(pal.muted, pal.window);
    subtitle->SetBackgroundColour(pal.window);
    titles->Add(subtitle, 0, wxTOP, FromDIP(1));
    header->Add(titles, 1, wxALIGN_CENTER_VERTICAL);
    outer->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    // 信息卡片：三行干净键值
    auto *card = new CardPanel(this);
    card->ApplyPalette(pal);
    auto *card_box = new wxBoxSizer(wxVERTICAL);

    auto add_kv_row = [&](const wxString &key, const wxString &val, bool with_divider) {
        if (with_divider) {
            auto *div = new wxPanel(card, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
            div->SetBackgroundColour(pal.border);
            card_box->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(8));
        }
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        auto *k = new UiLabel(card, wxID_ANY, key);
        k->SetFont(AboutLabelFont(card, 0, true));
        k->SetTextColors(pal.text, pal.card);
        k->SetBackgroundColour(pal.card);
        row->Add(k, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        row->AddStretchSpacer(1);
        auto *v = new UiLabel(card, wxID_ANY, val);
        v->SetFont(AboutLabelFont(card, -1));
        v->SetTextColors(pal.muted, pal.card);
        v->SetBackgroundColour(pal.card);
        row->Add(v, 0, wxALIGN_CENTER_VERTICAL);
        card_box->Add(row, 0, wxEXPAND);
    };

    add_kv_row(Tr("版本", "Version"), wxString::Format("v%s", NSU_VERSION), false);
    add_kv_row(Tr("跨平台重构", "Cross-platform"), wxString::FromUTF8("dabaizuihei"), true);
    add_kv_row(Tr("项目仓库", "Repository"), wxString::FromUTF8(NSU_REPOSITORY_URL), true);

    auto *card_pad = new wxBoxSizer(wxVERTICAL);
    card_pad->Add(card_box, 1, wxEXPAND | wxALL, FromDIP(12));
    card->SetSizer(card_pad);
    outer->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    SetSizer(outer);
    SetMinSize(FromDIP(wxSize(500, 240)));
    wxSize best = GetBestSize();
    if (best.x < FromDIP(500)) best.x = FromDIP(500);
    SetClientSize(best);
    Layout();
    CentreOnParent();

}
