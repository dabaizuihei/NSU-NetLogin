#pragma once
#include <wx/wx.h>
#include <wx/taskbar.h>
#include <wx/timer.h>
#include <wx/power.h>
#include <atomic>
#include <memory>
#include <thread>
#include <vector>
#include "nsu.h"
#include "widgets.h"

class ToastWindow;
class NsuTrayIcon;

enum { NSU_TRAY_OPEN = wxID_HIGHEST + 150, NSU_TRAY_EXIT };

class NsuOpEvent;
class NsuProgressEvent;
class NsuStateEvent;
class NsuLinksEvent;

wxDECLARE_EVENT(EVT_NSU_OP_DONE, NsuOpEvent);
wxDECLARE_EVENT(EVT_NSU_PROGRESS, NsuProgressEvent);
wxDECLARE_EVENT(EVT_NSU_STATE_LOADED, NsuStateEvent);
wxDECLARE_EVENT(EVT_NSU_LINKS, NsuLinksEvent);

struct NsuOpResult {
    int mode = 0;
    int result = NSU_RESULT_FAILED;
    wxString message;
    NsuSessionState state{-1, -1};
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
        ID_RADIO_WIRED = wxID_HIGHEST + 1,
        ID_RADIO_WIFI,
        ID_BTN_ONLINE,
        ID_BTN_OFFLINE,
        ID_BTN_REFRESH,
        ID_BTN_CONFIG,
        ID_BTN_STARTUP,
        ID_BTN_ABOUT,
        ID_BTN_PORTAL,
        ID_SWITCH_AUTOSTART,
        ID_SEG_PROVIDER,
        ID_SEG_THEME,
        ID_INPUT_ACCOUNT,
        ID_INPUT_PASSWORD,
        ID_INPUT_PACKAGE,
        ID_TRAY_OPEN,
        ID_TRAY_EXIT,
        ID_TIMER_MONITOR,
        ID_TIMER_INSTANCE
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
        OP_UNINSTALL_REMOVE = 202
    };

    struct PendingOp {
        int mode = 0;
        NsuConfig config{};
        NsuAdapter selected{};
        NsuAdapter other{};
        bool progress = false;
    };

    void BuildUi();
    void BindEvents();
    void ApplyTheme();
    void CenterInWorkArea();
    void ApplyLabelColors(wxWindow *container, const UiPalette &pal);
    void FillConfigFields(bool force);
    bool BuildInlineConfig(NsuConfig *out, wxString *error);
    void UpdateNetworkView(const NsuLinks &links);
    void UpdateDynamicControls();
    void UpdateCampusView();
    void RefreshState(bool explain);
    void SetStatus(const wxString &text, int tone);
    void ShowToast(int kind, const wxString &text);
    void ShowStartupWaitingToast();

    void StartLinksScan();
    void StartStateScan(bool explain);
    void BeginOperation(int mode);
    void LaunchOperation(PendingOp op);

    void OnMonitorTimer(wxTimerEvent &evt);
    void OnLinksLoaded(NsuLinksEvent &evt);
    void OnStateLoaded(NsuStateEvent &evt);
    void OnOperationDone(NsuOpEvent &evt);
    void OnProgress(NsuProgressEvent &evt);

    void OnWiredSelected(wxCommandEvent &evt);
    void OnWifiSelected(wxCommandEvent &evt);
    void OnOnline(wxCommandEvent &evt);
    void OnOffline(wxCommandEvent &evt);
    void OnRefresh(wxCommandEvent &evt);
    void OnConfig(wxCommandEvent &evt);
    void OnStartupToggle(wxCommandEvent &evt);
    void OnAutostartSwitch(wxCommandEvent &evt);
    void OnThemeSegment(wxCommandEvent &evt);
    void OnProviderSegment(wxCommandEvent &evt);
    void OnConfigInput(wxCommandEvent &evt);
    void OnAbout(wxCommandEvent &evt);
    void OnPortal(wxCommandEvent &evt);
    void OnClose(wxCloseEvent &evt);
    void OnSize(wxSizeEvent &evt);
    void OnInstanceTimer(wxTimerEvent &evt);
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
    CardPanel *hero_card_ = nullptr;
    CardPanel *adapter_card_ = nullptr;
    CardPanel *config_card_ = nullptr;
    CardPanel *general_card_ = nullptr;
    UiLabel *campus_label_ = nullptr;
    UiLabel *account_label_ = nullptr;
    UiLabel *status_label_ = nullptr;
    UiLabel *password_hint_label_ = nullptr;
    UiLabel *footer_label_ = nullptr;
    AdapterCard *wired_card_ = nullptr;
    AdapterCard *wifi_card_ = nullptr;
    ModernButton *online_btn_ = nullptr;
    ModernButton *offline_btn_ = nullptr;
    ModernButton *refresh_btn_ = nullptr;
    ModernButton *portal_btn_ = nullptr;
    ModernButton *config_btn_ = nullptr;
    ModernButton *about_btn_ = nullptr;
    SwitchCtrl *autostart_switch_ = nullptr;
    SegmentedCtrl *provider_seg_ = nullptr;
    SegmentedCtrl *theme_seg_ = nullptr;
    InputBox *account_edit_ = nullptr;
    InputBox *password_edit_ = nullptr;
    InputBox *package_edit_ = nullptr;

    std::vector<UiLabel *> text_labels_;
    std::vector<UiLabel *> muted_labels_;
    std::vector<UiLabel *> window_labels_;
    std::vector<CardPanel *> cards_;
    std::vector<wxPanel *> colorable_panels_;

    UiPalette pal_{};
    int theme_mode_ = 0; /* 0 = follow system, 1 = light, 2 = dark */
    bool is_dark_ = false;
    bool initial_config_filled_ = false;
    bool force_config_fill_ = false;
    bool config_dirty_ = false;

    wxString last_status_text_;
    int last_status_tone_ = -2;
    bool status_is_waiting_ = false;

    NsuTrayIcon *tray_ = nullptr;
    bool tray_ok_ = false;
    wxString tray_tip_;

    std::unique_ptr<ToastWindow> toast_;

    /* state */
    bool startup_mode_ = false;
    bool check_only_ = false;
    bool resident_ = false;
    bool state_loaded_ = false;
    bool state_explain_ = false;
    bool configured_ = false;
    bool config_open_ = false; /* modal About dialog open */
    bool choosing_ = false;
    bool busy_ = false;
    bool destroying_ = false;
    bool shown_once_ = false;
    int installed_ = -1;
    NsuConfig current_config_{};
    NsuConfig pending_config_{};

    NsuLinks visible_links_{};
    NsuLinks observed_links_{};
    NsuAdapter selected_adapter_{};
    NsuAdapter operation_adapter_{};
    NsuAdapter previous_wifi_{};
    NsuAdapter remembered_wifi_{};
    NsuAdapter remembered_wired_{};
    NsuSessionState operation_status_{-1, -1};
    NsuSessionState campus_state_{-1, -1};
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
    bool status_query_blocked_ = false;
    uint64_t next_status_check_ = 0;

    /* background work */
    std::thread worker_;
    std::thread links_thread_;
    std::thread state_thread_;
    bool links_scanning_ = false;
    bool state_scanning_ = false;

    wxTimer monitor_timer_;
    wxTimer instance_timer_;
};
