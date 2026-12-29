#include "dialogs.h"
#include <wx/clipbrd.h>
#include <wx/filename.h>
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include "nsu.h"

static void ApplyDialogTheme(wxWindow *win);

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

#include <functional>

static void ApplyDialogTheme(wxWindow *win) {
    const bool dark = wxSystemSettings::GetAppearance().IsDark();
    if (!dark) return;
    const wxColour bg(24, 32, 45);
    const wxColour fg(237, 242, 250);
    const wxColour muted(154, 168, 188);
    win->SetBackgroundColour(bg);
    std::function<void(wxWindow *)> walk = [&](wxWindow *w) {
        for (wxWindow *child : w->GetChildren()) {
            if (dynamic_cast<wxStaticText *>(child)) {
                wxStaticText *st = static_cast<wxStaticText *>(child);
                wxColour cur = st->GetForegroundColour();
                st->SetForegroundColour((cur.Red() < 130) ? fg : muted);
                st->SetBackgroundColour(bg);
            } else if (dynamic_cast<wxTextCtrl *>(child)) {
                child->SetBackgroundColour(wxColour(15, 22, 33));
                child->SetForegroundColour(fg);
            } else if (!dynamic_cast<wxButton *>(child)) {
                child->SetBackgroundColour(bg);
            }
            walk(child);
        }
    };
    walk(win);
}
ChooseDialog::ChooseDialog(wxWindow *parent, const wxString &wired_mac, const wxString &wifi_mac)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("校园网连接方式"), wxDefaultPosition, wxDefaultSize,
               wxDEFAULT_DIALOG_STYLE | wxSTAY_ON_TOP),
      timer_(this) {
    auto *outer = new wxBoxSizer(wxVERTICAL);

    auto *title = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("Wi-Fi 和网线均已连接"));
    wxFont tf = title->GetFont();
    tf.SetPointSize(tf.GetPointSize() + 2);
    tf.SetWeight(wxFONTWEIGHT_BOLD);
    title->SetFont(tf);
    outer->Add(title, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(22));

    auto *desc = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("选择用于校园网认证的网卡。"));
    outer->Add(desc, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    auto *wired = new wxButton(this, wxID_NO,
                               wxString::FromUTF8("使用网线（MAC ") + wired_mac + wxString::FromUTF8("）"));
    auto *wifi = new wxButton(this, wxID_YES,
                              wxString::FromUTF8("使用 Wi-Fi（MAC ") + wifi_mac + wxString::FromUTF8("）"));
    wired->SetMinSize(FromDIP(wxSize(360, 44)));
    wifi->SetMinSize(FromDIP(wxSize(360, 44)));
    outer->Add(wired, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(18));
    outer->Add(wifi, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    countdown_ = new wxStaticText(
        this, wxID_ANY, wxString::FromUTF8("10 秒后自动使用网线 MAC"));
    countdown_->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    outer->Add(countdown_, 0, wxALIGN_CENTER_HORIZONTAL | wxALL, FromDIP(16));

    SetSizerAndFit(outer);
    CentreOnParent();

    wired->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        timer_.Stop();
        EndModal(wxID_NO);
    });
    wifi->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) {
        timer_.Stop();
        EndModal(wxID_YES);
    });
    Bind(wxEVT_TIMER, &ChooseDialog::OnTick, this);
    Bind(wxEVT_CLOSE_WINDOW, &ChooseDialog::OnClose, this);
    timer_.Start(1000);
    ApplyDialogTheme(this);
}

void ChooseDialog::OnTick(wxTimerEvent &evt) {
    (void)evt;
    remaining_--;
    if (remaining_ <= 0) {
        timer_.Stop();
        EndModal(wxID_NO);
        return;
    }
    countdown_->SetLabel(wxString::Format(wxString::FromUTF8("%d 秒后自动使用网线 MAC"), remaining_));
    Layout();
}

void ChooseDialog::OnClose(wxCloseEvent &evt) {
    evt.Veto();
    timer_.Stop();
    EndModal(wxID_NO);
}

AboutDialog::AboutDialog(wxWindow *parent)
    : wxDialog(parent, wxID_ANY, wxString::FromUTF8("关于 NSU 校园网"),
               wxDefaultPosition, wxDefaultSize, wxDEFAULT_DIALOG_STYLE) {
    auto *outer = new wxBoxSizer(wxVERTICAL);

    auto *title = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("NSU 校园网自动登录"));
    wxFont tf = title->GetFont();
    tf.SetPointSize(tf.GetPointSize() + 4);
    tf.SetWeight(wxFONTWEIGHT_BOLD);
    title->SetFont(tf);
    outer->Add(title, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(22));

    auto *ver = new wxStaticText(
        this, wxID_ANY,
        wxString::Format(wxString::FromUTF8("v%s  ·  原作者：L1Xu4n  ·  跨平台重构：dabaizuihei"),
                             NSU_VERSION));
    ver->SetForegroundColour(wxSystemSettings::GetColour(wxSYS_COLOUR_GRAYTEXT));
    outer->Add(ver, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    auto *license = new wxStaticText(
        this, wxID_ANY,
        wxString::FromUTF8("本程序是 NSU-NetLogin 的跨平台重构版本，保留原版全部校园网功能与作者署名。"
                           "界面基于 wxWidgets 原生控件构建。"));
    license->Wrap(FromDIP(440));
    outer->Add(license, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(14));

    auto *repoLabel = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("项目仓库："));
    outer->Add(repoLabel, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(14));
    auto *repo = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(NSU_REPOSITORY_URL), wxDefaultPosition,
                               wxDefaultSize, wxTE_READONLY);
    outer->Add(repo, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    auto *origLabel = new wxStaticText(this, wxID_ANY, wxString::FromUTF8("原版项目："));
    outer->Add(origLabel, 0, wxLEFT | wxRIGHT | wxTOP, FromDIP(12));
    auto *orig = new wxTextCtrl(this, wxID_ANY, wxString::FromUTF8(NSU_ORIGINAL_URL), wxDefaultPosition,
                               wxDefaultSize, wxTE_READONLY);
    outer->Add(orig, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(6));

    auto *buttons = new wxBoxSizer(wxHORIZONTAL);
    auto *copy = new wxButton(this, wxID_ANY, wxString::FromUTF8("复制仓库地址"));
    auto *open = new wxButton(this, wxID_ANY, wxString::FromUTF8("打开 GitHub 仓库"));
    auto *close = new wxButton(this, wxID_CANCEL, wxString::FromUTF8("关闭"));
    buttons->Add(copy, 0, wxRIGHT, FromDIP(8));
    buttons->Add(open, 0, wxRIGHT, FromDIP(8));
    buttons->AddStretchSpacer(1);
    buttons->Add(close, 0);
    outer->Add(buttons, 0, wxEXPAND | wxALL, FromDIP(18));

    SetSizerAndFit(outer);
    SetMinSize(FromDIP(wxSize(520, -1)));
    Fit();
    CentreOnParent();

    copy->Bind(wxEVT_BUTTON, &AboutDialog::OnCopy, this);
    open->Bind(wxEVT_BUTTON, &AboutDialog::OnOpen, this);
    close->Bind(wxEVT_BUTTON, [this](wxCommandEvent &) { EndModal(wxID_CANCEL); });
    ApplyDialogTheme(this);
}

void AboutDialog::OnCopy(wxCommandEvent &evt) {
    (void)evt;
    if (wxTheClipboard->Open()) {
        wxTheClipboard->SetData(new wxTextDataObject(wxString::FromUTF8(NSU_REPOSITORY_URL)));
        wxTheClipboard->Close();
        wxMessageBox(wxString::FromUTF8("仓库地址已复制到剪贴板。"), wxString::FromUTF8("关于"),
                     wxOK | wxICON_INFORMATION, this);
    }
}

void AboutDialog::OnOpen(wxCommandEvent &evt) {
    (void)evt;
    if (!wxLaunchDefaultBrowser(wxString::FromUTF8(NSU_REPOSITORY_URL))) {
        wxMessageBox(wxString::FromUTF8("无法打开默认浏览器，请手动访问：") +
                         wxString::FromUTF8(NSU_REPOSITORY_URL),
                     wxString::FromUTF8("打开失败"), wxOK | wxICON_WARNING, this);
    }
}
