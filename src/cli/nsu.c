/*
 * nsu — pure C command line client for NSU-NetLogin (aligned with the GUI client).
 * Shares the same data dir, default config.native and multi-account vault slots as GUI.
 */
#ifdef _MSC_VER
#define _CRT_SECURE_NO_WARNINGS
#endif
#include "nsu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifndef _WIN32
#include <sys/stat.h>
#endif

#ifdef _WIN32
#include <windows.h>
#include <shellapi.h>
#include <io.h>
#include <stdarg.h>

/* Write UTF-8 text to real Windows consoles via UTF-16 WriteConsoleW (immune to codepage 936),
 * and write raw UTF-8 bytes when stdout/stderr are pipes or files (CTest/CI log redirection). */
static void nsu_cli_write_text(FILE *stream, const char *buf, size_t len) {
    if (!len) return;
    HANDLE h = (HANDLE)_get_osfhandle(_fileno(stream));
    DWORD mode = 0;
    if (h != INVALID_HANDLE_VALUE && GetConsoleMode(h, &mode)) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, buf, (int)len, NULL, 0);
        if (wlen > 0) {
            WCHAR *wbuf = (WCHAR *)malloc((size_t)wlen * sizeof(WCHAR));
            if (wbuf) {
                if (MultiByteToWideChar(CP_UTF8, 0, buf, (int)len, wbuf, wlen) == wlen) {
                    DWORD written = 0;
                    WriteConsoleW(h, wbuf, (DWORD)wlen, &written, NULL);
                    free(wbuf);
                    return;
                }
                free(wbuf);
            }
        }
    }
    fwrite(buf, 1, len, stream);
}

static int nsu_cli_vfprintf(FILE *stream, const char *fmt, va_list ap) {
    va_list cp;
    va_copy(cp, ap);
    int n = vsnprintf(NULL, 0, fmt, cp);
    va_end(cp);
    if (n < 0) return vfprintf(stream, fmt, ap);
    char *buf = (char *)malloc((size_t)n + 1u);
    if (!buf) return -1;
    vsnprintf(buf, (size_t)n + 1u, fmt, ap);
    nsu_cli_write_text(stream, buf, (size_t)n);
    free(buf);
    return n;
}

static int nsu_cli_fprintf(FILE *stream, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = nsu_cli_vfprintf(stream, fmt, ap);
    va_end(ap);
    return r;
}

static int nsu_cli_printf(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    int r = nsu_cli_vfprintf(stdout, fmt, ap);
    va_end(ap);
    return r;
}

#define fprintf nsu_cli_fprintf
#define printf nsu_cli_printf
#endif

#define MAX_SLOTS 64
#define MAX_NAMES 64

typedef struct {
    char slot_id[24];
    char file[48];
    NsuConfig cfg;
    int loaded;
} CliSlot;

typedef struct {
    char account[256];
    char name[128];
} CliNameMap;

typedef struct {
    char active[24];
    CliSlot slots[MAX_SLOTS];
    int slot_count;
    CliNameMap names[MAX_NAMES];
    int name_count;
} CliVault;

static void usage(void) {
    printf("NSU-NetLogin CLI %s\n"
           "\n"
           "用法：nsu <命令> [选项]\n"
           "\n"
           "校园网：\n"
           "  login   [--profile <槽位或序号>] [--package <完整套餐名>] [--kick|--no-kick] [--wait-phone]\n"
           "                            上线（重新校验密码并连接，非校园网环境直接拒绝）\n"
           "  logout  [--profile <槽位或序号>]  下线当前会话（无需本地账号配置）\n"
           "  status  [--profile <槽位或序号>]  查询在线状态、姓名与套餐（无需本地账号配置）\n"
           "  check                       检查是否处于校园网并测试认证接口\n"
           "  plans   [--profile <槽位或序号>]  登录后列出该账号可用套餐\n"
           "  adapters                    列出物理网卡与 IPv4/MAC（仅诊断用）\n"
           "\n"
           "配置与自启（与图形界面共用多账号库）：\n"
           "  config list                 列出全部已存账号配置与当前激活项\n"
           "  config show [--profile <槽位>]  显示当前或指定账号配置（不显示密码）\n"
           "  config set --account <账号> --password <密码> [--package <完整套餐名>]\n"
           "             [--provider 移动|联通|电信] [--slot <槽位ID>]\n"
           "  config use <槽位ID或序号>      切换激活账号（同步给图形界面）\n"
           "  autostart status|install|uninstall\n"
           "\n"
           "其他：\n"
           "  self-test                   运行离线自检（不访问网络与真实配置）\n"
           "  --version, -V               显示版本\n"
           "  --help, -h                  显示本帮助\n",
           nsu_version());
}

/* ------------------------------------------------------------ slot helpers */

static int slot_id_valid(const char *id) {
    size_t i, n = strlen(id);
    if (n == 0 || n > 20) return 0;
    for (i = 0; i < n; i++) {
        unsigned char c = (unsigned char)id[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9')))
            return 0;
    }
    return 1;
}

static void trim_inplace(char *s) {
    char *p = s;
    while (*p == ' ' || *p == '\t' || *p == '\r' || *p == '\n') p++;
    if (p != s) memmove(s, p, strlen(p) + 1);
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' || s[n - 1] == '\r' || s[n - 1] == '\n'))
        s[--n] = '\0';
}

static const char *vault_name_for(const CliVault *v, const char *account) {
    for (int i = 0; i < v->name_count; i++)
        if (strcmp(v->names[i].account, account) == 0) return v->names[i].name;
    return "";
}

static void profile_label(const CliVault *v, const NsuConfig *cfg, char *out, size_t cap) {
    const char *name = vault_name_for(v, cfg->account);
    const char *who = name[0] ? name : cfg->account;
    if (cfg->package[0])
        snprintf(out, cap, "%s  ·  %s", who, cfg->package);
    else if (cfg->provider[0])
        snprintf(out, cap, "%s  ·  %s", who, cfg->provider);
    else
        snprintf(out, cap, "%s", who);
}

static void vault_load(CliVault *v) {
    memset(v, 0, sizeof(*v));
    char path[1200];
    nsu_data_path("accounts_index.ini", path, sizeof(path));
    FILE *f = fopen(path, "rb");
    char line[2048];
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "active=", 7) == 0) {
                strncpy(v->active, line + 7, sizeof(v->active) - 1);
                trim_inplace(v->active);
            } else if (strncmp(line, "slot=", 5) == 0) {
                char id[64];
                strncpy(id, line + 5, sizeof(id) - 1);
                trim_inplace(id);
                if (!slot_id_valid(id) || v->slot_count >= MAX_SLOTS) continue;
                int dup = 0;
                for (int i = 0; i < v->slot_count; i++)
                    if (strcmp(v->slots[i].slot_id, id) == 0) { dup = 1; break; }
                if (!dup) {
                    snprintf(v->slots[v->slot_count].slot_id, 24, "%s", id);
                    v->slot_count++;
                }
            } else if (strncmp(line, "name=", 5) == 0 && v->name_count < MAX_NAMES) {
                char body[1024];
                strncpy(body, line + 5, sizeof(body) - 1);
                body[sizeof(body) - 1] = '\0';
                size_t bl = strlen(body);
                while (bl > 0 && (body[bl - 1] == '\r' || body[bl - 1] == '\n')) body[--bl] = '\0';
                char *tab = strchr(body, '\t');
                if (tab) {
                    *tab = '\0';
                    if (body[0] && tab[1]) {
                        snprintf(v->names[v->name_count].account, 256, "%s", body);
                        snprintf(v->names[v->name_count].name, 128, "%s", tab + 1);
                        v->name_count++;
                    }
                }
            }
        }
        fclose(f);
    }
    /* Keep only slots whose encrypted config file loads, like the GUI vault loader */
    int w = 0;
    for (int i = 0; i < v->slot_count; i++) {
        char fn[64];
        snprintf(fn, sizeof(fn), "acct_%s.native", v->slots[i].slot_id);
        NsuConfig cfg;
        memset(&cfg, 0, sizeof(cfg));
        if (nsu_config_load_named(fn, &cfg)) {
            snprintf(v->slots[w].slot_id, 24, "%s", v->slots[i].slot_id);
            snprintf(v->slots[w].file, sizeof(v->slots[w].file), "%s", fn);
            v->slots[w].cfg = cfg;
            v->slots[w].loaded = 1;
            w++;
        }
    }
    for (int i = w; i < v->slot_count; i++)
        nsu_secure_zero(&v->slots[i].cfg, sizeof(NsuConfig));
    v->slot_count = w;
    if (!slot_id_valid(v->active)) v->active[0] = '\0';
    int active_found = 0;
    for (int i = 0; i < v->slot_count; i++)
        if (strcmp(v->slots[i].slot_id, v->active) == 0) active_found = 1;
    if (!active_found && v->slot_count > 0) snprintf(v->active, sizeof(v->active), "%s", v->slots[0].slot_id);
}

static int vault_save_index(const CliVault *v) {
    const char *slots[MAX_SLOTS], *na[MAX_NAMES], *nv[MAX_NAMES];
    int ns = 0, nn = 0;
    for (int i = 0; i < v->slot_count && i < MAX_SLOTS; i++) slots[ns++] = v->slots[i].slot_id;
    for (int i = 0; i < v->name_count && i < MAX_NAMES; i++) {
        if (v->names[i].name[0]) { na[nn] = v->names[i].account; nv[nn] = v->names[i].name; nn++; }
    }
    return nsu_vault_save_index(v->active, slots, ns, na, nv, nn);
}

static int vault_find_ref(const CliVault *v, const char *ref) {
    if (!ref || !ref[0]) return -1;
    /* Exact slot_id */
    for (int i = 0; i < v->slot_count; i++)
        if (strcmp(v->slots[i].slot_id, ref) == 0) return i;
    /* 1-based index in config list */
    char *end = NULL;
    long num = strtol(ref, &end, 10);
    if (end && *end == '\0' && num >= 1 && num <= v->slot_count)
        return (int)(num - 1);
    /* Account number match (first slot of that account) */
    for (int i = 0; i < v->slot_count; i++)
        if (strcmp(v->slots[i].cfg.account, ref) == 0) return i;
    return -1;
}

static int load_target_config(const char *profile_ref, NsuConfig *c, CliVault *v_out) {
    CliVault local;
    CliVault *v = v_out ? v_out : &local;
    memset(c, 0, sizeof(*c));
    vault_load(v);
    if (profile_ref && profile_ref[0]) {
        int idx = vault_find_ref(v, profile_ref);
        if (idx < 0) {
            fprintf(stderr, "找不到指定账号配置：%s（可用 nsu config list 查看）\n", profile_ref);
            return 0;
        }
        *c = v->slots[idx].cfg;
        return 1;
    }
    if (nsu_config_load(c)) return 1;
    for (int i = 0; i < v->slot_count; i++) {
        if (strcmp(v->slots[i].slot_id, v->active) == 0) {
            *c = v->slots[i].cfg;
            return 1;
        }
    }
    return 0;
}

static void make_slot_id(char *out, size_t cap) {
    static unsigned counter = 0;
    unsigned long long t = (unsigned long long)nsu_tick_ms() + (++counter);
    snprintf(out, cap, "%llx", t);
}

static int ui_pref_kick_on_full(void) {
    char path[1200];
    nsu_data_path("ui_prefs.ini", path, sizeof(path));
    FILE *f = fopen(path, "rb");
    if (!f) return 0;
    char line[256];
    int kick = 0;
    while (fgets(line, sizeof(line), f)) {
        if (strncmp(line, "kick_on_full=", 13) == 0) {
            kick = atoi(line + 13) ? 1 : 0;
            break;
        }
    }
    fclose(f);
    return kick;
}

/* ------------------------------------------------------------ net helpers */

static int pick_bind_adapter(const NsuLinks *links, int choice, NsuAdapter *selected) {
    memset(selected, 0, sizeof(*selected));
    if (choice == 2 && links->wifi.index) {
        *selected = links->wifi;
    } else if (choice == 1 && links->wired.index) {
        *selected = links->wired;
    } else if (!nsu_pick_route_adapter(links, selected)) {
        if (links->wired.index) *selected = links->wired;
        else if (links->wifi.index) *selected = links->wifi;
    }
    return selected->index != 0;
}

static int check_campus_env(const NsuAdapter *ad) {
    if (!nsu_campus_probe(ad)) {
        printf("非校园网环境\n");
        fflush(stdout);
        return 0;
    }
    return 1;
}

static int parse_flags(int argc, char **argv, int start, const char **profile, const char **package,
                       int *adapter_choice, int *kick_override, int *wait_phone, int *err) {
    *err = 0;
    for (int i = start; i < argc; i++) {
        const char *a = argv[i];
        if (!strcmp(a, "--wired")) {
            *adapter_choice = 1;
        } else if (!strcmp(a, "--wifi")) {
            *adapter_choice = 2;
        } else if (!strcmp(a, "--kick")) {
            *kick_override = 1;
        } else if (!strcmp(a, "--no-kick")) {
            *kick_override = 0;
        } else if (!strcmp(a, "--wait-phone")) {
            *wait_phone = 1;
        } else if (!strcmp(a, "--profile") && i + 1 < argc) {
            *profile = argv[++i];
        } else if (!strncmp(a, "--profile=", 10)) {
            *profile = a + 10;
        } else if (!strcmp(a, "--package") && i + 1 < argc) {
            *package = argv[++i];
        } else if (!strncmp(a, "--package=", 10)) {
            *package = a + 10;
        } else {
            fprintf(stderr, "未知或参数不完整的选项：%s\n", a);
            *err = 1;
            return 0;
        }
    }
    return 1;
}

static int resolve_package_if_needed(NsuConfig *c, const char *override_package,
                                     const NsuAdapter *bind_ad) {
    (void)bind_ad;
    if (override_package && override_package[0]) {
        if (strlen(override_package) >= sizeof(c->package)) {
            fprintf(stderr, "套餐名称过长\n");
            return 0;
        }
        strncpy(c->package, override_package, sizeof(c->package) - 1);
        c->package[sizeof(c->package) - 1] = '\0';
    }
    if (c->package[0]) return 1;

    /* Fetch KXTC packages from a fresh password Login (switches stale IP session context if needed) */
    char pkgs[64][512];
    int count = 0;
    NsuSessionState st;
    memset(&st, 0, sizeof(st));
    int r = nsu_login_list_packages(c, pkgs, 64, &count, &st, 1);
    if (r != NSU_RESULT_OK) {
        fprintf(stderr, "%s\n", nsu_error);
        return 0;
    }
    int match_idx[64], match_n = 0;
    for (int i = 0; i < count; i++) {
        if (!c->provider[0] || strstr(pkgs[i], c->provider))
            match_idx[match_n++] = i;
    }
    if (match_n == 1) {
        strncpy(c->package, pkgs[match_idx[0]], sizeof(c->package) - 1);
        c->package[sizeof(c->package) - 1] = '\0';
        printf("自动选择套餐：%s\n", c->package);
        return 1;
    }
    if (match_n == 0) {
        fprintf(stderr, "账号下没有可匹配的套餐，以下是该账号全部套餐：\n");
    } else {
        fprintf(stderr, "存在多个可匹配套餐，请用 --package 指定完整套餐名后重试：\n");
    }
    for (int i = 0; i < count; i++) fprintf(stderr, "  %s\n", pkgs[i]);
    return 0;
}

static void print_login_ok(const NsuSessionState *st) {
    if (st && st->name[0])
        printf("已上线：%s", st->name);
    else
        printf("已上线");
    if (st && st->package[0])
        printf(" · %s", st->package);
    printf("\n");
}

static int cmd_login(int argc, char **argv) {
    NsuConfig c;
    NsuLinks links;
    NsuAdapter bind_ad;
    NsuSessionState state;
    const char *profile = NULL, *package = NULL;
    int adapter_choice = 0, kick_override = -1, wait_phone = 0, err = 0;
    if (!parse_flags(argc, argv, 2, &profile, &package, &adapter_choice, &kick_override, &wait_phone, &err))
        return 1;
    if (!load_target_config(profile, &c, NULL)) {
        if (!profile)
            fprintf(stderr, "尚未配置账号，请先运行：nsu config set --account <账号> --password <密码>，或在图形界面中保存\n");
        nsu_secure_zero(&c, sizeof(c));
        return 2;
    }
    memset(&links, 0, sizeof(links));
    memset(&bind_ad, 0, sizeof(bind_ad));
    int have_link = nsu_network_links(&links) != 0 && pick_bind_adapter(&links, adapter_choice, &bind_ad);
    (void)have_link;
    if (!check_campus_env(bind_ad.index ? &bind_ad : NULL)) {
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }
    if (!resolve_package_if_needed(&c, package, &bind_ad)) {
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }

    int kick = kick_override >= 0 ? kick_override : ui_pref_kick_on_full();
    nsu_set_kick_on_full(kick);
    printf("正在上线……\n");
    fflush(stdout);
    /* Same action as GUI manual 上线/重新上线: fresh Login with password check, never cached online shortcut */
    int r = nsu_connect(&c, NSU_ACTION_RELOGIN, NULL, bind_ad.index ? &bind_ad : NULL, NULL, &state);
    if (r == NSU_RESULT_PHONE && wait_phone) {
        uint64_t deadline = nsu_tick_ms() + 600000;
        printf("需要电话验证：请先完成运营商电话或验证码验证，程序将每 8 秒自动重试上线（最长 10 分钟）\n");
        fflush(stdout);
        while (nsu_tick_ms() < deadline) {
            nsu_sleep_ms(8000);
            r = nsu_connect(&c, NSU_ACTION_CONNECT, NULL, bind_ad.index ? &bind_ad : NULL, NULL, &state);
            if (r == NSU_RESULT_OK) break;
            if (r != NSU_RESULT_PHONE) {
                fprintf(stderr, "%s\n", nsu_error);
                break;
            }
            printf("电话验证尚未生效，8 秒后重试……\n");
            fflush(stdout);
        }
    }
    if (r == NSU_RESULT_OK) {
        printf("上线成功\n");
        print_login_ok(&state);
        nsu_log_write("命令行上线成功");
    } else if (r == NSU_RESULT_PHONE) {
        fprintf(stderr, "需要电话验证：请完成运营商电话或验证码验证后重试（可加 --wait-phone 自动等待重试）\n");
    } else {
        fprintf(stderr, "%s\n", nsu_error);
    }
    nsu_secure_zero(&c, sizeof(c));
    return r;
}

static int cmd_logout(int argc, char **argv) {
    NsuConfig c;
    NsuLinks links;
    NsuAdapter bind_ad;
    NsuSessionState state;
    const char *profile = NULL, *package = NULL;
    int adapter_choice = 0, kick_override = -1, wait_phone = 0, err = 0;
    if (!parse_flags(argc, argv, 2, &profile, &package, &adapter_choice, &kick_override, &wait_phone, &err))
        return 1;
    /* Logout works without any saved credentials: CloseNet only needs the portal session IP. */
    if (!load_target_config(profile, &c, NULL) && profile && profile[0]) {
        nsu_secure_zero(&c, sizeof(c));
        return 2;
    }
    memset(&links, 0, sizeof(links));
    memset(&bind_ad, 0, sizeof(bind_ad));
    nsu_network_links(&links);
    pick_bind_adapter(&links, adapter_choice, &bind_ad);
    if (!check_campus_env(bind_ad.index ? &bind_ad : NULL)) {
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }
    nsu_set_kick_on_full(0);
    int r = nsu_connect(&c, NSU_ACTION_DISCONNECT, NULL, bind_ad.index ? &bind_ad : NULL, NULL, &state);
    if (r == NSU_RESULT_OK)
        printf("已下线\n");
    else
        fprintf(stderr, "%s\n", nsu_error);
    nsu_secure_zero(&c, sizeof(c));
    return r;
}

static int cmd_status(int argc, char **argv) {
    NsuLinks links;
    NsuAdapter bind_ad;
    NsuSessionState state;
    NsuConfig dummy;
    const char *profile = NULL, *package = NULL;
    int adapter_choice = 0, kick_override = -1, wait_phone = 0, err = 0;
    if (!parse_flags(argc, argv, 2, &profile, &package, &adapter_choice, &kick_override, &wait_phone, &err))
        return 1;
    (void)profile;
    memset(&dummy, 0, sizeof(dummy));
    memset(&state, 0, sizeof(state));
    memset(&links, 0, sizeof(links));
    memset(&bind_ad, 0, sizeof(bind_ad));
    nsu_network_links(&links);
    pick_bind_adapter(&links, adapter_choice, &bind_ad);
    if (!check_campus_env(bind_ad.index ? &bind_ad : NULL))
        return 1;
    /* Pure read-only inspect: Check + GetInfo only, needs no account/password */
    int r = nsu_connect(&dummy, NSU_ACTION_INSPECT, NULL, bind_ad.index ? &bind_ad : NULL, NULL, &state);
    if (r != NSU_RESULT_OK) {
        fprintf(stderr, "%s\n", nsu_error);
        return r;
    }
    printf("状态：%s\n", state.selected == 1 ? "已上线" : (state.selected == 0 ? "未上线" : "未知"));
    if (state.name[0]) printf("姓名：%s\n", state.name);
    if (state.package[0]) printf("套餐：%s\n", state.package);
    return 0;
}

static int cmd_check(void) {
    NsuLinks links;
    NsuAdapter bind_ad;
    NsuSessionState state;
    NsuConfig dummy;
    memset(&dummy, 0, sizeof(dummy));
    memset(&state, 0, sizeof(state));
    memset(&links, 0, sizeof(links));
    memset(&bind_ad, 0, sizeof(bind_ad));
    nsu_network_links(&links);
    pick_bind_adapter(&links, 0, &bind_ad);
    if (!check_campus_env(bind_ad.index ? &bind_ad : NULL))
        return 1;
    int r = nsu_connect(&dummy, NSU_ACTION_CHECK_ONLY, NULL, bind_ad.index ? &bind_ad : NULL, NULL, &state);
    if (r == 0)
        printf("校园网接口检查通过\n");
    else
        fprintf(stderr, "%s\n", nsu_error);
    return r;
}

static int cmd_plans(int argc, char **argv) {
    const char *profile = NULL, *package = NULL;
    int adapter_choice = 0, kick_override = -1, wait_phone = 0, err = 0;
    if (!parse_flags(argc, argv, 2, &profile, &package, &adapter_choice, &kick_override, &wait_phone, &err))
        return 1;
    NsuConfig c;
    if (!load_target_config(profile, &c, NULL)) {
        if (!profile) fprintf(stderr, "尚未配置账号\n");
        nsu_secure_zero(&c, sizeof(c));
        return 2;
    }
    NsuLinks links;
    NsuAdapter bind_ad;
    memset(&links, 0, sizeof(links));
    memset(&bind_ad, 0, sizeof(bind_ad));
    nsu_network_links(&links);
    pick_bind_adapter(&links, adapter_choice, &bind_ad);
    if (!check_campus_env(bind_ad.index ? &bind_ad : NULL)) {
        nsu_secure_zero(&c, sizeof(c));
        return 1;
    }
    char pkgs[64][512];
    int count = 0;
    NsuSessionState st;
    memset(&st, 0, sizeof(st));
    int r = nsu_login_list_packages(&c, pkgs, 64, &count, &st, 1);
    if (r != NSU_RESULT_OK) {
        fprintf(stderr, "%s\n", nsu_error);
        nsu_secure_zero(&c, sizeof(c));
        return r;
    }
    if (count == 0) {
        printf("该账号未查询到可用套餐\n");
    } else {
        printf("可用套餐（共 %d 个）：\n", count);
        for (int i = 0; i < count; i++)
            printf("  %d. %s\n", i + 1, pkgs[i]);
    }
    nsu_secure_zero(&c, sizeof(c));
    return 0;
}

static int cmd_adapters(void) {
    NsuLinks links;
    memset(&links, 0, sizeof(links));
    if (!nsu_network_links(&links)) {
        fprintf(stderr, "无法读取网卡状态\n");
        return 1;
    }
    const NsuAdapter *items[2] = {&links.wired, &links.wifi};
    const char *names[2] = {"网线", "Wi-Fi"};
    const int up[2] = {links.wired_connected, links.wifi_connected};
    for (int i = 0; i < 2; i++) {
        const NsuAdapter *a = items[i];
        if (a->index)
            printf("%s：%s  IP %s  MAC %s  接口 %s\n", names[i], up[i] ? "链路正常" : "链路未就绪",
                   a->ip, a->mac, a->name[0] ? a->name : "-");
        else if (up[i])
            printf("%s：等待 IPv4 地址\n", names[i]);
        else
            printf("%s：未连接\n", names[i]);
    }
    return 0;
}

/* ------------------------------------------------------------ config */

static int cmd_config_list(void) {
    CliVault v;
    vault_load(&v);
    if (v.slot_count == 0) {
        printf("尚未保存任何账号槽位\n");
        return 0;
    }
    for (int i = 0; i < v.slot_count; i++) {
        char label[800];
        profile_label(&v, &v.slots[i].cfg, label, sizeof(label));
        int is_active = strcmp(v.slots[i].slot_id, v.active) == 0;
        printf("[%c] %d  %s\n", is_active ? '*' : ' ', i + 1, label);
    }
    return 0;
}

static int cmd_config_show(const char *profile) {
    NsuConfig c;
    CliVault v;
    if (!load_target_config(profile, &c, &v)) {
        if (!profile) fprintf(stderr, "尚未配置账号\n");
        nsu_secure_zero(&c, sizeof(c));
        return 2;
    }
    printf("账号：%s\n", c.account);
    const char *nm = vault_name_for(&v, c.account);
    if (nm[0]) printf("姓名：%s\n", nm);
    if (c.package[0]) printf("套餐：%s\n", c.package);
    else if (c.provider[0]) printf("运营商：%s\n", c.provider);
    printf("密码：已加密保存（不回显）\n");
    nsu_secure_zero(&c, sizeof(c));
    return 0;
}

static int provider_valid_or_empty(const char *p) {
    return !p[0] || !strcmp(p, "移动") || !strcmp(p, "联通") || !strcmp(p, "电信");
}

static int cmd_config_set(int argc, char **argv) {
    NsuConfig def_cfg;
    memset(&def_cfg, 0, sizeof(def_cfg));
    int have_def = nsu_config_load(&def_cfg);
    char account[256] = "", password[256] = "", provider[16] = "", package[512] = "", slot_arg[32] = "";
    int account_set = 0, password_set = 0, slot_set = 0;
    (void)have_def;

    for (int i = 3; i < argc; i++) {
        const char *arg = argv[i];
        const char *val = NULL;
        char key[32];
        const char *eq = strchr(arg, '=');
        if (!strncmp(arg, "--", 2) && eq) {
            size_t klen = (size_t)(eq - arg);
            if (klen >= sizeof(key)) klen = sizeof(key) - 1;
            memcpy(key, arg, klen);
            key[klen] = '\0';
            val = eq + 1;
        } else {
            strncpy(key, arg, sizeof(key) - 1);
            key[sizeof(key) - 1] = '\0';
            if (i + 1 >= argc) {
                fprintf(stderr, "选项 %s 缺少参数\n", key);
                return 1;
            }
            val = argv[++i];
        }
        if (!strcmp(key, "--account")) { strncpy(account, val, 255); account_set = 1; }
        else if (!strcmp(key, "--password")) { strncpy(password, val, 255); password_set = 1; }
        else if (!strcmp(key, "--provider")) { strncpy(provider, val, 15); }
        else if (!strcmp(key, "--package")) { strncpy(package, val, 511); }
        else if (!strcmp(key, "--slot")) { strncpy(slot_arg, val, 31); slot_set = 1; }
        else {
            fprintf(stderr, "未知选项：%s\n", key);
            return 1;
        }
    }
    if (!account_set) {
        if (have_def && def_cfg.account[0]) strncpy(account, def_cfg.account, sizeof(account) - 1);
        else { fprintf(stderr, "请通过 --account 指定非空校园网账号\n"); nsu_secure_zero(&def_cfg, sizeof(def_cfg)); return 1; }
    }
    /* Only inherit provider/package from default config when editing the same account */
    if (have_def && strcmp(def_cfg.account, account) == 0) {
        int has_p_flag = 0, has_pkg_flag = 0;
        for (int i = 3; i < argc; i++) {
            if (!strncmp(argv[i], "--provider", 10)) has_p_flag = 1;
            if (!strncmp(argv[i], "--package", 9)) has_pkg_flag = 1;
        }
        if (!has_p_flag) strncpy(provider, def_cfg.provider, sizeof(provider) - 1);
        if (!has_pkg_flag) strncpy(package, def_cfg.package, sizeof(package) - 1);
    }
    nsu_secure_zero(&def_cfg, sizeof(def_cfg));
    if (!provider_valid_or_empty(provider)) {
        fprintf(stderr, "--provider 只能为 移动、联通、电信 或留空\n");
        return 1;
    }
    if (slot_set && !slot_id_valid(slot_arg)) {
        fprintf(stderr, "--slot 只能包含 1-20 位字母或数字\n");
        return 1;
    }

    NsuConfig target;
    memset(&target, 0, sizeof(target));
    target.version = 1;
    strncpy(target.account, account, sizeof(target.account) - 1);
    strncpy(target.provider, provider, sizeof(target.provider) - 1);
    strncpy(target.package, package, sizeof(target.package) - 1);

    CliVault v;
    vault_load(&v);
    if (password_set && password[0]) {
        strncpy(target.password, password, sizeof(target.password) - 1);
    } else {
        /* Reuse saved password from the matching slot or default config */
        NsuConfig saved;
        int got = 0;
        memset(&saved, 0, sizeof(saved));
        if (nsu_config_load(&saved) && !strcmp(saved.account, target.account)) got = 1;
        if (!got) {
            for (int i = 0; i < v.slot_count; i++) {
                if (!strcmp(v.slots[i].cfg.account, target.account)) {
                    saved = v.slots[i].cfg;
                    got = 1;
                    break;
                }
            }
        }
        if (!got || !saved.password[0]) {
            fprintf(stderr, "首次配置该账号时必须通过 --password 指定密码\n");
            return 1;
        }
        strncpy(target.password, saved.password, sizeof(target.password) - 1);
        nsu_secure_zero(&saved, sizeof(saved));
    }

    /* Upsert matching vault slot (same account+provider+package as GUI ConfigSameProfile) */
    int slot_idx = -1;
    for (int i = 0; i < v.slot_count; i++) {
        if (!strcmp(v.slots[i].cfg.account, target.account) &&
            !strcmp(v.slots[i].cfg.provider, target.provider) &&
            !strcmp(v.slots[i].cfg.package, target.package)) {
            slot_idx = i;
            break;
        }
    }
    if (slot_idx < 0 && slot_set) slot_idx = vault_find_ref(&v, slot_arg);

    if (slot_idx < 0) {
        if (v.slot_count < MAX_SLOTS) {
            char new_id[24];
            do {
                make_slot_id(new_id, sizeof(new_id));
                int dup = 0;
                for (int i = 0; i < v.slot_count; i++)
                    if (!strcmp(v.slots[i].slot_id, new_id)) dup = 1;
                if (!dup) break;
            } while (1);
            snprintf(v.slots[v.slot_count].slot_id, 24, "%s", new_id);
            snprintf(v.slots[v.slot_count].file, sizeof(v.slots[v.slot_count].file),
                     "acct_%s.native", new_id);
            v.slot_count++;
            slot_idx = v.slot_count - 1;
        }
    }
    if (slot_idx < 0) {
        fprintf(stderr, "账号槽位数量已达上限或槽位创建失败，未保存配置\n");
        nsu_secure_zero(&target, sizeof(target));
        return 1;
    }
    snprintf(slot_arg, sizeof(slot_arg), "%s", v.slots[slot_idx].slot_id);
    snprintf(v.slots[slot_idx].file, sizeof(v.slots[slot_idx].file), "acct_%s.native", slot_arg);
    v.slots[slot_idx].cfg = target;
    v.slots[slot_idx].loaded = 1;
    /* Write slot file and index first; only publish config.native after both succeed so a disk
     * failure never leaves config.native ahead of a stale slot list. */
    if (!nsu_config_save_named(v.slots[slot_idx].file, &target)) {
        fprintf(stderr, "槽位配置写入失败：%s\n", nsu_error);
        nsu_secure_zero(&target, sizeof(target));
        return 1;
    }
    snprintf(v.active, sizeof(v.active), "%s", slot_arg);
    if (!vault_save_index(&v)) {
        if (nsu_error[0]) fprintf(stderr, "账号索引写入失败：%s\n", nsu_error);
        else fprintf(stderr, "账号索引写入失败，请检查磁盘空间或目录权限\n");
        nsu_secure_zero(&target, sizeof(target));
        return 1;
    }
    if (!nsu_config_save(&target)) {
        fprintf(stderr, "当前配置写入失败：%s\n", nsu_error);
        nsu_secure_zero(&target, sizeof(target));
        return 1;
    }
    nsu_reset_session();
    nsu_secure_zero(&target, sizeof(target));
    printf("账号配置已加密保存并设为当前激活配置\n");
    return 0;
}

static int cmd_config_use(const char *ref) {
    if (!ref || !ref[0]) {
        fprintf(stderr, "用法：nsu config use <槽位ID或序号>\n");
        return 1;
    }
    CliVault v;
    vault_load(&v);
    int idx = vault_find_ref(&v, ref);
    if (idx < 0) {
        fprintf(stderr, "找不到指定槽位：%s（可用 nsu config list 查看）\n", ref);
        return 1;
    }
    NsuConfig cfg = v.slots[idx].cfg;
    snprintf(v.active, sizeof(v.active), "%s", v.slots[idx].slot_id);
    if (!vault_save_index(&v)) {
        if (nsu_error[0]) fprintf(stderr, "账号索引写入失败：%s\n", nsu_error);
        else fprintf(stderr, "账号索引写入失败，请检查磁盘空间或目录权限\n");
        nsu_secure_zero(&cfg, sizeof(cfg));
        return 1;
    }
    if (!nsu_config_save(&cfg)) {
        fprintf(stderr, "%s\n", nsu_error);
        nsu_secure_zero(&cfg, sizeof(cfg));
        return 1;
    }
    nsu_secure_zero(&cfg, sizeof(cfg));
    nsu_reset_session();
    char label[800];
    profile_label(&v, &v.slots[idx].cfg, label, sizeof(label));
    printf("已切换到 %s\n", label);
    return 0;
}

static int cmd_autostart(const char *sub) {
    if (!strcmp(sub, "status")) {
        int s = nsu_autostart_status();
        printf("%s\n", s == 1 ? "已注册开机自启" : (s == 0 ? "未注册开机自启" : "自启状态未知"));
        return s < 0 ? 1 : 0;
    }
    if (!strcmp(sub, "install")) {
        NsuConfig c;
        int ok_cfg = nsu_config_load(&c);
        nsu_secure_zero(&c, sizeof(c));
        if (!ok_cfg) {
            fprintf(stderr, "请先配置账号再注册开机自启\n");
            return 2;
        }
        if (!nsu_autostart_set(1)) {
            fprintf(stderr, "%s\n", nsu_error);
            return 1;
        }
        printf("开机自启已注册\n");
        return 0;
    }
    if (!strcmp(sub, "uninstall")) {
        if (!nsu_autostart_set(0)) {
            fprintf(stderr, "%s\n", nsu_error);
            return 1;
        }
        printf("开机自启已卸载\n");
        return 0;
    }
    fprintf(stderr, "用法：nsu autostart status|install|uninstall\n");
    return 1;
}

int main(int argc, char **argv) {
#ifdef _WIN32
    /* Convert UTF-16 command line arguments to UTF-8 argv so Chinese inputs parse correctly. */
    {
        int wargc = 0;
        LPWSTR *wargv = CommandLineToArgvW(GetCommandLineW(), &wargc);
        if (wargv && wargc > 0) {
            char **uargv = (char **)calloc((size_t)wargc + 1u, sizeof(char *));
            if (uargv) {
                int ok = 1;
                for (int i = 0; i < wargc; i++) {
                    int n = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, NULL, 0, NULL, NULL);
                    uargv[i] = n > 0 ? (char *)malloc((size_t)n) : NULL;
                    if (!uargv[i] || WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, uargv[i], n, NULL, NULL) != n) {
                        ok = 0;
                        break;
                    }
                }
                if (ok) { argc = wargc; argv = uargv; }
                else {
                    for (int i = 0; i < wargc; i++) free(uargv[i]);
                    free(uargv);
                }
            }
        }
        if (wargv) LocalFree(wargv);
    }
#endif
    if (argc < 2) {
        usage();
        return 0;
    }
    if (!strcmp(argv[1], "--help") || !strcmp(argv[1], "-h") || !strcmp(argv[1], "help")) {
        usage();
        return 0;
    }
    if (!strcmp(argv[1], "--version") || !strcmp(argv[1], "-V") || !strcmp(argv[1], "version")) {
        printf("nsu %s\n", nsu_version());
        return 0;
    }
    int rc = 1;
    if (!strcmp(argv[1], "login") || !strcmp(argv[1], "online")) {
        rc = cmd_login(argc, argv);
    } else if (!strcmp(argv[1], "logout") || !strcmp(argv[1], "offline")) {
        rc = cmd_logout(argc, argv);
    } else if (!strcmp(argv[1], "status")) {
        rc = cmd_status(argc, argv);
    } else if (!strcmp(argv[1], "check")) {
        rc = cmd_check();
    } else if (!strcmp(argv[1], "plans") || !strcmp(argv[1], "packages")) {
        rc = cmd_plans(argc, argv);
    } else if (!strcmp(argv[1], "adapters")) {
        rc = cmd_adapters();
    } else if (!strcmp(argv[1], "config")) {
        if (argc >= 3 && !strcmp(argv[2], "list"))
            rc = cmd_config_list();
        else if (argc >= 3 && !strcmp(argv[2], "show")) {
            const char *profile = NULL;
            for (int i = 3; i + 1 < argc; i++)
                if (!strcmp(argv[i], "--profile")) profile = argv[i + 1];
            rc = cmd_config_show(profile);
        } else if (argc >= 3 && !strcmp(argv[2], "set")) {
            rc = cmd_config_set(argc, argv);
        } else if (argc >= 4 && !strcmp(argv[2], "use")) {
            rc = cmd_config_use(argv[3]);
        } else {
            fprintf(stderr, "用法：nsu config list|show|set|use\n");
            rc = 1;
        }
    } else if (!strcmp(argv[1], "autostart")) {
        rc = cmd_autostart(argc >= 3 ? argv[2] : "");
    } else if (!strcmp(argv[1], "self-test")) {
        rc = nsu_core_tests();
    } else {
        usage();
        rc = 1;
    }
    return rc;
}
