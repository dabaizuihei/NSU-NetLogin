#include "main_frame.h"
#ifndef _WIN32
#include <sys/stat.h>
#endif
#include "macos_style.h"
#include "dialogs.h"
#include <wx/settings.h>
#ifdef _WIN32
#include <windows.h>
#include <dwmapi.h>
#endif
#include <wx/bmpbndl.h>
#include "nsu_xpm.h"
#include "tray_icon_png.h"
#ifdef __linux__
#include <gtk/gtk.h>
#include <dlfcn.h>
#include <vector>
#include <string>
#endif
#include <wx/display.h>
#include <wx/utils.h>
#include <wx/file.h>
#include <wx/filename.h>
#include <wx/log.h>
#include <wx/spinctrl.h>
#include <wx/choice.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <algorithm>

wxDEFINE_EVENT(EVT_NSU_OP_DONE, NsuOpEvent);
wxDEFINE_EVENT(EVT_NSU_PROGRESS, NsuProgressEvent);
wxDEFINE_EVENT(EVT_NSU_STATE_LOADED, NsuStateEvent);
wxDEFINE_EVENT(EVT_NSU_LINKS, NsuLinksEvent);
wxDEFINE_EVENT(EVT_NSU_CAMPUS_ENV, wxCommandEvent);

int g_nsu_lang_mode = 0; /* 0 = follow system, 1 = Chinese, 2 = English */

static std::atomic<NsuMainFrame *> g_progress_frame{nullptr};

class NsuTrayIcon : public wxTaskBarIcon {
public:
    wxMenu *CreatePopupMenu() override {
        wxMenu *menu = new wxMenu();
        menu->Append(NSU_TRAY_OPEN, Tr("打开主窗口", "Open Window"));
        menu->AppendSeparator();
        menu->Append(NSU_TRAY_EXIT, Tr("退出", "Quit"));
        return menu;
    }
};

#ifdef __linux__
/* Linux system tray via modern AppIndicator / StatusNotifierItem protocol (works on GNOME & KDE),
 * loaded with dlopen at runtime so GTK/AppIndicator headers or hard link deps are not required
 * beyond GTK3 (already required by wxGTK). Falls back to wxTaskBarIcon when unavailable. */
struct NsuLinuxTray {
    using NewWithPathFn = void *(*)(const char *, const char *, int, const char *);
    using NewFn = void *(*)(const char *, const char *, int);
    using SetStatusFn = void (*)(void *, int);
    using SetIconFullFn = void (*)(void *, const char *, const char *);
    using SetTitleFn = void (*)(void *, const char *);
    using SetMenuFn = void (*)(void *, GtkMenu *);

    void *handle = nullptr;
    void *indicator = nullptr;
    GtkWidget *menu = nullptr;
    GtkWidget *open_item = nullptr;
    GtkWidget *quit_item = nullptr;
    NsuMainFrame *owner = nullptr;

    NewWithPathFn new_with_path = nullptr;
    NewFn new_basic = nullptr;
    SetStatusFn set_status = nullptr;
    SetIconFullFn set_icon_full = nullptr;
    SetTitleFn set_title = nullptr;
    SetMenuFn set_menu = nullptr;

    ~NsuLinuxTray() { Remove(); }

    static void OnOpenClicked(GtkMenuItem *, gpointer data) {
        auto *self = static_cast<NsuLinuxTray *>(data);
        if (self && self->owner) self->owner->HandleInstanceMessage(wxString::FromUTF8("show"));
    }

    static void OnQuitClicked(GtkMenuItem *, gpointer data) {
        auto *self = static_cast<NsuLinuxTray *>(data);
        if (self && self->owner) {
            wxCommandEvent evt(wxEVT_MENU, wxID_EXIT);
            wxPostEvent(self->owner, evt);
        }
    }

    bool LoadLibrary() {
        std::vector<std::string> names;
        names.push_back("libayatana-appindicator3.so.1");
        names.push_back("libappindicator3.so.1");
        const char *appdir = getenv("APPDIR");
        if (appdir && *appdir) {
            names.push_back(std::string(appdir) + "/usr/lib/libayatana-appindicator3.so.1");
            names.push_back(std::string(appdir) + "/usr/lib/libappindicator3.so.1");
        }
        for (const auto &name : names) {
            void *h = dlopen(name.c_str(), RTLD_LAZY | RTLD_LOCAL);
            if (!h) continue;
            auto nw = reinterpret_cast<NewWithPathFn>(dlsym(h, "app_indicator_new_with_path"));
            auto nb = reinterpret_cast<NewFn>(dlsym(h, "app_indicator_new"));
            auto ss = reinterpret_cast<SetStatusFn>(dlsym(h, "app_indicator_set_status"));
            auto si = reinterpret_cast<SetIconFullFn>(dlsym(h, "app_indicator_set_icon_full"));
            auto st = reinterpret_cast<SetTitleFn>(dlsym(h, "app_indicator_set_title"));
            auto sm = reinterpret_cast<SetMenuFn>(dlsym(h, "app_indicator_set_menu"));
            if ((!nw && !nb) || !ss || !si || !sm) {
                dlclose(h);
                continue;
            }
            handle = h;
            new_with_path = nw;
            new_basic = nb;
            set_status = ss;
            set_icon_full = si;
            set_title = st;
            set_menu = sm;
            return true;
        }
        return false;
    }

    void UpdateLabels() {
        if (!open_item || !quit_item) return;
        wxCharBuffer o = Tr("打开主窗口", "Open Window").ToUTF8();
        wxCharBuffer q = Tr("退出", "Quit").ToUTF8();
        gtk_menu_item_set_label(GTK_MENU_ITEM(open_item), o.data());
        gtk_menu_item_set_label(GTK_MENU_ITEM(quit_item), q.data());
    }

    void Retranslate() { UpdateLabels(); }

    bool Create(NsuMainFrame *frame) {
        owner = frame;
        if (!LoadLibrary()) return false;

        std::string icon_root;
        const char *xdg_cache = getenv("XDG_CACHE_HOME");
        const char *home = getenv("HOME");
        if (xdg_cache && *xdg_cache) icon_root = std::string(xdg_cache) + "/nsu-netlogin/icons";
        else if (home && *home) icon_root = std::string(home) + "/.cache/nsu-netlogin/icons";
        if (icon_root.empty()) return false;

        wxFileName::Mkdir(wxString::FromUTF8(icon_root.c_str()), 0755, wxPATH_MKDIR_FULL);
        wxFileName::Mkdir(wxString::FromUTF8((icon_root + "/hicolor/64x64/apps").c_str()), 0755, wxPATH_MKDIR_FULL);
        auto write_png = [](const std::string &path) {
            FILE *f = fopen(path.c_str(), "wb");
            if (!f) return false;
            size_t wrote = fwrite(nsu_tray_icon_png, 1, nsu_tray_icon_png_size, f);
            fclose(f);
            return wrote == nsu_tray_icon_png_size;
        };
        write_png(icon_root + "/nsu-netlogin.png");
        write_png(icon_root + "/hicolor/64x64/apps/nsu-netlogin.png");

        void *ind = new_with_path
            ? new_with_path("nsu-netlogin", "nsu-netlogin", 0, icon_root.c_str())
            : new_basic("nsu-netlogin", "nsu-netlogin", 0);
        if (!ind) return false;
        indicator = ind;

        menu = gtk_menu_new();
        g_object_ref_sink(menu);
        open_item = gtk_menu_item_new_with_label("");
        quit_item = gtk_menu_item_new_with_label("");
        GtkWidget *sep = gtk_separator_menu_item_new();
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), open_item);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), sep);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), quit_item);
        gtk_widget_show(open_item);
        gtk_widget_show(sep);
        gtk_widget_show(quit_item);
        UpdateLabels();
        g_signal_connect(open_item, "activate", G_CALLBACK(OnOpenClicked), this);
        g_signal_connect(quit_item, "activate", G_CALLBACK(OnQuitClicked), this);

        set_menu(indicator, GTK_MENU(menu));
        set_status(indicator, 1);
        set_icon_full(indicator, "nsu-netlogin", "NSU-NetLogin");
        return true;
    }

    void SetTip(const wxString &tip) {
        if (!indicator) return;
        wxCharBuffer t = tip.ToUTF8();
        set_icon_full(indicator, "nsu-netlogin", "NSU-NetLogin");
        if (set_title) set_title(indicator, t.data());
    }

    void Remove() {
        if (menu) {
            gtk_widget_destroy(menu);
        }
        if (indicator) {
            if (set_status) set_status(indicator, 0);
            g_object_unref(indicator);
            indicator = nullptr;
        }
        if (menu) {
            g_object_unref(menu);
            menu = nullptr;
        }
        open_item = nullptr;
        quit_item = nullptr;
        /* Keep shared library mapping open to avoid late GLib idle sources jumping into unloaded code. */
        handle = nullptr;
    }
};
#endif


static wxString U(const char *s) { return wxString::FromUTF8(s ? s : ""); }

static wxString first_line(const wxString &text) {
    wxString s = text;
    int pos = s.find_first_of("\r\n");
    if (pos != wxString::npos) s = s.Left(static_cast<size_t>(pos));
    return s;
}

static bool HasChineseIdeograph(const wxString &s) {
    for (size_t i = 0; i < s.length(); ++i) {
        unsigned long c = s[i].GetValue();
        if (c >= 0x4E00UL && c <= 0x9FFFUL) return true;
    }
    return false;
}

/* Item 13: translate known core/portal Chinese error & notice strings to concise English.
 * Strings without Chinese characters (already localized or raw portal English) pass through. */
static wxString LocalizeCoreErrorText(const wxString &raw) {
    if (raw.IsEmpty() || !NsuUseEnglish() || !HasChineseIdeograph(raw)) return raw;
    wxString s = raw;
    const wxString full_colon = wxString::FromUTF8("登录失败：");
    const wxString half_colon = wxString::FromUTF8("登录失败:");
    if (s.StartsWith(full_colon)) s = s.Mid(full_colon.size());
    else if (s.StartsWith(half_colon)) s = s.Mid(half_colon.size());
    if (s.EndsWith(wxString::FromUTF8("！"))) s = s.Left(s.size() - 1);

    static const struct { const char *zh; const char *en; } kMap[] = {
        {"用户名或密码不正确", "Incorrect username or password"},
        {"密码错误", "Incorrect username or password"},
        {"密码不正确", "Incorrect username or password"},
        {"无法登录校园网，请检查网络连接、账号及密码", "Cannot reach campus login. Check network, account and password"},
        {"连接校园网认证服务超时", "Campus login timed out. Check connection and retry"},
        {"无法连接，请稍后再试", "Connection failed, please try again later"},
        {"校园网要求扫码验证", "QR verification required. Open http://2.2.2.2/ to finish it"},
        {"套餐未唯一匹配或设备达到上限", "Plan not uniquely matched or device limit reached. Check plan name or online devices on WebCC"},
        {"在线设备数已达上限", "Online device limit reached"},
        {"设备已满员，门户拒绝上线", "Device limit reached and login rejected. Disconnect another device first or enable kick-on-full"},
        {"未找到匹配的套餐", "Saved plan not found for this account. Log in to reload plans and pick a plan"},
        {"套餐未唯一匹配", "Plan not uniquely matched. Select a specific plan from the profile dropdown first"},
        {"上线请求被门户拒绝", "Connect rejected by portal. Check that the plan belongs to this account"},
        {"设备已满员，自动下线一台在线设备失败", "Device limit reached and kicking a device failed. Check online devices on WebCC"},
        {"校园网尚未确认上线", "Connect not yet confirmed. Check status on WebCC"},
        {"校园网尚未确认下线", "Disconnect not yet confirmed. Check status on WebCC"},
        {"校园网拒绝下线", "Portal rejected disconnect. Check status on WebCC"},
        {"登录成功，但获取套餐列表失败", "Logged in, but failed to load plans. Try again later"},
        {"账号配置不完整或格式无效", "Account profile is incomplete or invalid"},
        {"账号配置保存失败", "Failed to save profile. Check data folder permissions"},
        {"配置保存失败", "Failed to save profile. Check data folder permissions"},
        {"登录失败，请检查账号和密码", "Login failed. Check account and password"},
        {"操作失败，请稍后再试", "Operation failed, please try again later"},
        {"自启动注册未完成", "Autostart registration incomplete. Check system settings and retry"},
        {"卸载未完成", "Autostart removal incomplete. Check status and retry"},
        {"无法移除开机自启配置", "Cannot remove autostart entry. Check file permissions"},
        {"无法确定程序路径，不能注册开机自启", "Cannot find app path to register autostart"},
        {"开机自启配置写入失败", "Cannot write autostart entry. Check user folder permissions"},
        {"请填写校园网账号", "Enter campus account"},
        {"请输入该账号的登录密码", "Enter password for this account"},
        {"请先点击「登录」获取套餐", "Click Login to load plans, then pick a plan and save"},
        {"请先选择套餐后再上线", "Select a plan before connecting"},
        {"上线成功，但保存配置失败", "Connected, but failed to save profile"},
        {"保存成功", "Saved"},
        {"开机自启设置失败", "Failed to update autostart"},
        {"未找到图形程序，请通过图形客户端开启开机自启", "GUI executable not found. Enable autostart from the GUI"},
        {"正在上线", "Connecting"},
        {"正在下线", "Disconnecting"},
        {"正在处理", "Processing"},
        {"查询失败", "Query failed"}
    };
    for (size_t i = 0; i < sizeof(kMap) / sizeof(kMap[0]); ++i) {
        if (s.Contains(wxString::FromUTF8(kMap[i].zh))) return wxString::FromUTF8(kMap[i].en);
    }
    if (s.Contains(wxString::FromUTF8("自启动操作失败")))
        return "Autostart operation failed. Check Task Scheduler or security software blocking history";
    if (s.Contains(wxString::FromUTF8("密码")) || s.Contains(wxString::FromUTF8("用户名")))
        return "Incorrect username or password";
    if (s.Contains(wxString::FromUTF8("套餐")))
        return "No matching network plan. Click Login to reload plans";
    if (s.Contains(wxString::FromUTF8("超时")))
        return "Connection timed out. Check network and retry";
    if (s.Contains(wxString::FromUTF8("自启动")) || s.Contains(wxString::FromUTF8("开机")))
        return "Autostart operation failed. Check system permissions";
    return "Operation failed. Check network and account settings";
}

static wxString LocalizeOpText(const wxString &msg, const wxString &msg_en) {
    if (!NsuUseEnglish()) return msg;
    if (!msg_en.IsEmpty()) return msg_en;
    return LocalizeCoreErrorText(msg);
}

static void zero_config(NsuConfig *c) {
    memset(c, 0, sizeof(*c));
}

static wxString StartupShowPrefPath() {
    return wxFileName(nsu_data_dir(), wxString::FromUTF8("ui_prefs.ini")).GetFullPath();
}

static wxString ReadUiPrefsText() {
    wxString path = StartupShowPrefPath();
    if (!wxFile::Exists(path)) return wxString();
    wxLogNull no_log; /* 读取失败仅回退默认值，不弹 wxLogError 模态框 */
    wxFile f;
    if (!f.Open(path, wxFile::read)) return wxString();
    char buf[1024] = {0};
    size_t n = f.Read(buf, sizeof(buf) - 1);
    f.Close();
    return wxString::FromUTF8(buf, n);
}

static bool g_win_pos_valid = false;
static int g_win_pos_x = 0;
static int g_win_pos_y = 0;

static bool ParsePrefInt(const wxString &content, const wxString &key, long *out) {
    int pos = content.Find(key + "=");
    if (pos == wxNOT_FOUND) return false;
    wxString tail = content.substr(pos + key.size() + 1);
    int end = 0;
    if (end < (int)tail.size() && tail[end] == '-') end++;
    int digits = end;
    while (end < (int)tail.size() && tail[end] >= '0' && tail[end] <= '9') end++;
    if (end == digits) return false;
    *out = wxAtoi(tail.substr(0, end));
    return true;
}

static void LoadUiPrefs(bool *show_win, bool *auto_relogin, int *interval_sec, bool *kick_full,
                        bool *launch_auto, int *theme_mode) {
    wxString content = ReadUiPrefsText();
    /* 首次安装（无偏好文件/字段）默认：自动上线关、静默启动关、满员踢下线关、掉线自动登录开、30秒、跟随系统 */
    *launch_auto = content.Contains("launch_auto_login=1");
    *show_win = !content.Contains("show_window_on_startup=0");
    *auto_relogin = !content.Contains("auto_relogin=0");
    *kick_full = content.Contains("kick_on_full=1");
    *interval_sec = 30;
    int pos = content.Find("check_interval=");
    if (pos != wxNOT_FOUND) {
        wxString tail = content.substr(pos + 15);
        int end = 0;
        while (end < (int)tail.size() && tail[end] >= '0' && tail[end] <= '9') end++;
        if (end > 0) {
            long v = wxAtoi(tail.substr(0, end));
            if (v >= 5 && v <= 600) *interval_sec = static_cast<int>(v);
        }
    }
    g_nsu_lang_mode = 0;
    long lv = 0;
    if (ParsePrefInt(content, "lang_mode", &lv) && lv >= 0 && lv <= 2)
        g_nsu_lang_mode = static_cast<int>(lv);
    *theme_mode = 0;
    pos = content.Find("theme_mode=");
    if (pos != wxNOT_FOUND) {
        wxString tail = content.substr(pos + 11);
        long v = wxAtoi(tail.substr(0, 1));
        if (!tail.IsEmpty() && tail[0] >= '0' && tail[0] <= '2' && v >= 0 && v <= 2)
            *theme_mode = static_cast<int>(v);
    }
    long wx_pos = 0, wy_pos = 0;
    if (ParsePrefInt(content, "win_x", &wx_pos) && ParsePrefInt(content, "win_y", &wy_pos)) {
        g_win_pos_x = static_cast<int>(wx_pos);
        g_win_pos_y = static_cast<int>(wy_pos);
        g_win_pos_valid = true;
    }
}

static void SaveUiPrefs(bool show_win, bool auto_relogin, int interval_sec, bool kick_full,
                        bool launch_auto, int theme_mode) {
    wxLogNull no_log;
    wxFileName dir(nsu_data_dir(), wxEmptyString);
    wxFileName::Mkdir(dir.GetPath(), wxS_DIR_DEFAULT, wxPATH_MKDIR_FULL);
    wxString text = wxString::Format("show_window_on_startup=%d\nauto_relogin=%d\ncheck_interval=%d\nkick_on_full=%d\nlaunch_auto_login=%d\ntheme_mode=%d\n",
                                     show_win ? 1 : 0, auto_relogin ? 1 : 0, interval_sec, kick_full ? 1 : 0,
                                     launch_auto ? 1 : 0, theme_mode);
    if (g_win_pos_valid)
        text += wxString::Format("win_x=%d\nwin_y=%d\n", g_win_pos_x, g_win_pos_y);
    text += wxString::Format("lang_mode=%d\n", g_nsu_lang_mode);
    /* Item 12: atomic replace (unique temp file + fsync + rename, 0600) instead of truncating in place. */
    wxCharBuffer pbuf = StartupShowPrefPath().utf8_str();
    wxCharBuffer tbuf = text.utf8_str();
    (void)nsu_write_file_atomic(pbuf.data(), tbuf.data(), static_cast<size_t>(tbuf.length()));
}

static bool VaultSlotIdValid(const wxString &id) {
    if (id.IsEmpty() || id.size() > 20) return false;
    for (wxUniChar ch : id) {
        if (!wxIsalnum(ch)) return false;
    }
    return true;
}

static wxString SlotConfigFileName(const wxString &slot_id) {
    return wxString::FromUTF8("acct_") + slot_id + wxString::FromUTF8(".native");
}

static wxString AccountVaultPath() {
    return wxFileName(nsu_data_dir(), wxString::FromUTF8("accounts_index.ini")).GetFullPath();
}

static std::string VaultDiskSignature() {
    std::string sig;
    wxString idx = AccountVaultPath();
    if (wxFile::Exists(idx)) {
        wxLogNull no_log;
        wxFile f;
        if (f.Open(idx, wxFile::read)) {
            char buf[16384];
            size_t n = f.Read(buf, sizeof(buf));
            f.Close();
            sig.append(buf, n);
        }
    }
    sig.push_back('\n');
    wxString cfgp = wxFileName(nsu_data_dir(), wxString::FromUTF8("config.native")).GetFullPath();
    if (wxFile::Exists(cfgp)) {
        wxLogNull no_log;
        wxFile f;
        if (f.Open(cfgp, wxFile::read)) {
            wxFileOffset len = f.Length();
            f.Close();
            sig += std::to_string((long long)len);
        }
    }
    return sig;
}

static bool ConfigSameProfile(const NsuConfig &a, const NsuConfig &b) {
    return strcmp(a.account, b.account) == 0 &&
           strcmp(a.provider, b.provider) == 0 &&
           strcmp(a.package, b.package) == 0;
}

static wxString ProfileChoiceLabel(const NsuConfig &cfg, const wxString &name = wxString()) {
    const wxString who = name.IsEmpty() ? wxString::FromUTF8(cfg.account) : name;
    if (cfg.package[0]) {
        return who + wxString::FromUTF8("  ·  ") + wxString::FromUTF8(cfg.package);
    }
    return who + wxString::FromUTF8("  ·  ") + wxString::FromUTF8(cfg.provider);
}

static wxString PackagePlaceholder() {
    return Tr("请先点击登录获取套餐", "Login to load plans");
}

NsuMainFrame::NsuMainFrame(bool startup_mode, bool check_only)
    : wxFrame(nullptr, wxID_ANY, wxString::FromUTF8("NSU-NetLogin"), wxDefaultPosition,
              wxDefaultSize, wxDEFAULT_FRAME_STYLE & ~(wxRESIZE_BORDER | wxMAXIMIZE_BOX)),
      startup_mode_(startup_mode),
      check_only_(check_only),
      monitor_timer_(this, ID_TIMER_MONITOR),
      refresh_reset_timer_(this, ID_TIMER_REFRESH_RESET),
      campus_notice_timer_(this, ID_TIMER_CAMPUS_NOTICE),
      settings_notice_timer_(this, ID_TIMER_SETTINGS_NOTICE),
      instance_timer_(this, ID_TIMER_INSTANCE) {
    zero_config(&current_config_);
    zero_config(&pending_config_);
    LoadUiPrefs(&show_window_on_startup_, &auto_relogin_, &auto_check_interval_, &kick_on_full_,
                &launch_auto_login_, &theme_mode_);
    lang_mode_ = g_nsu_lang_mode;
    launch_manual_gate_ = !launch_auto_login_;
    choose_pending_ = startup_mode_;
    recheck_pending_ = startup_mode_;

    if (const char *env_theme = std::getenv("NSU_THEME")) {
        if (std::strcmp(env_theme, "dark") == 0) theme_mode_ = 2;
        else if (std::strcmp(env_theme, "light") == 0) theme_mode_ = 1;
        else theme_mode_ = 0;
    }

    BuildUi();
    BindEvents();
    SetWindowIcons();
    {
        wxAcceleratorEntry acc_entries[1];
        acc_entries[0].Set(wxACCEL_CTRL, (int)'Q', wxID_EXIT);
        SetAcceleratorTable(wxAcceleratorTable(1, acc_entries));
    }

    InitTray();

    resident_ = true;
    if (show_window_on_startup_ && !startup_mode_) {
        shown_once_ = true;
        Show();
    }

    monitor_timer_.Start(2000);
    instance_timer_.Start(500);

    StartStateScan(true);
    StartLinksScan();
    StartCampusProbe();
}

NsuMainFrame::~NsuMainFrame() {
    nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
    destroying_ = true;
    monitor_timer_.Stop();
    refresh_reset_timer_.Stop();
    campus_notice_timer_.Stop();
    settings_notice_timer_.Stop();
    instance_timer_.Stop();
    g_progress_frame.store(nullptr);
    if (busy_) {
        nsu_cancel_connect();
        nsu_cancel_inspect();
    }
    if (worker_.joinable()) worker_.join();
    if (links_thread_.joinable()) links_thread_.join();
    if (campus_probe_thread_.joinable()) campus_probe_thread_.join();
    if (state_thread_.joinable()) state_thread_.join();
    RemoveTray();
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
    auto *root_sizer = new wxBoxSizer(wxVERTICAL);
    book_ = new wxSimplebook(root, wxID_ANY);
    root_sizer->Add(book_, 1, wxEXPAND);

    main_page_ = new wxPanel(book_, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    settings_page_ = new wxPanel(book_, wxID_ANY, wxDefaultPosition, wxDefaultSize, wxBORDER_NONE);
    auto *outer = new wxBoxSizer(wxVERTICAL);

    /* ---------- Main page header ---------- */
    auto *header = new wxBoxSizer(wxHORIZONTAL);
    wxVector<wxBitmap> logo_bmps;
    wxBitmap logo_b1(nsu_logo_xpm);
    logo_b1.SetScaleFactor(1.0);
    logo_bmps.push_back(logo_b1);
    wxBitmap logo_b2(nsu_logo_xpm_2x);
    logo_b2.SetScaleFactor(2.0);
    logo_bmps.push_back(logo_b2);
    wxBitmap logo_b3(nsu_logo_xpm_3x);
    logo_b3.SetScaleFactor(3.0);
    logo_bmps.push_back(logo_b3);
    auto *logo = new wxStaticBitmap(main_page_, wxID_ANY, wxBitmapBundle::FromBitmaps(logo_bmps),
                                    wxDefaultPosition, FromDIP(wxSize(48, 48)));
    header->Add(logo, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    auto *titles = new wxBoxSizer(wxVERTICAL);
    auto *title = new UiLabel(main_page_, wxID_ANY, wxString::FromUTF8("NSU-NetLogin"));
    title->SetFont(LabelFont(main_page_, 7, true));
    text_labels_.push_back(title);
    auto *subtitle = new UiLabel(main_page_, wxID_ANY, Tr("校园网入网认证客户端", "Campus Network"));
    subtitle->SetTranslatable("校园网入网认证客户端", "Campus Network");
    subtitle->SetFont(LabelFont(main_page_, -1));
    muted_labels_.push_back(subtitle);
    titles->Add(title, 0);
    titles->Add(subtitle, 0, wxTOP, FromDIP(1));
    header->Add(titles, 1, wxALIGN_CENTER_VERTICAL);
    settings_btn_ = new ModernButton(main_page_, ID_BTN_SETTINGS, Tr("设置", "Settings"),
                                     ModernButton::Secondary, 34);
    settings_btn_->SetTranslatable("设置", "Settings");
    header->Add(settings_btn_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    about_btn_ = new ModernButton(main_page_, ID_BTN_ABOUT, Tr("关于", "About"),
                                  ModernButton::Secondary, 34);
    about_btn_->SetTranslatable("关于", "About");
    header->Add(about_btn_, 0, wxALIGN_CENTER_VERTICAL);
    outer->Add(header, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));

    /* ---------- Hero status card ---------- */
    hero_card_ = new CardPanel(main_page_);
    cards_.push_back(hero_card_);
    auto *hero_sizer = new wxBoxSizer(wxVERTICAL);

    auto *hero_top = new wxBoxSizer(wxHORIZONTAL);
    campus_label_ = new UiLabel(hero_card_, wxID_ANY, wxString::FromUTF8("校园网 · 状态加载中"));
    campus_label_->SetFont(LabelFont(hero_card_, 4, true));
    text_labels_.push_back(campus_label_);
    hero_top->Add(campus_label_, 1, wxALIGN_CENTER_VERTICAL);
    portal_btn_ = new ModernButton(hero_card_, ID_BTN_PORTAL, wxString::FromUTF8("打开 WebCC"),
                                   ModernButton::Secondary, 32);
    hero_top->Add(portal_btn_, 0, wxALIGN_CENTER_VERTICAL);
    hero_sizer->Add(hero_top, 0, wxEXPAND);

    account_label_ = new UiLabel(hero_card_, wxID_ANY, wxString::FromUTF8("正在从校园网获取姓名……"));
    account_label_->SetFont(LabelFont(hero_card_, -1));
    muted_labels_.push_back(account_label_);
    hero_sizer->Add(account_label_, 0, wxEXPAND | wxTOP, FromDIP(3));


    auto *actions = new wxBoxSizer(wxHORIZONTAL);
    online_btn_ = new ModernButton(hero_card_, ID_BTN_ONLINE, wxString::FromUTF8("上线"),
                                   ModernButton::Primary, 38);
    offline_btn_ = new ModernButton(hero_card_, ID_BTN_OFFLINE, wxString::FromUTF8("下线"),
                                    ModernButton::Secondary, 38);
    refresh_btn_ = new ModernButton(hero_card_, ID_BTN_REFRESH, Tr("刷新", "Refresh"),
                                    ModernButton::Secondary, 38);
    actions->Add(online_btn_, 2, wxEXPAND | wxRIGHT, FromDIP(10));
    actions->Add(offline_btn_, 1, wxEXPAND | wxRIGHT, FromDIP(10));
    actions->Add(refresh_btn_, 1, wxEXPAND);
    hero_sizer->Add(actions, 0, wxEXPAND | wxTOP, FromDIP(8));

    auto *hero_sizer_pad = new wxBoxSizer(wxVERTICAL);
    hero_sizer_pad->Add(hero_sizer, 1, wxEXPAND | wxALL, FromDIP(12));
    hero_card_->SetSizer(hero_sizer_pad);
    outer->Add(hero_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));

    /* ---------- Inline account configuration card ---------- */
    config_card_ = new CardPanel(main_page_);
    cards_.push_back(config_card_);
    auto *cfg_box = new wxBoxSizer(wxVERTICAL);
    auto *cfg_head = new wxBoxSizer(wxHORIZONTAL);
    auto *cfg_title = new UiLabel(config_card_, wxID_ANY, Tr("账号配置", "Account"));
    cfg_title->SetTranslatable("账号配置", "Account");
    cfg_title->SetFont(LabelFont(config_card_, 1, true));
    text_labels_.push_back(cfg_title);
    cfg_head->Add(cfg_title, 1, wxALIGN_CENTER_VERTICAL);
    cfg_box->Add(cfg_head, 0, wxEXPAND | wxBOTTOM, FromDIP(8));

    auto *acct_row = new wxBoxSizer(wxHORIZONTAL);
    account_choice_ = new DropdownCtrl(config_card_, ID_CHOICE_ACCOUNT, wxEmptyString, wxDefaultPosition,
                                   FromDIP(wxSize(180, 34)));
    account_choice_->SetMinSize(FromDIP(wxSize(120, 34)));
    acct_row->Add(account_choice_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    config_btn_ = new ModernButton(config_card_, ID_BTN_CONFIG, Tr("保存", "Save"),
                                   ModernButton::Secondary, 32);
    config_btn_->SetTranslatable("保存", "Save");
    acct_row->Add(config_btn_, 0, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    del_account_btn_ = new ModernButton(config_card_, ID_BTN_DEL_ACCOUNT,
                                        Tr("删除", "Delete"), ModernButton::Secondary, 32);
    del_account_btn_->SetTranslatable("删除", "Delete");
    acct_row->Add(del_account_btn_, 0, wxALIGN_CENTER_VERTICAL);
    cfg_box->Add(acct_row, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto *grid = new wxFlexGridSizer(2, FromDIP(12), FromDIP(6));
    grid->AddGrowableCol(0, 1);
    grid->AddGrowableCol(1, 1);

    auto makeField = [&](const char *zh_text, const char *en_text, wxWindow *field) -> wxBoxSizer * {
        auto *cell = new wxBoxSizer(wxVERTICAL);
        auto *lbl = new UiLabel(config_card_, wxID_ANY, Tr(zh_text, en_text));
        lbl->SetTranslatable(zh_text, en_text);
        lbl->SetFont(LabelFont(config_card_, -1, true));
        text_labels_.push_back(lbl);
        cell->Add(lbl, 0, wxBOTTOM, FromDIP(3));
        cell->Add(field, 1, wxEXPAND);
        grid->Add(cell, 1, wxEXPAND);
        return cell;
    };

    account_edit_ = MakeInput(config_card_, ID_INPUT_ACCOUNT, Tr("账号", "Account"));
    password_edit_ = MakeInput(config_card_, ID_INPUT_PASSWORD, Tr("密码", "Password"),
                               wxTE_PASSWORD);
    makeField("校园网账号", "Account", account_edit_);
    makeField("校园网密码", "Password", password_edit_);
    login_err_label_ = new UiLabel(config_card_, wxID_ANY, wxString());
    login_err_label_->SetFont(LabelFont(config_card_, -2));
    login_err_label_->SetTextColors(pal_.danger, pal_.card);
    login_err_label_->Hide();
    config_card_->Bind(wxEVT_SIZE, [this](wxSizeEvent &e) {
        CallAfter(&NsuMainFrame::PositionLoginError);
        e.Skip();
    });
    cfg_box->Add(grid, 0, wxEXPAND | wxBOTTOM, FromDIP(10));

    auto *pkg_lbl = new UiLabel(config_card_, wxID_ANY, Tr("可用套餐", "Plan"));
    pkg_lbl->SetTranslatable("可用套餐", "Plan");
    pkg_lbl->SetFont(LabelFont(config_card_, -1, true));
    text_labels_.push_back(pkg_lbl);
    cfg_box->Add(pkg_lbl, 0, wxBOTTOM, FromDIP(3));
    auto *pkg_row = new wxBoxSizer(wxHORIZONTAL);
    package_choice_ = new DropdownCtrl(config_card_, ID_CHOICE_PACKAGE, wxEmptyString, wxDefaultPosition,
                                   FromDIP(wxSize(-1, 34)));
    package_choice_->SetMinSize(FromDIP(wxSize(120, 34)));
    pkg_row->Add(package_choice_, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(8));
    login_pkg_btn_ = new ModernButton(config_card_, ID_BTN_LOGIN_PKG, Tr("登录", "Login"),
                                      ModernButton::Primary, 32);
    login_pkg_btn_->SetTranslatable("登录", "Login");
    login_pkg_btn_->SetMinSize(FromDIP(wxSize(88, 32)));
    pkg_row->Add(login_pkg_btn_, 0, wxALIGN_CENTER_VERTICAL);
    cfg_box->Add(pkg_row, 0, wxEXPAND);

    account_edit_->TextCtrl()->Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent &e) {
        if (e.GetKeyCode() == WXK_TAB && !e.ShiftDown()) {
            password_edit_->SetFocus();
            return;
        }
        e.Skip();
    });
    password_edit_->TextCtrl()->Bind(wxEVT_CHAR_HOOK, [this](wxKeyEvent &e) {
        if (e.GetKeyCode() == WXK_TAB) {
            if (e.ShiftDown()) account_edit_->SetFocus();
            else package_choice_->SetFocus();
            return;
        }
        e.Skip();
    });
    SetPackageChoices(wxArrayString(), wxString());

    auto *cfg_box_pad = new wxBoxSizer(wxVERTICAL);
    cfg_box_pad->Add(cfg_box, 1, wxEXPAND | wxALL, FromDIP(12));
    config_card_->SetSizer(cfg_box_pad);
    outer->Add(config_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(8));
    outer->Add(0, FromDIP(10), 0);

    main_page_->SetSizer(outer);

    /* ---------- Dedicated Settings page ---------- */
    auto *set_outer = new wxBoxSizer(wxVERTICAL);
    auto *set_head = new wxBoxSizer(wxHORIZONTAL);
    back_settings_btn_ = new ModernButton(settings_page_, ID_BTN_SETTINGS_BACK,
                                          Tr("返回", "Back"), ModernButton::Secondary, 34);
    back_settings_btn_->SetTranslatable("返回", "Back");
    set_head->Add(back_settings_btn_, 0, wxALIGN_CENTER_VERTICAL);
    auto *set_titles = new wxBoxSizer(wxVERTICAL);
    auto *set_title = new UiLabel(settings_page_, wxID_ANY, wxString::FromUTF8("设置"));
    set_title->SetTranslatable("设置", "Settings");
    set_title->SetFont(LabelFont(settings_page_, 4, true));
    text_labels_.push_back(set_title);
    set_titles->Add(set_title, 0);
    set_head->Add(set_titles, 1, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    set_outer->Add(set_head, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    settings_subtitle_label_ = new UiLabel(settings_page_, wxID_ANY, wxString());
    settings_subtitle_label_->SetFont(LabelFont(settings_page_, -1, true));
    settings_subtitle_label_->SetTextColors(pal_.success, pal_.window);
    /* Item 15: put inside set_head AFTER set_titles (proportion 1) so sizer keeps it right-aligned in
     * the elastic space, never overlapping the title and never shifting other controls. */
    set_head->Add(settings_subtitle_label_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(10));
    settings_subtitle_label_->Hide();

    /* ---------- General settings card with switches ---------- */
    general_card_ = new CardPanel(settings_page_);
    cards_.push_back(general_card_);
    auto *gen_box = new wxBoxSizer(wxVERTICAL);

    auto *row1 = new wxBoxSizer(wxHORIZONTAL);
    auto *r1_text = new wxBoxSizer(wxVERTICAL);
    auto *r1_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("开机启动"));
    r1_title->SetTranslatable("开机启动", "Launch at Startup");
    r1_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(r1_title);
    r1_text->Add(r1_title, 0);
    row1->Add(r1_text, 1, wxALIGN_CENTER_VERTICAL);
    autostart_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_AUTOSTART);
    row1->Add(autostart_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row1, 0, wxEXPAND);

    auto *divider0 = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider0);
    gen_box->Add(divider0, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_popup = new wxBoxSizer(wxHORIZONTAL);
    auto *rp_text = new wxBoxSizer(wxVERTICAL);
    auto *rp_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("静默启动"));
    rp_title->SetTranslatable("静默启动", "Silent Startup");
    rp_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(rp_title);
    rp_text->Add(rp_title, 0);
    row_popup->Add(rp_text, 1, wxALIGN_CENTER_VERTICAL);
    startup_show_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_STARTUP_SHOW);
    startup_show_switch_->SetValue(!show_window_on_startup_);
    row_popup->Add(startup_show_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row_popup, 0, wxEXPAND);

    auto *divider_launch_auto = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider_launch_auto);
    gen_box->Add(divider_launch_auto, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_launch_auto = new wxBoxSizer(wxHORIZONTAL);
    auto *la_text = new wxBoxSizer(wxVERTICAL);
    auto *la_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("自动上线"));
    la_title->SetTranslatable("自动上线", "Auto Connect");
    la_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(la_title);
    la_text->Add(la_title, 0);
    row_launch_auto->Add(la_text, 1, wxALIGN_CENTER_VERTICAL);
    launch_auto_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_LAUNCH_AUTO);
    launch_auto_switch_->SetValue(launch_auto_login_);
    row_launch_auto->Add(launch_auto_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row_launch_auto, 0, wxEXPAND);

    auto *divider_kick = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider_kick);
    gen_box->Add(divider_kick, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_kick = new wxBoxSizer(wxHORIZONTAL);
    auto *rk_text = new wxBoxSizer(wxVERTICAL);
    auto *rk_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("设备满员时踢下线"));
    rk_title->SetTranslatable("设备满员时踢下线", "Kick Device When Full");
    rk_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(rk_title);
    rk_text->Add(rk_title, 0);
    row_kick->Add(rk_text, 1, wxALIGN_CENTER_VERTICAL);
    kick_full_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_KICK_FULL);
    kick_full_switch_->SetValue(kick_on_full_);
    row_kick->Add(kick_full_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row_kick, 0, wxEXPAND);

    auto *divider_relogin = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider_relogin);
    gen_box->Add(divider_relogin, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_relogin = new wxBoxSizer(wxHORIZONTAL);
    auto *rl_text = new wxBoxSizer(wxVERTICAL);
    auto *rl_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("掉线自动登录"));
    rl_title->SetTranslatable("掉线自动登录", "Auto Reconnect");
    rl_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(rl_title);
    rl_text->Add(rl_title, 0);
    row_relogin->Add(rl_text, 1, wxALIGN_CENTER_VERTICAL);
    auto_relogin_switch_ = new SwitchCtrl(general_card_, ID_SWITCH_AUTO_RELGIN);
    auto_relogin_switch_->SetValue(auto_relogin_);
    row_relogin->Add(auto_relogin_switch_, 0, wxALIGN_CENTER_VERTICAL | wxLEFT, FromDIP(12));
    gen_box->Add(row_relogin, 0, wxEXPAND);

    auto *divider_interval = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider_interval);
    gen_box->Add(divider_interval, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_interval = new wxBoxSizer(wxHORIZONTAL);
    auto *ri_text = new wxBoxSizer(wxVERTICAL);
    auto *ri_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("掉线检测（秒）"));
    ri_title->SetTranslatable("掉线检测（秒）", "Check Interval (s)");
    ri_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(ri_title);
    ri_text->Add(ri_title, 0);
    row_interval->Add(ri_text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    interval_spin_ = MakeInput(general_card_, ID_SPIN_CHECK_INTERVAL, wxEmptyString, wxTE_CENTER);
    interval_spin_->ChangeValue(wxString::Format("%d", auto_check_interval_));
    interval_spin_->TextCtrl()->SetFont(LabelFont(general_card_, 0, false));
    interval_spin_->SetMinSize(wxSize(FromDIP(90), FromDIP(38)));
    interval_spin_->SetMaxLength(3);
    row_interval->Add(interval_spin_, 0, wxALIGN_CENTER_VERTICAL);
    gen_box->Add(row_interval, 0, wxEXPAND);

    auto *divider = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider);
    gen_box->Add(divider, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row2 = new wxBoxSizer(wxHORIZONTAL);
    auto *r2_text = new wxBoxSizer(wxVERTICAL);
    auto *r2_title = new UiLabel(general_card_, wxID_ANY, wxString::FromUTF8("外观与深色模式"));
    r2_title->SetTranslatable("外观与深色模式", "Appearance");
    r2_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(r2_title);
    r2_text->Add(r2_title, 0);
    row2->Add(r2_text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    wxArrayString modes;
    modes.Add(Tr("跟随系统", "System"));
    modes.Add(Tr("浅色", "Light"));
    modes.Add(Tr("深色", "Dark"));
    theme_seg_ = new SegmentedCtrl(general_card_, ID_SEG_THEME, modes, 70);
    theme_seg_->SetSelection(theme_mode_);
    row2->Add(theme_seg_, 0, wxALIGN_CENTER_VERTICAL);
    gen_box->Add(row2, 0, wxEXPAND);

    auto *divider_lang = new wxPanel(general_card_, wxID_ANY, wxDefaultPosition, FromDIP(wxSize(-1, 1)));
    colorable_panels_.push_back(divider_lang);
    gen_box->Add(divider_lang, 0, wxEXPAND | wxTOP | wxBOTTOM, FromDIP(6));

    auto *row_lang = new wxBoxSizer(wxHORIZONTAL);
    auto *lg_text = new wxBoxSizer(wxVERTICAL);
    auto *lang_title = new UiLabel(general_card_, wxID_ANY, Tr("语言", "Language"));
    lang_title->SetTranslatable("语言", "Language");
    lang_title->SetFont(LabelFont(general_card_, 0, true));
    text_labels_.push_back(lang_title);
    lg_text->Add(lang_title, 0);
    row_lang->Add(lg_text, 1, wxALIGN_CENTER_VERTICAL | wxRIGHT, FromDIP(12));
    wxArrayString lang_modes;
    lang_modes.Add(Tr("跟随系统", "System"));
    lang_modes.Add(wxString::FromUTF8("中文"));
    lang_modes.Add(wxString::FromUTF8("English"));
    lang_seg_ = new SegmentedCtrl(general_card_, ID_SEG_LANG, lang_modes, 70);
    lang_seg_->SetSelection(lang_mode_);
    row_lang->Add(lang_seg_, 0, wxALIGN_CENTER_VERTICAL);
    gen_box->Add(row_lang, 0, wxEXPAND);
    auto *gen_box_pad = new wxBoxSizer(wxVERTICAL);
    gen_box_pad->Add(gen_box, 1, wxEXPAND | wxALL, FromDIP(12));
    general_card_->SetSizer(gen_box_pad);
    set_outer->Add(general_card_, 0, wxEXPAND | wxLEFT | wxRIGHT | wxTOP, FromDIP(10));
    set_outer->Add(0, FromDIP(12), 0);

    settings_page_->SetSizer(set_outer);

    about_panel_ = new AboutPanel(book_);
    book_->AddPage(main_page_, wxString::FromUTF8("主页"), true);
    book_->AddPage(settings_page_, wxString::FromUTF8("设置"), false);
    book_->AddPage(about_panel_, Tr("关于", "About"), false);

    root->SetSizer(root_sizer);
    auto *frame_sizer = new wxBoxSizer(wxVERTICAL);
    frame_sizer->Add(root, 1, wxEXPAND);
    SetSizer(frame_sizer);

    offline_btn_->SetTranslatable("下线", "Disconnect");
    portal_btn_->SetTranslatable("打开 WebCC", "Open WebCC");

    ApplyTooltips();
    ApplyTheme();
    SetMinSize(FromDIP(wxSize(480, 230)));
    wxSize initial_best = main_page_->GetBestSize();
    if (initial_best.x < FromDIP(480)) initial_best.x = FromDIP(480);
    SetClientSize(initial_best);
    Layout();
    RestoreSavedWindowPosition();
}

void NsuMainFrame::RestoreSavedWindowPosition() {
    if (g_win_pos_valid) {
        wxPoint grab(g_win_pos_x + FromDIP(60), g_win_pos_y + FromDIP(14));
        for (size_t i = 0; i < wxDisplay::GetCount(); ++i) {
            wxDisplay d(i);
            if (d.IsOk() && d.GetClientArea().Contains(grab)) {
                SetPosition(wxPoint(g_win_pos_x, g_win_pos_y));
                return;
            }
        }
    }
    CenterInWorkArea();
}

void NsuMainFrame::CommitWindowPosition() {
    wxPoint p = GetPosition();
    g_win_pos_x = p.x;
    g_win_pos_y = p.y;
    g_win_pos_valid = true;
    pos_dirty_since_ = 0;
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_,
                launch_auto_login_, theme_mode_);
}

void NsuMainFrame::OnMove(wxMoveEvent &evt) {
    evt.Skip();
    if (destroying_ || !shown_once_ || !IsShown()) return;
    pos_dirty_since_ = nsu_tick_ms();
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
    auto is_page_bg = [&](wxWindow *p) {
        return p == container || p == main_page_ || p == settings_page_ || p == root_panel_;
    };
    for (UiLabel *l : text_labels_) {
        l->SetForegroundColour(pal.text);
        l->SetBackgroundColour(is_page_bg(l->GetParent()) ? pal.window : pal.card);
    }
    for (UiLabel *l : muted_labels_) {
        l->SetForegroundColour(pal.muted);
        l->SetBackgroundColour(is_page_bg(l->GetParent()) ? pal.window : pal.card);
    }
    for (UiLabel *l : window_labels_) {
        l->SetForegroundColour(pal.muted);
        l->SetBackgroundColour(pal.window);
    }
}

void NsuMainFrame::ApplyTooltips() {
    // 统一只直述开关作用，不写“开启/关闭分别怎样”
    if (settings_btn_) settings_btn_->SetToolTip(Tr("打开设置", "Open settings"));
    if (about_btn_) about_btn_->SetToolTip(Tr("查看版本与项目信息", "View version and project info"));
    if (portal_btn_) portal_btn_->SetToolTip(Tr("打开校园网认证页面", "Open the campus network portal"));
    if (back_settings_btn_) back_settings_btn_->SetToolTip(Tr("返回主页", "Back to the main window"));
    if (autostart_switch_) autostart_switch_->SetToolTip(Tr("系统启动后自动运行本程序", "Launch the app automatically at system startup"));
    if (startup_show_switch_) startup_show_switch_->SetToolTip(Tr("启动时在后台与托盘运行，不弹出主窗口", "Run in the tray at startup without opening the main window"));
    if (launch_auto_switch_) launch_auto_switch_->SetToolTip(Tr("打开软件后自动连接校园网", "Connect to the campus network automatically when the app opens"));
    if (kick_full_switch_) kick_full_switch_->SetToolTip(Tr("在线设备满员时先踢下一台设备再连接", "Disconnect an online device before connecting when slots are full"));
    if (auto_relogin_switch_) auto_relogin_switch_->SetToolTip(Tr("检测到掉线时自动重新登录校园网", "Log back in automatically when the campus network drops"));
    if (interval_spin_) interval_spin_->TextCtrl()->SetToolTip(Tr("检测校园网登录状态的间隔秒数（5–600 秒）", "Interval in seconds between network checks (5-600)"));
}

void NsuMainFrame::ApplyLanguage() {
    g_nsu_lang_mode = lang_mode_;
    for (UiLabel *l : text_labels_) if (l) l->Retranslate();
    for (UiLabel *l : muted_labels_) if (l) l->Retranslate();
    for (UiLabel *l : window_labels_) if (l) l->Retranslate();
    for (ModernButton *b : {offline_btn_, portal_btn_, config_btn_, about_btn_, settings_btn_,
                            back_settings_btn_, del_account_btn_, login_pkg_btn_}) {
        if (b) b->Retranslate();
    }
    if (refresh_btn_) {
        wxString cur = refresh_btn_->GetLabel();
        bool is_refreshed = (cur == wxString::FromUTF8("已刷新") || cur == wxString::FromUTF8("Refreshed"));
        refresh_btn_->SetLabel(is_refreshed ? Tr("已刷新", "Refreshed") : Tr("刷新", "Refresh"));
    }
    if (theme_seg_) {
        theme_seg_->SetItems({Tr("跟随系统", "System"), Tr("浅色", "Light"), Tr("深色", "Dark")});
        theme_seg_->SetSelection(theme_mode_);
    }
    if (lang_seg_) {
        lang_seg_->SetItems({Tr("跟随系统", "System"), wxString::FromUTF8("中文"), wxString::FromUTF8("English")});
        lang_seg_->SetSelection(lang_mode_);
    }
    if (about_panel_) about_panel_->Retranslate();
#ifdef __linux__
    if (linux_tray_) linux_tray_->Retranslate();
#endif
    if (account_edit_) account_edit_->SetHint(Tr("账号", "Account"));
    if (password_edit_) password_edit_->SetHint(Tr("密码", "Password"));
    if (account_choice_ && account_choice_->GetCount() > 0) {
        wxString s0 = account_choice_->GetString(0);
        if (s0 == wxString::FromUTF8("新增配置") || s0 == wxString::FromUTF8("Add Profile"))
            account_choice_->SetString(0, Tr("新增配置", "Add Profile"));
    }
    if (package_choice_ && package_choice_->GetCount() == 1) {
        wxString s0 = package_choice_->GetString(0);
        if (s0 == wxString::FromUTF8("请先点击登录获取套餐") || s0 == wxString::FromUTF8("Login to load plans"))
            package_choice_->SetString(0, PackagePlaceholder());
    }

    UpdateDynamicControls();
    UpdateCampusView();
    ApplyLoginErrorLabel();
    RenderSettingsSubtitle();
    if (account_label_) {
        wxString cur = account_label_->GetLabel();
        if (cur == wxString::FromUTF8("正在获取姓名……") || cur == wxString::FromUTF8("Loading Name") ||
            cur == wxString::FromUTF8("暂未获取到姓名") || cur == wxString::FromUTF8("Name Unavailable")) {
            account_label_->SetLabel((!state_loaded_ || (campus_state_.selected == -1 && (busy_ || state_scanning_)))
                                         ? Tr("正在获取姓名……", "Loading Name")
                                         : Tr("暂未获取到姓名", "Name Unavailable"));
        }
    }
    Layout();
    if (main_page_) main_page_->Layout();
    if (settings_page_) settings_page_->Layout();
    Refresh();
}

void NsuMainFrame::OnLanguageSegment(wxCommandEvent &evt) {
    lang_mode_ = evt.GetInt();
    if (lang_mode_ < 0 || lang_mode_ > 2) lang_mode_ = 0;
    g_nsu_lang_mode = lang_mode_;
    if (lang_seg_ && lang_seg_->GetSelection() != lang_mode_) lang_seg_->SetSelection(lang_mode_);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_,
                launch_auto_login_, theme_mode_);
    ApplyLanguage();
}

void NsuMainFrame::SwitchSettingsPage(bool show_settings) {
    SwitchToPage(show_settings ? 1 : 0);
}

void NsuMainFrame::SwitchToPage(int page_idx) {
    if (!book_ || !main_page_ || !settings_page_ || !about_panel_) return;
    if (book_->GetSelection() == 1 && page_idx != 1 && interval_spin_) CommitCheckInterval();
    wxPanel *page = page_idx == 1 ? settings_page_ : (page_idx == 2 ? about_panel_ : main_page_);
    Freeze();
    book_->SetSelection(page_idx);
    SetMinSize(FromDIP(wxSize(480, 230)));
    wxSize best = page->GetBestSize();
    int fixed_w = main_page_->GetBestSize().x;
    if (fixed_w < FromDIP(480)) fixed_w = FromDIP(480);
    best.x = fixed_w;
    SetClientSize(best);
    Layout();
    Thaw();
    Refresh();
}

void NsuMainFrame::OnSettingsPage(wxCommandEvent &evt) {
    (void)evt;
    SwitchSettingsPage(true);
}

void NsuMainFrame::OnBackMainPage(wxCommandEvent &evt) {
    (void)evt;
    SwitchSettingsPage(false);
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
    if (book_) { book_->SetBackgroundColour(pal_.window); book_->Refresh(); }
    if (main_page_) { main_page_->SetBackgroundColour(pal_.window); main_page_->Refresh(); }
    if (settings_page_) { settings_page_->SetBackgroundColour(pal_.window); settings_page_->Refresh(); }
    for (CardPanel *c : cards_) c->ApplyPalette(pal_);
    for (wxPanel *p : colorable_panels_) p->SetBackgroundColour(pal_.border);

    ApplyLabelColors(root_panel_, pal_);
    RenderSettingsSubtitle();
    if (login_err_label_) {
        login_err_label_->SetTextColors(login_err_success_tone_ ? pal_.success : pal_.danger, pal_.card);
        PositionLoginError();
    }
    for (InputBox *b : {account_edit_, password_edit_, interval_spin_}) {
        if (b) b->SetInputColors(pal_);
    }
    if (about_panel_) about_panel_->SetPaletteColors(pal_);
    for (auto *b : {online_btn_, offline_btn_, refresh_btn_, portal_btn_, config_btn_, about_btn_, settings_btn_, back_settings_btn_, del_account_btn_, login_pkg_btn_})
        if (b) b->SetPaletteColors(pal_);
    for (auto *ch : {account_choice_, package_choice_}) {
        if (!ch) continue;
        ch->SetPaletteColors(pal_);
        ch->SetFont(LabelFont(config_card_, 0, false));
    }
    for (auto *b : {about_btn_, settings_btn_, back_settings_btn_})
        if (b) b->SetOuterBg(pal_.window);
    if (theme_seg_) theme_seg_->SetPaletteColors(pal_);
    if (lang_seg_) lang_seg_->SetPaletteColors(pal_);
    if (autostart_switch_) autostart_switch_->SetPaletteColors(pal_);
    if (startup_show_switch_) startup_show_switch_->SetPaletteColors(pal_);
    if (launch_auto_switch_) launch_auto_switch_->SetPaletteColors(pal_);
    if (auto_relogin_switch_) auto_relogin_switch_->SetPaletteColors(pal_);
    if (kick_full_switch_) kick_full_switch_->SetPaletteColors(pal_);

    if (campus_label_) campus_label_->SetTextColors(pal_.text, pal_.card);
    UpdateCampusView();
    UpdateDynamicControls();
    Refresh();
}

void NsuMainFrame::FillConfigFields(bool force) {
    if (!state_loaded_ || editing_new_) return;
    if (initial_config_filled_ && !force) return;
    initial_config_filled_ = true;
    force_config_fill_ = false;
    config_dirty_ = false;

    account_edit_->ChangeValue(configured_ ? U(current_config_.account) : wxString());
    password_edit_->ChangeValue(wxEmptyString);
    password_edit_->SetHint(Tr("密码", "Password"));
    if (configured_ && current_config_.package[0]) {
        wxString saved_pkg = U(current_config_.package);
        if (package_choice_ && package_choice_->FindString(saved_pkg) != wxNOT_FOUND) {
            package_choice_->SetSelection(package_choice_->FindString(saved_pkg));
        } else {
            wxArrayString arr;
            arr.Add(saved_pkg);
            SetPackageChoices(arr, saved_pkg);
        }
    } else {
        SetPackageChoices(wxArrayString(), wxString());
    }
}

bool NsuMainFrame::BuildInlineCredentials(NsuConfig *out, wxString *error) {
    wxString account = account_edit_->GetValue();
    account.Trim(true).Trim(false);
    wxString password = password_edit_->GetValue();
    if (account.empty()) {
        if (error) *error = wxString::FromUTF8("请填写校园网账号");
        account_edit_->SetFocus();
        return false;
    }
    wxString fallback_pwd;
    if (password.empty()) {
        // Prefer the currently selected slot's saved password for the same account, then any slot's.
        int edit_idx = editing_account_id_.empty() ? -1 : VaultIndexBySlot(editing_account_id_);
        wxCharBuffer acc_u = account.utf8_str();
        if (edit_idx >= 0 &&
            strcmp(accounts_[edit_idx].cfg.account, acc_u.data()) == 0 &&
            accounts_[edit_idx].cfg.password[0]) {
            fallback_pwd = U(accounts_[edit_idx].cfg.password);
        }
        if (fallback_pwd.empty()) {
            for (const auto &e : accounts_) {
                if (account == U(e.cfg.account) && e.cfg.password[0]) {
                    fallback_pwd = U(e.cfg.password);
                    break;
                }
            }
        }
        if (fallback_pwd.empty() && configured_ &&
            strcmp(current_config_.account, acc_u.data()) == 0 && current_config_.password[0]) {
            fallback_pwd = U(current_config_.password);
        }
        if (fallback_pwd.empty()) {
            if (error) *error = wxString::FromUTF8("请输入该账号的登录密码");
            password_edit_->SetFocus();
            return false;
        }
    }

    NsuConfig cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.version = NSU_CONFIG_VERSION;
    wxString pwd_text = password.empty() ? fallback_pwd : password;
    wxCharBuffer acc = account.utf8_str();
    wxCharBuffer pwd = pwd_text.utf8_str();
    strncpy(cfg.account, acc.data(), sizeof(cfg.account) - 1);
    strncpy(cfg.password, pwd.data(), sizeof(cfg.password) - 1);
    if (out) *out = cfg;
    nsu_secure_zero(&cfg.password, sizeof(cfg.password));
    return true;
}

bool NsuMainFrame::BuildInlineConfig(NsuConfig *out, wxString *error) {
    NsuConfig cfg;
    if (!BuildInlineCredentials(&cfg, error)) return false;
    wxString pkg = package_choice_ ? package_choice_->GetStringSelection() : wxString();
    pkg.Trim(true).Trim(false);
    if (pkg.IsEmpty() || pkg == PackagePlaceholder()) {
        if (error) *error = wxString::FromUTF8("请先点击「登录」获取套餐，再从下拉框选择套餐后保存");
        nsu_secure_zero(&cfg.password, sizeof(cfg.password));
        return false;
    }
    wxString prov = wxString::FromUTF8("移动");
    if (pkg.Contains(wxString::FromUTF8("联通"))) prov = wxString::FromUTF8("联通");
    else if (pkg.Contains(wxString::FromUTF8("电信"))) prov = wxString::FromUTF8("电信");
    else if (pkg.Contains(wxString::FromUTF8("移动"))) prov = wxString::FromUTF8("移动");
    else if (current_config_.provider[0]) prov = U(current_config_.provider);
    wxCharBuffer pkg_buf = pkg.utf8_str();
    wxCharBuffer prov_buf = prov.utf8_str();
    strncpy(cfg.provider, prov_buf.data(), sizeof(cfg.provider) - 1);
    strncpy(cfg.package, pkg_buf.data(), sizeof(cfg.package) - 1);
    if (out) *out = cfg;
    nsu_secure_zero(&cfg.password, sizeof(cfg.password));
    return true;
}

void NsuMainFrame::SetPackageChoices(const wxArrayString &items, const wxString &prefer_pkg) {
    if (!package_choice_) return;
    package_choice_->Clear();
    if (items.IsEmpty()) {
        package_choice_->Append(PackagePlaceholder());
        package_choice_->SetSelection(0);
        return;
    }
    package_choice_->Append(items);
    int sel = prefer_pkg.IsEmpty() ? wxNOT_FOUND : package_choice_->FindString(prefer_pkg);
    package_choice_->SetSelection(sel == wxNOT_FOUND ? 0 : sel);
}

void NsuMainFrame::BindEvents() {
    Bind(EVT_NSU_OP_DONE, &NsuMainFrame::OnOperationDone, this);
    Bind(EVT_NSU_PROGRESS, &NsuMainFrame::OnProgress, this);
    Bind(EVT_NSU_STATE_LOADED, &NsuMainFrame::OnStateLoaded, this);
    Bind(EVT_NSU_LINKS, &NsuMainFrame::OnLinksLoaded, this);
    Bind(EVT_NSU_CAMPUS_ENV, &NsuMainFrame::OnCampusEnv, this);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnMonitorTimer, this, ID_TIMER_MONITOR);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnRefreshResetTimer, this, ID_TIMER_REFRESH_RESET);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnCampusNoticeTimer, this, ID_TIMER_CAMPUS_NOTICE);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnSettingsNoticeTimer, this, ID_TIMER_SETTINGS_NOTICE);
    Bind(wxEVT_TIMER, &NsuMainFrame::OnInstanceTimer, this, ID_TIMER_INSTANCE);
    Bind(wxEVT_CLOSE_WINDOW, &NsuMainFrame::OnClose, this);
    Bind(wxEVT_SIZE, &NsuMainFrame::OnSize, this);
    Bind(wxEVT_MOVE, &NsuMainFrame::OnMove, this);
#ifdef wxHAS_POWER_EVENTS
    Bind(wxEVT_POWER_RESUME, &NsuMainFrame::OnPowerResume, this);
#endif
    Bind(wxEVT_MENU, &NsuMainFrame::OnExit, this, wxID_EXIT);

    Bind(wxEVT_BUTTON, &NsuMainFrame::OnOnline, this, ID_BTN_ONLINE);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnOffline, this, ID_BTN_OFFLINE);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnRefresh, this, ID_BTN_REFRESH);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnConfig, this, ID_BTN_CONFIG);
    Bind(wxEVT_CHOICE, &NsuMainFrame::OnAccountChoice, this, ID_CHOICE_ACCOUNT);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnDeleteAccount, this, ID_BTN_DEL_ACCOUNT);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnAutostartSwitch, this, ID_SWITCH_AUTOSTART);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnStartupShowSwitch, this, ID_SWITCH_STARTUP_SHOW);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnLaunchAutoLoginSwitch, this, ID_SWITCH_LAUNCH_AUTO);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnAutoReloginSwitch, this, ID_SWITCH_AUTO_RELGIN);
    Bind(EVT_NSU_SWITCH, &NsuMainFrame::OnKickFullSwitch, this, ID_SWITCH_KICK_FULL);
    if (interval_spin_) {
        interval_spin_->Bind(wxEVT_TEXT_ENTER, [this](wxCommandEvent &) { CommitCheckInterval(); });
        interval_spin_->Bind(wxEVT_KILL_FOCUS, [this](wxFocusEvent &) { CommitCheckInterval(); });
        interval_spin_->Bind(wxEVT_TEXT, [this](wxCommandEvent &) {
            interval_dirty_since_ = nsu_tick_ms();
        });
    }
    Bind(EVT_NSU_SEGMENT, &NsuMainFrame::OnThemeSegment, this, ID_SEG_THEME);
    Bind(EVT_NSU_SEGMENT, &NsuMainFrame::OnLanguageSegment, this, ID_SEG_LANG);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnLoginFetchPackages, this, ID_BTN_LOGIN_PKG);
    for (int id : {ID_INPUT_ACCOUNT, ID_INPUT_PASSWORD}) {
        Bind(wxEVT_TEXT, &NsuMainFrame::OnConfigInput, this, id);
        Bind(wxEVT_TEXT_ENTER, &NsuMainFrame::OnLoginFetchPackages, this, id);
    }
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnAbout, this, ID_BTN_ABOUT);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnAboutBack, this, NSU_ID_ABOUT_BACK);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnSettingsPage, this, ID_BTN_SETTINGS);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnBackMainPage, this, ID_BTN_SETTINGS_BACK);
    Bind(wxEVT_BUTTON, &NsuMainFrame::OnPortal, this, ID_BTN_PORTAL);
}

void NsuMainFrame::SetStatus(const wxString &text, int tone) {
    (void)tone;
    if (text.IsEmpty() || text == last_logged_status_) return;
    last_logged_status_ = text;
    std::string u = text.utf8_str().data();
    nsu_log_write(u.c_str());
}

/* Item 2: user clicks while a background OP_INSPECT is running must never be swallowed silently.
 * Cancel the current inspect (cooperatively in core) and queue the user's action to run immediately
 * once OnOperationDone for that inspect arrives, showing instant inline feedback on hero label. */
bool NsuMainFrame::HandleBusyUserAction(int defer_action, int choice_idx) {
    if (!busy_) return false;
    if (last_mode_ == OP_INSPECT && !choosing_ && !destroying_ && pending_manual_action_ == PMA_NONE) {
        pending_manual_action_ = defer_action;
        pending_manual_choice_ = choice_idx;
        if (defer_action == PMA_ONLINE)
            ShowCampusNotice(wxString::FromUTF8("正在上线"), pal_.accent, 15000);
        else if (defer_action == PMA_OFFLINE)
            ShowCampusNotice(wxString::FromUTF8("正在下线"), pal_.accent, 15000);
        else
            ShowCampusNotice(wxString::FromUTF8("正在处理"), pal_.accent, 15000);
        nsu_cancel_inspect();
        UpdateCampusView();
    }
    return true;
}

/* Item 8: fit hero label text to its current width with ellipsis instead of hard 14-char cut;
 * keeps 17pt font size and never squeezes the right-side portal button. Full text lives in tooltip. */
wxString NsuMainFrame::FitCampusLabel(const wxString &text) {
    if (!campus_label_ || text.IsEmpty()) return text;
    int avail = campus_label_->GetClientSize().x - FromDIP(6);
    if (avail < FromDIP(60)) return text;
    wxClientDC dc(campus_label_);
    dc.SetFont(campus_label_->GetFont());
    if (dc.GetTextExtent(text).x <= avail) return text;
    const wxString ell = wxString::FromUTF8("…");
    wxString cur = text;
    while (cur.size() > 2 && dc.GetTextExtent(cur + ell).x > avail)
        cur.RemoveLast();
    return cur + ell;
}

static wxString ExtractDialNumber(const wxString &msg) {
    wxString line = msg;
    size_t nl = line.find('\n');
    if (nl != wxString::npos) line = line.Left(nl);
    line.Replace(wxString::FromUTF8("\r"), wxEmptyString);
    const wxString marker = wxString::FromUTF8("请拨打：");
    size_t pos = line.find(marker);
    if (pos == wxString::npos) return wxString();
    wxString num = line.Mid(pos + marker.length());
    num.Trim(true);
    num.Trim(false);
    return num;
}

void NsuMainFrame::UpdatePhoneVerifyHint(const wxString &message) {
    wxString num = ExtractDialNumber(message);
    if (num.IsEmpty()) num = wxString::FromUTF8("028-64888500");
    num.Replace(wxString::FromUTF8("02864888500"), wxString::FromUTF8("028-64888500"));
    phone_verify_hint_ = Tr("需要电话验证", "Phone Verification") + wxString::FromUTF8(" · ") + num;
}

void NsuMainFrame::SetLoginError(const wxString &msg, bool success_tone, const wxString &msg_en) {
    /* Item 13: remember Chinese source + optional English text so language switches re-render immediately. */
    login_err_msg_zh_ = msg;
    login_err_msg_en_ = msg_en;
    login_err_success_tone_ = success_tone;
    ApplyLoginErrorLabel();
}

void NsuMainFrame::ApplyLoginErrorLabel() {
    if (!login_err_label_) return;
    wxString shown = LocalizeOpText(login_err_msg_zh_, login_err_msg_en_);
    const wxString full_colon = wxString::FromUTF8("登录失败：");
    const wxString half_colon = wxString::FromUTF8("登录失败:");
    if (shown.StartsWith(full_colon)) shown = shown.Mid(full_colon.size());
    else if (shown.StartsWith(half_colon)) shown = shown.Mid(half_colon.size());
    if (shown.EndsWith(wxString::FromUTF8("！"))) shown = shown.Left(shown.size() - 1);
    login_err_label_->SetLabel(shown);
    if (shown.IsEmpty()) {
        login_err_label_->Hide();
    } else {
        login_err_label_->SetTextColors(login_err_success_tone_ ? pal_.success : pal_.danger, pal_.card);
        PositionLoginError();
        login_err_label_->Show();
        login_err_label_->Raise();
    }
    if (config_card_) config_card_->Refresh();
    login_err_label_->Refresh();
}

void NsuMainFrame::PositionLoginError() {
    if (!login_err_label_ || !password_edit_) return;
    wxPoint p = password_edit_->GetPosition();
    int y = p.y + password_edit_->GetSize().y + FromDIP(1);
    login_err_label_->SetPosition(wxPoint(p.x, y));
    login_err_label_->SetSize(wxSize(password_edit_->GetSize().x, FromDIP(16)));
}

void NsuMainFrame::ShowCampusNotice(const wxString &text, const wxColour &colour, int duration_ms) {
    if (!campus_label_) return;
    campus_notice_active_ = true;
    campus_notice_text_ = text;
    campus_notice_colour_ = colour;
    UpdateCampusView();
    if (campus_notice_timer_.IsRunning()) campus_notice_timer_.Stop();
    if (duration_ms > 0) campus_notice_timer_.StartOnce(duration_ms);
}

void NsuMainFrame::ClearCampusNotice() {
    campus_notice_active_ = false;
    campus_notice_text_.Clear();
    if (campus_notice_timer_.IsRunning()) campus_notice_timer_.Stop();
}

void NsuMainFrame::OnCampusNoticeTimer(wxTimerEvent &evt) {
    (void)evt;
    ClearCampusNotice();
    UpdateCampusView();
}

void NsuMainFrame::ShowSettingsNotice(const wxString &text, int tone, int duration_ms) {
    settings_notice_text_ = text;
    settings_notice_tone_ = tone;
    RenderSettingsSubtitle();
    if (settings_notice_timer_.IsRunning()) settings_notice_timer_.Stop();
    if (duration_ms > 0) settings_notice_timer_.StartOnce(duration_ms);
}

void NsuMainFrame::RenderSettingsSubtitle() {
    if (!settings_subtitle_label_) return;
    if (settings_notice_tone_ == -1 || settings_notice_text_.IsEmpty()) {
        bool was_shown = settings_subtitle_label_->IsShown();
        settings_subtitle_label_->Hide();
        if (was_shown && settings_page_) settings_page_->Layout();
        return;
    }
    /* Item 15: label lives in set_head (sizer right-aligned). Never move it by absolute coordinates or
     * shift window layout; ellipsize only if it would exceed the free header width, full text in tooltip. */
    wxString full = LocalizeCoreErrorText(settings_notice_text_);
    wxClientDC dc(settings_subtitle_label_);
    dc.SetFont(settings_subtitle_label_->GetFont());
    int page_w = settings_page_ ? settings_page_->GetClientSize().x : 0;
    if (page_w <= 0) page_w = FromDIP(480);
    int max_w = page_w - FromDIP(230);
    if (max_w < FromDIP(100)) max_w = FromDIP(100);
    wxString shown = full;
    if (dc.GetTextExtent(shown).x > max_w) {
        wxString ell = wxString::FromUTF8("…");
        while (shown.size() > 1 && dc.GetTextExtent(shown + ell).x > max_w) shown.RemoveLast();
        shown += ell;
    }
    wxColour fg = settings_notice_tone_ == 0 ? pal_.success : pal_.danger;
    settings_subtitle_label_->SetTextColors(fg, pal_.window);
    if (settings_subtitle_label_->GetLabel() != shown) {
        settings_subtitle_label_->SetLabel(shown);
        if (settings_page_) settings_page_->Layout();
    }
    settings_subtitle_label_->SetToolTip(full);
    if (!settings_subtitle_label_->IsShown()) {
        settings_subtitle_label_->Show();
        if (settings_page_) settings_page_->Layout();
    }
    settings_subtitle_label_->Refresh();
}

void NsuMainFrame::OnSettingsNoticeTimer(wxTimerEvent &evt) {
    (void)evt;
    settings_notice_tone_ = -1;
    settings_notice_text_.Clear();
    RenderSettingsSubtitle();
}
void NsuMainFrame::UpdateNetworkView(const NsuLinks &links) {
    visible_links_ = links;
    NsuAdapter cur{};
    wxString key;
    if (nsu_pick_route_adapter(&visible_links_, &cur) && cur.ip[0])
        key = wxString::Format("%d:%s", cur.index, cur.ip);
    if (!active_net_key_set_) {
        active_net_key_ = key;
        active_net_key_set_ = true;
    } else if (key != active_net_key_) {
        active_net_key_ = key;
        HandleActiveNetworkChanged();
    }
    UpdateDynamicControls();
    UpdateCampusView();
}

void NsuMainFrame::HandleActiveNetworkChanged() {
    /* Route adapter/IP switched (e.g. Campus A Wi-Fi -> Campus B Wi-Fi): drop previous network's cached
     * online user immediately and inspect who is actually online on the current campus network. */
    campus_state_.selected = campus_state_.other = -1;
    campus_state_.name[0] = campus_state_.package[0] = campus_state_.group[0] = '\0';
    campus_notice_active_ = false;
    campus_verification_ = false;
    status_query_blocked_ = false;
    next_status_check_ = 0;
    next_campus_probe_ = 0;
    recheck_pending_ = false;
    auto_connect_hold_until_ = 0;
    manual_inspect_ = false;
    nsu_reset_session();
    StartCampusProbe();
    if (busy_ && last_mode_ == OP_INSPECT) nsu_cancel_inspect();
    RefreshState(false);
    if (!busy_ && !choosing_ && campus_env_ok_ && !destroying_)
        BeginOperation(OP_INSPECT);
}

void NsuMainFrame::UpdateDynamicControls() {
    if (!online_btn_) return;
    /* Background OP_INSPECT must never grey out or disable controls the user may be typing in. */
    const bool ui_busy = busy_ && last_mode_ != OP_INSPECT;
    const bool can_operate = !ui_busy && configured_ && campus_env_ok_;
    /* Item 7: going online needs saved credentials, but going offline never requires local credentials. */
    const bool can_disconnect = !ui_busy && campus_env_ok_ && (configured_ || campus_state_.selected == 1);
    online_btn_->Enable(can_operate);
    if (online_btn_) {
        const bool show_reonline = (campus_state_.selected == 1) || (reonline_chain_ && busy_);
        wxString want = show_reonline ? Tr("重新上线", "Reconnect")
                                      : Tr("上线", "Connect");
        if (online_btn_->GetLabel() != want) online_btn_->SetLabel(want);
    }
    offline_btn_->Enable(can_disconnect);
    /* 刷新只查询校园网状态，未保存账号时同样可用 */
    refresh_btn_->Enable(!ui_busy);
    config_btn_->Enable(!ui_busy);
    if (account_choice_) {
        account_choice_->Enable(!ui_busy);
    }
    if (del_account_btn_) del_account_btn_->Enable(!ui_busy && !editing_new_ && !accounts_.empty());
    /* Text fields stay editable at all times so typing never loses cursor/focus. */
    account_edit_->Enable(true);
    password_edit_->Enable(true);
    if (package_choice_) package_choice_->Enable(!ui_busy);
    if (login_pkg_btn_) login_pkg_btn_->Enable(!ui_busy);
    const bool autostart_op_busy = ui_busy && (last_mode_ == OP_AUTOSTART_INSTALL || last_mode_ == OP_UNINSTALL_KEEP);
    (void)autostart_op_busy;
    /* Disable the switch during register/unregister and keep its dot synced to real state. */
    autostart_switch_->Enable(!ui_busy && (configured_ || installed_ != 0));
    autostart_switch_->SetValue(installed_ > 0);
    if (startup_show_switch_) {
        startup_show_switch_->SetValue(!show_window_on_startup_);
        startup_show_switch_->Enable(!ui_busy);
    }
    if (launch_auto_switch_) {
        launch_auto_switch_->SetValue(launch_auto_login_);
        launch_auto_switch_->Enable(!ui_busy);
    }
    if (auto_relogin_switch_) {
        auto_relogin_switch_->SetValue(auto_relogin_);
        auto_relogin_switch_->Enable(!ui_busy);
    }
    if (interval_spin_) interval_spin_->Enable(!ui_busy);
    portal_btn_->Enable(!ui_busy);

    if (tray_ok_) {
        wxString tip = wxString::FromUTF8("NSU-NetLogin");
        if (campus_verification_) tip += Tr("\n需要电话验证", "\nPhone Verification");
        else if (campus_state_.selected == 1) tip += Tr("\n已上线", "\nOnline");
        else if (campus_state_.selected == 0) tip += Tr("\n未上线", "\nOffline");
        if (!campus_env_ok_) tip += Tr("\n非校园网环境·后台待命", "\nOff Campus Network");
        if (tip != tray_tip_) {
#ifdef __linux__
            if (linux_tray_) {
                linux_tray_->SetTip(tip);
            } else
#endif
            if (tray_) tray_->SetIcon(wxIcon(nsu_app_xpm), tip);
            tray_tip_ = tip;
        }
    }
}

void NsuMainFrame::UpdateCampusView() {
    if (!campus_label_) return;
    if (!campus_env_ok_) {
        wxFont nf = LabelFont(hero_card_, 4, true);
        if (campus_label_->GetFont() != nf) campus_label_->SetFont(nf);
        wxString want = Tr("非校园网环境", "Not on Campus Network");
        if (campus_label_->GetLabel() != want) campus_label_->SetLabel(want);
        campus_label_->SetTextColors(pal_.text, pal_.card);
        return;
    }
    if (campus_notice_active_ && !campus_notice_text_.IsEmpty()) {
        wxFont nf = LabelFont(hero_card_, 4, true);
        if (campus_label_->GetFont() != nf) campus_label_->SetFont(nf);
        wxString notice_txt = LocalizeCoreErrorText(campus_notice_text_);
        wxString disp = FitCampusLabel(notice_txt);
        if (campus_label_->GetLabel() != disp) campus_label_->SetLabel(disp);
        campus_label_->SetTextColors(campus_notice_colour_, pal_.card);
        return;
    }
    wxFont normal_f = LabelFont(hero_card_, 4, true);
    if (campus_label_->GetFont() != normal_f) campus_label_->SetFont(normal_f);
    wxString text;
    int tone = -1;
    if (!state_loaded_) {
        text = Tr("正在检查", "Checking");
    } else if (busy_ && last_mode_ == OP_DISCONNECT) {
        text = Tr("正在下线", "Disconnecting");
    } else if (!campus_env_ok_ && !busy_) {
        text = Tr("非校园网环境", "Not on Campus Network");
    } else if (campus_verification_) {
        text = phone_verify_hint_.IsEmpty()
            ? Tr("需要电话验证", "Phone Verification") + wxString::FromUTF8(" · 028-64888500")
            : phone_verify_hint_;
        tone = 2;
    } else if (busy_ && (last_mode_ == OP_CONNECT || last_mode_ == OP_CONNECT_MANUAL ||
                         last_mode_ == OP_SWITCH_ACCOUNT)) {
        text = Tr("正在上线", "Connecting");
    } else if (campus_state_.selected == 1) {
        text = Tr("已上线", "Online");
        tone = 0;
    } else if (campus_state_.selected == -1) {
        text = (busy_ && last_mode_ == OP_INSPECT) ? Tr("正在检查", "Checking")
                                                   : Tr("待确认", "Unknown");
    } else {
        text = Tr("未上线", "Offline");
    }
    wxString disp = FitCampusLabel(text);
    if (campus_label_->GetLabel() != disp) campus_label_->SetLabel(disp);
    wxColour colour = tone == 0 ? pal_.success : (tone == 1 ? pal_.danger : (tone == 2 ? pal_.warning : pal_.text));
    campus_label_->SetTextColors(colour, pal_.card);
}

void NsuMainFrame::RefreshState(bool explain) {
    if (state_loaded_) FillConfigFields(force_config_fill_);

    wxString account_text;
    if (!campus_env_ok_) {
        account_text.Clear();
    } else if (campus_state_.name[0]) {
        account_text = U(campus_state_.name);
    } else if (!state_loaded_ || (campus_state_.selected == -1 && (busy_ || state_scanning_))) {
        account_text = Tr("正在获取姓名……", "Loading Name");
    } else {
        account_text = Tr("暂未获取到姓名", "Name Unavailable");
    }
    if (campus_state_.name[0] && campus_state_.package[0])
        account_text += wxString::FromUTF8("  ·  ") + U(campus_state_.package);
    const bool account_changed = (account_label_ && account_label_->GetLabel() != account_text);
    if (account_label_) account_label_->SetLabel(account_text);
    if (account_changed && hero_card_) hero_card_->Layout();

    UpdateDynamicControls();
    UpdateCampusView();

    if (explain && !busy_) {
        if (!configured_)
            if (campus_state_.selected == 1)
                SetStatus(wxString::FromUTF8("当前校园网已上线；如需掉线自动重连，请在下方登录并保存账号"), -1);
            else
                SetStatus(wxString::FromUTF8("请先在下方“账号配置”中填写账号密码并保存"), -1);
        else if (installed_ == 0) SetStatus(wxString::FromUTF8("已就绪，可点击“上线”立即连接，或开启“开机启动”开关"), -1);
        else SetStatus(wxString::FromUTF8("已就绪，连接校园网后自动登录，也可点击“上线”立即连接"), -1);
    }
}

void NsuMainFrame::StartLinksScan() {
    if (links_scanning_ || destroying_) return;
    next_links_scan_ = nsu_tick_ms() + 5000;
    links_scanning_ = true;
    links_thread_ = std::thread([this]() {
        NsuLinks links;
        memset(&links, 0, sizeof(links));
        bool ok = nsu_network_links(&links) != 0;
        wxQueueEvent(this, new NsuLinksEvent(ok, links));
    });
}

void NsuMainFrame::StartCampusProbe() {
    if (campus_probe_running_ || destroying_) return;
    NsuAdapter ad;
    memset(&ad, 0, sizeof(ad));
    if (selected_adapter_.index) ad = selected_adapter_;
    else if (prefer_wifi_ && visible_links_.wifi.index) ad = visible_links_.wifi;
    else if (nsu_pick_route_adapter(&visible_links_, &ad)) {}
    else if (visible_links_.wired.index) ad = visible_links_.wired;
    else if (visible_links_.wifi.index) ad = visible_links_.wifi;

    if (!ad.index) {
        next_campus_probe_ = 0; /* 等首次网卡扫描回来后立即探测 */
        if (campus_env_ok_) {
            campus_env_ok_ = false;
            campus_state_.selected = campus_state_.other = -1;
            campus_state_.name[0] = campus_state_.package[0] = campus_state_.group[0] = '\0';
            campus_notice_active_ = false;
            RefreshState(false);
        }
        return;
    }
    next_campus_probe_ = nsu_tick_ms() + 10000;
    if (campus_probe_thread_.joinable()) campus_probe_thread_.join();
    campus_probe_running_ = true;
    campus_probe_thread_ = std::thread([this, ad]() {
        int ok = nsu_campus_probe(&ad);
        wxCommandEvent evt(EVT_NSU_CAMPUS_ENV, wxID_ANY);
        evt.SetInt(ok ? 1 : 0);
        wxQueueEvent(this, new wxCommandEvent(evt));
    });
}

void NsuMainFrame::OnCampusEnv(wxCommandEvent &evt) {
    if (campus_probe_thread_.joinable()) campus_probe_thread_.join();
    campus_probe_running_ = false;
    if (destroying_) return;
    bool ok = evt.GetInt() != 0;
    bool changed = (campus_env_ok_ != ok);
    bool manual_env_done = manual_env_refresh_;
    manual_env_refresh_ = false;
    campus_env_ok_ = ok;
    if (changed) {
        if (ok) {
            /* 检测到校园网认证环境：立即恢复自动检测/自动登录流程 */
            recheck_pending_ = true;
            next_status_check_ = 0;
            SetStatus(wxString::FromUTF8("已检测到校园网认证环境，开始自动检测与登录"), -1);
            if (state_loaded_ && !busy_ && !choosing_)
                ProcessLinks(visible_links_);
        } else {
            /* 非校园网：终止待触发的自动选网，仅驻留后台待命，清空旧在线账号/套餐缓存与残留提示 */
            choose_pending_ = false;
            campus_state_.selected = campus_state_.other = -1;
            campus_state_.name[0] = campus_state_.package[0] = campus_state_.group[0] = '\0';
            campus_notice_active_ = false;
            SetStatus(wxString::FromUTF8("未检测到校园网认证环境，程序在后台待命（不执行自动登录）"), -1);
        }
        RefreshState(false);
    }
    if (manual_env_done && !destroying_) {
        /* Manual 刷新 clicked while off campus: probe now re-checked 2.2.2.2 environment. */
        if (!ok) {
            /* Still off campus: hero stays "非校园网环境"; 已刷新 feedback was already shown on click. */
            UpdateCampusView();
        } else if (busy_ && last_mode_ == OP_INSPECT) {
            /* ProcessLinks above already kicked a status query; let it show 已刷新 on completion. */
            manual_inspect_ = true;
        } else if (!busy_) {
            manual_inspect_ = true;
            BeginOperation(OP_INSPECT);
        }
    }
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

void NsuMainFrame::BeginOperation(int mode, const NsuConfig *explicit_cfg, bool force_relogin,
                                  const wxString &save_slot_id) {
    if (!campus_env_ok_ && (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL || mode == OP_PHONE_RETRY ||
                            mode == OP_DISCONNECT || mode == OP_SWITCH_ACCOUNT))
        return;
    if (busy_ || choosing_ || destroying_) return;
    if (worker_.joinable()) worker_.join();

    PendingOp op;
    op.mode = mode;
    op.kick_on_full = kick_on_full_;
    op.force_relogin = force_relogin || mode == OP_SWITCH_ACCOUNT || mode == OP_CONNECT_MANUAL;
    if (explicit_cfg && (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL ||
                         mode == OP_CONNECT_MANUAL || mode == OP_SWITCH_ACCOUNT || mode == OP_PHONE_RETRY)) {
        op.config = *explicit_cfg;
        op.has_explicit_config = true;
        connecting_account_ = U(explicit_cfg->account);
    } else if (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL || mode == OP_SWITCH_ACCOUNT ||
               mode == OP_PHONE_RETRY) {
        connecting_account_ = U(current_config_.account);
    }

    if (mode == OP_CONFIG_SAVE) {
        op.config = pending_config_;
        op.slot_id = target_slot_id_;
        op.make_active = (active_account_id_.empty() || !configured_ || target_slot_id_ == active_account_id_);
        save_make_active_ = op.make_active;
    } else if (mode == OP_FETCH_PACKAGES) {
        op.config = pending_config_;
        op.allow_session_switch = fetch_allow_switch_;
    } else {
        /* Socket binding hint only (direct connect bypassing system proxy); no adapter selection UI. */
        NsuAdapter bind_ad;
        memset(&bind_ad, 0, sizeof(bind_ad));
        if (!nsu_pick_route_adapter(&visible_links_, &bind_ad)) {
            if (visible_links_.wired.index) bind_ad = visible_links_.wired;
            else if (visible_links_.wifi.index) bind_ad = visible_links_.wifi;
        }
        operation_adapter_ = bind_ad;
        selected_adapter_ = bind_ad;
        op.selected = bind_ad;
        memset(&op.other, 0, sizeof(op.other));
        operation_wifi_ = 0;
        operation_status_.selected = operation_status_.other = -1;
        if (mode == OP_DISCONNECT) manual_offline_ = true;
        else if (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL || mode == OP_SWITCH_ACCOUNT ||
                 mode == OP_PHONE_RETRY)
            manual_offline_ = false;
        recheck_pending_ = false;
        if (mode != OP_CHECK_ONLY && !phone_verify_mode_) campus_verification_ = false;
        if (!phone_verify_mode_) {
            phone_verify_hint_.Clear();
            }
    }
    /* Item 1: remember candidate config in memory only; disk save happens only after verified success. */
    manual_save_pending_ = (mode == OP_CONNECT_MANUAL && !save_slot_id.empty());
    if (manual_save_pending_) {
        manual_save_cfg_ = op.config;
        manual_save_slot_ = save_slot_id;
    } else {
        nsu_secure_zero(&manual_save_cfg_, sizeof(manual_save_cfg_));
        manual_save_slot_.Clear();
    }

    if (mode != OP_INSPECT) {
        portal_btn_->Show(state_loaded_);
        if (mode == OP_DISCONNECT) SetStatus(wxString::FromUTF8("正在发送校园网下线请求……"), -1);
        else if (mode == OP_FETCH_PACKAGES) SetStatus(wxString::FromUTF8("正在登录并获取可用套餐……"), -1);
        else SetStatus(wxString::FromUTF8("正在处理，请稍候……"), -1);
    } else if (manual_inspect_) {
        SetStatus(wxString::FromUTF8("正在查询校园网状态……"), -1);
    }

    op.progress = (mode == OP_CONNECT || mode == OP_CONNECT_MANUAL ||
                   mode == OP_SWITCH_ACCOUNT || mode == OP_CHECK_ONLY);
    busy_ = true;
    last_mode_ = mode;
    last_result_ = 1;
    UpdateDynamicControls();
    UpdateCampusView();
    LaunchOperation(op);
}

void NsuMainFrame::LaunchOperation(PendingOp op) {
    g_progress_frame.store(this);
    nsu_reset_connect_cancel();
    worker_ = std::thread([this, op]() mutable {
        NsuOpResult r;
        r.mode = op.mode;
        r.result = NSU_RESULT_FAILED;
        NsuConfig cfg;
        memset(&cfg, 0, sizeof(cfg));

        if (op.mode == OP_CONFIG_SAVE) {
            cfg = op.config;
            bool ok = true;
            if (op.make_active) ok = nsu_config_save(&cfg) != 0;
            if (ok && !op.slot_id.empty()) {
                std::string slot_fn = SlotConfigFileName(op.slot_id).utf8_str().data();
                ok = nsu_config_save_named(slot_fn.c_str(), &cfg) != 0;
            }
            if (ok) {
                r.result = NSU_RESULT_OK;
                r.message = wxString::FromUTF8("账号已保存"); r.message_en = "Profile saved";
                nsu_reset_session();
            } else {
                r.message = nsu_error[0] ? U(nsu_error) : wxString::FromUTF8("配置保存失败"); r.message_en = nsu_error[0] ? wxString() : wxString("Failed to save profile. Check data folder permissions");
            }
            nsu_secure_zero(cfg.password, sizeof(cfg.password));
            nsu_secure_zero(&op.config.password, sizeof(op.config.password));
        } else if (op.mode == OP_FETCH_PACKAGES) {
            char pkgs[64][512];
            int count = 0;
            memset(pkgs, 0, sizeof(pkgs));
            NsuSessionState st{-1, -1, {0}, {0}, {0}, 0};
            r.result = nsu_login_list_packages(&op.config, pkgs, 64, &count, &st, op.allow_session_switch ? 1 : 0);
            r.state = st;
            r.has_state = true;
            if (r.result == NSU_RESULT_OK) {
                for (int i = 0; i < count; ++i) r.packages.Add(U(pkgs[i]));
                if (count > 0) {
                    r.message = wxString::Format(wxString::FromUTF8("登录成功，当前账号共 %d 个可用套餐，请选择后保存"), count);
                    r.message_en = wxString::Format("Login succeeded. %d plans available - select one and save", count);
                } else {
                    r.message = wxString::FromUTF8("登录成功，但该账号下未查询到可用套餐");
                    r.message_en = "Login succeeded, but no available plans found for this account";
                }
            } else {
                r.message = nsu_error[0] ? U(nsu_error) : wxString::FromUTF8("登录失败，请检查账号和密码");
            }
            for (int i = 0; i < 64; ++i) nsu_secure_zero(pkgs[i], sizeof(pkgs[i]));
            nsu_secure_zero(&op.config.password, sizeof(op.config.password));
        } else if (op.mode == OP_AUTOSTART_INSTALL) {
            if (!nsu_config_load(&cfg)) {
                r.result = NSU_RESULT_CONFIG;
                r.message = wxString::FromUTF8("请先打开主程序配置账号"); r.message_en = "Open the main app to configure an account first";
            } else {
                bool ok = nsu_autostart_set(1) != 0 && nsu_autostart_status() == 1;
                if (ok) {
                    r.result = NSU_RESULT_OK;
                    r.message = wxString::FromUTF8("自启动已注册，现在可点击“上线”");
                        r.message_en = "Autostart registered. Click Online to connect";
                } else {
                    r.message = nsu_error[0] ? U(nsu_error)
                                             : wxString::FromUTF8("自启动注册未完成，请检查系统设置后重试");
                }
                nsu_secure_zero(cfg.password, sizeof(cfg.password));
            }
        } else if (op.mode == OP_UNINSTALL_KEEP) {
            bool ok = nsu_autostart_set(0) != 0 && nsu_autostart_status() == 0;
            if (!ok) {
                r.message = nsu_error[0] ? U(nsu_error)
                                         : wxString::FromUTF8("卸载未完成：仍有自启项或无法确认状态，请稍后重试");
            } else {
                r.result = NSU_RESULT_OK;
                r.message = wxString::FromUTF8("已检查：自启动已卸载，账号配置已保留");
                    r.message_en = "Autostart uninstalled; account profile kept";
            }
        } else {
            bool have_cfg = op.has_explicit_config
                                ? (memcpy(&cfg, &op.config, sizeof(cfg)), true)
                                : (nsu_config_load(&cfg) != 0);
            /* Item 7: DISCONNECT never needs local credentials. */
            if (!have_cfg && op.mode != OP_INSPECT && op.mode != OP_DISCONNECT) {
                r.result = NSU_RESULT_CONFIG;
                r.message = wxString::FromUTF8("请先打开主程序配置账号"); r.message_en = "Open the main app to configure an account first";
            } else {
                int action = NSU_ACTION_CONNECT;
                if (op.mode == OP_CHECK_ONLY) action = NSU_ACTION_CHECK_ONLY;
                else if (op.mode == OP_DISCONNECT) action = NSU_ACTION_DISCONNECT;
                else if (op.mode == OP_INSPECT) action = NSU_ACTION_INSPECT;
                else if (op.mode == OP_PHONE_RETRY) action = NSU_ACTION_PHONE_RETRY;
                else if (op.force_relogin || op.mode == OP_SWITCH_ACCOUNT) action = NSU_ACTION_RELOGIN;

                NsuProgress progress = op.progress ? &NsuMainFrame::ProgressCallback : nullptr;
                nsu_set_kick_on_full(op.kick_on_full ? 1 : 0);
                r.result = nsu_connect(&cfg, action, progress, &op.selected, &op.other, &r.state);
                r.has_state = true;
                if (r.result == NSU_RESULT_OK) {
                    if (action == NSU_ACTION_CHECK_ONLY) {
                        r.message = wxString::FromUTF8("校园网接口检查通过");
                        r.message_en = "Campus network check passed";
                    } else if (action == NSU_ACTION_DISCONNECT) {
                        r.message = wxString::FromUTF8("已下线");
                        r.message_en = "Disconnected";
                    } else if (action == NSU_ACTION_INSPECT) {
                        if (r.state.selected == 1) {
                            r.message = wxString::FromUTF8("当前校园网已在线");
                            r.message_en = "Currently online on campus network";
                        } else if (r.state.selected == 0) {
                            r.message = wxString::FromUTF8("当前校园网未上线");
                            r.message_en = "Currently offline on campus network";
                        } else {
                            r.message = wxEmptyString;
                        }
                    } else {
                        r.message = wxString::FromUTF8("校园网已连接，可以正常使用网络了");
                        r.message_en = "Connected to campus network";
                    }
                } else {
                    r.message = U(nsu_error);
                    if (r.message.IsEmpty()) r.message = wxString::FromUTF8("操作失败，请稍后再试");
                }
                nsu_secure_zero(cfg.password, sizeof(cfg.password));
                nsu_secure_zero(op.config.password, sizeof(op.config.password));
            }
        }

        if (op.mode != OP_INSPECT) {
            wxString log = r.result == NSU_RESULT_PHONE
                               ? wxString::FromUTF8("校园网要求电话验证，等待验证期间将自动定时尝试上线")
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
    const bool was_manual_inspect = manual_inspect_;
    manual_inspect_ = false;
    busy_ = false;
    const NsuOpResult r = evt.result;
    last_mode_ = r.mode;
    last_result_ = r.result;
    if (r.mode == OP_INSPECT && pending_manual_action_ != PMA_NONE && !destroying_) {
        /* Item 2: this inspect was preempted by a manual click; discard stale result and run queued action now. */
        const int deferred = pending_manual_action_;
        const int deferred_choice = pending_manual_choice_;
        pending_manual_action_ = PMA_NONE;
        pending_manual_choice_ = -1;
        ClearCampusNotice();
        UpdateDynamicControls();
        UpdateCampusView();
        if (deferred == PMA_CHOICE) {
            if (deferred_choice >= 0 && deferred_choice < static_cast<int>(accounts_.size()))
                SelectProfileInForm(deferred_choice);
        } else {
            wxCommandEvent dummy(wxEVT_BUTTON, wxID_ANY);
            switch (deferred) {
                case PMA_ONLINE: OnOnline(dummy); break;
                case PMA_OFFLINE: OnOffline(dummy); break;
                case PMA_REFRESH: OnRefresh(dummy); break;
                case PMA_SAVE: OnConfig(dummy); break;
                case PMA_LOGIN_PLANS: OnLoginFetchPackages(dummy); break;
                default: break;
            }
        }
        return;
    }
    if (r.mode != OP_INSPECT) ClearCampusNotice();
    if (r.mode == OP_DISCONNECT && reonline_chain_) {
        manual_offline_ = false;
        BeginOperation(OP_CONNECT_MANUAL);
        UpdateDynamicControls();
        return;
    }
    if (r.mode == OP_CONNECT_MANUAL && reonline_chain_) {
        reonline_chain_ = false;
    }
    const bool portal_was_shown = portal_btn_ && portal_btn_->IsShown();

    bool stale_net_inspect = false;
    if (r.mode == OP_INSPECT) {
        NsuAdapter cur_ad{};
        if (operation_adapter_.ip[0] && nsu_pick_route_adapter(&visible_links_, &cur_ad) &&
            cur_ad.ip[0] && strcmp(operation_adapter_.ip, cur_ad.ip) != 0)
            stale_net_inspect = true;
    }
    if (r.mode == OP_CONNECT || r.mode == OP_CONNECT_MANUAL || r.mode == OP_SWITCH_ACCOUNT ||
        r.mode == OP_PHONE_RETRY || r.mode == OP_DISCONNECT || r.mode == OP_INSPECT) {
        campus_state_.selected = (r.has_state && r.state.selected >= 0) ? r.state.selected : -1;
        campus_state_.other = -1;
        campus_state_.package[0] = '\0';
        campus_state_.group[0] = '\0';
        campus_state_.name[0] = '\0';
        if (r.has_state) {
            if (r.state.package[0])
                snprintf(campus_state_.package, sizeof(campus_state_.package), "%s", r.state.package);
            if (r.state.group[0])
                snprintf(campus_state_.group, sizeof(campus_state_.group), "%s", r.state.group);
            if (r.state.name[0])
                snprintf(campus_state_.name, sizeof(campus_state_.name), "%s", r.state.name);
        }
        if (r.has_state && r.result == NSU_RESULT_OK && r.state.selected == 1 && r.state.name[0] && r.state.fresh_login &&
            (r.mode == OP_CONNECT || r.mode == OP_CONNECT_MANUAL || r.mode == OP_SWITCH_ACCOUNT ||
             r.mode == OP_PHONE_RETRY) &&
            !connecting_account_.IsEmpty()) {
            RememberAccountName(connecting_account_, U(r.state.name));
        }
        if (stale_net_inspect) {
            /* Query finished after network switched: never display old network's A user here. */
            campus_state_.selected = campus_state_.other = -1;
            campus_state_.name[0] = campus_state_.package[0] = campus_state_.group[0] = '\0';
        }
        const uint64_t done_now = nsu_tick_ms();
        if (r.mode == OP_DISCONNECT) {
            phone_verify_mode_ = false;
            campus_verification_ = false;
            if (phone_verify_cfg_valid_) {
                nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
                phone_verify_cfg_valid_ = false;
            }
            status_query_blocked_ = (r.result != NSU_RESULT_OK);
            next_status_check_ = done_now + AutoCheckIntervalMs();
        } else if (r.result == NSU_RESULT_PHONE) {
            UpdatePhoneVerifyHint(r.message);
            /* 电话验证：进入温和的自动重试循环，每 10 秒只重试 OpenNet 不重复 Login */
            if (!phone_verify_mode_) {
                phone_verify_deadline_ = done_now + 600000;
                phone_verify_cfg_ = current_config_;
                phone_verify_cfg_valid_ = phone_verify_cfg_.account[0] && phone_verify_cfg_.password[0];
            }
            phone_verify_mode_ = true;
            campus_verification_ = true;
            status_query_blocked_ = false;
            next_phone_retry_at_ = done_now + 10000;
            next_status_check_ = done_now + 30000;
            manual_offline_ = false;
        } else if (phone_verify_mode_) {
            if (r.result == NSU_RESULT_OK && campus_state_.selected == 1) {
                /* 电话验证生效，已上线 */
                phone_verify_mode_ = false;
                campus_verification_ = false;
                if (phone_verify_cfg_valid_) {
                    nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
                    phone_verify_cfg_valid_ = false;
                }
                status_query_blocked_ = false;
                next_status_check_ = done_now + 3000;
            } else {
                /* 仍在等待运营商侧验证生效，按 10 秒间隔继续重试上线 */
                campus_verification_ = true;
                status_query_blocked_ = false;
                next_phone_retry_at_ = done_now + 10000;
                next_status_check_ = done_now + 30000;
            }
        } else {
            campus_verification_ = false;
            status_query_blocked_ = (r.result != NSU_RESULT_OK);
            next_status_check_ = done_now + AutoCheckIntervalMs();
        }
        if (!phone_verify_mode_ && r.result != NSU_RESULT_OK && r.result != NSU_RESULT_PHONE &&
            (r.mode == OP_CONNECT || r.mode == OP_CONNECT_MANUAL || r.mode == OP_SWITCH_ACCOUNT)) {
            /* 上线失败后允许继续查询状态并在 1.5 秒内重新获取一次真实姓名/在线状态，同时冷却自动重连 30 秒 */
            status_query_blocked_ = false;
            next_status_check_ = nsu_tick_ms() + 1500;
            auto_connect_hold_until_ = nsu_tick_ms() + 30000;
        }
        if (r.mode == OP_DISCONNECT && r.result == NSU_RESULT_OK) {
            campus_state_.selected = 0;
            manual_offline_ = true;
        }
        if (stale_net_inspect) {
            status_query_blocked_ = false;
            next_status_check_ = 0;
        }
    } else if (r.mode == OP_CONFIG_SAVE && r.result == NSU_RESULT_OK) {
        campus_state_.selected = campus_state_.other = -1;
        campus_state_.name[0] = '\0';
        campus_state_.package[0] = '\0';
        campus_state_.group[0] = '\0';
        campus_verification_ = false;
        status_query_blocked_ = false;
        next_status_check_ = 0;
    }

    if (r.mode == OP_DISCONNECT) {
        phone_verify_hint_.Clear();
    }
    /* Item 1: persist manual-online credentials only after fresh password verification + online success. */
    if (manual_save_pending_ && r.mode == OP_CONNECT_MANUAL) {
        NsuConfig cand = manual_save_cfg_;
        wxString cand_slot = manual_save_slot_;
        if (r.result == NSU_RESULT_PHONE) {
            phone_verify_cfg_ = cand;
            phone_verify_cfg_valid_ = cand.account[0] && cand.password[0];
        } else if (r.result == NSU_RESULT_OK && r.has_state && r.state.selected == 1) {
            std::string fn = SlotConfigFileName(cand_slot).utf8_str().data();
            if (nsu_config_save_named(fn.c_str(), &cand) && nsu_config_save(&cand)) {
                int idx = VaultIndexBySlot(cand_slot);
                if (idx >= 0) {
                    accounts_[idx].cfg = cand;
                } else {
                    AccountEntry e;
                    e.slot_id = cand_slot;
                    e.cfg = cand;
                    accounts_.push_back(e);
                }
                active_account_id_ = cand_slot;
                editing_account_id_ = cand_slot;
                editing_new_ = false;
                current_config_ = cand;
                configured_ = true;
                config_dirty_ = false;
                initial_config_filled_ = true;
                SaveAccountVaultIndex();
                RebuildAccountChoices(cand_slot);
                SetLoginError(wxString());
            } else {
                SetLoginError(r.message.IsEmpty() ? wxString::FromUTF8("上线成功，但保存配置失败") : r.message,
                              false, r.message_en);
            }
        }
        /* Failure (e.g. wrong password): leave saved config, vault and active account untouched. */
        nsu_secure_zero(&cand.password, sizeof(cand.password));
    }
    manual_save_pending_ = false;
    manual_save_slot_.Clear();
    nsu_secure_zero(&manual_save_cfg_, sizeof(manual_save_cfg_));

    if (r.mode == OP_CONFIG_SAVE && r.result == NSU_RESULT_OK) {
        NsuConfig saved_cfg = pending_config_;
        wxString saved_slot = target_slot_id_;
        editing_new_ = false;
        if (!saved_slot.empty()) {
            int idx = VaultIndexBySlot(saved_slot);
            if (idx >= 0) {
                accounts_[idx].cfg = saved_cfg;
            } else {
                AccountEntry e;
                e.slot_id = saved_slot;
                e.cfg = saved_cfg;
                accounts_.push_back(e);
            }
            editing_account_id_ = saved_slot;
            if (save_make_active_) {
                active_account_id_ = saved_slot;
                current_config_ = saved_cfg;
                configured_ = true;
            }
        }
        SaveAccountVaultIndex();
        RebuildAccountChoices(saved_slot);
        zero_config(&pending_config_);
        force_config_fill_ = save_make_active_;
        initial_config_filled_ = true;
        config_dirty_ = false;
        target_slot_id_.Clear();
        if (!save_make_active_) FillFieldsFromConfig(saved_cfg);
        nsu_secure_zero(&saved_cfg.password, sizeof(saved_cfg.password));
    } else if (r.mode == OP_AUTOSTART_INSTALL && r.result == NSU_RESULT_OK) {
        installed_ = 1;
    } else if (r.mode == OP_UNINSTALL_KEEP && r.result == NSU_RESULT_OK) {
        installed_ = 0;
    }

    if (r.mode == OP_FETCH_PACKAGES && r.result == NSU_RESULT_OK) {
        /* Core verified KXTC and name belong to the freshly authenticated target account. */
        SetPackageChoices(r.packages, fetch_prefer_pkg_);
        if (r.state.fresh_login && r.state.name[0] && !fetch_account_.IsEmpty())
            RememberAccountName(fetch_account_, U(r.state.name));
    }

    RefreshState(false);

    if (r.mode == OP_INSPECT) {
        portal_btn_->Show(state_loaded_);
        if (r.result == NSU_RESULT_PHONE) {
            UpdatePhoneVerifyHint(r.message);
            ClearCampusNotice();
            SetStatus(wxString::FromUTF8("请按提示完成电话验证，程序将每 10 秒自动尝试上线"), 1);
            portal_btn_->Show();
        } else if (r.result != NSU_RESULT_OK) {
            status_query_blocked_ = false;
            /* Status API unreachable: immediately re-check campus web portal so leaving campus
             * (e.g. cable pulled with same LAN IP) flips to 非校园网环境 without waiting 10s.
             * Does not touch next_status_check_ / AutoCheckIntervalMs() / auto_relogin_. */
            if (campus_env_ok_ && !destroying_) StartCampusProbe();
            SetStatus(wxString::FromUTF8("状态查询失败，点击“刷新”重试"), 1);
            if (was_manual_inspect) {
                refresh_reset_timer_.Stop();
                if (refresh_btn_) {
                    refresh_btn_->SetTextColorOverride(wxColour(), false);
                    refresh_btn_->SetLabel(Tr("刷新", "Refresh"));
                    refresh_btn_->Refresh();
                }
                ShowCampusNotice(wxString::FromUTF8("查询失败"),
                                 pal_.danger, 5000);
            }
        } else if (campus_state_.selected == 1 || campus_state_.selected == 0) {
            SetStatus(wxString::FromUTF8(campus_state_.selected == 1 ? "校园网状态已刷新：当前已在线"
                                                                     : "校园网状态已刷新：当前未上线"),
                      campus_state_.selected == 1 ? 0 : -1);
            if (was_manual_inspect && refresh_btn_) {
                refresh_btn_->SetLabel(Tr("已刷新", "Refreshed"));
                refresh_btn_->SetTextColorOverride(wxColour(), false);
                refresh_btn_->Refresh();
                refresh_reset_timer_.StartOnce(1800);
            }
        }
        if (r.result == NSU_RESULT_OK) campus_env_ok_ = true;
    } else if (r.mode == OP_FETCH_PACKAGES) {
        SetStatus(first_line(r.message), r.result != NSU_RESULT_OK ? 1 : (r.packages.IsEmpty() ? -1 : 0));
        if (r.result != NSU_RESULT_OK) SetLoginError(first_line(r.message), false, r.message_en);
        else SetLoginError(wxString());
        if (r.result == NSU_RESULT_OK && campus_env_ok_ && !destroying_) next_status_check_ = 0;
    } else {
        wxString msg = LocalizeOpText(r.message, r.message_en);
        wxString summary = first_line(msg);
        int tone = r.result == NSU_RESULT_OK ? 0 : (r.result == NSU_RESULT_CONFIG || r.result == NSU_RESULT_BUSY ? -1 : 1);
        SetStatus(summary, tone);
        portal_btn_->Show(state_loaded_);
        if (r.mode == OP_CONFIG_SAVE) {
            SetLoginError(r.result == NSU_RESULT_OK ? wxString::FromUTF8("保存成功") : summary,
                          r.result == NSU_RESULT_OK,
                          r.result == NSU_RESULT_OK ? wxString::FromUTF8("Saved") : r.message_en);
        } else if (r.mode == OP_AUTOSTART_INSTALL || r.mode == OP_UNINSTALL_KEEP) {
            if (r.result != NSU_RESULT_OK) {
                ShowSettingsNotice(summary.IsEmpty() ? wxString::FromUTF8("开机自启设置失败") : summary, 1, 6000);
            }
        } else if (r.mode != OP_CHECK_ONLY) {
            if (r.result == NSU_RESULT_PHONE || campus_verification_) {
                ClearCampusNotice();
            } else if (r.result == NSU_RESULT_OK) {
                ClearCampusNotice();
            } else {
                /* Item 8: show untruncated error summary (ellipsized only to fit width, full in tooltip). */
                if (!msg.IsEmpty() && summary.IsEmpty()) summary = msg;
                ShowCampusNotice(summary.IsEmpty() ? wxString::FromUTF8("操作失败，请稍后再试")
                                                  : summary, pal_.danger, 8000);
            }
        }
    }
    UpdateDynamicControls();
    UpdateCampusView();
    if (root_panel_ && (!portal_btn_ || portal_btn_->IsShown() != portal_was_shown))
        root_panel_->Layout();

    if (r.mode == OP_INSPECT && configured_ && auto_relogin_ && campus_env_ok_ && !manual_offline_ &&
        nsu_tick_ms() >= auto_connect_hold_until_ && !launch_manual_gate_ &&
        !campus_verification_ && !status_query_blocked_ && r.result == NSU_RESULT_OK &&
        campus_state_.selected == 0 && !destroying_) {
        /* 定时检测确认未登录/掉线：自动触发上线 */
        SetStatus(wxString::FromUTF8("检测到校园网登录已掉线，正在自动登录……"), -1);
        BeginOperation(OP_CONNECT);
    }

    if (r.mode == OP_CONFIG_SAVE || r.mode == OP_AUTOSTART_INSTALL || r.mode == OP_UNINSTALL_KEEP) {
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
        ShowCampusNotice(wxString::FromUTF8("正在上线"), pal_.accent, 20000);
    } else if (evt.stage == NSU_STAGE_READY) {
        SetStatus(wxString::FromUTF8("正在登录…"), -1);
        ShowCampusNotice(wxString::FromUTF8("正在上线"), pal_.accent, 20000);
    } else {
        SetStatus(wxString::FromUTF8("正在检查校园网连接…"), -1);
        ShowCampusNotice(wxString::FromUTF8("正在上线"), pal_.accent, 20000);
    }
}

void NsuMainFrame::OnMonitorTimer(wxTimerEvent &evt) {

    (void)evt;
    if (theme_mode_ == 0 && !destroying_) {
        bool sys_dark = wxSystemSettings::GetAppearance().IsDark();
        if (sys_dark != is_dark_) ApplyTheme();
    }
    if (interval_spin_) {
        wxWindow *f = wxWindow::FindFocus();
        bool focused = (f == interval_spin_ || (f && interval_spin_->IsDescendant(f)));
        if (interval_focused_ && !focused) CommitCheckInterval();
        interval_focused_ = focused;
        if (interval_dirty_since_ && nsu_tick_ms() - interval_dirty_since_ >= 1500) {
            interval_dirty_since_ = 0;
            CommitCheckInterval();
        }
    }
    if (pos_dirty_since_ && nsu_tick_ms() - pos_dirty_since_ >= 1000) {
        CommitWindowPosition();
    }
    PollExternalVaultChanges();
    if (destroying_) return;
    if (nsu_tick_ms() >= next_links_scan_ && !links_scanning_) StartLinksScan();
    if (busy_ || choosing_) return;
    /* Already confirmed on campus: periodic OP_INSPECT proves 2.2.2.2 reachability and owns
     * offline detection at AutoCheckIntervalMs() (>=5s). Avoid a redundant 10s GET / probe.
     * Off campus we keep probing on schedule to detect re-entering campus promptly. */
    if (!campus_env_ok_ && nsu_tick_ms() >= next_campus_probe_) StartCampusProbe();
    ProcessLinks(visible_links_);
}

void NsuMainFrame::OnLinksLoaded(NsuLinksEvent &evt) {
    if (links_thread_.joinable()) links_thread_.join();
    links_scanning_ = false;
    if (destroying_ || !evt.ok) return;
    UpdateNetworkView(evt.links);
    if (!campus_env_ok_ && nsu_tick_ms() >= next_campus_probe_) StartCampusProbe();
}

void NsuMainFrame::ProcessLinks(const NsuLinks &links_in) {
    (void)links_in;
    if (busy_ || choosing_ || !state_loaded_ || destroying_) return;

    if (check_only_) {
        if (!configured_) return;
        check_only_ = false;
        BeginOperation(OP_CHECK_ONLY);
        return;
    }

    if (!campus_env_ok_) {
        /* 非校园网环境（2.2.2.2 未返回 WebCC 认证页）：程序挂后台待命，不做自动登录 */
        if (configured_)
            SetStatus(wxString::FromUTF8("未检测到校园网认证环境（2.2.2.2），后台待命，不执行自动登录"), -1);
        UpdateCampusView();
        return;
    }

    if (phone_verify_mode_) {
        /* 电话验证期间：不跑 OP_INSPECT 周期刷新和普通自动重连，只按 10 秒间隔串行重试上线（不重发 Login） */
        const uint64_t now = nsu_tick_ms();
        if (now >= phone_verify_deadline_) {
            phone_verify_mode_ = false;
            campus_verification_ = true;
            if (phone_verify_cfg_valid_) {
                nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
                phone_verify_cfg_valid_ = false;
            }
            next_status_check_ = now + AutoCheckIntervalMs();
            SetStatus(wxString::FromUTF8("电话验证自动等待已暂停，完成验证后可点击上线继续"), -1);
        } else if (now >= next_phone_retry_at_) {
            next_phone_retry_at_ = now + 10000;
            if (phone_verify_cfg_valid_ && phone_verify_cfg_.account[0]) {
                BeginOperation(OP_PHONE_RETRY, &phone_verify_cfg_, false);
            } else if (configured_ && current_config_.account[0]) {
                BeginOperation(OP_PHONE_RETRY, &current_config_, false);
            } else {
                phone_verify_mode_ = false;
                if (phone_verify_cfg_valid_) {
                    nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
                    phone_verify_cfg_valid_ = false;
                }
            }
        }
        UpdateCampusView();
        return;
    }

    if (!configured_) {
        /* 未保存账号：仍按周期查询真实校园网在线状态，只展示不自动上下线 */
        recheck_pending_ = false;
        const uint64_t now = nsu_tick_ms();
        if (!status_query_blocked_ && now >= next_status_check_) {
            next_status_check_ = now + AutoCheckIntervalMs();
            BeginOperation(OP_INSPECT);
        }
        UpdateCampusView();
        return;
    }

    if (launch_manual_gate_) {
        /* 关闭“自动上线”：本次启动仅刷新状态，手动选择配置或点上线后才登录 */
        recheck_pending_ = false;
        const uint64_t now = nsu_tick_ms();
        if (!status_query_blocked_ && now >= next_status_check_) {
            next_status_check_ = now + AutoCheckIntervalMs();
            BeginOperation(OP_INSPECT);
        }
        UpdateCampusView();
        return;
    }

    if (manual_offline_ || !auto_relogin_ || nsu_tick_ms() < auto_connect_hold_until_) {
        /* 手动暂停/未开自动登录/失败冷却期：不自动上线，但仍按周期刷新主页真实状态与姓名 */
        recheck_pending_ = false;
        const uint64_t now = nsu_tick_ms();
        if (!status_query_blocked_ && now >= next_status_check_) {
            next_status_check_ = now + AutoCheckIntervalMs();
            BeginOperation(OP_INSPECT);
        }
        UpdateCampusView();
        return;
    }

    if (recheck_pending_) {
        recheck_pending_ = false;
        BeginOperation(OP_CONNECT);
        return;
    }

    const uint64_t now = nsu_tick_ms();
    if (!status_query_blocked_ && now >= next_status_check_) {
        next_status_check_ = now + AutoCheckIntervalMs();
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
    if (!vault_loaded_) {
        vault_loaded_ = true;
        LoadAccountVault();
        if (configured_) {
            int active_idx = VaultIndexBySlot(active_account_id_);
            if (active_idx < 0 || !ConfigSameProfile(accounts_[active_idx].cfg, current_config_)) {
                for (const auto &e : accounts_) {
                    if (ConfigSameProfile(e.cfg, current_config_)) {
                        active_account_id_ = e.slot_id;
                        break;
                    }
                }
            }
        }
        if (!editing_account_id_) editing_account_id_ = active_account_id_;
        RebuildAccountChoices(editing_account_id_);
        editing_account_id_ = active_account_id_;
        SaveAccountVaultIndex();
    }
    const bool explain = state_explain_;
    state_explain_ = false;

    if (!shown_once_) {
        shown_once_ = true;
        if ((!show_window_on_startup_ || startup_mode_) && tray_ok_) {
            /* 关闭“启动时弹出主窗口”：静默启动，直接驻留系统托盘 */
            Hide();
        } else {
            Show();
        }
    } else if (startup_mode_ && !show_window_on_startup_ && tray_ok_ && IsShown()) {
        /* no-op: user already opened the window */
    }
    next_status_check_ = 0;
    RefreshState(explain);
}

void NsuMainFrame::OnOnline(wxCommandEvent &evt) {
    (void)evt;
    if (!campus_env_ok_) return;
    if (HandleBusyUserAction(PMA_ONLINE) || choosing_) return;
    if (campus_verification_ || phone_verify_mode_) {
        /* 电话验证期间点上线：复用原会话 Cookie，绝不 CloseNet 或强制重登，只触发一次温和重试 */
        startup_mode_ = false;
        launch_manual_gate_ = false;
        manual_offline_ = false;
        reonline_chain_ = false;
        NsuConfig target;
        wxString err;
        bool have_target = BuildInlineConfig(&target, &err);
        if (!have_target && configured_ && current_config_.account[0]) {
            target = current_config_;
            have_target = true;
        }
        if (have_target && target.account[0]) {
            current_config_ = target;
            phone_verify_cfg_ = target;
            phone_verify_cfg_valid_ = phone_verify_cfg_.password[0] != 0;
        }
        phone_verify_mode_ = true;
        campus_verification_ = true;
        status_query_blocked_ = false;
        phone_verify_deadline_ = nsu_tick_ms() + 600000;
        next_phone_retry_at_ = nsu_tick_ms();
        ClearCampusNotice();
        UpdateCampusView();
        ProcessLinks(visible_links_);
        nsu_secure_zero(target.password, sizeof(target.password));
        return;
    }
    startup_mode_ = false;
    launch_manual_gate_ = false;
    reonline_chain_ = false;

    NsuConfig target;
    wxString err;
    bool have_target = BuildInlineConfig(&target, &err);
    if (!have_target && configured_ && current_config_.package[0]) {
        wxString typed_acct = account_edit_ ? account_edit_->GetValue() : wxString();
        typed_acct.Trim(true).Trim(false);
        if (typed_acct.IsEmpty() || typed_acct == U(current_config_.account)) {
            target = current_config_;
            have_target = true;
        }
    }
    if (!have_target) {
        if (err.IsEmpty()) err = wxString::FromUTF8("请先选择套餐后再上线");
        SetLoginError(err);
        return;
    }

    /* Item 1: do NOT write config.native or vault before verifying the typed password on the portal.
     * Candidate config is kept in memory by BeginOperation and committed only on verified online success. */
    int slot_idx = -1;
    for (size_t i = 0; i < accounts_.size(); ++i) {
        if (ConfigSameProfile(accounts_[i].cfg, target)) {
            slot_idx = static_cast<int>(i);
            break;
        }
    }
    if (slot_idx < 0 && !editing_account_id_.empty()) {
        int ei = VaultIndexBySlot(editing_account_id_);
        if (ei >= 0 && strcmp(accounts_[ei].cfg.account, target.account) == 0) slot_idx = ei;
    }
    wxString slot = slot_idx >= 0 ? accounts_[slot_idx].slot_id : NewVaultSlotId();
    SetLoginError(wxString());
    BeginOperation(OP_CONNECT_MANUAL, &target, true, slot);
    nsu_secure_zero(target.password, sizeof(target.password));
}

void NsuMainFrame::OnOffline(wxCommandEvent &evt) {
    (void)evt;
    if (!campus_env_ok_) return;
    if (HandleBusyUserAction(PMA_OFFLINE) || choosing_) return;
    phone_verify_mode_ = false;
    campus_verification_ = false;
    if (phone_verify_cfg_valid_) {
        nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
        phone_verify_cfg_valid_ = false;
    }
    BeginOperation(OP_DISCONNECT);
}

void NsuMainFrame::MarkRefreshButtonRefreshed() {
    if (!refresh_btn_) return;
    refresh_reset_timer_.Stop();
    refresh_btn_->SetTextColorOverride(wxColour(), false);
    refresh_btn_->SetLabel(Tr("已刷新", "Refreshed"));
    refresh_btn_->Refresh();
    refresh_reset_timer_.StartOnce(1800);
}

void NsuMainFrame::OnRefresh(wxCommandEvent &evt) {
    (void)evt;
    if (manual_env_refresh_) return;
    if (HandleBusyUserAction(PMA_REFRESH) || choosing_) return;
    refresh_reset_timer_.Stop();
    if (refresh_btn_) {
        refresh_btn_->SetTextColorOverride(wxColour(), false);
        refresh_btn_->SetLabel(Tr("刷新", "Refresh"));
        refresh_btn_->Refresh();
    }
    status_query_blocked_ = false;
    if (!campus_env_ok_) {
        /* Off campus: don't run OP_INSPECT against an unreachable 2.2.2.2 JSON API (up to 8s timeout
         * with zero visible feedback). Instead immediately re-check the campus portal environment. */
        manual_env_refresh_ = true;
        manual_inspect_ = false;
        MarkRefreshButtonRefreshed();
        next_links_scan_ = 0;
        if (!links_scanning_) StartLinksScan();
        next_campus_probe_ = 0;
        StartCampusProbe();
        if (!campus_probe_running_) {
            /* No usable network interface available: probe finished immediately without event. */
            manual_env_refresh_ = false;
            UpdateCampusView();
        }
        return;
    }
    manual_inspect_ = true;
    BeginOperation(OP_INSPECT);
}

void NsuMainFrame::OnConfig(wxCommandEvent &evt) {
    (void)evt;
    if (HandleBusyUserAction(PMA_SAVE) || choosing_) return;
    NsuConfig cfg;
    wxString error;
    if (!BuildInlineConfig(&cfg, &error)) {
        SetStatus(error, 1);
        SetLoginError(error);
        return;
    }
    SetLoginError(wxString());
    pending_config_ = cfg;
    int target_idx = -1;
    for (size_t i = 0; i < accounts_.size(); ++i) {
        if (ConfigSameProfile(accounts_[i].cfg, cfg)) {
            target_idx = static_cast<int>(i);
            break;
        }
    }
    if (target_idx < 0 && !editing_new_ && !editing_account_id_.empty()) {
        int ei = VaultIndexBySlot(editing_account_id_);
        if (ei >= 0 && strcmp(accounts_[ei].cfg.account, cfg.account) == 0) target_idx = ei;
    }
    target_slot_id_ = target_idx >= 0 ? accounts_[target_idx].slot_id : NewVaultSlotId();
    BeginOperation(OP_CONFIG_SAVE);
}

void NsuMainFrame::OnAutostartSwitch(wxCommandEvent &evt) {
    (void)evt;
    OnStartupToggle(evt);
    UpdateDynamicControls();
}

uint64_t NsuMainFrame::AutoCheckIntervalMs() const {
    int sec = auto_check_interval_;
    if (sec < 5) sec = 5;
    if (sec > 600) sec = 600;
    return static_cast<uint64_t>(sec) * 1000ULL;
}

void NsuMainFrame::OnStartupShowSwitch(wxCommandEvent &evt) {
    bool silent = (evt.GetInt() != 0);
    show_window_on_startup_ = !silent;
    if (startup_show_switch_) startup_show_switch_->SetValue(silent);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_, launch_auto_login_, theme_mode_);
    SetStatus(silent
                  ? wxString::FromUTF8("已开启静默启动，下次启动将直接进入系统托盘")
                  : wxString::FromUTF8("已关闭静默启动，下次启动时弹出主窗口"), -1);
}

void NsuMainFrame::OnLaunchAutoLoginSwitch(wxCommandEvent &evt) {
    launch_auto_login_ = (evt.GetInt() != 0);
    if (launch_auto_switch_) launch_auto_switch_->SetValue(launch_auto_login_);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_, launch_auto_login_, theme_mode_);
    if (launch_auto_login_) {
        launch_manual_gate_ = false;
        SetStatus(wxString::FromUTF8("已开启自动上线，下次打开软件自动上线"), -1);
    } else {
        SetStatus(wxString::FromUTF8("已关闭自动上线，下次打开软件需手动选择配置登录"), -1);
    }
}

void NsuMainFrame::OnAutoReloginSwitch(wxCommandEvent &evt) {
    auto_relogin_ = (evt.GetInt() != 0);
    if (auto_relogin_switch_) auto_relogin_switch_->SetValue(auto_relogin_);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_, launch_auto_login_, theme_mode_);
    if (auto_relogin_) {
        manual_offline_ = false;
        status_query_blocked_ = false;
        recheck_pending_ = true;
        next_status_check_ = 0;
        SetStatus(wxString::FromUTF8("已开启掉线自动登录，开始检测登录状态"), -1);
        if (campus_env_ok_ && state_loaded_ && configured_ && !busy_ && !choosing_)
            ProcessLinks(visible_links_);
    } else {
        choose_pending_ = false;
        recheck_pending_ = false;
        SetStatus(wxString::FromUTF8("已关闭掉线自动登录，仅保留手动上线"), -1);
    }
}

void NsuMainFrame::OnKickFullSwitch(wxCommandEvent &evt) {
    kick_on_full_ = (evt.GetInt() != 0);
    if (kick_full_switch_) kick_full_switch_->SetValue(kick_on_full_);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_, launch_auto_login_, theme_mode_);
    SetStatus(kick_on_full_
                  ? wxString::FromUTF8("已开启设备满员踢下线：满员上线时会先下线一台在线设备再上线")
                  : wxString::FromUTF8("已关闭设备满员踢下线：上线时不会踢下其他已上线设备"),
              -1);
}

void NsuMainFrame::OnCheckInterval(wxCommandEvent &evt) {
    (void)evt;
    CommitCheckInterval();
}

void NsuMainFrame::CommitCheckInterval() {
    if (!interval_spin_) return;
    wxString txt = interval_spin_->GetValue();
    txt.Trim(true);
    txt.Trim(false);
    long v = 0;
    if (txt.IsEmpty() || !txt.ToLong(&v)) return;
    if (v < 5) v = 5;
    if (v > 600) v = 600;
    interval_dirty_since_ = 0;
    const wxString want_txt = wxString::Format("%ld", v);
    if (interval_spin_->GetValue() != want_txt) interval_spin_->ChangeValue(want_txt);
    if (v == auto_check_interval_) return;
    auto_check_interval_ = static_cast<int>(v);
    next_status_check_ = 0;
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_, launch_auto_login_, theme_mode_);
    SetStatus(wxString::Format("自动检测间隔已设为 %d 秒", static_cast<int>(v)), -1);
}

void NsuMainFrame::OnThemeSegment(wxCommandEvent &evt) {
    theme_mode_ = evt.GetInt();
    if (theme_mode_ < 0 || theme_mode_ > 2) theme_mode_ = 0;
    if (theme_seg_ && theme_seg_->GetSelection() != theme_mode_)
        theme_seg_->SetSelection(theme_mode_);
    SaveUiPrefs(show_window_on_startup_, auto_relogin_, auto_check_interval_, kick_on_full_,
                launch_auto_login_, theme_mode_);
    ApplyTheme();
}

void NsuMainFrame::OnLoginFetchPackages(wxCommandEvent &evt) {
    (void)evt;
    if (HandleBusyUserAction(PMA_LOGIN_PLANS) || choosing_) return;
    NsuConfig cfg;
    wxString error;
    if (!BuildInlineCredentials(&cfg, &error)) {
        SetStatus(error, 1);
        SetLoginError(error);
        return;
    }
    SetLoginError(wxString());
    wxString cur_sel = package_choice_ ? package_choice_->GetStringSelection() : wxString();
    if (!cur_sel.IsEmpty() && cur_sel != PackagePlaceholder())
        fetch_prefer_pkg_ = cur_sel;
    else if (configured_ && current_config_.package[0] &&
             account_edit_->GetValue() == U(current_config_.account))
        fetch_prefer_pkg_ = U(current_config_.package);
    else
        fetch_prefer_pkg_.Clear();
    fetch_account_ = U(cfg.account);
    fetch_allow_switch_ = true;
    if (campus_state_.selected == 1 && campus_state_.name[0] && cfg.account[0]) {
        auto nit = account_names_.find(U(cfg.account));
        if (nit != account_names_.end() && !nit->second.IsEmpty() &&
            nit->second == wxString::FromUTF8(campus_state_.name))
            fetch_allow_switch_ = false; /* online session already belongs to this account */
    }
    pending_config_ = cfg;
    BeginOperation(OP_FETCH_PACKAGES);
    zero_config(&pending_config_);
    nsu_secure_zero(&cfg.password, sizeof(cfg.password));
}

void NsuMainFrame::OnConfigInput(wxCommandEvent &evt) {
    config_dirty_ = true;
    SetLoginError(wxString());
    if (evt.GetId() == ID_INPUT_ACCOUNT && package_choice_) {
        SetPackageChoices(wxArrayString(), wxString());
    }
    evt.Skip();
}

int NsuMainFrame::VaultIndexBySlot(const wxString &slot_id) const {
    for (size_t i = 0; i < accounts_.size(); ++i) {
        if (accounts_[i].slot_id == slot_id) return static_cast<int>(i);
    }
    return -1;
}

wxString NsuMainFrame::NewVaultSlotId() const {
    int max_n = 0;
    for (const auto &e : accounts_) {
        if (e.slot_id.StartsWith("a")) {
            long n = 0;
            if (e.slot_id.Mid(1).ToLong(&n) && n > max_n && n < 100000) max_n = static_cast<int>(n);
        }
    }
    wxString id = wxString::Format("a%d", max_n + 1);
    while (VaultIndexBySlot(id) >= 0) {
        ++max_n;
        id = wxString::Format("a%d", max_n + 1);
    }
    return id;
}

void NsuMainFrame::LoadAccountVault() {
    accounts_.clear();
    active_account_id_.Clear();

    wxString content;
    const wxString idx_path = AccountVaultPath();
    if (wxFile::Exists(idx_path)) {
        wxLogNull no_log;
        wxFile f;
        if (f.Open(idx_path, wxFile::read)) {
            char buf[8192] = {0};
            size_t n = f.Read(buf, sizeof(buf) - 1);
            f.Close();
            content = wxString::FromUTF8(buf, n);
        }
    }

    wxString active_raw;
    wxArrayString order;
    size_t line_pos = 0;
    while (line_pos <= content.size()) {
        size_t nl = content.find('\n', line_pos);
        wxString line = (nl == wxString::npos) ? content.Mid(line_pos)
                                               : content.Mid(line_pos, nl - line_pos);
        line_pos = (nl == wxString::npos) ? content.size() + 1 : nl + 1;
        line.Trim(true).Trim(false);
        if (line.StartsWith("active=")) {
            active_raw = line.Mid(7);
            active_raw.Trim(true).Trim(false);
        } else if (line.StartsWith("name=")) {
            wxString rest = line.Mid(5);
            int tab = rest.Find('\t');
            if (tab != wxNOT_FOUND) {
                wxString acc = rest.Left(tab), nm = rest.Mid(tab + 1);
                acc.Trim(true).Trim(false);
                nm.Trim(true).Trim(false);
                if (!acc.IsEmpty() && !nm.IsEmpty()) account_names_[acc] = nm;
            }
        } else if (line.StartsWith("slot=")) {
            wxString id = line.Mid(5);
            id.Trim(true).Trim(false);
            if (VaultSlotIdValid(id) && order.Index(id) == wxNOT_FOUND) order.Add(id);
        }
    }

    for (const wxString &id : order) {
        NsuConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        std::string fn = SlotConfigFileName(id).utf8_str().data();
        if (nsu_config_load_named(fn.c_str(), &cfg)) {
            AccountEntry e;
            e.slot_id = id;
            e.cfg = cfg;
            accounts_.push_back(e);
        }
        nsu_secure_zero(&cfg, sizeof(cfg));
    }

    if (VaultSlotIdValid(active_raw) && VaultIndexBySlot(active_raw) >= 0) {
        active_account_id_ = active_raw;
    } else if (!accounts_.empty()) {
        active_account_id_ = accounts_[0].slot_id;
    }

    if (accounts_.empty()) {
        NsuConfig legacy;
        memset(&legacy, 0, sizeof(legacy));
        if (nsu_config_load(&legacy)) {
            AccountEntry e;
            e.slot_id = NewVaultSlotId();
            e.cfg = legacy;
            accounts_.push_back(e);
            active_account_id_ = e.slot_id;
            std::string fn = SlotConfigFileName(e.slot_id).utf8_str().data();
            nsu_config_save_named(fn.c_str(), &legacy);
        }
        nsu_secure_zero(&legacy, sizeof(legacy));
    }
    for (auto it = account_names_.begin(); it != account_names_.end();) {
        bool still_used = false;
        for (const auto &e : accounts_) {
            if (it->first == U(e.cfg.account)) { still_used = true; break; }
        }
        if (!still_used) it = account_names_.erase(it);
        else ++it;
    }
    SaveAccountVaultIndex();
}

void NsuMainFrame::SaveAccountVaultIndex() {
    /* Item 12: route through shared core merge-writer (atomic unique temp + rename, merge on-disk slots
     * added by CLI/other GUI instance, never resurrect removed slots whose .native file is gone). */
    std::vector<std::string> slot_store, acc_store, name_store;
    std::vector<const char *> slot_ptrs, name_acc_ptrs, name_val_ptrs;
    for (const auto &e : accounts_) {
        wxCharBuffer sb = e.slot_id.utf8_str();
        slot_store.emplace_back(sb.data() ? sb.data() : "");
    }
    for (const auto &kv : account_names_) {
        wxCharBuffer ab = kv.first.utf8_str();
        wxCharBuffer nb = kv.second.utf8_str();
        acc_store.emplace_back(ab.data() ? ab.data() : "");
        name_store.emplace_back(nb.data() ? nb.data() : "");
    }
    for (const auto &s : slot_store) slot_ptrs.push_back(s.c_str());
    for (size_t i = 0; i < acc_store.size(); ++i) {
        name_acc_ptrs.push_back(acc_store[i].c_str());
        name_val_ptrs.push_back(name_store[i].c_str());
    }
    wxCharBuffer active_buf = active_account_id_.utf8_str();
    (void)nsu_vault_save_index(active_buf.data(),
                               slot_ptrs.empty() ? nullptr : slot_ptrs.data(), static_cast<int>(slot_ptrs.size()),
                               name_acc_ptrs.empty() ? nullptr : name_acc_ptrs.data(),
                               name_val_ptrs.empty() ? nullptr : name_val_ptrs.data(),
                               static_cast<int>(name_acc_ptrs.size()));
    vault_disk_sig_ = VaultDiskSignature();
}

/* Item 11: detect CLI config set / config use edits while GUI stays open, without interrupting
 * an in-progress operation or overwriting unsaved text the user is typing. */
void NsuMainFrame::PollExternalVaultChanges() {
    if (!vault_loaded_ || !state_loaded_ || busy_ || choosing_ || state_scanning_ || destroying_) return;
    const uint64_t now = nsu_tick_ms();
    if (now < next_vault_poll_ms_) return;
    next_vault_poll_ms_ = now + 2000;
    std::string sig = VaultDiskSignature();
    if (sig == vault_disk_sig_) return;
    if (editing_new_ || config_dirty_) return; /* retry once editing finishes */

    const wxString prev_active = active_account_id_;
    const wxString prev_edit = editing_account_id_;
    NsuConfig prev_cfg;
    memset(&prev_cfg, 0, sizeof(prev_cfg));
    int prev_idx = VaultIndexBySlot(prev_edit);
    if (prev_idx >= 0) prev_cfg = accounts_[prev_idx].cfg;

    LoadAccountVault();
    vault_disk_sig_ = VaultDiskSignature();

    int show_idx = VaultIndexBySlot(prev_edit);
    if (active_account_id_ != prev_active) {
        int ai = VaultIndexBySlot(active_account_id_);
        if (ai >= 0) SelectProfileInForm(ai);
        else RebuildAccountChoices(editing_account_id_);
    } else if (show_idx >= 0) {
        bool changed = !ConfigSameProfile(accounts_[show_idx].cfg, prev_cfg) ||
                       strcmp(accounts_[show_idx].cfg.password, prev_cfg.password) != 0;
        if (changed) SelectProfileInForm(show_idx);
        else RebuildAccountChoices(editing_account_id_);
    } else {
        RebuildAccountChoices(editing_account_id_);
    }
    memset(&prev_cfg, 0, sizeof(prev_cfg));
    /* Reload config.native into current_config_ so auto-reconnect uses CLI-selected account. */
    StartStateScan(false);
    UpdateDynamicControls();
}

wxString NsuMainFrame::ProfileLabel(const NsuConfig &cfg) const {
    auto it = account_names_.find(U(cfg.account));
    return ProfileChoiceLabel(cfg, it != account_names_.end() ? it->second : wxString());
}

void NsuMainFrame::RememberAccountName(const wxString &account, const wxString &name) {
    if (account.IsEmpty() || name.IsEmpty()) return;
    auto it = account_names_.find(account);
    if (it != account_names_.end() && it->second == name) return;
    account_names_[account] = name;
    SaveAccountVaultIndex();
    RebuildAccountChoices(editing_account_id_);
}

void NsuMainFrame::RebuildAccountChoices(const wxString &select_slot_id) {
    if (!account_choice_) return;
    wxArrayString items;
    int sel = -1;
    for (const auto &e : accounts_) {
        items.Add(ProfileLabel(e.cfg));
        if (e.slot_id == select_slot_id) sel = static_cast<int>(items.GetCount()) - 1;
    }
    items.Add(Tr("新增配置", "Add Profile"));
    if (editing_new_) {
        sel = static_cast<int>(items.GetCount()) - 1;
    }
    account_choice_->Clear();
    account_choice_->Append(items);
    account_choice_->SetSelection(sel < 0 ? 0 : sel);
}

void NsuMainFrame::FillFieldsFromConfig(const NsuConfig &cfg) {
    SetLoginError(wxString());
    account_edit_->ChangeValue(U(cfg.account));
    password_edit_->ChangeValue(wxEmptyString);
    password_edit_->SetHint(Tr("密码", "Password"));
    if (cfg.package[0]) {
        wxArrayString arr;
        arr.Add(U(cfg.package));
        SetPackageChoices(arr, U(cfg.package));
    } else {
        SetPackageChoices(wxArrayString(), wxString());
    }
}

void NsuMainFrame::ActivateAccount(int idx, bool connect_now) {
    if (idx < 0 || idx >= static_cast<int>(accounts_.size())) return;
    launch_manual_gate_ = false;
    AccountEntry entry = accounts_[idx];
    if (!nsu_config_save(&entry.cfg)) {
        RebuildAccountChoices(active_account_id_);
        SetStatus(wxString::FromUTF8("切换账号失败：无法写入当前账号配置"), 1);
        nsu_secure_zero(&entry.cfg, sizeof(entry.cfg));
        return;
    }
    active_account_id_ = entry.slot_id;
    editing_account_id_ = entry.slot_id;
    editing_new_ = false;
    current_config_ = entry.cfg;
    configured_ = true;
    config_dirty_ = false;
    initial_config_filled_ = true;
    force_config_fill_ = false;
    SaveAccountVaultIndex();

    nsu_reset_session();
    manual_offline_ = false;
    status_query_blocked_ = false;
    campus_verification_ = false;
    phone_verify_mode_ = false;
    if (phone_verify_cfg_valid_) {
        nsu_secure_zero(&phone_verify_cfg_, sizeof(phone_verify_cfg_));
        phone_verify_cfg_valid_ = false;
    }
    campus_state_.selected = campus_state_.other = -1;
    next_status_check_ = 0;
    recheck_pending_ = false;

    RebuildAccountChoices(entry.slot_id);
    FillFieldsFromConfig(entry.cfg);
    RefreshState(false);

    if (connect_now) {
        SetStatus(wxString::FromUTF8("已切换到 ") + ProfileLabel(entry.cfg), -1);
        if (campus_env_ok_ && !busy_ && !choosing_ && state_loaded_) {
            BeginOperation(OP_SWITCH_ACCOUNT, &entry.cfg, true);
        }
    }
    nsu_secure_zero(&entry.cfg, sizeof(entry.cfg));
}

void NsuMainFrame::SelectProfileInForm(int idx) {
    if (idx < 0 || idx >= static_cast<int>(accounts_.size())) return;
    AccountEntry entry = accounts_[idx];
    editing_account_id_ = entry.slot_id;
    editing_new_ = false;
    config_dirty_ = false;
    /* Item 11: dropdown selection only fills the form. It never switches network, rewrites config.native
     * active=, calls nsu_reset_session or disconnects the current online session. Only clicking 上线 applies it. */
    RebuildAccountChoices(entry.slot_id);
    FillFieldsFromConfig(entry.cfg);
    nsu_secure_zero(&entry.cfg, sizeof(entry.cfg));
    SetLoginError(wxString());
    UpdateDynamicControls();
}

void NsuMainFrame::OnAccountChoice(wxCommandEvent &evt) {
    int sel = evt.GetSelection();
    if (sel < 0 && account_choice_) sel = account_choice_->GetSelection();
    if (!state_loaded_) {
        RebuildAccountChoices(editing_account_id_);
        return;
    }
    if (busy_) {
        if (last_mode_ == OP_INSPECT && !choosing_ &&
            sel >= 0 && sel < static_cast<int>(accounts_.size())) {
            HandleBusyUserAction(PMA_CHOICE, sel);
        }
        RebuildAccountChoices(editing_account_id_);
        return;
    }
    if (sel == static_cast<int>(accounts_.size())) {
        if (editing_new_) return;
        wxCommandEvent dummy(wxEVT_BUTTON, ID_BTN_NEW_ACCOUNT);
        OnNewAccount(dummy);
        return;
    }
    if (sel >= 0 && sel < static_cast<int>(accounts_.size())) {
        SelectProfileInForm(sel);
    }
}

void NsuMainFrame::OnNewAccount(wxCommandEvent &evt) {
    SetLoginError(wxString());
    (void)evt;
    if (busy_ || !state_loaded_) return;
    editing_new_ = true;
    editing_account_id_.Clear();
    config_dirty_ = true;
    RebuildAccountChoices("");
    const wxString cur_acct = account_edit_->GetValue();
    password_edit_->ChangeValue(wxEmptyString);
    bool has_saved_pwd = false;
    if (!cur_acct.empty()) {
        wxCharBuffer acc_u = cur_acct.utf8_str();
        for (const auto &e : accounts_) {
            if (strcmp(e.cfg.account, acc_u.data()) == 0 && e.cfg.password[0]) {
                has_saved_pwd = true;
                break;
            }
        }
    }
    password_edit_->SetHint(Tr("密码", "Password"));
    SetPackageChoices(wxArrayString(), wxString());
    UpdateDynamicControls();
    if (root_panel_) root_panel_->Layout();
    password_edit_->SetFocus();
    SetStatus(wxString::FromUTF8("正在新增配置：点击「登录」获取套餐，选择套餐后保存"), -1);
}

void NsuMainFrame::OnDeleteAccount(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || accounts_.empty()) return;
    int idx = -1;
    if (!editing_account_id_.empty()) idx = VaultIndexBySlot(editing_account_id_);
    if (idx < 0) {
        int sel = account_choice_ ? account_choice_->GetSelection() : 0;
        if (sel >= 0 && sel < static_cast<int>(accounts_.size())) idx = sel;
    }
    if (idx < 0) return;

    const wxString del_label = ProfileLabel(accounts_[idx].cfg);
    wxMessageDialog dlg(this, wxString::FromUTF8("确定从已存账号列表中删除 ") + del_label +
                                   wxString::FromUTF8(" 吗？"),
                        wxString::FromUTF8("删除已存账号"), wxYES_NO | wxICON_QUESTION);
    dlg.SetYesNoLabels(wxString::FromUTF8("删除"), wxString::FromUTF8("取消"));
    if (dlg.ShowModal() != wxID_YES) return;

    const wxString deleted_slot = accounts_[idx].slot_id;
    const bool deleted_active = (!active_account_id_.empty() && deleted_slot == active_account_id_);
    std::string fn = SlotConfigFileName(deleted_slot).utf8_str().data();
    nsu_config_remove_named(fn.c_str());
    accounts_.erase(accounts_.begin() + idx);

    if (!deleted_active && !active_account_id_.empty()) {
        SaveAccountVaultIndex();
        RebuildAccountChoices(active_account_id_);
        editing_account_id_ = active_account_id_;
        editing_new_ = false;
        FillFieldsFromConfig(current_config_);
        UpdateDynamicControls();
        SetStatus(wxString::FromUTF8("已删除所选账号"), 0);
        return;
    }

    if (accounts_.empty()) {
        nsu_config_remove();
        configured_ = false;
        zero_config(&current_config_);
        active_account_id_.Clear();
        editing_account_id_.Clear();
        target_slot_id_.Clear();
        editing_new_ = false;
        manual_offline_ = true;
        recheck_pending_ = false;
        SaveAccountVaultIndex();
        RebuildAccountChoices("");
        account_edit_->ChangeValue(wxEmptyString);
        password_edit_->ChangeValue(wxEmptyString);
        password_edit_->SetHint(Tr("密码", "Password"));
        SetPackageChoices(wxArrayString(), wxString());
        RefreshState(false);
        SetStatus(wxString::FromUTF8("已删除所选账号，当前没有已存账号"), -1);
        next_status_check_ = 0;
        status_query_blocked_ = false;
        BeginOperation(OP_INSPECT);
    } else {
        /* Deleted the active profile and others remain: switch saved active config without touching network. */
        int next_idx = std::min(idx, static_cast<int>(accounts_.size()) - 1);
        ActivateAccount(next_idx, false);
        SetStatus(wxString::FromUTF8("已删除所选账号，已切换到剩余账号"), 0);
    }
}

void NsuMainFrame::OnStartupToggle(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) {
        UpdateDynamicControls();
        return;
    }
    RefreshState(false);
    if (installed_ < 0) {
        SetStatus(wxString::FromUTF8("无法确认自启状态，请检查系统自启设置后重试"), 1);
        UpdateDynamicControls();
        return;
    }
    if (installed_ == 0) {
        if (!configured_) {
            SetStatus(wxString::FromUTF8("请先打开主程序配置账号"), 1);
            UpdateDynamicControls();
            return;
        }
        BeginOperation(OP_AUTOSTART_INSTALL);
        return;
    }
    /* Item 5: turning off Launch at Startup is a pure switch — never show a modal and never delete configs. */
    BeginOperation(OP_UNINSTALL_KEEP);
}

void NsuMainFrame::OnAbout(wxCommandEvent &evt) {
    (void)evt;
    if (busy_ || choosing_) return;
    SwitchToPage(2);
    if (about_panel_) about_panel_->StartPageCheck();
}

void NsuMainFrame::OnAboutBack(wxCommandEvent &evt) {
    (void)evt;
    SwitchToPage(0);
}

void NsuMainFrame::SetWindowIcons() {
#ifdef _WIN32
    wxIconBundle bundle;
    wxIcon big_icon, small_icon;
    HMODULE mod = GetModuleHandleW(nullptr);
    HICON h_big = mod ? (HICON)::LoadImageW(mod, MAKEINTRESOURCEW(1), IMAGE_ICON, 32, 32, LR_DEFAULTCOLOR) : nullptr;
    HICON h_small = mod ? (HICON)::LoadImageW(mod, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR) : nullptr;
    if (h_big && big_icon.CreateFromHICON(h_big)) bundle.AddIcon(big_icon);
    if (h_small && small_icon.CreateFromHICON(h_small)) bundle.AddIcon(small_icon);
    if (!bundle.IsEmpty()) SetIcons(bundle);
#else
    SetIcon(wxIcon(nsu_logo_xpm));
#endif
}

void NsuMainFrame::OnPortal(wxCommandEvent &evt) {
    (void)evt;
    OpenPortalDirect(this);
}

void NsuMainFrame::OnClose(wxCloseEvent &evt) {
    CommitCheckInterval();
    CommitWindowPosition();
    if (resident_ && tray_ok_ && evt.CanVeto()) {
        /* Closing to tray never kills an ongoing connection. */
        evt.Veto();
        Hide();
        return;
    }
    if (choosing_) {
        if (evt.CanVeto()) evt.Veto();
        return;
    }
    if (busy_) {
        nsu_cancel_connect();
        nsu_cancel_inspect();
    }
    destroying_ = true;
    monitor_timer_.Stop();
    refresh_reset_timer_.Stop();
    campus_notice_timer_.Stop();
    settings_notice_timer_.Stop();
    instance_timer_.Stop();
    evt.Skip();
}

void NsuMainFrame::OnSize(wxSizeEvent &evt) {
    evt.Skip();
}

void NsuMainFrame::OnRefreshResetTimer(wxTimerEvent &evt) {
    (void)evt;
    if (!refresh_btn_) return;
    refresh_reset_timer_.Stop();
    refresh_btn_->SetTextColorOverride(wxColour(), false);
    refresh_btn_->SetLabel(Tr("刷新", "Refresh"));
    refresh_btn_->Refresh();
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
        if (state_loaded_ && configured_ && !busy_ && !choosing_) ProcessLinks(visible_links_);
    }
}

void NsuMainFrame::InitTray() {
    tray_tip_ = wxString::FromUTF8("NSU-NetLogin");
#ifdef __linux__
    linux_tray_ = new NsuLinuxTray();
    if (linux_tray_->Create(this)) {
        tray_ok_ = true;
        linux_tray_->SetTip(tray_tip_);
        return;
    }
    delete linux_tray_;
    linux_tray_ = nullptr;
#endif
    tray_ = new NsuTrayIcon();
    tray_ok_ = tray_->SetIcon(wxIcon(nsu_app_xpm), tray_tip_);
    tray_->Bind(wxEVT_MENU, &NsuMainFrame::OnTrayOpen, this, NSU_TRAY_OPEN);
    tray_->Bind(wxEVT_MENU, &NsuMainFrame::OnTrayExit, this, NSU_TRAY_EXIT);
    tray_->Bind(wxEVT_TASKBAR_LEFT_DCLICK, &NsuMainFrame::OnTrayLeftDclick, this);
}

void NsuMainFrame::RemoveTray() {
#ifdef __linux__
    if (linux_tray_) {
        delete linux_tray_;
        linux_tray_ = nullptr;
    }
#endif
    if (tray_) {
        tray_->RemoveIcon();
        delete tray_;
        tray_ = nullptr;
    }
    tray_ok_ = false;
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
    CommitWindowPosition();
    if (choosing_) return;
    if (destroying_) return;
    if (busy_) {
        nsu_cancel_connect();
        nsu_cancel_inspect();
    }
    resident_ = false;
    RemoveTray();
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
    if (state_loaded_ && configured_ && !busy_ && !choosing_ && !destroying_)
        ProcessLinks(visible_links_);
}
#endif

void NsuMainFrame::DisableResidentForTest() {
    resident_ = false;
    RemoveTray();
}
