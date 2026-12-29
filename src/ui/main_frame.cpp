#include "main_frame.h"
#include "dialogs.h"
#include "macos_style.h"
#include <wx/settings.h>
#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif
#include "toast.h"
#include "nsu_xpm.h"
#include <wx/display.h>
#include <wx/utils.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>

wxDEFINE_EVENT(EVT_NSU_OP_DONE, NsuOpEvent);
wxDEFINE_EVENT(EVT_NSU_PROGRESS, NsuProgressEvent);
wxDEFINE_EVENT(EVT_NSU_STATE_LOADED, NsuStateEvent);
wxDEFINE_EVENT(EVT_NSU_LINKS, NsuLinksEvent);

static std::atomic<NsuMainFrame *> g_progress_frame{nullptr};

class NsuTrayIcon : public wxTaskBarIcon {
public:
    wxMenu *CreatePopupMenu() override {
        wxMenu *menu = new wxMenu();
        menu->Append(NSU_TRAY_OPEN, wxString::FromUTF8("打开主窗口"));
        menu->AppendSeparator();
        menu->Append(NSU_TRAY_EXIT, wxString::FromUTF8("退出"));
        return menu;
    }
};

static wxString U(const char *s) { return wxString::FromUTF8(s ? s : ""); }

static bool same_ad(const NsuAdapter &a, const NsuAdapter &b) {
    return a.index != 0 && b.index != 0 && nsu_same_adapter(&a, &b);
}

static wxString first_line(const wxString &text) {
    wxString s = text;
    int pos = s.find_first_of("\r\n");
    if (pos != wxString::npos) s = s.Left(static_cast<size_t>(pos));
    return s;
}

static void zero_config(NsuConfig *c) {
    memset(c, 0, sizeof(*c));
}

NsuMainFrame::NsuMainFrame(bool startup_mode, bool check_only)
    : wxFrame(nullptr, wxID_ANY, wxString::FromUTF8("NSU 校园网自动登录"), wxDefaultPosition,
              wxDefaultSize, wxDEFAULT_FRAME_STYLE & ~(wxRESIZE_BORDER | wxMAXIMIZE_BOX)),
      startup_mode_(startup_mode),
      check_only_(check_only),
      monitor_timer_(this, ID_TIMER_MONITOR),
      instance_timer_(this, ID_TIMER_INSTANCE) {
    zero_config(&current_config_);
    zero_config(&pending_config_);
    choose_pending_ = startup_mode_;
    recheck_pending_ = startup_mode_;

    if (const char *env_theme = std::getenv("NSU_THEME")) {
        if (std::strcmp(env_theme, "dark") == 0) theme_mode_ = 2;
        else if (std::strcmp(env_theme, "light") == 0) theme_mode_ = 1;
        else theme_mode_ = 0;
    }

    BuildUi();
    BindEvents();

    tray_ = new NsuTrayIcon();
    wxIcon tray_icon(nsu_app_xpm);
    tray_tip_ = wxString::FromUTF8("NSU 校园网自动登录");
    tray_ok_ = tray_->SetIcon(tray_icon, tray_tip_);
    tray_->Bind(wxEVT_MENU, &NsuMainFrame::OnTrayOpen, this, NSU_TRAY_OPEN);
    tray_->Bind(wxEVT_MENU, &NsuMainFrame::OnTrayExit, this, NSU_TRAY_EXIT);
    tray_->Bind(wxEVT_TASKBAR_LEFT_DCLICK, &NsuMainFrame::OnTrayLeftDclick, this);

    resident_ = true;
    if (!startup_mode_) {
        shown_once_ = true;
        Show();
        CenterInWorkArea();
    }

    monitor_timer_.Start(2000);
    instance_timer_.Start(500);

    StartStateScan(true);
    StartLinksScan();
}

NsuMainFrame::~NsuMainFrame() {
    destroying_ = true;
    monitor_timer_.Stop();
    instance_timer_.Stop();
    g_progress_frame.store(nullptr);
    if (worker_.joinable()) worker_.join();
    if (links_thread_.joinable()) links_thread_.join();
    if (state_thread_.joinable()) state_thread_.join();
    if (toast_) {
        ToastWindow *t = toast_.release();
        t->Destroy();
    }
    if (tray_) {
        tray_->RemoveIcon();
        delete tray_;
        tray_ = nullptr;
    }
    zero_config(&current_config_);
    zero_config(&pending_config_);
}

static wxFont LabelFont(wxWindow *w, int delta = 0, bool bold = false) {
    wxFont f = w->GetFont();
    if (delta != 0) f.SetPointSize(f.GetPointSize() + delta);
    f.SetWeight(bold ? wxFONTWEIGHT_BOLD : wxFONTWEIGHT_NORMAL);
    return f;
}

static InputBox *MakeInput(wxWindow *parent, int id, const wxString &hint, long style = 0) {
    InputBox *b = new InputBox(parent, id, hint, style);
    b->TextCtrl()->SetFont(LabelFont(parent, 0));
    return b;
}

void NsuMainFrame::BuildUi() {
    wxPanel *root = new wxPanel(this, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    root_panel_ = root;

    auto *outer = new wxBoxSizer(wxVERTICAL);

    /* ---------- Header ---------- */
    auto *header = new wxBoxSizer(wxHORIZONTAL);
    auto *logo = new wxStaticBitmap(root, wxID_ANY, wxBitmap(nsu_logo_xpm));
    header->Add(logo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    auto *titles = new wxBoxSizer(wxVERTICAL);
    auto *title = new UiLabel(root, wxID_ANY, wxString::FromUTF8("NSU-NetLogin"));
    title->SetFont(LabelFont(root, 7, true));
    text_labels_.push_back(title);
    auto *subtitle = new UiLabel(root, wxID_ANY,
                                      wxString::FromUTF8("成都东软学院 WebCC 校园网自动登录"));
    subtitle->SetFont(LabelFont(root, -1));
    muted_labels_.push_back(subtitle);
    titles->Add(title, 0);
    titles->Add(subtitle, 0, wxTOP, FromDIP(1));
    header->Add(titles, 1, wxALIGN_CENTER_VERTICAL);
    about_btn_ = new ModernButton(root, ID_BTN_ABOUT, wxString::FromUTF8("关于"),
                                  ModernButton::Secondary, 34);
    about_btn_->SetToolTip(wxString::FromUTF8("版本、作者与原项目署名说明"));
    header->Add(about_btn_, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    /* ---------- Hero status card ---------- */
    hero_card_ = new CardPanel(root);
    cards_.push_back(hero_card_);
    auto *hero_sizer = new wxBoxSizer(wxVERTICAL);

    auto *hero_top = new wxBoxSizer(wxHORIZONTAL);
    campus_label_ = new UiLabel(hero_card_, wxID_ANY, wxString::FromUTF8("校园网 · 状态加载中"));
    campus_label_->SetFont(LabelFont(hero_card_, 4, true));
    text_labels_.push_back(campus_label_);
    hero_top->Add(campus_label_, 1, wxALIGN_CENTER_VERTICAL);
    portal_btn_ = new ModernButton(hero_card_, ID_BTN_PORTAL, wxString::FromUTF8("直连验证网页"),
                                   ModernButton::Secondary, 32);
    portal_btn_->SetToolTip(wxString::FromUTF8("使用不带系统代理的独立浏览器配置打开 http://2.2.2.2/，避免 Clash 拦截校园网页面"));
    hero_top->Add(portal_btn_, 0, wxALIGN_CENTER_VERTICAL);
    hero_sizer->Add(hero_top, 0, wxEXPAND);

    account_label_ = new UiLabel(hero_card_, wxID_ANY, wxString::FromUTF8("正在读取本机账号配置……"));
    account_label_->SetFont(LabelFont(hero_card_, -1));
    muted_labels_.push_back(account_label_);
    hero_sizer->Add(account_label_, 0, wxTOP, FromDIP(3));

    status_label_ = new UiLabel(hero_card_, wxID_ANY, wxString::FromUTF8("正在初始化……"));
    status_label_->SetMinSize(FromDIP(wxSize(-1, 22)));
    status_label_->SetFont(LabelFont(hero_card_, -1));
    hero_sizer->Add(status_label_, 0, wxEXPAND | wxTOP, FromDIP(2));

    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    online_btn_ = new ModernButton(hero_card_, ID_BTN_ONLINE, wxString::FromUTF8("上线"),
                                   ModernButton::Primary, 38);
    offline_btn_ = new ModernButton(hero_card_, ID_BTN_OFFLINE, wxString::FromUTF8("下线"),
                                    ModernButton::Secondary, 38);
    refresh_btn_ = new ModernButton(hero_card_, ID_BTN_REFRESH, wxString::FromUTF8("刷新"),
                                    ModernButton::Secondary, 38);
    actions->Add(online_btn_, 2, wxEXPAND | wxRIGHT, FromDIP(10));
    actions->Add(offline_btn_, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    actions->Add(refresh_btn_, 1, wxEXPAND);
    hero_sizer->Add(actions, 0, wxEXPAND | wxTOP, FromDIP(8));

    auto *hero_sizer_pad = new wxBoxSizer(wxVERTICAL);
    hero_sizer_pad->Add(hero_sizer, 1, wxEXPAND | wxALL, FromDIP(12));
    hero_card_->SetSizer(hero_sizer_pad);
    outer->Add(hero_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    /* ---------- Adapter selection card ---------- */
    adapter_card_ = new CardPanel(root);
    cards_.push_back(adapter_card_);
    auto *ad_box = new wxBoxSizer(wxVERTICAL);
    auto *ad_head = new wxBoxSizer(wxHORIZONTAL);
    auto *ad_title = new UiLabel(adapter_card_, wxID_ANY, wxString::FromUTF8("认证网卡"));
    ad_title->SetFont(LabelFont(adapter_card_, 1, true));
    text_labels_.push_back(ad_title);
    ad_head->Add(ad_title, 1, wxALIGN_CENTER_VERTICAL);
    auto *ad_hint = new UiLabel(adapter_card_, wxID_ANY, wxString::FromUTF8("点击卡片选择登录网卡"));
    ad_hint->SetFont(LabelFont(adapter_card_, -1));
    muted_labels_.push_back(ad_hint);
    ad_head->Add(ad_hint, 0, wxALIGN_CENTER_VERTICAL);
    ad_box->Add(ad_head, 0, wxEXPAND);

    auto *ad_row = new wxBoxSizer(wxHORIZONTAL);
    wired_card_ = new AdapterCard(adapter_card_, ID_RADIO_WIRED, wxString::FromUTF8("网线（有线）"),
                                  wxString::FromUTF8("LAN"));
    wifi_card_ = new AdapterCard(adapter_card_, ID_RADIO_WIFI, wxString::FromUTF8("Wi-Fi 无线"),
                                 wxString::FromUTF8("WiFi"));
    ad_row->Add(wired_card_, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    ad_row->Add(wifi_card_, 1, wxEXPAND);
    ad_box->Add(ad_row, 0, wxEXPAND | wxTOP, FromDIP(8));
    auto *ad_box_pad = new wxBoxSizer(wxVERTICAL);
    ad_box_pad->Add(ad_box, 1, wxEXPAND | wxALL, FromDIP(12));
    adapter_card_->SetSizer(ad_box_pad);
    outer->Add(adapter_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    /* ---------- Inline account configuration card ---------- */
    config_card_ = new CardPanel(root);
    cards_.push_back(config_card_);
    auto *cfg_box = new wxBoxSizer(wxVERTICAL);
    auto *cfg_head = new wxBoxSizer(wxHORIZONTAL);
    auto *cfg_title = new UiLabel(config_card_, wxID_ANY, wxString::FromUTF8("账号配置"));
    cfg_title->SetFont(LabelFont(config_card_, 1, true));
    text_labels_.push_back(cfg_title);
    cfg_head->Add(cfg_title, 1, wxALIGN_CENTER_VERTICAL);
    auto *cfg_sub = new UiLabel(config_card_, wxID_ANY, wxString::FromUTF8("密码加密保存在本机，日志不记录密码"));
    cfg_sub->SetFont(LabelFont(config_card_, -1));
    muted_labels_.push_back(cfg_sub);
    cfg_head->Add(cfg_sub, 0, wxALIGN_CENTER_VERTICAL);
    cfg_box->Add(cfg_head, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto *grid = new wxFlexGridSizer(2, FromDIP(12), FromDIP(6));
    grid->AddGrowableCol(0, 1);
    grid->AddGrowableCol(1, 1);

    auto makeField = [&](const char *label_text, wxWindow *field) {
        auto *cell = new wxBoxSizer(wxVERTICAL);
        auto *lbl = new UiLabel(config_card_, wxID_ANY, wxString::FromUTF8(label_text));
        lbl->SetFont(LabelFont(config_card_, -1, true));
        text_labels_.push_back(lbl);
        cell->Add(lbl, 0, wxBOTTOM, FromDIP(3));
        cell->Add(field, 1, wxEXPAND);
        grid->Add(cell, 1, wxEXPAND);
    };

    account_edit_ = MakeInput(config_card_, ID_INPUT_ACCOUNT, wxString::FromUTF8("学号或校园网账号"));
    package_edit_ = MakeInput(config_card_, ID_INPUT_PACKAGE, wxString::FromUTF8("如 学生-移动-200M"));
    package_edit_->SetMaxLength(511);
    password_edit_ = MakeInput(config_card_, ID_INPUT_PASSWORD, wxString::FromUTF8("不修改原密码可留空"),
                               wxTE_PASSWORD);
    wxArrayString providers;
    providers.Add(wxString::FromUTF8("移动"));
    providers.Add(wxString::FromUTF8("联通"));
    providers.Add(wxString::FromUTF8("电信"));
    provider_seg_ = new SegmentedCtrl(config_card_, ID_SEG_PROVIDER, providers, 76);
    provider_seg_->SetMinSize(FromDIP(wxSize(-1, 32)));

    makeField("校园网账号", account_edit_);
    makeField("登录密码", password_edit_);
    makeField("运营商", provider_seg_);
    makeField("套餐（可留空）", package_edit_);
    cfg_box->Add(grid, 0, wxEXPAND);

    auto *cfg_bottom = new wxBoxSizer(wxHORIZONTAL);
    auto *cfg_tip = new UiLabel(config_card_, wxID_ANY,
                                     wxString::FromUTF8("修改账号后需填写新密码；保存后立即生效。"));
    cfg_tip->SetFont(LabelFont(config_card_, -1));
    muted_labels_.push_back(cfg_tip);
    cfg_bottom->Add(cfg_tip, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(10));
    config_btn_ = new ModernButton(config_card_, ID_BTN_CONFIG, wxString::FromUTF8("保存账号配置"),
                                   ModernButton::Secondary, 34);
    cfg_bottom->Add(config_btn_, 0, wxALIGN_CENTER_VERTICAL);
    cfg_box->Add(cfg_bottom, 0, wxEXPAND | wxTOP, FromDIP(8));
    auto *cfg_box_pad = new wxBoxSizer(wxVERTICAL);
    cfg_box_pad->Add(cfg_box, 1, wxEXPAND | wxALL, FromDIP(12));
    config_card_->SetSizer(cfg_box_pad);
    outer->Add(config_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    /* ---------- General settings card with switches ---------- */
    general_card_ = new CardPanel(root);
    cards_.push_back(general_card_);
    auto *gen_box = new wxBoxSizer(wxVERTICAL);

    auto *row1 = new wxBoxSizer(wxHORIZONTAL);
    auto *r1_text = new wxBoxSizer(wxVERTICAL);
    auto *r1_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("开机自动启动"));
    r1_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(r1_title);
    auto *r1_sub = new UiLabel(general_card_, wxID_ANY,
                                    wxString::FromUTF8("开机或解锁后自动检测并登录校园网（开启/关闭开关）"));
    r1_sub->SetFont(LabelFont(general_card_, -1));
    muted_labels_.push_back(r1_sub);
    r1_text->Add(r1_title, 0);
    r1_text->Add(r1_sub, 0, wxTOP, FromDIP(2));
    row1->Add(r1_text, 1, wxALIGN_CENTER_VERTICAL);
    autostart_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_AUTOSTART);
    autostart_switch_->SetToolTip(wxString::FromUTF8("注册或卸载开机自启动"));
    row1->Add(autostart_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row1, 0, wxEXPAND);

    auto *divider = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider);
    gen_box->Add(divider, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row2 = new wxBoxSizer(wxHORIZONTAL);
    auto *r2_text = new wxBoxSizer(wxVERTICAL);
    auto *r2_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("外观与深色模式"));
    r2_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(r2_title);
    auto *r2_sub = new UiLabel(general_card_, wxID_ANY,
                                    wxString::FromUTF8("跟随系统时随系统外观自动切换浅色/深色"));
    r2_sub->SetFont(LabelFont(general_card_, -1));
    muted_labels_.push_back(r2_sub);
    r2_text->Add(r2_title, 0);
    r2_text->Add(r2_sub, 0, wxTOP, FromDIP(2));
    row2->Add(r2_text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    wxArrayString modes;
    modes.Add(wxString::FromUTF8("跟随系统"));
    modes.Add(wxString::FromUTF8("浅色"));
    modes.Add(wxString::FromUTF8("深色"));
    theme_seg_ = new SegmentedCtrl(general_card_, ID_SEG_THEME, modes, 70);
    theme_seg_->SetSelection(theme_mode_);
    row2->Add(theme_seg_, 0, wxALIGN_CENTER_VERTICAL);
    gen_box->Add(row2, 0, wxEXPAND);
    auto *gen_box_pad = new wxBoxSizer(wxVERTICAL);
    gen_box_pad->Add(gen_box, 1, wxEXPAND | wxALL, FromDIP(12));
    general_card_->SetSizer(gen_box_pad);
    outer->Add(general_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    footer_label_ = new UiLabel(
        root, wxID_ANY,
        wxString::Format(wxString::FromUTF8("v%s  ·  原版作者 L1Xu4n  ·  跨平台重构 dabaizuihei"), NSU_VERSION));
    footer_label_->SetFont(LabelFont(root, -1));
    window_labels_.push_back(footer_label_);
    outer->Add(footer_label_, 0, wxALIGN_CENTER_HORIZONTAL | wxTOP | wxBOTTOM, FromDIP(6));

    root->SetSizer(outer);
    auto *frame_sizer = new wxBoxSizer(wxVERTICAL);
    frame_sizer->Add(root, 1, wxEXPAND);
    SetSizer(frame_sizer);

    ApplyTheme();
    Fit();
    SetMinSize(GetSize());
    Layout();
    CenterInWorkArea();
}

void NsuMainFrame::CenterInWorkArea() {
    wxDisplay disp(this);
    wxRect area = disp.IsOk() ? disp.GetClientArea() : wxRect(0, 0, 1440, 800);
    wxSize sz = GetSize();
    int x = area.GetX() + (area.GetWidth() - sz.GetWidth()) / 2;
    int y = area.GetY() + (area.GetHeight() - sz.GetHeight()) / 2;
    if (y < area.GetY()) y = area.GetY();
    SetPosition(wxPoint(x, y));
}

void NsuMainFrame::ApplyLabelColors(wxWindow *container, const UiPalette &pal) {
    (void)container;
    for (UiLabel *l : text_labels_) {
        l->SetForegroundColour(pal.text);
        l->SetBackgroundColour(l->GetParent() == container ? pal.window : pal.card);
    }
    for (UiLabel *l : muted_labels_) {
        l->SetForegroundColour(pal.muted);
        l->SetBackgroundColour(l->GetParent() == container ? pal.window : pal.card);
    }
    for (UiLabel *l : window_labels_) {
        l->SetForegroundColour(pal.muted);
        l->SetBackgroundColour(pal.window);
    }
}

void NsuMainFrame::ApplyTheme() {
    bool dark = (theme_mode_ == 2) || (theme_mode_ == 0 && wxSystemSettings::GetAppearance().IsDark());
    is_dark_ = dark;
    pal_ = MakeUiPalette(dark);

    NsuApplyNativeWindowAppearance(this, dark);
#ifdef _WIN32
    BOOL dark_val = dark ? TRUE : FALSE;
    DwmSetWindowAttribute(reinterpret_cast<HWND>(GetHWND()), 20, &dark_val, sizeof(dark_val));
#endif

    SetBackgroundColour(pal_.window);
    root_panel_->SetBackgroundColour(pal_.window);
    root_panel_->Refresh();
    for (CardPanel *c : cards_) c->ApplyPalette(pal_);
    for (wxPanel *p : colorable_panels_) p->SetBackgroundColour(pal_.border);

    ApplyLabelColors(root_panel_, pal_);
    for (InputBox *b : {account_edit_, password_edit_, package_edit_}) {
        if (b) b->SetInputColors(pal_);
    }
    if (about_btn_) about_btn_->SetOuterBg(pal_.window);
    for (auto *b : {online_btn_, offline_btn_, refresh_btn_, portal_btn_, config_btn_, about_btn_})
        if (b) b->SetPaletteColors(pal_);
    for (auto *c : {wired_card_, wifi_card_}) if (c) c->SetPaletteColors(pal_);
    if (provider_seg_) provider_seg_->SetPaletteColors(pal_);
    if (theme_seg_) theme_seg_->SetPaletteColors(pal_);
    if (autostart_switch_) autostart_switch_->SetPaletteColors(pal_);

    if (status_label_) {
        wxColour sc = last_status_tone_ == 0 ? pal_.success : (last_status_tone_ == 1 ? pal_.danger : pal_.text);
        status_label_->SetForegroundColour(sc);
        status_label_->SetBackgroundColour(pal_.card);
    }
    if (campus_label_) campus_label_->SetTextColors(pal_.text, pal_.card);
    UpdateCampusView();
    UpdateDynamicControls();
    Refresh();
}

void NsuMainFrame::FillConfigFields(bool force) {
    if (!state_loaded_) return;
    if (initial_config_filled_ && !force) return;
    initial_config_filled_ = true;
    force_config_fill_ = false;
    config_dirty_ = false;

    account_edit_->ChangeValue(configured_ ? U(current_config_.account) : wxString());
    password_edit_->ChangeValue(wxEmptyString);
    package_edit_->ChangeValue(configured_ ? U(current_config_.package) : wxString());
    password_edit_->SetHint(wxString::FromUTF8(configured_ ? "密码已保存，不修改可留空" : "请输入上网密码"));

    int prov = 0;
    if (configured_) {
        if (strcmp(current_config_.provider, "联通") == 0) prov = 1;
        else if (strcmp(current_config_.provider, "电信") == 0) prov = 2;
    }
    provider_seg_->SetSelection(prov);
}

bool NsuMainFrame::BuildInlineConfig(NsuConfig *out, wxString *error) {
    wxString account = account_edit_->GetValue();
    account.Trim(true).Trim(false);
    wxString password = password_edit_->GetValue();
    int prov = provider_seg_->GetSelection();

    if (account.empty() || prov < 0) {
        if (error) *error = wxString::FromUTF8("请填写账号、密码并选择运营商。");
        return false;
    }
    const bool same_account = configured_ && strcmp(current_config_.account, account.utf8_str().data()) == 0;
    if (password.empty() && (!configured_ || current_config_.password[0] == '\0' || !same_account)) {
        if (error) *error = wxString::FromUTF8("请填写新密码（首次配置或更换账号时必须填写密码）。");
        password_edit_->SetFocus();
        return false;
    }

    NsuConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.version = NSU_CONFIG_VERSION;
    wxCharBuffer acc = account.utf8_str();
    wxString pwd_text = password.empty() ? U(current_config_.password) : password;
    wxCharBuffer pwd = pwd_text.utf8_str();
    const char *prov_text = prov == 0 ? "移动" : (prov == 1 ? "联通" : "电信");
    wxString pkg = package_edit_->GetValue();
    pkg.Trim(true).Trim(false);
    wxCharBuffer pkg_buf = pkg.utf8_str();

    strncpy(cfg.account, acc.data(), sizeof(cfg.account) - 1);
    strncpy(cfg.password, pwd.data(), sizeof(cfg.password) - 1);
    strncpy(cfg.provider, prov_text, sizeof(cfg.provider) - 1);
    strncpy(cfg.package, pkg_buf.data(), sizeof(cfg.package) - 1);

    if (!out) return false;
    *out = cfg;
    return true;
}

void NsuMainFrame::BindEvents() {
    Bind(EVT_NSU_OP_DONE, &NsuMainFrame::OnOperationDone, this);
    Bind(EVT_NSU_PROGRESS, &NsuMainFrame::OnProgress, this);
    Bind(EVT_NSU_STATE_LOADED, &NsuMainFrame::OnStateLoaded, this);
    Bind(EVT_NSU_LINKS, &NsuMainFrame::OnLinksLoaded, this);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnMonitorTimer, this, ID_TIMER_MONITOR);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnInstanceTimer, this, ID_TIMER_INSTANCE);
    Bind(wxEVT_CLOSE_WINDOW, &NsuMainFrame::OnClose, this);
    Bind(wxEVT_SIZE, &NsuMainFrame::OnSize, this);
#ifdef wxHAS_POWER_EVENTS
    Bind(wxEVT_POWER_RESUME, &NsuMainFrame::OnPowerResume, this);
#endif
    Bind(wxEVT_MENU, &NsuMainFrame::OnExit, this, wxID_EXIT);

    Bind(wxEVT_RADIOBUTTON, &NsuMainFrame::OnWiredSelected, this, ID_RADIO_WIRED);
    Bind(wxEVT_RADIOBUTTON, &NsuMainFrame::OnWifiSelected, this, ID_RADIO_WIFI);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnOnline, this, ID_BTN_ONLINE);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnOffline, this, ID_BTN_OFFLINE);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnRefresh, this, ID_BTN_REFRESH);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnConfig, this, ID_BTN_CONFIG);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnAutostartSwitch, this, ID_SWITCH_AUTOSTART);
    Bind(EVT_NSU_SEGMENT, &NsuMainFrame::OnThemeSegment, this, ID_SEG_THEME);
    Bind(EVT_NSU_SEGMENT, &NsuMainFrame::OnProviderSegment, this, ID_SEG_PROVIDER);
    for (int id : {ID_INPUT_ACCOUNT, ID_INPUT_PASSWORD, ID_INPUT_PACKAGE}) {
        Bind(wxEVT_TEXT, &NsuMainFrame::OnConfigInput, this, id);
        Bind(wxEVT_TEXT_ENTER, &NsuMainFrame::OnConfig, this, id);
    }
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnAbout, this, ID_BTN_ABOUT);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnPortal, this, ID_BTN_PORTAL);
}

void NsuMainFrame::SetStatus(const wxString &text, int tone) {
    wxString shown = text.IsEmpty() ? wxString(" ") : text;
    if (shown == last_status_text_ && tone == last_status_tone_) return;
    last_status_text_ = shown;
    last_status_tone_ = tone;
    wxColour colour = tone == 0 ? pal_.success : (tone == 1 ? pal_.danger : pal_.text);
    status_label_->SetForegroundColour(colour);
    status_label_->SetBackgroundColour(pal_.card);
    status_label_->SetLabel(shown);
    int w = hero_card_ ? hero_card_->GetClientSize().x - FromDIP(32) : GetClientSize().x - FromDIP(80);
    if (w > FromDIP(200)) status_label_->Wrap(w);
    Layout();
}

void NsuMainFrame::ShowToast(int kind, const wxString &text) {
    if (!toast_) toast_ = std::make_unique<ToastWindow>(this);
    toast_->ShowMessage(static_cast<ToastWindow::Kind>(kind), text);
}

void NsuMainFrame::ShowStartupWaitingToast() {
    ShowToast(ToastWindow::KindProgress,
              wxString::FromUTF8("正在等待校园网连接。\r\n连接 Wi-Fi 或插入网线后将自动登录；"
                                 "关闭提示不影响后台检测。"));
}

void NsuMainFrame::UpdateNetworkView(const NsuLinks &links) {
    const bool changed = !same_ad(visible_links_.wired, links.wired) ||
                         !same_ad(visible_links_.wifi, links.wifi);
    if (changed) {
        campus_state_.selected = campus_state_.other = -1;
        operation_status_.selected = operation_status_.other = -1;
        next_status_check_ = 0;
        status_query_blocked_ = false;
        campus_verification_ = false;
    }
    visible_links_ = links;

    if (ui_choice_ == 0 || (ui_choice_ == 1 && !links.wired.index) ||
        (ui_choice_ == 2 && !links.wifi.index)) {
        ui_choice_ = links.wired.index ? 1 : (links.wifi.index ? 2 : 0);
        selection_pending_ = false;
    }

    auto status_of = [](const NsuAdapter &ad, bool link_up) {
        if (ad.index) return wxString::FromUTF8("已连接");
        if (link_up) return wxString::FromUTF8("等待 IP");
        return wxString::FromUTF8("未连接");
    };

    wxString wired_l1 = links.wired.index ? U(links.wired.ip)
                                          : wxString::FromUTF8(links.wired_connected ? "网线已接入，正在获取地址" : "连接校园网网线后可用");
    wxString wired_l2 = links.wired.index ? (wxString::FromUTF8("MAC ") + U(links.wired.mac))
                                          : wxString::FromUTF8("接口 ") + U(links.wired.name);
    wired_card_->SetAdapterInfo(status_of(links.wired, links.wired_connected != 0), wired_l1, wired_l2,
                                links.wired.index != 0, ui_choice_ == 1);

    wxString wifi_l1 = links.wifi.index ? U(links.wifi.ip)
                                        : wxString::FromUTF8(links.wifi_connected ? "Wi-Fi 已连接，正在获取地址" : "连接校园网 Wi-Fi（NSU-SDN）后可用");
    wxString wifi_l2 = links.wifi.index ? (wxString::FromUTF8("MAC ") + U(links.wifi.mac))
                                        : wxString::FromUTF8("无线网卡自动识别");
    wifi_card_->SetAdapterInfo(status_of(links.wifi, links.wifi_connected != 0), wifi_l1, wifi_l2,
                               links.wifi.index != 0, ui_choice_ == 2);

    UpdateDynamicControls();
    UpdateCampusView();
}

void NsuMainFrame::UpdateDynamicControls() {
    if (!online_btn_) return;
    const bool ready = ui_choice_ == 1 ? visible_links_.wired.index != 0
                                       : (ui_choice_ == 2 && visible_links_.wifi.index != 0);
    const bool can_operate = !busy_ && configured_ && ready;
    online_btn_->Enable(can_operate);
    offline_btn_->Enable(can_operate);
    refresh_btn_->Enable(can_operate);
    wired_card_->SetCardEnabled(!busy_ && visible_links_.wired.index != 0);
    wifi_card_->SetCardEnabled(!busy_ && visible_links_.wifi.index != 0);
    config_btn_->Enable(!busy_);
    account_edit_->Enable(!busy_);
    password_edit_->Enable(!busy_);
    package_edit_->Enable(!busy_);
    provider_seg_->Enable(!busy_);
    autostart_switch_->Enable(!busy_ && (configured_ || installed_ != 0));
    autostart_switch_->SetValue(installed_ > 0);
    portal_btn_->Enable(!busy_);

    if (tray_ && tray_ok_) {
        wxString tip = wxString::FromUTF8("NSU 校园网自动登录");
        if (campus_verification_) tip += wxString::FromUTF8("\n需要电话验证");
        else if (campus_state_.selected == 1) tip += wxString::FromUTF8("\n已上线");
        else if (campus_state_.selected == 0) tip += wxString::FromUTF8("\n未上线");
        if (manual_offline_) tip += wxString::FromUTF8("\n自动重连已暂停");
        if (tip != tray_tip_) {
            tray_->SetIcon(wxIcon(nsu_app_xpm), tip);
            tray_tip_ = tip;
        }
    }
}

void NsuMainFrame::UpdateCampusView() {
    if (!campus_label_) return;
    wxString text;
    int tone = -1;
    if (!state_loaded_) {
        text = wxString::FromUTF8("校园网 · 正在读取状态");
    } else if (!configured_) {
        text = wxString::FromUTF8("校园网 · 尚未配置账号");
    } else if (!visible_links_.wired.index && !visible_links_.wifi.index) {
        text = wxString::FromUTF8("校园网 · 未连接网络");
    } else if (busy_ && (last_mode_ == OP_CONNECT || last_mode_ == OP_CONNECT_MANUAL)) {
        text = wxString::FromUTF8("校园网 · 正在上线（") +
               wxString::FromUTF8(operation_wifi_ ? "Wi-Fi" : "网线") + wxString::FromUTF8("）");
    } else if (busy_ && last_mode_ == OP_DISCONNECT) {
        text = wxString::FromUTF8("校园网 · 正在下线");
    } else if (campus_verification_) {
        text = wxString::FromUTF8("校园网 · 需要电话验证");
        tone = 1;
    } else if (campus_state_.selected == 1) {
        text = wxString::FromUTF8("校园网 · 已上线（") +
               wxString::FromUTF8(ui_choice_ == 2 ? "Wi-Fi" : "网线") + wxString::FromUTF8("）");
        tone = 0;
    } else if (campus_state_.selected == -1) {
        text = (busy_ && last_mode_ == OP_INSPECT) ? wxString::FromUTF8("校园网 · 正在查询")
                                                   : wxString::FromUTF8("校园网 · 状态待确认");
    } else {
        text = wxString::FromUTF8("校园网 · 未上线");
    }
    if (campus_label_->GetLabel() != text) campus_label_->SetLabel(text);
    wxColour colour = tone == 0 ? pal_.success : (tone == 1 ? pal_.danger : pal_.text);
    campus_label_->SetForegroundColour(colour);
    campus_label_->SetBackgroundColour(pal_.card);
}

void NsuMainFrame::RefreshState(bool explain) {
    if (state_loaded_) FillConfigFields(force_config_fill_);

    if (!state_loaded_) {
        if (account_label_) account_label_->SetLabel(wxString::FromUTF8("正在读取本机账号配置……"));
    } else if (configured_) {
        wxString acc = wxString::FromUTF8("当前账号：") + U(current_config_.account) +
                       wxString::FromUTF8("  ·  ") + U(current_config_.provider);
        if (current_config_.package[0]) acc += wxString::FromUTF8("  ·  ") + U(current_config_.package);
        account_label_->SetLabel(acc);
    } else {
        account_label_->SetLabel(wxString::FromUTF8("尚未配置账号 · 请在下方填写账号与密码并保存"));
    }

    UpdateDynamicControls();
    UpdateCampusView();

    if (explain && !busy_) {
        if (!configured_) SetStatus(wxString::FromUTF8("请先在下方“账号配置”中填写账号密码并保存。"), -1);
        else if (installed_ == 0) SetStatus(wxString::FromUTF8("已就绪。可点击“上线”立即连接，或开启“开机自动启动”开关。"), -1);
        else SetStatus(wxString::FromUTF8("已就绪。连接校园网后自动登录，也可点击“上线”立即连接。"), -1);
    }
    Layout();
}

void NsuMainFrame::StartLinksScan() {
    if (links_scanning_ || destroying_) return;
    links_scanning_ = true;
    links_thread_ = std::thread([this]() {
        NsuLinks links;
        memset(&links, 0, sizeof(links));
        bool ok = nsu_network_links(&links) != 0;
        wxQueueEvent(this, new NsuLinksEvent(ok, links));
    });
}

void NsuMainFrame::StartStateScan(bool explain) {
    state_explain_ = state_explain_ || explain;
    if (state_scanning_ || destroying_) return;
    state_scanning_ = true;
    state_thread_ = std::thread([this]() {
        NsuStateResult r;
        memset(&r.config, 0, sizeof(r.config));
        r.configured = nsu_config_load(&r.config) != 0;
        r.installed = nsu_autostart_status();
        wxQueueEvent(this, new NsuStateEvent(r));
        if (r.config.password[0]) nsu_secure_zero(r.config.password, sizeof(r.config.password));
    });
}

void NsuMainFrame::BeginOperation(int mode) {
    if (busy_ || choosing_ || destroying_) return;
    if (worker_.joinable()) worker_.join();

    PendingOp op;
    op.mode = mode;

    if (mode == OP_CONFIG_SAVE) {
        op.config = pending_config_;
    } else {
        NsuLinks links = visible_links_;
        if (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL || mode == OP_DISCONNECT ||
            mode == OP_INSPECT || mode == OP_CHECK_ONLY) {
            if (mode == OP_INSPECT) {
                operation_adapter_ = ui_choice_ == 2 ? links.wifi : links.wired;
                if (!operation_adapter_.index) return;
                previous_wifi_ = ui_choice_ == 2 ? links.wired : links.wifi;
                op.selected = operation_adapter_;
                op.other = previous_wifi_;
            } else if (mode == OP_DISCONNECT || mode == OP_CONNECT_MANUAL) {
                NsuAdapter chosen = ui_choice_ == 2 ? links.wifi : links.wired;
                if (!chosen.index) {
                    UpdateNetworkView(links);
                    SetStatus(wxString::FromUTF8("所选网卡已断开，请重新选择。"), 1);
                    return;
                }
                selected_adapter_ = chosen;
                prefer_wifi_ = ui_choice_ == 2;
                manual_offline_ = (mode == OP_DISCONNECT);
                selection_pending_ = false;
                choose_pending_ = false;
                previous_wifi_ = ui_choice_ == 2
                                     ? (links.wired.index ? links.wired : remembered_wired_)
                                     : (links.wifi.index ? links.wifi : remembered_wifi_);
                if (links.wifi.index) remembered_wifi_ = links.wifi;
                if (links.wired.index) remembered_wired_ = links.wired;
                observed_links_ = links;
                operation_adapter_ = selected_adapter_;
                recheck_pending_ = false;
                op.selected = selected_adapter_;
                op.other = previous_wifi_;
            } else if (mode == OP_CONNECT) {
                if (!links.wifi.index || !same_ad(observed_links_.wired, links.wired)) prefer_wifi_ = false;
                selected_adapter_ = prefer_wifi_ && links.wifi.index
                                        ? links.wifi
                                        : (links.wired.index ? links.wired : links.wifi);
                ui_choice_ = (links.wifi.index && same_ad(selected_adapter_, links.wifi)) ? 2 : 1;
                previous_wifi_ = ui_choice_ == 2
                                     ? (links.wired.index ? links.wired : remembered_wired_)
                                     : (links.wifi.index ? links.wifi : remembered_wifi_);
                if (links.wifi.index) remembered_wifi_ = links.wifi;
                if (links.wired.index) remembered_wired_ = links.wired;
                observed_links_ = links;
                operation_adapter_ = selected_adapter_;
                recheck_pending_ = false;
                op.selected = selected_adapter_;
                op.other = previous_wifi_;
            } else if (mode == OP_CHECK_ONLY) {
                selected_adapter_ = links.wired.index ? links.wired : links.wifi;
                if (!selected_adapter_.index) {
                    SetStatus(wxString::FromUTF8("尚未连接校园网 Wi-Fi 或网线。"), 1);
                    return;
                }
                operation_adapter_ = selected_adapter_;
                op.selected = selected_adapter_;
                op.other = links.wired.index ? links.wifi : links.wired;
            }

            operation_wifi_ = ui_choice_ == 2 ? 1 : 0;
            operation_status_.selected = operation_status_.other = -1;
            if (mode != OP_CHECK_ONLY) campus_verification_ = false;
            UpdateNetworkView(links);
        }
    }

    if (mode != OP_INSPECT) {
        portal_btn_->Show(state_loaded_);
        if (mode == OP_DISCONNECT) SetStatus(wxString::FromUTF8("正在下线所选网卡的校园网会话……"), -1);
        else SetStatus(wxString::FromUTF8("正在处理，请稍候……"), -1);
    }

    op.progress = (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL || mode == OP_CHECK_ONLY);
    busy_ = true;
    last_mode_ = mode;
    last_result_ = 1;
    UpdateDynamicControls();
    UpdateCampusView();
    if (root_panel_) root_panel_->Layout();
    LaunchOperation(op);
}

void NsuMainFrame::LaunchOperation(PendingOp op) {
    g_progress_frame.store(this);
    worker_ = std::thread([this, op]() mutable {
        NsuOpResult r;
        r.mode = op.mode;
        r.result = NSU_RESULT_FAILED;
        NsuConfig cfg;
        memset(&cfg, 0, sizeof(cfg));

        if (op.mode == OP_CONFIG_SAVE) {
            cfg = op.config;
            bool ok = nsu_config_save(&cfg) != 0;
            if (ok) {
                r.result = NSU_RESULT_OK;
                r.message = wxString::FromUTF8("账号已保存。建议注册开机自启，也可直接连接。");
                nsu_reset_session();
            } else {
                r.message = nsu_error[0] ? U(nsu_error) : wxString::FromUTF8("配置保存失败。");
            }
            nsu_secure_zero(cfg.password, sizeof(cfg.password));
            nsu_secure_zero(&op.config.password, sizeof(op.config.password));
        } else if (op.mode == OP_AUTOSTART_INSTALL) {
            if (!nsu_config_load(&cfg)) {
                r.result = NSU_RESULT_CONFIG;
                r.message = wxString::FromUTF8("请先打开主程序配置账号。");
            } else {
                bool ok = nsu_autostart_set(1) != 0 && nsu_autostart_status() == 1;
                if (ok) {
                    r.result = NSU_RESULT_OK;
                    r.message = wxString::FromUTF8("自启动已注册。现在可点击“上线”。");
                } else {
                    r.message = nsu_error[0] ? U(nsu_error)
                                             : wxString::FromUTF8("自启动注册未完成，请检查系统设置后重试。");
                }
                nsu_secure_zero(cfg.password, sizeof(cfg.password));
            }
        } else if (op.mode == OP_UNINSTALL_KEEP || op.mode == OP_UNINSTALL_REMOVE) {
            bool ok = nsu_autostart_set(0) != 0 && nsu_autostart_status() == 0;
            if (!ok) {
                r.message = nsu_error[0] ? U(nsu_error)
                                         : wxString::FromUTF8("卸载未完成：仍有自启项或无法确认状态，请稍后重试。");
            } else if (op.mode == OP_UNINSTALL_REMOVE) {
                if (nsu_config_remove()) {
                    r.result = NSU_RESULT_OK;
                    r.message = wxString::FromUTF8("已检查：自启动已卸载，账号配置已删除。");
                    nsu_reset_session();
                } else {
                    r.result = NSU_RESULT_FAILED;
                    r.message = wxString::FromUTF8("账号配置删除失败，请检查文件权限。");
                }
            } else {
                r.result = NSU_RESULT_OK;
                r.message = wxString::FromUTF8("已检查：自启动已卸载，账号配置已保留。");
            }
        } else {
            if (!nsu_config_load(&cfg)) {
                r.result = NSU_RESULT_CONFIG;
                r.message = wxString::FromUTF8("请先打开主程序配置账号。");
            } else {
                int action = NSU_ACTION_CONNECT;
                if (op.mode == OP_CHECK_ONLY) action = NSU_ACTION_CHECK_ONLY;
                else if (op.mode == OP_DISCONNECT) action = NSU_ACTION_DISCONNECT;
                else if (op.mode == OP_INSPECT) action = NSU_ACTION_INSPECT;

                NsuProgress progress = op.progress ? &NsuMainFrame::ProgressCallback : nullptr;
                r.result = nsu_connect(&cfg, action, progress, &op.selected, &op.other, &r.state);
                r.has_state = true;
                if (r.result == NSU_RESULT_OK) {
                    if (action == NSU_ACTION_CHECK_ONLY)
                        r.message = wxString::FromUTF8("校园网接口检查通过。");
                    else if (action == NSU_ACTION_DISCONNECT)
                        r.message = wxString::FromUTF8("自动重连已暂停，点击“上线”恢复。");
                    else if (action == NSU_ACTION_INSPECT)
                        r.message = wxEmptyString;
                    else
                        r.message = wxString::FromUTF8("校园网已连接，可以正常使用网络了。");
                } else {
                    r.message = U(nsu_error);
                    if (r.message.IsEmpty()) r.message = wxString::FromUTF8("操作失败，请稍后重试。");
                }
                nsu_secure_zero(cfg.password, sizeof(cfg.password));
            }
        }

        if (op.mode != OP_INSPECT) {
            wxString log = r.result == NSU_RESULT_PHONE
                               ? wxString::FromUTF8("校园网要求电话验证，自动操作已暂停。")
                               : r.message;
            wxCharBuffer buf = log.utf8_str();
            nsu_log_write(buf.data());
        }

        wxQueueEvent(this, new NsuOpEvent(r));
    });
}

void NsuMainFrame::ProgressCallback(int stage) {
    NsuMainFrame *frame = g_progress_frame.load();
    if (!frame || frame->destroying_) return;
    wxQueueEvent(frame, new NsuProgressEvent(stage));
}

void NsuMainFrame::OnOperationDone(NsuOpEvent &evt) {
    if (worker_.joinable()) worker_.join();
    g_progress_frame.store(nullptr);
    busy_ = false;
    const NsuOpResult r = evt.result;
    last_mode_ = r.mode;
    last_result_ = r.result;

    if (r.mode == OP_CONNECT || r.mode == OP_CONNECT_MANUAL || r.mode == OP_DISCONNECT ||
        r.mode == OP_INSPECT) {
        const int idx = operation_wifi_ ? 1 : 0;
        const NsuAdapter &current = idx ? visible_links_.wifi : visible_links_.wired;
        const NsuAdapter &other = idx ? visible_links_.wired : visible_links_.wifi;
        campus_state_.selected = (same_ad(current, operation_adapter_) && r.has_state) ? r.state.selected : -1;
        campus_state_.other = (same_ad(other, previous_wifi_) && r.has_state) ? r.state.other : -1;
        campus_verification_ = (r.result == NSU_RESULT_PHONE);
        status_query_blocked_ = (r.result != NSU_RESULT_OK && same_ad(current, operation_adapter_));
        next_status_check_ = nsu_tick_ms() + 20000;
    } else if ((r.mode == OP_CONFIG_SAVE || r.mode == OP_UNINSTALL_REMOVE) && r.result == NSU_RESULT_OK) {
        campus_state_.selected = campus_state_.other = -1;
        campus_verification_ = false;
        status_query_blocked_ = false;
        next_status_check_ = 0;
    }

    if (r.mode == OP_CONFIG_SAVE && r.result == NSU_RESULT_OK) {
        current_config_ = pending_config_;
        configured_ = true;
        zero_config(&pending_config_);
        force_config_fill_ = true;
    } else if (r.mode == OP_UNINSTALL_REMOVE && r.result == NSU_RESULT_OK) {
        configured_ = false;
        zero_config(&current_config_);
        zero_config(&pending_config_);
        force_config_fill_ = true;
    } else if (r.mode == OP_AUTOSTART_INSTALL && r.result == NSU_RESULT_OK) {
        installed_ = 1;
    } else if ((r.mode == OP_UNINSTALL_KEEP || r.mode == OP_UNINSTALL_REMOVE) &&
               r.result == NSU_RESULT_OK) {
        installed_ = 0;
    }

    RefreshState(false);

    if (r.mode == OP_INSPECT) {
        portal_btn_->Show(state_loaded_);
        if (r.result == NSU_RESULT_PHONE) {
            SetStatus(wxString::FromUTF8("请按提示完成电话验证，可点击右上角直连网页完成。"), 1);
            portal_btn_->Show();
            ShowToast(ToastWindow::KindPhone, r.message);
        } else if (r.result != NSU_RESULT_OK) {
            SetStatus(wxString::FromUTF8("状态查询失败，点击“刷新”重试。"), 1);
        } else {
            if (manual_offline_)
                SetStatus(wxString::FromUTF8("自动重连已暂停，点击“上线”恢复。"), -1);
            else
                SetStatus(wxEmptyString, -1);
        }
    } else {
        wxString msg = r.message;
        wxString summary = first_line(msg);
        int tone = r.result == NSU_RESULT_OK ? 0 : (r.result == NSU_RESULT_CONFIG || r.result == NSU_RESULT_BUSY ? -1 : 1);
        SetStatus(summary, tone);
        portal_btn_->Show(state_loaded_);
        int kind = r.result == NSU_RESULT_PHONE ? ToastWindow::KindPhone
                 : r.result == NSU_RESULT_OK ? ToastWindow::KindSuccess
                                             : ToastWindow::KindError;
        if (r.mode != OP_CHECK_ONLY) ShowToast(kind, msg);
    }
    UpdateDynamicControls();
    UpdateCampusView();
    if (root_panel_) root_panel_->Layout();

    if (r.mode != OP_INSPECT && !(r.mode == OP_CONFIG_SAVE || r.mode == OP_AUTOSTART_INSTALL ||
                                  r.mode == OP_UNINSTALL_KEEP || r.mode == OP_UNINSTALL_REMOVE)) {
        if (r.result == NSU_RESULT_OK && r.mode != OP_CHECK_ONLY) {
            next_status_check_ = nsu_tick_ms() + 20000;
        }
    }

    if (r.mode == OP_CONFIG_SAVE || r.mode == OP_AUTOSTART_INSTALL || r.mode == OP_UNINSTALL_KEEP ||
        r.mode == OP_UNINSTALL_REMOVE) {
        StartStateScan(false);
    }

    if (r.mode == OP_CHECK_ONLY) {
        if (wxTheApp) {
            wxTheApp->CallAfter([this]() {
                Destroy();
                wxTheApp->ExitMainLoop();
            });
        }
    }
}

void NsuMainFrame::OnProgress(NsuProgressEvent &evt) {
    if (evt.stage == NSU_STAGE_WAITING) {
        SetStatus(wxString::FromUTF8("正在等待网络就绪…"), -1);
        ShowToast(ToastWindow::KindProgress, wxString::FromUTF8(NSU_WAIT_GUIDANCE));
    } else if (evt.stage == NSU_STAGE_READY) {
        SetStatus(wxString::FromUTF8("正在登录…"), -1);
        ShowToast(ToastWindow::KindProgress, wxString::FromUTF8("校园网已就绪，正在自动登录，请稍候。"));
    } else {
        SetStatus(wxString::FromUTF8("正在检查校园网连接…"), -1);
        ShowToast(ToastWindow::KindProgress,
                  wxString::FromUTF8("正在检查校园网连接。尚未连接时，将等待 Wi-Fi 或网线就绪后自动登录。"));
    }
}

void NsuMainFrame::OnMonitorTimer(wxTimerEvent &evt) {
    (void)evt;
    if (theme_mode_ == 0 && !destroying_) {
        bool sys_dark = wxSystemSettings::GetAppearance().IsDark();
        if (sys_dark != is_dark_) ApplyTheme();
    }
    if (destroying_ || busy_ || choosing_) return;
    if (!links_scanning_) StartLinksScan();
}

void NsuMainFrame::OnLinksLoaded(NsuLinksEvent &evt) {
    if (links_thread_.joinable()) links_thread_.join();
    links_scanning_ = false;
    if (destroying_ || !evt.ok) return;
    UpdateNetworkView(evt.links);
    if (choosing_) return;
    ProcessLinks(evt.links);
}

void NsuMainFrame::ProcessLinks(const NsuLinks &links_in) {
    if (busy_ || choosing_ || !configured_ || !state_loaded_ || destroying_) return;
    NsuLinks links = links_in;

    if (check_only_) {
        if (links.wired.index || links.wifi.index) {
            check_only_ = false;
            BeginOperation(OP_CHECK_ONLY);
        }
        return;
    }

    if (!links.wifi.index) prefer_wifi_ = false;
    bool recheck = false;

    if (choose_pending_ && !manual_offline_ && (links.wired.index || links.wifi.index)) {
        choose_pending_ = false;
        if (links.wired.index && links.wifi.index) {
            choosing_ = true;
            ChooseDialog dlg(this, U(links.wired.mac), U(links.wifi.mac));
            const int rc = dlg.ShowModal();
            choosing_ = false;
            if (destroying_ || busy_) return;
            prefer_wifi_ = (rc == wxID_YES);
            const NsuLinks fresh = visible_links_;
            UpdateNetworkView(fresh);
            links = fresh;
        } else {
            prefer_wifi_ = (!links.wired.index && links.wifi.index);
        }
        recheck = true;
    }

    if (manual_offline_ || selection_pending_) return;

    NsuAdapter desired;
    memset(&desired, 0, sizeof(desired));
    if (prefer_wifi_ && links.wifi.index) desired = links.wifi;
    else if (links.wired.index) desired = links.wired;
    else desired = links.wifi;

    if (links.wifi.index) remembered_wifi_ = links.wifi;
    if (links.wired.index) remembered_wired_ = links.wired;
    observed_links_ = links;

    if (!desired.index) {
        if (selected_adapter_.index) {
            memset(&selected_adapter_, 0, sizeof(selected_adapter_));
            operation_status_.selected = operation_status_.other = -1;
            status_query_blocked_ = false;
            campus_verification_ = false;
            next_status_check_ = 0;
            SetStatus(wxString::FromUTF8("尚未连接校园网 Wi-Fi 或网线。"), -1);
        }
        UpdateCampusView();
        return;
    }

    if (recheck_pending_) {
        recheck_pending_ = false;
        recheck = true;
    }

    if (recheck || !same_ad(selected_adapter_, desired)) {
        prefer_wifi_ = links.wifi.index && same_ad(desired, links.wifi);
        BeginOperation(OP_CONNECT);
        return;
    }

    const uint64_t now = nsu_tick_ms();
    if (!status_query_blocked_ && now >= next_status_check_) {
        next_status_check_ = now + 4000; /* avoid tight retrigger before worker sets busy */
        BeginOperation(OP_INSPECT);
    }
}

void NsuMainFrame::OnStateLoaded(NsuStateEvent &evt) {
    if (state_thread_.joinable()) state_thread_.join();
    state_scanning_ = false;
    if (destroying_) return;
    const NsuStateResult &sr = evt.result;
    configured_ = sr.configured && sr.config.account[0] && sr.config.password[0];
    if (configured_) current_config_ = sr.config;
    else zero_config(&current_config_);
    installed_ = sr.installed;
    state_loaded_ = true;
    const bool explain = state_explain_;
    state_explain_ = false;

    if (!shown_once_) {
        shown_once_ = true;
        if (startup_mode_ && configured_ && tray_ok_) {
            ShowStartupWaitingToast();
        } else {
            Show();
            CenterInWorkArea();
        }
    } else if (startup_mode_ && configured_ && tray_ok_ && IsShown()) {
        /* no-op: user already opened the window */
    }
    RefreshState(explain);
}

void NsuMainFrame::OnWiredSelected(wxCommandEvent &evt) {
    (void)evt;
    ui_choice_ = 1;
    selection_pending_ = true;
    UpdateNetworkView(visible_links_);
    SetStatus(wxString::FromUTF8("已选择网线，点击“上线”或“下线”。"), -1);
}

void NsuMainFrame::OnWifiSelected(wxCommandEvent &evt) {
    (void)evt;
    ui_choice_ = 2;
    selection_pending_ = true;
    UpdateNetworkView(visible_links_);
    SetStatus(wxString::FromUTF8("已选择 Wi-Fi，点击“上线”或“下线”。"), -1);
}

void NsuMainFrame::OnOnline(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) return;
    startup_mode_ = false;
    BeginOperation(OP_CONNECT_MANUAL);
}

void NsuMainFrame::OnOffline(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) return;
    BeginOperation(OP_DISCONNECT);
}

void NsuMainFrame::OnRefresh(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) return;
    status_query_blocked_ = false;
    BeginOperation(OP_INSPECT);
}

void NsuMainFrame::OnConfig(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) return;
    NsuConfig cfg;
    wxString error;
    if (!BuildInlineConfig(&cfg, &error)) {
        SetStatus(error, 1);
        return;
    }
    pending_config_ = cfg;
    BeginOperation(OP_CONFIG_SAVE);
}

void NsuMainFrame::OnAutostartSwitch(wxCommandEvent &evt) {
    (void)evt;
    OnStartupToggle(evt);
    UpdateDynamicControls();
}

void NsuMainFrame::OnThemeSegment(wxCommandEvent &evt) {
    theme_mode_ = evt.GetInt();
    if (theme_mode_ < 0 || theme_mode_ > 2) theme_mode_ = 0;
    ApplyTheme();
}

void NsuMainFrame::OnProviderSegment(wxCommandEvent &evt) {
    (void)evt;
    config_dirty_ = true;
}

void NsuMainFrame::OnConfigInput(wxCommandEvent &evt) {
    (void)evt;
    config_dirty_ = true;
}

void NsuMainFrame::OnStartupToggle(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || config_open_ || choosing_) return;
    RefreshState(false);
    if (installed_ < 0) {
        SetStatus(wxString::FromUTF8("无法确认自启状态，请检查系统自启设置后重试。"), 1);
        return;
    }
    if (installed_ == 0) {
        if (!configured_) {
            SetStatus(wxString::FromUTF8("请先打开主程序配置账号。"), 1);
            return;
        }
        BeginOperation(OP_AUTOSTART_INSTALL);
        return;
    }
    wxMessageDialog dlg(
        this,
        wxString::FromUTF8("是否同时删除已保存的账号配置？请选择“是”删除配置并卸载，选择“否”仅卸载自启动；"
                            "需要保留自启动时请取消。"),
        wxString::FromUTF8("卸载自启动"), wxYES_NO | wxCANCEL | wxICON_QUESTION);
    dlg.SetYesNoLabels(wxString::FromUTF8("卸载并删除配置"), wxString::FromUTF8("仅卸载自启动"));
    const int ans = dlg.ShowModal();
    if (ans == wxID_YES) BeginOperation(OP_UNINSTALL_REMOVE);
    else if (ans == wxID_NO) BeginOperation(OP_UNINSTALL_KEEP);
}

void NsuMainFrame::OnAbout(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || config_open_ || choosing_) return;
    config_open_ = true;
    AboutDialog dlg(this);
    dlg.ShowModal();
    config_open_ = false;
}

void NsuMainFrame::OnPortal(wxCommandEvent &evt) {
    (void)evt;
    OpenPortalDirect(this);
}

void NsuMainFrame::OnClose(wxCloseEvent &evt) {
    if (busy_ || config_open_ || choosing_) {
        if (evt.CanVeto()) evt.Veto();
        return;
    }
    if (resident_ && tray_ok_) {
        if (evt.CanVeto()) {
            evt.Veto();
            Hide();
            return;
        }
    }
    destroying_ = true;
    monitor_timer_.Stop();
    instance_timer_.Stop();
    if (toast_) {
        ToastWindow *t = toast_.release();
        t->Destroy();
    }
    evt.Skip();
}

void NsuMainFrame::OnSize(wxSizeEvent &evt) {
    if (status_label_) {
        const int w = (hero_card_ ? hero_card_->GetClientSize().x : evt.GetSize().x) - FromDIP(34);
        if (w > FromDIP(200)) status_label_->Wrap(w);
    }
    evt.Skip();
}

void NsuMainFrame::OnInstanceTimer(wxTimerEvent &evt) {
    (void)evt;
    if (destroying_) return;
    char msg[64];
    if (nsu_instance_poll(msg, sizeof(msg))) HandleInstanceMessage(U(msg));
}

void NsuMainFrame::HandleInstanceMessage(const wxString &message) {
    if (destroying_) return;
    if (message == wxString::FromUTF8("show")) {
        if (!IsShown()) Show();
        Iconize(false);
        Raise();
        RequestUserAttention(wxUSER_ATTENTION_INFO);
    } else if (message == wxString::FromUTF8("startup")) {
        recheck_pending_ = true;
        if (state_loaded_ && configured_ && !busy_ && !choosing_) StartLinksScan();
    }
}

void NsuMainFrame::OnTrayOpen(wxCommandEvent &evt) {
    (void)evt;
    HandleInstanceMessage(wxString::FromUTF8("show"));
}

void NsuMainFrame::OnTrayExit(wxCommandEvent &evt) {
    (void)evt;
    OnExit(evt);
}

void NsuMainFrame::OnExit(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || config_open_ || choosing_) return;
    if (destroying_) return;
    resident_ = false;
    if (tray_) {
        tray_->RemoveIcon();
        tray_ok_ = false;
    }
    Destroy();
}

void NsuMainFrame::OnTrayLeftDclick(wxTaskBarIconEvent &evt) {
    (void)evt;
    HandleInstanceMessage(wxString::FromUTF8("show"));
}

#ifdef wxHAS_POWER_EVENTS
void NsuMainFrame::OnPowerResume(wxPowerEvent &evt) {
    (void)evt;
    recheck_pending_ = true;
    if (state_loaded_ && configured_ && !busy_ && !choosing_ && !destroying_) StartLinksScan();
}
#endif

void NsuMainFrame::DisableResidentForTest() {
    resident_ = false;
    if (tray_) {
        tray_->RemoveIcon();
        tray_ok_ = false;
    }
}
