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
#include <wx/timer.h>
#include <mutex>
#include <string>
#include <thread>


static bool LaunchChromiumDirect(const wxString &exe, const wxString &profile_dir) {
    if (exe.empty() || !wxFileName::FileExists(exe)) return false;
    wxString cmd = wxString::Format("\"%s\" --no-proxy-server --user-data-dir=\"%s\" \"%s\"",
                                   exe, profile_dir, wxString::FromUTF8(NSU_PORTAL_URL));
    return wxExecute(cmd, wxEXEC_ASYNC) != 0;
}

bool OpenPortalDirect(wxWindow *parent) {
    (void)parent;
    /* Item 16: prefer the user's default browser; only fall back to an isolated direct-profile
     * Chromium process when the system default browser cannot be launched at all. */
    if (wxLaunchDefaultBrowser(wxString::FromUTF8(NSU_PORTAL_URL)))
        return true;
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
    return false;
}



enum { ID_ABOUT_UPDATE_BTN = 29101, ID_ABOUT_UPDATE_TIMER = 29102 };

struct AboutUpdateState {
    std::mutex mu;
    int stage = 0; /* 0 idle, 1 checking, 2 checked, 3 check_error, 4 downloading, 5 downloaded, 6 download_error */
    volatile int cancel = 0;
    NsuUpdateInfo info{};
    std::string msg;
};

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

    /* Auto-update entry lives here on the About card; status is inline, never popup/toast. */
    card_bg_ = pal.card;
    update_state_ = std::make_shared<AboutUpdateState>();
    {
        auto *div = new wxPanel(card, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
        div->SetBackgroundColour(pal.border);
        card_box->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(8));
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        auto *k = new UiLabel(card, wxID_ANY, Tr("更新", "Updates"));
        k->SetFont(AboutLabelFont(card, 0, true));
        k->SetTextColors(pal.text, pal.card);
        k->SetBackgroundColour(pal.card);
        row->Add(k, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        row->AddStretchSpacer(1);
        update_btn_ = new wxButton(card, ID_ABOUT_UPDATE_BTN, Tr("检查更新", "Check Update"));
        update_btn_->SetFont(AboutLabelFont(card, -1));
        row->Add(update_btn_, 0, wxALIGN_CENTER_VERTICAL);
        card_box->Add(row, 0, wxEXPAND);
    }
    update_status_ = new UiLabel(card, wxID_ANY, wxString());
    update_status_->SetFont(AboutLabelFont(card, -1));
    update_status_->SetTextColors(pal.muted, pal.card);
    update_status_->SetBackgroundColour(pal.card);
    card_box->Add(update_status_, 0, wxEXPAND | wxTOP, FromDIP(6));

    auto *card_pad = new wxBoxSizer(wxVERTICAL);
    card_pad->Add(card_box, 1, wxEXPAND | wxALL, FromDIP(12));
    card->SetSizer(card_pad);
    outer->Add(card, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(12));

    SetSizer(outer);
    wxSize best = GetBestSize();
    if (best.x < FromDIP(500)) best.x = FromDIP(500);
    best.y += FromDIP(24); /* reserve one inline status line so feedback never shifts the layout */
    SetMinSize(best);
    SetClientSize(best);
    Layout();
    CentreOnParent();

    Bind(wxEVT_BUTTON, &AboutDialog::OnUpdateButton, this, ID_ABOUT_UPDATE_BTN);
    Bind(wxEVT_TIMER, &AboutDialog::OnUpdateTimer, this, ID_ABOUT_UPDATE_TIMER);
    update_timer_ = new wxTimer(this, ID_ABOUT_UPDATE_TIMER);
    update_timer_->Start(250);
    StartUpdateCheck();
}

AboutDialog::~AboutDialog() {
    if (update_timer_) {
        update_timer_->Stop();
        delete update_timer_;
        update_timer_ = nullptr;
    }
    if (update_state_) update_state_->cancel = 1;
}

void AboutDialog::SetUpdateStatus(const wxString &text, const wxColour &fg) {
    if (!update_status_) return;
    update_status_->SetToolTip(text);
    if (update_status_->GetLabel() != text) update_status_->SetLabel(text);
    update_status_->SetTextColors(fg, card_bg_);
}

void AboutDialog::StartUpdateCheck() {
    if (!update_state_) return;
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        if (update_state_->stage == 1 || update_state_->stage == 4) return;
        update_state_->stage = 1;
        update_state_->msg.clear();
    }
    last_shown_stage_ = -1;
    if (update_btn_) {
        update_btn_->SetLabel(Tr("检查更新", "Check Update"));
        update_btn_->Enable(false);
    }
    const UiPalette pal = MakeUiPalette(wxSystemSettings::GetAppearance().IsDark());
    SetUpdateStatus(Tr("正在从 GitHub 检查最新版本……", "Checking GitHub for the latest version..."), pal.muted);

    auto st = update_state_;
    std::thread([st]() {
        NsuUpdateInfo info;
        memset(&info, 0, sizeof(info));
        int ok = nsu_update_check(&info);
        std::string err = ok ? std::string() : std::string(nsu_error);
        std::lock_guard<std::mutex> lock(st->mu);
        st->info = info;
        st->msg = err;
        st->stage = ok ? 2 : 3;
    }).detach();
}

void AboutDialog::StartUpdateDownload() {
    if (!update_state_) return;
    NsuUpdateInfo info{};
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        if (update_state_->stage == 4) return;
        if (!update_state_->info.available) {
            StartUpdateCheck();
            return;
        }
        info = update_state_->info;
        update_state_->stage = 4;
        update_state_->msg.clear();
    }
    last_shown_stage_ = -1;
    if (update_btn_) {
        update_btn_->SetLabel(Tr("下载更新", "Update Now"));
        update_btn_->Enable(false);
    }
    const UiPalette pal = MakeUiPalette(wxSystemSettings::GetAppearance().IsDark());
    SetUpdateStatus(Tr("正在下载更新包并校验 SHA256……", "Downloading update package and verifying SHA256..."), pal.muted);

    auto st = update_state_;
    std::thread([st, info]() mutable {
        char path[1200];
        memset(path, 0, sizeof(path));
        int ok = nsu_update_download(&info, path, sizeof(path), &st->cancel);
        std::string out = ok ? std::string(path) : std::string(nsu_error);
        std::lock_guard<std::mutex> lock(st->mu);
        st->msg = out;
        st->stage = ok ? 5 : 6;
    }).detach();
}

void AboutDialog::OnUpdateButton(wxCommandEvent &evt) {
    (void)evt;
    bool want_download = false;
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        want_download = (update_state_->stage == 2 && update_state_->info.available);
    }
    if (want_download) StartUpdateDownload();
    else StartUpdateCheck();
}

void AboutDialog::OnUpdateTimer(wxTimerEvent &evt) {
    (void)evt;
    if (!update_state_ || !update_status_) return;
    int stage = 0;
    NsuUpdateInfo info{};
    std::string msg;
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        stage = update_state_->stage;
        info = update_state_->info;
        msg = update_state_->msg;
        if (stage == 5) update_state_->stage = 0; /* consume once */
    }
    if (stage != 5 && stage == last_shown_stage_) return;
    last_shown_stage_ = stage;

    const UiPalette pal = MakeUiPalette(wxSystemSettings::GetAppearance().IsDark());
    if (stage == 1 || stage == 4) return; /* already shown in Start* */
    if (stage == 2) {
        if (info.available) {
            wxString label = Tr("发现新版本 ", "New version available: ") + wxString::FromUTF8(info.tag);
            SetUpdateStatus(label, pal.accent);
            if (update_btn_) {
                update_btn_->SetLabel(Tr("下载更新", "Update Now"));
                update_btn_->Enable(true);
            }
        } else {
            SetUpdateStatus(Tr("当前已是最新版本", "You are already using the latest version"), pal.success);
            if (update_btn_) {
                update_btn_->SetLabel(Tr("检查更新", "Check Update"));
                update_btn_->Enable(true);
            }
        }
    } else if (stage == 3) {
        SetUpdateStatus(Tr("检查更新失败，请检查网络连接后重试", "Update check failed. Check your network and retry"), pal.danger);
        if (update_btn_) {
            update_btn_->SetLabel(Tr("检查更新", "Check Update"));
            update_btn_->Enable(true);
        }
    } else if (stage == 6) {
        SetUpdateStatus(Tr("下载或校验失败，点击重新尝试", "Download or checksum failed. Click to retry"), pal.danger);
        if (update_btn_) {
            update_btn_->SetLabel(Tr("下载更新", "Update Now"));
            update_btn_->Enable(true);
        }
    } else if (stage == 5) {
        int ar = nsu_update_apply(msg.c_str());
        if (ar == 1) {
            SetUpdateStatus(Tr("安装程序已启动，正在退出软件……", "Installer started, quitting app..."), pal.success);
            if (update_btn_) update_btn_->Enable(false);
            wxWindow *parent = GetParent();
            EndModal(wxID_OK);
            if (parent) {
                wxCommandEvent quit_evt(wxEVT_MENU, wxID_EXIT);
                wxPostEvent(parent, quit_evt);
            }
            return;
        }
        if (update_btn_) {
            update_btn_->SetLabel(Tr("检查更新", "Check Update"));
            update_btn_->Enable(true);
        }
        if (ar == 2) {
#ifdef __APPLE__
            SetUpdateStatus(Tr("已打开 DMG，退出软件后拖入应用程序覆盖", "DMG opened. Quit app and drag to Applications"), pal.success);
#else
            SetUpdateStatus(Tr("已打开更新包，请按提示安装", "Package opened. Follow installer prompts"), pal.success);
#endif
        } else if (ar == 3) {
            SetUpdateStatus(Tr("已替换当前 AppImage，重启软件后生效", "AppImage updated. Restart app to take effect"), pal.success);
        } else if (ar == 4) {
            SetUpdateStatus(Tr("更新包已下载校验：", "Update package saved: ") + wxString::FromUTF8(msg.c_str()), pal.success);
        } else {
            wxString detail = wxString::FromUTF8(nsu_error);
            SetUpdateStatus(Tr("无法启动安装，请手动安装更新包", "Could not start installer. Install package manually"), pal.danger);
            if (!detail.IsEmpty()) update_status_->SetToolTip(detail);
        }
    }
}

