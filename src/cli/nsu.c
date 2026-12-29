/*
 * nsu — pure C command line client for NSU-NetLogin (no GUI toolkit dependency).
 */
#include "nsu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <windows.h>
#endif

static void usage(void) {
    printf("NSU-NetLogin 命令行工具 nsu %s\n"
           "\n"
           "用法：nsu <命令> [选项]\n"
           "\n"
           "校园网：\n"
           "  login   [--wired|--wifi]    上线（默认优先网线，双网卡可指定）\n"
           "  logout  [--wired|--wifi]    下线所选网卡的本机会话\n"
           "  status  [--wired|--wifi]    查询校园网会话状态（不改变连接）\n"
           "  check                       只读检查校园网接口\n"
           "  adapters                    列出物理网卡与 IPv4/MAC\n"
           "\n"
           "配置与自启：\n"
           "  config show                 显示当前账号配置（不显示密码）\n"
           "  config set --account <账号> --password <密码> [--provider 移动|联通|电信]\n"
           "             [--package <完整套餐名>]\n"
           "  autostart status|install|uninstall\n"
           "\n"
           "其他：\n"
           "  self-test                   运行离线自检（不访问网络与真实配置）\n"
           "  --version, -V               显示版本\n"
           "  --help, -h                  显示本帮助\n",
           nsu_version());
}

static int load_config(NsuConfig *c) {
    if (nsu_config_load(c)) {
        printf("账号：%s    运营商：%s", c->account, c->provider);
        if (c->package[0])
            printf("    套餐：%s", c->package);
        printf("\n");
        return 1;
    }
    fprintf(stderr, "尚未配置账号，请先运行：nsu config set --account <账号> --password <密码> --provider 移动\n");
    return 0;
}

static int pick_adapter(const NsuLinks *links, int choice, NsuAdapter *selected, NsuAdapter *other) {
    memset(other, 0, sizeof(*other));
    if (choice == 2) {
        *selected = links->wifi;
        *other = links->wired;
    } else if (choice == 1) {
        *selected = links->wired;
        *other = links->wifi;
    } else {
        *selected = links->wired.index ? links->wired : links->wifi;
        *other = links->wired.index ? links->wifi : links->wired;
    }
    return selected->index != 0;
}

static void print_adapters(const NsuLinks *links) {
    const NsuAdapter *items[2] = {&links->wired, &links->wifi};
    const char *names[2] = {"网线", "Wi-Fi"};
    const int up[2] = {links->wired_connected, links->wifi_connected};
    for (int i = 0; i < 2; i++) {
        const NsuAdapter *a = items[i];
        if (a->index)
            printf("%s：已连接  %s  IP %s  MAC %s  接口 %s\n", names[i], up[i] ? "链路正常" : "链路未就绪", a->ip,
                   a->mac, a->name[0] ? a->name : "-");
        else if (up[i])
            printf("%s：等待 IPv4 地址\n", names[i]);
        else
            printf("%s：未连接\n", names[i]);
    }
}

static void progress_printer(int stage) {
    static int last = -1;
    if (stage == last)
        return;
    last = stage;
    if (stage == NSU_STAGE_CHECKING)
        printf("正在检查校园网连接……\n"), fflush(stdout);
    else if (stage == NSU_STAGE_WAITING)
        printf("等待 Wi-Fi 或网线连接（最多约 3 分钟）……\n"), fflush(stdout);
    else if (stage == NSU_STAGE_READY)
        printf("校园网已就绪，正在登录……\n"), fflush(stdout);
}

static int parse_adapter_flag(int argc, char **argv, int start) {
    for (int i = start; i < argc; i++) {
        if (!strcmp(argv[i], "--wired"))
            return 1;
        if (!strcmp(argv[i], "--wifi"))
            return 2;
    }
    return 0;
}

static int cmd_login(int argc, char **argv, int disconnect) {
    NsuConfig c;
    NsuLinks links;
    NsuAdapter selected, other;
    NsuSessionState state;
    int choice = parse_adapter_flag(argc, argv, 2);
    int r;
    memset(&c, 0, sizeof(c));
    if (!load_config(&c))
        return 2;
    if (!nsu_network_links(&links)) {
        fprintf(stderr, "无法读取网卡状态，请稍后重试。\n");
        return 1;
    }
    print_adapters(&links);
    if (!pick_adapter(&links, choice, &selected, &other)) {
        fprintf(stderr, "%s\n", disconnect ? "所选网卡尚未连接，无法确认下线目标。" : "尚未连接校园网 Wi-Fi 或网线，无法上线。");
        return 1;
    }
    printf("使用%s网卡 %s（IP %s，MAC %s）\n", choice == 2 ? " Wi-Fi " : (selected.name[0] && choice == 1 ? "网线" : (links.wifi.index && !links.wired.index ? " Wi-Fi " : "网线 ")),
           selected.name[0] ? selected.name : "-", selected.ip, selected.mac);
    printf("正在%s……\n", disconnect ? "下线" : "上线");
    fflush(stdout);
    r = nsu_connect(&c, disconnect ? NSU_ACTION_DISCONNECT : NSU_ACTION_CONNECT,
                    disconnect ? NULL : progress_printer, &selected, &other, &state);
    if (r == 0) {
        if (disconnect)
            printf("已确认下线。自动重连不会由命令行保持；需要时请重新运行 nsu login。\n");
        else {
            printf("上线成功：可以正常使用网络了。\n");
            nsu_log_write("命令行上线成功。");
        }
    } else if (r == NSU_RESULT_PHONE) {
        printf("%s\n", nsu_error);
        nsu_log_write("校园网要求电话验证，自动操作已暂停。");
    } else {
        fprintf(stderr, "%s\n", nsu_error);
        nsu_log_write(nsu_error);
    }
    nsu_secure_zero(&c, sizeof(c));
    return r;
}

static int cmd_status(int argc, char **argv) {
    NsuConfig c;
    NsuLinks links;
    NsuAdapter selected, other;
    NsuSessionState state;
    int choice = parse_adapter_flag(argc, argv, 2);
    int r;
    memset(&c, 0, sizeof(c));
    memset(&state, 0, sizeof(state));
    if (!load_config(&c))
        return 2;
    if (!nsu_network_links(&links)) {
        fprintf(stderr, "无法读取网卡状态，请稍后重试。\n");
        return 1;
    }
    print_adapters(&links);
    if (!pick_adapter(&links, choice, &selected, &other)) {
        printf("校园网：未连接网络。\n");
        return 1;
    }
    r = nsu_connect(&c, NSU_ACTION_INSPECT, NULL, &selected, &other, &state);
    if (r == 0) {
        const char *names[2] = {"网线", "Wi-Fi"};
        int sel_kind = (&selected == &links.wifi || (choice == 2 && selected.index == links.wifi.index) ||
                        (choice == 0 && !links.wired.index)) ? 1 : 0;
        printf("校园网状态：%s（%s）%s\n", state.selected == 1 ? "已上线" : "未上线", names[sel_kind],
               selected.index ? "" : " · 无可用网卡");
        if (other.index)
            printf("另一网卡（%s）：%s\n", names[1 - sel_kind], state.other == 1 ? "本机会话在线" : "本机未上线");
    } else if (r == NSU_RESULT_PHONE) {
        printf("%s\n", nsu_error);
    } else {
        fprintf(stderr, "%s\n", nsu_error);
    }
    nsu_secure_zero(&c, sizeof(c));
    return r;
}

static int cmd_check(void) {
    NsuConfig c;
    NsuLinks links;
    NsuAdapter selected, other;
    NsuSessionState state;
    int r;
    memset(&c, 0, sizeof(c));
    if (!load_config(&c))
        return 2;
    if (!nsu_network_links(&links)) {
        fprintf(stderr, "无法读取网卡状态，请稍后重试。\n");
        return 1;
    }
    if (!pick_adapter(&links, 0, &selected, &other)) {
        fprintf(stderr, "尚未连接校园网 Wi-Fi 或网线。\n");
        return 1;
    }
    r = nsu_connect(&c, NSU_ACTION_CHECK_ONLY, NULL, &selected, &other, &state);
    if (r == 0)
        printf("校园网接口检查通过。\n");
    else
        fprintf(stderr, "%s\n", nsu_error);
    nsu_secure_zero(&c, sizeof(c));
    return r;
}

static int cmd_adapters(void) {
    NsuLinks links;
    if (!nsu_network_links(&links)) {
        fprintf(stderr, "无法读取网卡状态。\n");
        return 1;
    }
    print_adapters(&links);
    return 0;
}

static int cmd_config_show(void) {
    NsuConfig c;
    if (!load_config(&c)) {
        nsu_secure_zero(&c, sizeof(c));
        return 2;
    }
    printf("密码：已加密保存（不回显）\n");
    nsu_secure_zero(&c, sizeof(c));
    return 0;
}

static int cmd_config_set(int argc, char **argv) {
    NsuConfig c;
    int have = nsu_config_load(&c);
    char old_account[256] = "";
    if (have)
        strncpy(old_account, c.account, sizeof(old_account) - 1);
    char account[256] = "", password[256] = "", provider[16] = "", package[512] = "";
    int account_set = 0, password_set = 0, provider_set = 0, package_set = 0;
    if (!have)
        memset(&c, 0, sizeof(c));
    for (int i = 3; i < argc; i++) {
        const char *arg = argv[i];
        const char *val = NULL;
        char key[32];
        const char *eq = strchr(arg, '=');
        if (!strncmp(arg, "--", 2) && eq) {
            size_t klen = (size_t)(eq - arg);
            if (klen >= sizeof(key))
                klen = sizeof(key) - 1;
            memcpy(key, arg, klen);
            key[klen] = '\0';
            val = eq + 1;
        } else {
            strncpy(key, arg, sizeof(key) - 1);
            key[sizeof(key) - 1] = '\0';
            if (i + 1 >= argc) {
                fprintf(stderr, "选项 %s 缺少参数。\n", key);
                return 1;
            }
            val = argv[++i];
        }
        if (!strcmp(key, "--account")) {
            strncpy(account, val, sizeof(account) - 1);
            account[sizeof(account) - 1] = '\0';
            account_set = 1;
        } else if (!strcmp(key, "--password")) {
            strncpy(password, val, sizeof(password) - 1);
            password[sizeof(password) - 1] = '\0';
            password_set = 1;
        } else if (!strcmp(key, "--provider")) {
            strncpy(provider, val, sizeof(provider) - 1);
            provider[sizeof(provider) - 1] = '\0';
            provider_set = 1;
        } else if (!strcmp(key, "--package")) {
            strncpy(package, val, sizeof(package) - 1);
            package[sizeof(package) - 1] = '\0';
            package_set = 1;
        } else {
            fprintf(stderr, "未知选项：%s\n", key);
            nsu_secure_zero(&c, sizeof(c));
            return 1;
        }
    }
    if (account_set) {
        if (!account[0]) {
            fprintf(stderr, "账号不能为空。\n");
            return 1;
        }
        if (have && old_account[0] && strcmp(account, old_account) != 0 && !(password_set && password[0])) {
            fprintf(stderr, "更换账号时必须同时通过 --password 指定新密码。\n");
            nsu_secure_zero(&c, sizeof(c));
            nsu_secure_zero(&password, sizeof(password));
            return 1;
        }
        nsu_secure_zero(c.account, sizeof(c.account));
        strncpy(c.account, account, sizeof(c.account) - 1);
    }
    if (!c.account[0]) {
        fprintf(stderr, "请通过 --account 指定校园网账号。\n");
        return 1;
    }
    if (password_set && password[0]) {
        nsu_secure_zero(c.password, sizeof(c.password));
        strncpy(c.password, password, sizeof(c.password) - 1);
    } else if (!c.password[0]) {
        fprintf(stderr, "更换账号或首次配置时必须通过 --password 指定密码。\n");
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }
    if (provider_set) {
        nsu_secure_zero(c.provider, sizeof(c.provider));
        strncpy(c.provider, provider, sizeof(c.provider) - 1);
    } else if (!c.provider[0]) {
        strncpy(c.provider, "移动", sizeof(c.provider) - 1);
    }
    if (package_set) {
        nsu_secure_zero(c.package, sizeof(c.package));
        strncpy(c.package, package, sizeof(c.package) - 1);
    }
    c.version = 1;
    if (!nsu_config_save(&c)) {
        fprintf(stderr, "%s\n", nsu_error);
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }
    nsu_reset_session();
    nsu_secure_zero(&password, sizeof(password));
    nsu_secure_zero(&c, sizeof(c));
    printf("账号配置已加密保存。\n");
    return 0;
}

static int cmd_autostart(const char *sub) {
    if (!strcmp(sub, "status")) {
        int s = nsu_autostart_status();
        printf("%s\n", s == 1 ? "开机自启：已注册" : (s == 0 ? "开机自启：未注册" : "开机自启：状态未知"));
        return s < 0 ? 1 : 0;
    }
    if (!strcmp(sub, "install")) {
        NsuConfig c;
        int ok = nsu_config_load(&c);
        nsu_secure_zero(&c, sizeof(c));
        if (!ok) {
            fprintf(stderr, "请先配置账号，再注册开机自启。\n");
            return 2;
        }
        if (!nsu_autostart_set(1)) {
            fprintf(stderr, "%s\n", nsu_error);
            return 1;
        }
        printf("开机自启已注册。\n");
        return 0;
    }
    if (!strcmp(sub, "uninstall")) {
        if (!nsu_autostart_set(0)) {
            fprintf(stderr, "%s\n", nsu_error);
            return 1;
        }
        printf("开机自启已卸载。\n");
        return 0;
    }
    fprintf(stderr, "用法：nsu autostart status|install|uninstall\n");
    return 1;
}

int main(int argc, char **argv) {
    int rc = 1;
#ifdef _WIN32
    WSADATA wsa;
    SetConsoleOutputCP(CP_UTF8);
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    if (argc < 2) {
        usage();
        rc = 0;
    } else if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "help")) {
        usage();
        rc = 0;
    } else if (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-V") || !strcmp(argv[1], "version")) {
        printf("nsu %s\n", nsu_version());
        rc = 0;
    } else if (!strcmp(argv[1], "login") || !strcmp(argv[1], "online")) {
        rc = cmd_login(argc, argv, 0);
    } else if (!strcmp(argv[1], "logout") || !strcmp(argv[1], "offline")) {
        rc = cmd_login(argc, argv, 1);
    } else if (!strcmp(argv[1], "status")) {
        rc = cmd_status(argc, argv);
    } else if (!strcmp(argv[1], "check")) {
        rc = cmd_check();
    } else if (!strcmp(argv[1], "adapters")) {
        rc = cmd_adapters();
    } else if (!strcmp(argv[1], "config")) {
        if (argc >= 3 && !strcmp(argv[2], "show"))
            rc = cmd_config_show();
        else if (argc >= 3 && !strcmp(argv[2], "set"))
            rc = cmd_config_set(argc, argv);
        else {
            fprintf(stderr, "用法：nsu config show | nsu config set --account <账号> --password <密码> ...\n");
            rc = 1;
        }
    } else if (!strcmp(argv[1], "autostart")) {
        rc = cmd_autostart(argc >= 3 ? argv[2] : "");
    } else if (!strcmp(argv[1], "self-test")) {
        rc = nsu_core_tests();
        if (rc == 0) {
            printf("自检通过。\n");
        } else {
            fprintf(stderr, "自检失败。\n");
        }
    } else {
        fprintf(stderr, "未知命令：%s\n\n", argv[1]);
        usage();
        rc = 1;
    }
#ifdef _WIN32
    WSACleanup();
#endif
    return rc;
}
