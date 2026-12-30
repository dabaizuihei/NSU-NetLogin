#pragma once
#include <wx/wx.h>
#include <wx/simplebook.h>
#include <wx/taskbar.h>
#include <wx/timer.h>
#include <wx/power.h>
#include <atomic>
#include <memory>
#include <map>
#include <thread>
#include <vector>
#include "nsu.h"
#include "widgets.h"

class NsuTrayIcon;
class AboutPanel;
class wxSpinCtrl;

enum { NSU_TRAY_OPEN = wxID_HIGHEST + 150, NSU_TRAY_EXIT };

class NsuOpEvent;
class NsuProgressEvent;
class NsuStateEvent;
class NsuLinksEvent;

wxDECLARE_EVENT(EVT_NSU_OP_DONE, NsuOpEvent);
wxDECLARE_EVENT(EVT_NSU_PROGRESS, NsuProgressEvent);
wxDECLARE_EVENT(EVT_NSU_STATE_LOADED, NsuStateEvent);
wxDECLARE_EVENT(EVT_NSU_LINKS, NsuLinksEvent);
wxDECLARE_EVENT(EVT_NSU_CAMPUS_ENV, wxCommandEvent);

struct NsuOpResult {
    int mode = 0;
    int result = NSU_RESULT_FAILED;
    wxString message;
    wxString message_en;
    wxArrayString packages;
    NsuSessionState state{-1, -1, {0}, {0}, {0}, 0};
    bool has_state = false;
};

struct NsuStateResult {
    bool configured = false;
    int installed = -1;
    NsuConfig config{};
};

struct NsuLinksResult {
    bool ok = false;
    NsuLinks links{};
};

class NsuOpEvent : public wxEvent {
public:
    explicit NsuOpEvent(const NsuOpResult &r) : wxEvent(0, EVT_NSU_OP_DONE), result(r) {}
    wxEvent *Clone() const override { return new NsuOpEvent(*this); }
    NsuOpResult result;
};

class NsuProgressEvent : public wxEvent {
public:
    explicit NsuProgressEvent(int s) : wxEvent(0, EVT_NSU_PROGRESS), stage(s) {}
    wxEvent *Clone() const override { return new NsuProgressEvent(*this); }
    int stage;
};

class NsuStateEvent : public wxEvent {
public:
    explicit NsuStateEvent(const NsuStateResult &r) : wxEvent(0, EVT_NSU_STATE_LOADED), result(r) {}
    wxEvent *Clone() const override { return new NsuStateEvent(*this); }
    NsuStateResult result;
};

class NsuLinksEvent : public wxEvent {
public:
    NsuLinksEvent(bool o, const NsuLinks &l) : wxEvent(0, EVT_NSU_LINKS), ok(o), links(l) {}
    wxEvent *Clone() const override { return new NsuLinksEvent(*this); }
    bool ok;
    NsuLinks links;
};

class NsuMainFrame : public wxFrame {
public:
    NsuMainFrame(bool startup_mode, bool check_only);
    ~NsuMainFrame() override;

    void HandleInstanceMessage(const wxString &message);
    void DisableResidentForTest();

private:
    enum {
        ID_BTN_ONLINE,
        ID_BTN_OFFLINE,
        ID_BTN_REFRESH,
        ID_BTN_CONFIG,
        ID_BTN_STARTUP,
        ID_BTN_ABOUT,
        ID_BTN_SETTINGS,
        ID_BTN_SETTINGS_BACK,
        ID_BTN_PORTAL,
        ID_SWITCH_AUTOSTART,
        ID_SWITCH_STARTUP_SHOW,
        ID_SWITCH_LAUNCH_AUTO,
        ID_SWITCH_AUTO_RELGIN,
        ID_SWITCH_KICK_FULL,
        ID_SPIN_CHECK_INTERVAL,
        ID_CHOICE_ACCOUNT,
        ID_BTN_NEW_ACCOUNT,
        ID_BTN_DEL_ACCOUNT,
        ID_CHOICE_PACKAGE,
        ID_SEG_THEME,
        ID_SEG_LANG,
        ID_INPUT_ACCOUNT,
        ID_INPUT_PASSWORD,
        ID_BTN_LOGIN_PKG,
        ID_TRAY_OPEN,
        ID_TRAY_EXIT,
        ID_TIMER_MONITOR,
        ID_TIMER_INSTANCE,
        ID_TIMER_REFRESH_RESET,
        ID_TIMER_CAMPUS_NOTICE,
        ID_TIMER_SETTINGS_NOTICE
    };

    enum OpMode {
        OP_CONFIG_SAVE = 102,
        OP_CONNECT = 101,
        OP_CHECK_ONLY = 104,
        OP_CONNECT_MANUAL = 106,
        OP_DISCONNECT = 105,
        OP_INSPECT = 107,
        OP_AUTOSTART_INSTALL = 103,
        OP_UNINSTALL_KEEP = 201,
        OP_FETCH_PACKAGES = 203,
        OP_SWITCH_ACCOUNT = 204,
        OP_PHONE_RETRY = 205
    };

    struct PendingOp {
        int mode = 0;
        NsuConfig config{};
        wxString slot_id;
        NsuAdapter selected{};
        NsuAdapter other{};
        bool progress = false;
        bool kick_on_full = false;
        bool make_active = true;
        bool has_explicit_config = false;
        bool force_relogin = false;
        bool allow_session_switch = true;
    };

    void BuildUi();
    void BindEvents();
    void ApplyTheme();
    void CenterInWorkArea();
    void ApplyLabelColors(wxWindow *container, const UiPalette &pal);
    void FillConfigFields(bool force);
    bool BuildInlineConfig(NsuConfig *out, wxString *error);
    bool BuildInlineCredentials(NsuConfig *out, wxString *error);
    void UpdateNetworkView(const NsuLinks &links);
    void UpdateDynamicControls();
    void MarkRefreshButtonRefreshed();
    void UpdateCampusView();
    void RefreshState(bool explain);
    void SetStatus(const wxString &text, int tone);
    bool HandleBusyUserAction(int defer_action, int choice_idx = -1);
    wxString FitCampusLabel(const wxString &s);
    void UpdatePhoneVerifyHint(const wxString &message);
    void SetLoginError(const wxString &msg, bool success_tone = false, const wxString &msg_en = wxString());
    void ApplyLoginErrorLabel();
    void PositionLoginError();

    void StartLinksScan();
    void StartCampusProbe();
    void OnCampusEnv(wxCommandEvent &evt);
    void StartStateScan(bool explain);
    void BeginOperation(int mode, const NsuConfig *explicit_cfg = nullptr, bool force_relogin = false,
                        const wxString &save_slot_id = wxString());
    void LaunchOperation(PendingOp op);

    void OnMonitorTimer(wxTimerEvent &evt);
    void OnLinksLoaded(NsuLinksEvent &evt);
    void OnStateLoaded(NsuStateEvent &evt);
    void OnOperationDone(NsuOpEvent &evt);
    void OnProgress(NsuProgressEvent &evt);

    void OnOnline(wxCommandEvent &evt);
    void OnOffline(wxCommandEvent &evt);
    void OnRefresh(wxCommandEvent &evt);
    void OnConfig(wxCommandEvent &evt);
    void OnStartupToggle(wxCommandEvent &evt);
    void OnAutostartSwitch(wxCommandEvent &evt);
    void OnStartupShowSwitch(wxCommandEvent &evt);
    void OnLaunchAutoLoginSwitch(wxCommandEvent &evt);
    void OnAutoReloginSwitch(wxCommandEvent &evt);
    void OnKickFullSwitch(wxCommandEvent &evt);
    void OnCheckInterval(wxCommandEvent &evt);
    void CommitCheckInterval();
    uint64_t AutoCheckIntervalMs() const;
    struct AccountEntry {
        wxString slot_id;
        NsuConfig cfg;
    };
    void LoadAccountVault();
    void PollExternalVaultChanges();
    void SaveAccountVaultIndex();
    wxString NewVaultSlotId() const;
    int VaultIndexBySlot(const wxString &slot_id) const;
    void RebuildAccountChoices(const wxString &select_slot_id);
    wxString ProfileLabel(const NsuConfig &cfg) const;
    void RememberAccountName(const wxString &account, const wxString &name);
    void FillFieldsFromConfig(const NsuConfig &cfg);
    void SetPackageChoices(const wxArrayString &items, const wxString &prefer_pkg);
    void ActivateAccount(int idx, bool connect_now);
    void SelectProfileInForm(int idx);
    void OnAccountChoice(wxCommandEvent &evt);
    void OnNewAccount(wxCommandEvent &evt);
    void OnDeleteAccount(wxCommandEvent &evt);
    void OnThemeSegment(wxCommandEvent &evt);
    void OnLoginFetchPackages(wxCommandEvent &evt);
    void OnConfigInput(wxCommandEvent &evt);
    void OnAbout(wxCommandEvent &evt);
    void OnAboutBack(wxCommandEvent &evt);
    void OnSettingsPage(wxCommandEvent &evt);
    void OnBackMainPage(wxCommandEvent &evt);
    void SwitchSettingsPage(bool show_settings);
    void SwitchToPage(int page_idx);
    void SetWindowIcons();
    void ApplyLanguage();
    void ApplyTooltips();
    void OnLanguageSegment(wxCommandEvent &evt);
    void OnPortal(wxCommandEvent &evt);
    void OnClose(wxCloseEvent &evt);
    void OnSize(wxSizeEvent &evt);
    void OnMove(wxMoveEvent &evt);
    void RestoreSavedWindowPosition();
    void CommitWindowPosition();
    void OnInstanceTimer(wxTimerEvent &evt);
    void OnRefreshResetTimer(wxTimerEvent &evt);
    void OnCampusNoticeTimer(wxTimerEvent &evt);
    void OnSettingsNoticeTimer(wxTimerEvent &evt);
    void ShowCampusNotice(const wxString &text, const wxColour &colour, int duration_ms = 5000);
    void ClearCampusNotice();
    void ShowSettingsNotice(const wxString &text, int tone, int duration_ms = 6000);
    void RenderSettingsSubtitle();
    void OnTrayOpen(wxCommandEvent &evt);
    void OnTrayExit(wxCommandEvent &evt);
    void OnTrayLeftDclick(wxTaskBarIconEvent &evt);
#ifdef wxHAS_POWER_EVENTS
    void OnPowerResume(wxPowerEvent &evt);
#endif
    void OnExit(wxCommandEvent &evt);
    void ProcessLinks(const NsuLinks &links);

    static void ProgressCallback(int stage);

    /* widgets */
    wxPanel *root_panel_ = nullptr;
    wxSimplebook *book_ = nullptr;
    wxPanel *main_page_ = nullptr;
    wxPanel *settings_page_ = nullptr;
    AboutPanel *about_panel_ = nullptr;
    CardPanel *hero_card_ = nullptr;
    CardPanel *config_card_ = nullptr;
    CardPanel *general_card_ = nullptr;
    UiLabel *campus_label_ = nullptr;
    UiLabel *account_label_ = nullptr;
    UiLabel *password_hint_label_ = nullptr;
    ModernButton *online_btn_ = nullptr;
    ModernButton *offline_btn_ = nullptr;
    ModernButton *refresh_btn_ = nullptr;
    ModernButton *portal_btn_ = nullptr;
    ModernButton *config_btn_ = nullptr;
    ModernButton *about_btn_ = nullptr;
    ModernButton *settings_btn_ = nullptr;
    ModernButton *back_settings_btn_ = nullptr;
    SwitchCtrl *autostart_switch_ = nullptr;
    SwitchCtrl *startup_show_switch_ = nullptr;
    SwitchCtrl *launch_auto_switch_ = nullptr;
    SwitchCtrl *auto_relogin_switch_ = nullptr;
    SwitchCtrl *kick_full_switch_ = nullptr;
    InputBox *interval_spin_ = nullptr;
    DropdownCtrl *account_choice_ = nullptr;
    ModernButton *del_account_btn_ = nullptr;
    UiLabel *login_err_label_ = nullptr;
    bool login_err_success_tone_ = false;
    wxString login_err_msg_zh_;
    wxString login_err_msg_en_;
    DropdownCtrl *package_choice_ = nullptr;
    ModernButton *login_pkg_btn_ = nullptr;
    SegmentedCtrl *theme_seg_ = nullptr;
    SegmentedCtrl *lang_seg_ = nullptr;
    InputBox *account_edit_ = nullptr;
    InputBox *password_edit_ = nullptr;

    std::vector<UiLabel *> text_labels_;
    std::vector<UiLabel *> muted_labels_;
    std::vector<UiLabel *> window_labels_;
    std::vector<CardPanel *> cards_;
    std::vector<wxPanel *> colorable_panels_;

    UiPalette pal_{};
    int theme_mode_ = 0; /* 0 = follow system, 1 = light, 2 = dark */
    int lang_mode_ = 0; /* 0 = follow system, 1 = Chinese, 2 = English */
    bool show_window_on_startup_ = true; /* 1 = popup main window at startup, 0 = silent to tray */
    bool auto_relogin_ = true; /* 1 = auto check login state and relogin when offline */
    bool launch_auto_login_ = false; /* 1 = auto login when app opens; 0 = wait for manual config choice (default off) */
    bool launch_manual_gate_ = false; /* runtime gate: block auto-connect until manual choice */
    bool kick_on_full_ = false; /* 1 = kick one online device when max devices reached, then go online */
    int auto_check_interval_ = 30; /* seconds between automatic login-state checks (5..600) */
    bool interval_focused_ = false;
    uint64_t interval_dirty_since_ = 0;
    uint64_t pos_dirty_since_ = 0;
    uint64_t next_links_scan_ = 0;
    std::vector<AccountEntry> accounts_;
    std::map<wxString, wxString> account_names_;
    wxString fetch_account_;
    wxString active_account_id_;
    wxString editing_account_id_;
    wxString target_slot_id_;
    wxString connecting_account_;
    bool save_make_active_ = true;
    wxString fetch_prefer_pkg_;
    bool fetch_allow_switch_ = true;
    bool editing_new_ = false;
    bool vault_loaded_ = false;
    std::string vault_disk_sig_;
    uint64_t next_vault_poll_ms_ = 0;
    bool is_dark_ = false;
    bool initial_config_filled_ = false;
    bool force_config_fill_ = false;
    bool config_dirty_ = false;

    wxString last_logged_status_;
    enum PendingManualAction {
        PMA_NONE = 0, PMA_ONLINE, PMA_OFFLINE, PMA_REFRESH, PMA_SAVE, PMA_LOGIN_PLANS, PMA_CHOICE
    };
    int pending_manual_action_ = PMA_NONE;
    int pending_manual_choice_ = -1;
    bool manual_save_pending_ = false;
    NsuConfig manual_save_cfg_{};
    wxString manual_save_slot_;
    wxString phone_verify_hint_;
    bool status_is_waiting_ = false;

    NsuTrayIcon *tray_ = nullptr;
    struct NsuLinuxTray *linux_tray_ = nullptr;
    bool tray_ok_ = false;
    wxString tray_tip_;
    void InitTray();
    void RemoveTray();


    /* state */
    bool startup_mode_ = false;
    bool check_only_ = false;
    bool resident_ = false;
    bool state_loaded_ = false;
    bool state_explain_ = false;
    bool configured_ = false;
    bool choosing_ = false;
    bool busy_ = false;
    bool destroying_ = false;
    bool shown_once_ = false;
    int installed_ = -1;
    NsuConfig current_config_{};
    NsuConfig pending_config_{};

    NsuLinks visible_links_{};
    wxString active_net_key_;
    bool active_net_key_set_ = false;
    void HandleActiveNetworkChanged();
    NsuLinks observed_links_{};
    NsuAdapter selected_adapter_{};
    NsuAdapter operation_adapter_{};
    NsuAdapter previous_wifi_{};
    NsuAdapter remembered_wifi_{};
    NsuAdapter remembered_wired_{};
    NsuSessionState operation_status_{-1, -1, {0}, {0}, {0}, 0};
    NsuSessionState campus_state_{-1, -1, {0}, {0}, {0}, 0};
    int operation_wifi_ = 0;
    int last_mode_ = 0;
    int last_result_ = 1;
    int ui_choice_ = 0; /* 0 none, 1 wired, 2 wifi */
    bool prefer_wifi_ = false;
    bool manual_offline_ = false;
    bool selection_pending_ = false;
    bool choose_pending_ = false;
    bool recheck_pending_ = false;
    bool campus_verification_ = false;
    bool phone_verify_mode_ = false;
    NsuConfig phone_verify_cfg_{};
    bool phone_verify_cfg_valid_ = false;
    uint64_t next_phone_retry_at_ = 0;
    uint64_t phone_verify_deadline_ = 0;
    bool status_query_blocked_ = false;
    bool manual_inspect_ = false;
    bool manual_env_refresh_ = false;
    bool reonline_chain_ = false;
    uint64_t next_status_check_ = 0;
    uint64_t auto_connect_hold_until_ = 0;

    /* background work */
    std::thread worker_;
    std::thread links_thread_;
    std::thread campus_probe_thread_;
    bool campus_probe_running_ = false;
    bool campus_env_ok_ = false;
    uint64_t next_campus_probe_ = 0;
    std::thread state_thread_;
    bool links_scanning_ = false;
    bool state_scanning_ = false;

    wxTimer monitor_timer_;
    wxTimer refresh_reset_timer_;
    wxTimer campus_notice_timer_;
    wxTimer settings_notice_timer_;
    bool campus_notice_active_ = false;
    wxString campus_notice_text_;
    wxColour campus_notice_colour_;
    UiLabel *settings_subtitle_label_ = nullptr;
    wxString settings_notice_text_;
    int settings_notice_tone_ = -1;
    wxTimer instance_timer_;
};
