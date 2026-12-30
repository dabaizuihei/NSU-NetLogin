#include "i18n.h"
#include "widgets.h"
#include "dialogs.h"
#include <wx/stdpaths.h>
#include <wx/utils.h>
#include <wx/filename.h>
#include "nsu.h"
#include <wx/timer.h>
#include <mutex>
#include <string>
#include <cstring>
#include <thread>

static bool LaunchChromiumDirect(const wxString &exe, const wxString &profile_dir) {
    if (exe.empty() || !wxFileName::FileExists(exe)) return false;
    wxString cmd = wxString::Format("\"%s\" --incognito --no-proxy-server --user-data-dir=\"%s\" \"%s\"",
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
    const wxString names[] = {"google-chrome", "chromium", "chromium-browser", "microsoft-edge"};
    for (const wxString &name : names) {
        wxArrayString out_lines;
        const wxString find_cmd = wxString::FromUTF8("sh -c 'command -v ") + name + wxString::FromUTF8("'");
        if (wxExecute(find_cmd, out_lines, wxEXEC_SYNC) <= 0 || out_lines.IsEmpty()) continue;
        wxString path = out_lines[0];
        path.Trim(true).Trim(false);
        if (!path.IsEmpty() && LaunchChromiumDirect(path, profile)) return true;
    }
#endif
    /* Fallback to the default browser only when no direct no-proxy Chromium launch worked. */
    return wxLaunchDefaultBrowser(wxString::FromUTF8(NSU_PORTAL_URL));
}

enum { ID_ABOUT_UPDATE_BTN = 29101, ID_ABOUT_UPDATE_TIMER = 29102 };

struct AboutUpdateState {
    std::mutex mu;
    int stage = 0;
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

AboutPanel::AboutPanel(wxWindow *parent)
    : wxPanel(parent, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE) {
    const UiPalette pal = MakeUiPalette(wxSystemSettings::GetAppearance().IsDark());
    SetBackgroundColour(pal.window);

    auto *outer = new wxBoxSizer(wxVERTICAL);
    auto *head = new wxBoxSizer(wxHORIZONTAL);
    back_btn_ = new ModernButton(this, NSU_ID_ABOUT_BACK, Tr("返回", "Back"),
                                 ModernButton::Secondary, 34);
    back_btn_->SetTranslatable("返回", "Back");
    head->Add(back_btn_, 0, wxALIGN_CENTER_VERTICAL);
    title_ = new UiLabel(this, wxID_ANY, Tr("关于", "About"));
    title_->SetTranslatable("关于", "About");
    title_->SetFont(AboutLabelFont(this, 4, true));
    head->Add(title_, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    outer->Add(head, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    card_ = new CardPanel(this);
    card_->ApplyPalette(pal);
    auto *card_box = new wxBoxSizer(wxVERTICAL);

    auto make_divider = [&](int idx, bool top_margin) {
        auto *div = new wxPanel(card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
        div->SetBackgroundColour(pal.border);
        card_box->Add(div, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(top_margin ? 8 : 0));
        dividers_[idx] = div;
    };

    auto add_kv = [&](int div_idx, bool with_div, const char *zh, const char *en,
                     UiLabel **k_out, UiLabel **v_out, const wxString &val, bool top_margin = true) {
        if (with_div) make_divider(div_idx, top_margin);
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        auto *k = new UiLabel(card_, wxID_ANY, Tr(zh, en));
        k->SetFont(AboutLabelFont(card_, 0, true));
        row->Add(k, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        row->AddStretchSpacer(1);
        auto *v = new UiLabel(card_, wxID_ANY, val);
        v->SetFont(AboutLabelFont(card_, -1));
        row->Add(v, 0, wxALIGN_CENTER_VERTICAL);
        card_box->Add(row, 0, wxEXPAND);
        *k_out = k;
        if (v_out) *v_out = v;
    };

    add_kv(0, false, "版本", "Version", &k_ver_, &v_ver_, wxString::Format("v%s", NSU_VERSION));
    add_kv(0, true, "跨平台重构", "Cross-platform", &k_rebuild_, &v_rebuild_, wxString::FromUTF8("dabaizuihei"));
    add_kv(1, true, "项目仓库", "Repository", &k_repo_, &v_repo_, wxString::FromUTF8(NSU_REPOSITORY_URL));

    make_divider(2, true);
    {
        auto *row = new wxBoxSizer(wxHORIZONTAL);
        k_update_ = new UiLabel(card_, wxID_ANY, Tr("更新", "Updates"));
        k_update_->SetFont(AboutLabelFont(card_, 0, true));
        row->Add(k_update_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
        row->AddStretchSpacer(1);
        update_btn_ = new ModernButton(card_, ID_ABOUT_UPDATE_BTN, Tr("检查更新", "Check Update"),
                                       ModernButton::Primary, 32);
        update_btn_->SetTranslatable("检查更新", "Check Update");
        row->Add(update_btn_, 0, wxALIGN_CENTER_VERTICAL);
        card_box->Add(row, 0, wxEXPAND);
    }
    update_status_ = new UiLabel(card_, wxID_ANY, wxString());
    update_status_->SetFont(AboutLabelFont(card_, -1));
    card_box->Add(update_status_, 0, wxEXPAND | wxTOP, FromDIP(6));


    auto *card_pad = new wxBoxSizer(wxVERTICAL);
    card_pad->Add(card_box, 1, wxEXPAND | wxALL, FromDIP(12));
    card_->SetSizer(card_pad);
    outer->Add(card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    outer->Add(0, FromDIP(12), 0);

    SetSizer(outer);
    SetPaletteColors(pal);
    Layout();

    Bind(wxEVT_BUTTON, &AboutPanel::OnUpdateButton, this, ID_ABOUT_UPDATE_BTN);
    Bind(wxEVT_TIMER, &AboutPanel::OnUpdateTimer, this, ID_ABOUT_UPDATE_TIMER);
    update_state_ = std::make_shared<AboutUpdateState>();
    update_timer_ = new wxTimer(this, ID_ABOUT_UPDATE_TIMER);
    update_timer_->Start(250);
}

AboutPanel::~AboutPanel() {
    if (update_timer_) {
        update_timer_->Stop();
        delete update_timer_;
        update_timer_ = nullptr;
    }
    if (update_state_) update_state_->cancel = 1;
}

void AboutPanel::Retranslate() {
    if (back_btn_) back_btn_->Retranslate();
    if (title_) title_->Retranslate();
    if (k_ver_) k_ver_->SetLabel(Tr("版本", "Version"));
    if (k_rebuild_) k_rebuild_->SetLabel(Tr("跨平台重构", "Cross-platform"));
    if (k_repo_) k_repo_->SetLabel(Tr("项目仓库", "Repository"));
    if (k_update_) k_update_->SetLabel(Tr("更新", "Updates"));
    Layout();
}

void AboutPanel::SetPaletteColors(const UiPalette &pal) {
    pal_ = pal;
    SetBackgroundColour(pal.window);
    if (card_) card_->ApplyPalette(pal);
    if (title_) title_->SetTextColors(pal.text, pal.window);
    UiLabel *keys[] = {k_ver_, k_rebuild_, k_repo_, k_update_};
    for (UiLabel *k : keys) if (k) k->SetTextColors(pal.text, pal.card);
    UiLabel *vals[] = {v_ver_, v_rebuild_, v_repo_};
    for (UiLabel *v : vals) if (v) v->SetTextColors(pal.muted, pal.card);
    for (wxPanel *d : dividers_) if (d) d->SetBackgroundColour(pal.border);
    if (update_status_) update_status_->SetTextColors(last_status_fg_, pal.card);
    if (back_btn_) { back_btn_->SetPaletteColors(pal); back_btn_->SetOuterBg(pal.window); }
    if (update_btn_) update_btn_->SetPaletteColors(pal);
}

void AboutPanel::SetUpdateStatus(const wxString &text, const wxColour &fg) {
    last_status_fg_ = fg;
    if (!update_status_) return;
    update_status_->SetToolTip(text);
    if (update_status_->GetLabel() != text) update_status_->SetLabel(text);
    update_status_->SetTextColors(fg, pal_.card);
}

void AboutPanel::StartPageCheck() {
    StartUpdateCheck();
}

void AboutPanel::StartUpdateCheck() {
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
    const UiPalette &pal = pal_;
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

void AboutPanel::StartUpdateDownload() {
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
    const UiPalette &pal = pal_;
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

void AboutPanel::OnUpdateButton(wxCommandEvent &evt) {
    (void)evt;
    bool want_download = false;
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        want_download = (update_state_->stage == 2 && update_state_->info.available);
    }
    if (want_download) StartUpdateDownload();
    else StartUpdateCheck();
}

void AboutPanel::OnUpdateTimer(wxTimerEvent &evt) {
    (void)evt;
    if (!IsShown() || !update_state_ || !update_status_) return;
    int stage = 0;
    NsuUpdateInfo info{};
    std::string msg;
    {
        std::lock_guard<std::mutex> lock(update_state_->mu);
        stage = update_state_->stage;
        info = update_state_->info;
        msg = update_state_->msg;
        if (stage == 5) update_state_->stage = 0;
    }
    if (stage != 5 && stage == last_shown_stage_) return;
    last_shown_stage_ = stage;

    const UiPalette &pal = pal_;
    if (stage == 1 || stage == 4) return;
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
            wxWindow *top = wxGetTopLevelParent(this);
            if (top) {
                wxCommandEvent quit_evt(wxEVT_MENU, wxID_EXIT);
                wxPostEvent(top, quit_evt);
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
