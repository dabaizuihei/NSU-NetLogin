#include <wx/wx.h>
#include <cstdio>
#include <cstring>
#include "main_frame.h"
#include "nsu.h"
#ifdef _WIN32
#include <winsock2.h>
#endif

static const char *kInstanceKey = "NSU-NetLogin";

class NsuApp : public wxApp {
public:
    bool OnInit() override;
    int OnExit() override;

private:
    bool claimed_ = false;
#ifdef _WIN32
    bool winsock_ready_ = false;
#endif
};

bool NsuApp::OnInit() {
    SetAppName(wxString::FromUTF8("NSU-NetLogin"));
    SetVendorName(wxString::FromUTF8("NSU"));

    bool startup = false;
    bool check_only = false;
    bool show_help = false;
    bool show_version = false;

    for (int i = 1; i < argc; ++i) {
        wxString arg = argv[i];
        if (arg == "--startup" || arg == "--minimized" || arg == "/startup") startup = true;
        else if (arg == "--check-only" || arg == "/check-only") { check_only = true; startup = true; }
        else if (arg == "--version" || arg == "-v" || arg == "/version") show_version = true;
        else if (arg == "--help" || arg == "-h" || arg == "/?") show_help = true;
    }

    if (show_version) {
        std::printf("NSU-NetLogin %s\n", NSU_VERSION);
        return false;
    }
    if (show_help) {
        std::printf(
            "NSU-NetLogin %s\n"
            "用法：NSU-NetLogin [--startup] [--minimized] [--check-only] [--version]\n"
            "  --startup     隐藏启动并在后台等待校园网连接后自动登录\n"
            "  --minimized   同 --startup\n"
            "  --check-only  仅检查校园网接口后退出\n"
            "  --version     显示版本信息\n"
            "命令行版本（nsu）提供 login/online/logout/status/check/self-test 等子命令。\n",
            NSU_VERSION);
        return false;
    }

#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return false;
    winsock_ready_ = true;
#endif
    if (!nsu_instance_claim(kInstanceKey)) {
        nsu_instance_notify(kInstanceKey, startup ? "startup" : "show");
        return false;
    }
    claimed_ = true;

    NsuMainFrame *frame = new NsuMainFrame(startup, check_only);
    if (!startup && !check_only) SetTopWindow(frame);
    return true;
}

int NsuApp::OnExit() {
    if (claimed_) {
        nsu_instance_release();
        claimed_ = false;
    }
#ifdef _WIN32
    if (winsock_ready_) {
        WSACleanup();
        winsock_ready_ = false;
    }
#endif
    return wxApp::OnExit();
}

wxIMPLEMENT_APP(NsuApp);
