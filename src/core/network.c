#include "core.h"
#include <ctype.h>
#ifdef _WIN32
#include <windows.h>
#endif

static NsuTransport cached_portal;
static int cached_portal_valid;
static char cached_account[256];
static int kick_on_full_flag = 0;

void nsu_set_kick_on_full(int enabled) { kick_on_full_flag = enabled ? 1 : 0; }

/* Clear in-memory portal cookies after account edits; credentials and cookies are never persisted here. */
void nsu_reset_session(void) {
    nsu_secure_zero(&cached_portal, sizeof(cached_portal));
    nsu_secure_zero(cached_account, sizeof(cached_account));
    cached_portal_valid = 0;
}

void nsu_test_only_reset_session(void) { nsu_reset_session(); }

static const char **test_replies;
static const char **test_actions;
static int test_index, test_count, test_mismatch;
static int test_action = NSU_ACTION_CONNECT;
static const NsuAdapter *test_selected, *test_wifi;
static const char *test_close_ip_expected;
static uint64_t test_clock;

/* Run the offline-test fixtures or the direct socket transport. */
static int request(NsuTransport *conn, const char *body, NsuJson *j) {
    if (test_replies) {
        char expected[96];
        const char *reply;
        if (test_index >= test_count) {
            test_mismatch = 1;
            return NSU_RESULT_PHONE;
        }
        snprintf(expected, sizeof(expected), "\"DoWhat\":\"%s\"", test_actions[test_index]);
        if (!strstr(body, expected))
            test_mismatch = 1;
        if (!strcmp(test_actions[test_index], "CloseNet")) {
            NsuJson *sent = (NsuJson *)calloc(1, sizeof(NsuJson));
            const char *sent_ip;
            if (!sent || !nsu_json_parse(sent, body))
                test_mismatch = 1;
            else {
                sent_ip = nsu_json_str(sent, nsu_json_prop(sent, 1, "IP"));
                if (test_close_ip_expected ? strcmp(sent_ip, test_close_ip_expected) != 0 : !*sent_ip)
                    test_mismatch = 1;
            }
            free(sent);
        }
        reply = test_replies[test_index++];
        if (!reply)
            return NSU_RESULT_FAILED; /* NULL fixtures represent a transport failure. */
        if (!nsu_json_parse(j, reply)) {
            test_mismatch = 1;
            return NSU_RESULT_PHONE;
        }
        return nsu_phone_message(j) ? NSU_RESULT_PHONE : NSU_RESULT_OK;
    }
    {
        char *reply = (char *)calloc(65536, 1);
        int result = NSU_RESULT_FAILED;
        if (reply && nsu_portal_post(conn, body, reply, 65536) && nsu_json_parse(j, reply) &&
            nsu_json_prop(j, 1, "Result"))
            result = nsu_phone_message(j) ? NSU_RESULT_PHONE : NSU_RESULT_OK;
        if (reply) {
            nsu_secure_zero(reply, 65536);
            free(reply);
        }
        return result;
    }
}

#ifdef _WIN32
static volatile LONG g_inspect_cancel;
static void set_inspect_cancel(int v) { InterlockedExchange(&g_inspect_cancel, v ? 1 : 0); }
static int get_inspect_cancel(void) { return (int)InterlockedCompareExchange(&g_inspect_cancel, 0, 0); }
static volatile LONG g_connect_cancel;
static void set_connect_cancel(int v) { InterlockedExchange(&g_connect_cancel, v ? 1 : 0); }
static int get_connect_cancel(void) { return (int)InterlockedCompareExchange(&g_connect_cancel, 0, 0); }
#else
static volatile int g_inspect_cancel;
static void set_inspect_cancel(int v) { __atomic_store_n(&g_inspect_cancel, v, __ATOMIC_SEQ_CST); }
static int get_inspect_cancel(void) { return __atomic_load_n(&g_inspect_cancel, __ATOMIC_SEQ_CST); }
static volatile int g_connect_cancel;
static void set_connect_cancel(int v) { __atomic_store_n(&g_connect_cancel, v, __ATOMIC_SEQ_CST); }
static int get_connect_cancel(void) { return __atomic_load_n(&g_connect_cancel, __ATOMIC_SEQ_CST); }
#endif

void nsu_cancel_inspect(void) { set_inspect_cancel(1); }
void nsu_cancel_connect(void) { set_connect_cancel(1); }
void nsu_reset_connect_cancel(void) { set_connect_cancel(0); }

static int get_any_cancel(void) { return get_inspect_cancel() || get_connect_cancel(); }

/* Returns 1 when full sleep completed, 0 when cancelled. Sleeps in <=100ms chunks so quitting
 * the app never waits through long 3s/20s retry pauses. */
static int pause_ms(unsigned ms, int cancellable) {
    (void)cancellable;
    if (get_any_cancel())
        return 0;
    if (test_replies) {
        test_clock += ms;
        return get_any_cancel() ? 0 : 1;
    }
    unsigned done_ms = 0;
    while (done_ms < ms) {
        unsigned chunk = (ms - done_ms > 100u) ? 100u : (ms - done_ms);
        if (get_any_cancel())
            return 0;
        nsu_sleep_ms(chunk);
        done_ms += chunk;
    }
    return get_any_cancel() ? 0 : 1;
}

static uint64_t network_ticks(void) { return test_replies ? test_clock : nsu_tick_ms(); }

/* Pick the session IP recorded by the portal (NAT/router IP), never assume the local NIC IP matches. */
static void close_ip_from_info(NsuJson *j, const NsuAdapter *fallback, char *out, size_t cap) {
    int data = nsu_json_prop(j, 1, "Data"), oia = nsu_json_prop(j, data, "OIA");
    const char *dip = nsu_json_str(j, nsu_json_prop(j, data, "IP"));
    const char *ip = "";
    out[0] = '\0';
    /* Prefer the current session's own Data.IP (portal/router IP under NAT) over OIA[0], which
     * may belong to another online device. Only fall back to OIA[0] when Data.IP is absent. */
    if (dip && *dip)
        ip = dip;
    else if (j->n[oia].type == NSU_JSON_ARR && j->n[oia].child)
        ip = nsu_json_str(j, nsu_json_prop(j, j->n[oia].child, "IP"));
    if (*ip)
        nsu_strlcpy(out, ip, cap);
    else if (fallback && fallback->ip[0])
        nsu_strlcpy(out, fallback->ip, cap);
}

/* 0 = explicit contradiction with target config; 1 = no contradiction (fresh Login already verified target). */
static int online_package_matches(NsuJson *j, const NsuConfig *c) {
    int data = nsu_json_prop(j, 1, "Data"), oia = nsu_json_prop(j, data, "OIA");
    const char *ip = nsu_json_str(j, nsu_json_prop(j, data, "IP"));
    int node = 0, n;
    if (j->n[oia].type == NSU_JSON_ARR) {
        for (n = j->n[oia].child; n; n = j->n[n].next) {
            if (!node) node = n;
            if (ip && *ip && !strcmp(ip, nsu_json_str(j, nsu_json_prop(j, n, "IP")))) {
                node = n;
                break;
            }
        }
    }
    if (node) {
        const char *yhm = nsu_json_str(j, nsu_json_prop(j, node, "YHM"));
        if (yhm && *yhm && strcmp(yhm, c->account) != 0)
            return 0;
        int po = nsu_json_prop(j, node, "Package");
        const char *pn = nsu_json_str(j, nsu_json_prop(j, po, "套餐名称"));
        if (pn && *pn && c->package[0] && strcmp(pn, c->package) != 0)
            return 0;
    }
    const char *dyhm = nsu_json_str(j, nsu_json_prop(j, data, "YHM"));
    if (dyhm && *dyhm && strcmp(dyhm, c->account) != 0)
        return 0;
    return 1;
}

/* 1 when portal reports max-online count MOC and OIA already occupies all slots. */
static int oia_full(NsuJson *j) {
    int data = nsu_json_prop(j, 1, "Data"), oia = nsu_json_prop(j, data, "OIA"),
        moc = nsu_json_prop(j, data, "MOC"), count = 0, i;
    int limit = nsu_json_integer(j, moc);
    if (limit <= 0 || j->n[oia].type != NSU_JSON_ARR)
        return 0;
    for (i = j->n[oia].child; i; i = j->n[i].next)
        count++;
    return count >= limit;
}

static void fill_status_info(NsuSessionState *status, NsuJson *j, int state) {
    if (!status) return;
    status->selected = state;
    status->other = -1;
    status->name[0] = '\0'; status->package[0] = '\0'; status->group[0] = '\0';
    status->package[0] = '\0';
    status->group[0] = '\0';
    if (j) {
        int data = nsu_json_prop(j, 1, "Data");
        const char *xm = nsu_json_str(j, nsu_json_prop(j, data, "XM"));
        const char *ug = nsu_json_str(j, nsu_json_prop(j, data, "UG"));
        const char *ip = nsu_json_str(j, nsu_json_prop(j, data, "IP"));
        int oia = nsu_json_prop(j, data, "OIA"), chosen = 0, node;
        if (xm && *xm) nsu_strlcpy(status->name, xm, sizeof(status->name));
        if (ug && *ug) nsu_strlcpy(status->group, ug, sizeof(status->group));
        if (j->n[oia].type == NSU_JSON_ARR) {
            for (node = j->n[oia].child; node; node = j->n[node].next) {
                const char *oip = nsu_json_str(j, nsu_json_prop(j, node, "IP"));
                if (!chosen) chosen = node;
                if (ip && *ip && oip && !strcmp(ip, oip)) { chosen = node; break; }
            }
        }
        if (chosen) {
            int po = nsu_json_prop(j, chosen, "Package");
            const char *pn = nsu_json_str(j, nsu_json_prop(j, po, "套餐名称"));
            if (pn && *pn) nsu_strlcpy(status->package, pn, sizeof(status->package));
        }
    }
}

/* Bounded login/logout/inspect protocol; no local MAC or local-IP identity matching. */
int nsu_connect(const NsuConfig *c, int action, NsuProgress progress, const NsuAdapter *selected,
                const NsuAdapter *old_wifi, NsuSessionState *status) {
    NsuTransport *conn = (NsuTransport *)calloc(1, sizeof(NsuTransport));
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    int r = NSU_RESULT_FAILED, i, state;
    int waiting = 0, disconnect_sent = 0;
    int check_only = action == NSU_ACTION_CHECK_ONLY;
    int inspect_only = action == NSU_ACTION_INSPECT, authenticated = 0;
    int phone_retry = action == NSU_ACTION_PHONE_RETRY;
    int force_relogin = (action == NSU_ACTION_RELOGIN);
    int opened_here = 0;
    int offline_checks = 0;
    uint64_t until;
    char encrypted[4096], qname[1600], qpass[25000], body[30000], package[512], qpackage[3100],
        token[4096], qtoken[25000], close_ip[64];
    (void)old_wifi;
    memset(close_ip, 0, sizeof(close_ip));
    if (!inspect_only) set_inspect_cancel(0);
    nsu_set_error("无法连接，请稍后再试");
    if (status) {
        status->selected = status->other = -1;
        status->name[0] = '\0'; status->package[0] = '\0'; status->group[0] = '\0';
        status->fresh_login = 0;
    }
    if (!j || !conn)
        goto done;
    if (selected)
        conn->adapter = *selected; /* socket routing hint only; never compared against portal MAC */
    if (force_relogin) nsu_reset_session();
    if (!inspect_only && !force_relogin && !test_replies && cached_portal_valid &&
        (!strcmp(cached_account, c->account) || action == NSU_ACTION_DISCONNECT) &&
        nsu_same_adapter(&cached_portal.adapter, &conn->adapter)) {
        nsu_secure_zero(conn, sizeof(*conn));
        *conn = cached_portal;
    }
    if (!check_only && progress)
        progress(NSU_STAGE_CHECKING);
    until = network_ticks() + (check_only ? 0 : ((inspect_only || phone_retry) ? 8000 : 180000));
authenticate:
    do {
        if (get_connect_cancel() || (inspect_only && get_inspect_cancel())) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
        if (!test_replies && !conn->adapter.index) {
            NsuLinks links;
            memset(&links, 0, sizeof(links));
            if (nsu_network_links(&links)) {
                nsu_pick_route_adapter(&links, &conn->adapter);
            }
        }
        r = request(conn, "{\"DoWhat\":\"Check\"}", j);
        if (r != NSU_RESULT_FAILED)
            break;
        if (get_connect_cancel() || (inspect_only && get_inspect_cancel())) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
        if (!check_only && !inspect_only && !waiting) {
            waiting = 1;
            if (progress)
                progress(NSU_STAGE_WAITING);
        }
        if (network_ticks() >= until) {
            if (!check_only && !inspect_only)
                nsu_strlcpy(nsu_error, "连接校园网认证服务超时，请检查网络连接后重试",
                            NSU_ERROR_CAP);
            goto done;
        }
        if (!pause_ms((inspect_only || phone_retry) ? 800 : 3000, 1)) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
    } while (1);
    if (r)
        goto done;
    if (check_only)
        goto done;
    if (progress)
        progress(NSU_STAGE_READY);
    int check_ok = nsu_json_success(j);
    /* CONNECT/RELOGIN always perform a fresh password Login even when Check returns Result:true
     * ("已上线IP，免认证" or "已登录IP，免认证"), because that IP's auth context may belong to another
     * account. Login itself never kicks an online session off. DISCONNECT never needs Login. */
    if (!inspect_only && action != NSU_ACTION_DISCONNECT && action != NSU_ACTION_PHONE_RETRY &&
        (action == NSU_ACTION_CONNECT || action == NSU_ACTION_RELOGIN || !check_ok || force_relogin)) {
        if (!strcmp(nsu_json_str(j, nsu_json_prop(j, 1, "Result")), "needQRLogin")) {
            nsu_strlcpy(nsu_error, "校园网要求扫码验证，请打开 http://2.2.2.2/ 手动完成", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (!nsu_des_password_hex(c->account, c->password, encrypted, sizeof(encrypted)) ||
            !nsu_json_quote(c->account, qname, sizeof(qname)) ||
            !nsu_json_quote(encrypted, qpass, sizeof(qpass))) {
            r = NSU_RESULT_FAILED;
            goto done;
        }
        snprintf(body, sizeof(body), "{\"DoWhat\":\"Login\",\"username\":%s,\"password\":%s,\"remember\":false}",
                 qname, qpass);
        r = request(conn, body, j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            const char *lmsg = nsu_json_str(j, nsu_json_prop(j, 1, "Message"));
            if (lmsg && *lmsg)
                snprintf(nsu_error, NSU_ERROR_CAP, "%s", lmsg);
            else
                nsu_strlcpy(nsu_error, "用户名或密码不正确", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (status) status->fresh_login = 1;
    }
    if (!inspect_only) authenticated = 1;
    r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
    if (r)
        goto done;
    state = nsu_online(j);
    if (!nsu_json_success(j) || state < 0) {
        if (inspect_only && !check_ok) {
            fill_status_info(status, NULL, 0);
            r = NSU_RESULT_OK;
            goto done;
        }
        r = NSU_RESULT_FAILED;
        goto done;
    }
    fill_status_info(status, j, state);
    /* Status inspection authenticates the portal if needed, but never changes network sessions. */
    if (inspect_only)
        goto done;
    /* Auto-connect with an IP already online: never blindly adopt another account's session.
     * Password Login above verified c->account; if the online session explicitly conflicts on
     * account/package, force RELOGIN (CloseNet current IP session, fresh Login, OpenNet) once. */
    if (state == 1 && action == NSU_ACTION_CONNECT && !force_relogin && !online_package_matches(j, c)) {
        force_relogin = 1;
        nsu_reset_session();
    }
    if (action == NSU_ACTION_DISCONNECT || (force_relogin && state == 1)) {
        if (state == 0)
            goto done;
        if (disconnect_sent) {
            if (++offline_checks >= 5) {
                nsu_strlcpy(nsu_error, "校园网尚未确认下线，请在网页检查后重试", NSU_ERROR_CAP);
                r = NSU_RESULT_FAILED;
                goto done;
            }
            if (!pause_ms(1000, inspect_only)) {
                r = NSU_RESULT_BUSY;
                goto done;
            }
            goto authenticate;
        }
        close_ip_from_info(j, &conn->adapter, close_ip, sizeof(close_ip));
        if (close_ip[0]) {
            char quoted_ip[128];
            if (!nsu_json_quote(close_ip, quoted_ip, sizeof(quoted_ip))) {
                r = NSU_RESULT_FAILED;
                goto done;
            }
            snprintf(body, sizeof(body), "{\"DoWhat\":\"CloseNet\",\"IP\":%s}", quoted_ip);
        } else {
            nsu_strlcpy(body, "{\"DoWhat\":\"CloseNet\"}", sizeof(body));
        }
        r = request(conn, body, j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            nsu_strlcpy(nsu_error, "校园网拒绝下线，请在网页检查后重试", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        disconnect_sent = 1;
        if (action == NSU_ACTION_DISCONNECT) {
            /* Confirm offline via GetInfo only; never loop back to Check every second. */
            for (i = 0; i < 5; i++) {
                if (!pause_ms(1000, 1)) {
                    r = NSU_RESULT_BUSY;
                    goto done;
                }
                r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
                if (r)
                    goto done;
                if (nsu_online(j) == 0) {
                    fill_status_info(status, j, 0);
                    r = NSU_RESULT_OK;
                    goto done;
                }
            }
            fill_status_info(status, j, nsu_online(j) == 1 ? 1 : 0);
            nsu_strlcpy(nsu_error, "校园网尚未确认下线，请在网页检查后重试", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (!pause_ms(1000, inspect_only)) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
        goto authenticate;
    }
    if (state == 1)
        goto done;
    if (kick_on_full_flag && oia_full(j)) {
        /* Device slots are all occupied: take one online device offline (prefer an IP other than our
         * current Data.IP), refresh GetInfo, then open. */
        int data = nsu_json_prop(j, 1, "Data"), oia = nsu_json_prop(j, data, "OIA");
        const char *dip = nsu_json_str(j, nsu_json_prop(j, data, "IP"));
        char qip[128];
        close_ip[0] = '\0';
        for (int pass = 0; pass < 2 && !close_ip[0]; pass++) {
            for (int node = j->n[oia].child; node; node = j->n[node].next) {
                const char *kip = nsu_json_str(j, nsu_json_prop(j, node, "IP"));
                if (!kip || !*kip)
                    continue;
                if (pass == 0 && dip && *dip && strcmp(kip, dip) == 0)
                    continue;
                nsu_strlcpy(close_ip, kip, sizeof(close_ip));
                break;
            }
        }
        if (!close_ip[0])
            close_ip_from_info(j, &conn->adapter, close_ip, sizeof(close_ip));
        if (!nsu_json_quote(close_ip, qip, sizeof(qip))) {
            r = NSU_RESULT_FAILED;
            goto done;
        }
        snprintf(body, sizeof(body), "{\"DoWhat\":\"CloseNet\",\"IP\":%s}", qip);
        r = request(conn, body, j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            nsu_strlcpy(nsu_error, "设备已满员，自动下线一台在线设备失败，请在网页检查后重试",
                        NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (!pause_ms(1000, inspect_only)) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
        r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (nsu_online(j) == 1) {
            fill_status_info(status, j, 1);
            goto done;
        }
    }
    if (!nsu_package_name(j, c, package, sizeof(package))) {
        if (oia_full(j))
            nsu_strlcpy(nsu_error, "在线设备数已达上限", NSU_ERROR_CAP);
        else if (c->package[0])
            nsu_strlcpy(nsu_error, "未找到匹配的套餐，请重新获取并选择该账号下的具体套餐", NSU_ERROR_CAP);
        else
            nsu_strlcpy(nsu_error, "套餐未唯一匹配，请在账号配置下拉框中选择该账号的具体套餐后重试", NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    if (!nsu_json_quote(package, qpackage, sizeof(qpackage))) {
        r = NSU_RESULT_FAILED;
        goto done;
    }
    snprintf(body, sizeof(body), "{\"DoWhat\":\"OpenNet\",\"Package\":%s}", qpackage);
    r = request(conn, body, j);
    if (r)
        goto done;
    i = nsu_json_prop(j, 1, "Result");
    if (nsu_json_integer(j, i) == 192) {
        int seconds = 60, sec = nsu_json_prop(j, 1, "Sec");
        if (nsu_json_integer(j, sec) >= 0)
            seconds = nsu_json_integer(j, sec);
        if (seconds < 1)
            seconds = 1;
        if (seconds > 60)
            seconds = 60;
        if (strlen(nsu_json_str(j, nsu_json_prop(j, 1, "Token"))) >= sizeof(token) ||
            !strcmp(nsu_json_str(j, nsu_json_prop(j, 1, "Token")), "") ||
            !nsu_json_quote(nsu_json_str(j, nsu_json_prop(j, 1, "Token")), qtoken, sizeof(qtoken))) {
            r = NSU_RESULT_FAILED;
            goto done;
        }
        nsu_strlcpy(token, nsu_json_str(j, nsu_json_prop(j, 1, "Token")), sizeof(token));
        snprintf(body, sizeof(body), "{\"DoWhat\":\"ReConnect\",\"Token\":%s}", qtoken);
        until = network_ticks() + (uint64_t)seconds * 1000u;
        do {
            if (get_connect_cancel() || (inspect_only && get_inspect_cancel())) {
                r = NSU_RESULT_BUSY;
                goto done;
            }
            if (!pause_ms(2000, 1)) {
                r = NSU_RESULT_BUSY;
                goto done;
            }
            r = request(conn, body, j);
            if (r)
                goto done;
            if (nsu_json_success(j))
                break;
            if (strcmp(nsu_json_str(j, nsu_json_prop(j, 1, "Result")), "wait")) {
                r = NSU_RESULT_FAILED;
                goto done;
            }
        } while (network_ticks() < until);
    } else if (!nsu_json_success(j)) {
        const char *omsg = nsu_json_str(j, nsu_json_prop(j, 1, "Message"));
        if (omsg && *omsg)
            snprintf(nsu_error, NSU_ERROR_CAP, "%s", omsg);
        else if (oia_full(j))
            nsu_strlcpy(nsu_error, "设备已满员，门户拒绝上线，请先手动下线一台设备或开启满员踢下线", NSU_ERROR_CAP);
        else
            nsu_strlcpy(nsu_error, "上线请求被门户拒绝，请检查所选套餐是否有效或属于该账号", NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    opened_here = 1;
    for (i = 0; i < 10; i++) {
        if (get_connect_cancel() || (inspect_only && get_inspect_cancel())) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
        r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
        if (r)
            goto done;
        if (nsu_json_success(j) && nsu_online(j) == 1) {
            fill_status_info(status, j, 1);
            if (status && opened_here) status->fresh_login = 1;
            goto done;
        }
        if (!pause_ms(2000, inspect_only)) {
            r = NSU_RESULT_BUSY;
            goto done;
        }
    }
    r = NSU_RESULT_FAILED;
    nsu_strlcpy(nsu_error, "校园网尚未确认上线，请在网页检查后重试", NSU_ERROR_CAP);
done:
    if (inspect_only) set_inspect_cancel(0);
    if (status && r) {
        /* Keep last real GetInfo fields (selected/name/package/group) for UI display; only clear auth flag */
        status->fresh_login = 0;
    }
    if (r == NSU_RESULT_PHONE)
        nsu_phone_guidance(j);
    if (!test_replies && authenticated && conn) {
        nsu_secure_zero(&cached_portal, sizeof(cached_portal));
        cached_portal = *conn;
        nsu_strlcpy(cached_account, c->account, sizeof(cached_account));
        cached_portal_valid = 1;
    }
    if (conn) {
        nsu_secure_zero(conn, sizeof(*conn));
        free(conn);
    }
    if (j) {
        nsu_secure_zero(j, sizeof(*j));
        free(j);
    }
    nsu_secure_zero(encrypted, sizeof(encrypted));
    nsu_secure_zero(body, sizeof(body));
    nsu_secure_zero(qpass, sizeof(qpass));
    nsu_secure_zero(token, sizeof(token));
    nsu_secure_zero(qtoken, sizeof(qtoken));
    return r;
}

/* Fresh password Login, then read this account's KXTC packages and verified name from GetInfo.
 * Never sends OpenNet. When allow_session_switch is non-zero and this IP is still online under an
 * existing session (nsu_online == 1), closes that IP session first so GetInfo stops returning the
 * other account's KXTC/XM. */
int nsu_login_list_packages(const NsuConfig *c, char packages[][512], int max_count, int *count,
                            NsuSessionState *status, int allow_session_switch) {
    NsuTransport *conn = (NsuTransport *)calloc(1, sizeof(NsuTransport));
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    int r = NSU_RESULT_FAILED, authenticated = 0, n = 0, waiting = 0, z;
    uint64_t until;
    char encrypted[4096], qname[1600], qpass[25000], body[30000];
    if (count) *count = 0;
    if (status) {
        status->selected = status->other = -1;
        status->name[0] = '\0'; status->package[0] = '\0'; status->group[0] = '\0';
        status->fresh_login = 0;
    }
    if (packages) {
        for (z = 0; z < max_count; z++) packages[z][0] = '\0';
    }
    if (!c || !j || !conn) goto done;
    /* Explicit login must never reuse cached cookies or "IP already online" shortcuts. */
    nsu_reset_session();
    nsu_strlcpy(nsu_error, "无法登录校园网，请检查网络连接、账号及密码", NSU_ERROR_CAP);
    until = network_ticks() + 30000;
    do {
        if (!test_replies && !conn->adapter.index) {
            NsuLinks links;
            memset(&links, 0, sizeof(links));
            if (nsu_network_links(&links)) nsu_pick_route_adapter(&links, &conn->adapter);
        }
        r = request(conn, "{\"DoWhat\":\"Check\"}", j);
        if (r != NSU_RESULT_FAILED) break;
        if (!waiting) waiting = 1;
        if (network_ticks() >= until) {
            nsu_strlcpy(nsu_error, "连接校园网认证服务超时，请检查网络连接后重试", NSU_ERROR_CAP);
            goto done;
        }
        pause_ms(3000, 0);
    } while (1);
    if (r) goto done;
    /* Always send a fresh Login: portal Check returns "已上线IP，免认证" without checking password. */
    if (!nsu_des_password_hex(c->account, c->password, encrypted, sizeof(encrypted)) ||
        !nsu_json_quote(c->account, qname, sizeof(qname)) ||
        !nsu_json_quote(encrypted, qpass, sizeof(qpass))) {
        r = NSU_RESULT_FAILED;
        goto done;
    }
    snprintf(body, sizeof(body), "{\"DoWhat\":\"Login\",\"username\":%s,\"password\":%s,\"remember\":false}",
             qname, qpass);
    r = request(conn, body, j);
    if (r) goto done;
    if (!nsu_json_success(j)) {
        const char *msg = nsu_json_str(j, nsu_json_prop(j, 1, "Message"));
        if (msg && *msg)
            snprintf(nsu_error, NSU_ERROR_CAP, "登录失败：%s", msg);
        else
            nsu_strlcpy(nsu_error, "登录失败：请检查账号和密码是否正确", NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    authenticated = 1;
    r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
    if (r) goto done;
    if (!nsu_json_success(j)) {
        nsu_strlcpy(nsu_error, "登录成功，但获取套餐列表失败，请稍后重试", NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    int state = nsu_online(j);
    if (state == 1 && allow_session_switch) {
        /* This IP itself still has an online session (another user A or an old session): GetInfo keeps
         * returning that session's KXTC and XM. Close only this IP's session (never OpenNet here),
         * confirm offline, then re-run fresh Login so auth context and GetInfo belong to target B. */
        char close_ip[64], qip[128], cbody[512];
        memset(close_ip, 0, sizeof(close_ip));
        close_ip_from_info(j, &conn->adapter, close_ip, sizeof(close_ip));
        if (close_ip[0] && nsu_json_quote(close_ip, qip, sizeof(qip)))
            snprintf(cbody, sizeof(cbody), "{\"DoWhat\":\"CloseNet\",\"IP\":%s}", qip);
        else
            nsu_strlcpy(cbody, "{\"DoWhat\":\"CloseNet\"}", sizeof(cbody));
        r = request(conn, cbody, j);
        if (r != NSU_RESULT_OK) goto done;
        if (!nsu_json_success(j)) {
            nsu_strlcpy(nsu_error, "当前 IP 原在线会话下线失败，无法获取该账号套餐，请稍后重试", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        int released = 0;
        if (!pause_ms(800, 1)) { r = NSU_RESULT_BUSY; goto done; }
        for (int attempt = 0; attempt < 6; attempt++) {
            r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
            if (r) goto done;
            if (!nsu_json_success(j)) {
                nsu_strlcpy(nsu_error, "查询下线状态失败，无法获取该账号套餐", NSU_ERROR_CAP);
                r = NSU_RESULT_FAILED;
                goto done;
            }
            if (nsu_online(j) == 0) { released = 1; break; }
            if (!pause_ms(1000, 1)) { r = NSU_RESULT_BUSY; goto done; }
        }
        if (!released) {
            nsu_strlcpy(nsu_error, "当前 IP 下线尚未确认，请稍后重新获取套餐", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        /* Re-run fresh Login (body above still holds the exact Login JSON, not overwritten). */
        r = request(conn, body, j);
        if (r) goto done;
        if (!nsu_json_success(j)) {
            const char *msg = nsu_json_str(j, nsu_json_prop(j, 1, "Message"));
            if (msg && *msg)
                snprintf(nsu_error, NSU_ERROR_CAP, "登录失败：%s", msg);
            else
                nsu_strlcpy(nsu_error, "登录失败：请检查账号和密码是否正确", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
        if (r) goto done;
        if (!nsu_json_success(j) || nsu_online(j) != 0) {
            nsu_strlcpy(nsu_error, "登录成功，但获取套餐上下文失败，请稍后重试", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        state = 0;
    }
    fill_status_info(status, j, -1);
    if (status) {
        /* XM and KXTC are now verified to belong to the freshly authenticated account: this IP is
         * offline (state == 0) or caller confirmed the online session already belongs to c. */
        status->selected = -1;
        status->package[0] = '\0';
        status->fresh_login = 1;
    }
    if (packages && max_count > 0) {
        int data = nsu_json_prop(j, 1, "Data"), kxtc = nsu_json_prop(j, data, "KXTC");
        if (kxtc > 0 && j->n[kxtc].type == NSU_JSON_ARR) {
            for (int node = j->n[kxtc].child; node && n < max_count; node = j->n[node].next) {
                const char *nm = nsu_json_str(j, nsu_json_prop(j, node, "套餐名称"));
                int dup = 0;
                if (!nm || !*nm || strlen(nm) >= 512) continue;
                for (int q = 0; q < n; q++)
                    if (!strcmp(packages[q], nm)) { dup = 1; break; }
                if (dup) continue;
                nsu_strlcpy(packages[n], nm, 512);
                n++;
            }
        }
    }
    if (count) *count = n;
    r = NSU_RESULT_OK;
done:
    if (status && r) {
        status->selected = status->other = -1;
        status->name[0] = '\0'; status->package[0] = '\0'; status->group[0] = '\0';
        status->fresh_login = 0;
    }
    if (r == NSU_RESULT_PHONE) nsu_phone_guidance(j);
    if (!test_replies && authenticated && conn) {
        nsu_secure_zero(&cached_portal, sizeof(cached_portal));
        cached_portal = *conn;
        nsu_strlcpy(cached_account, c->account, sizeof(cached_account));
        cached_portal_valid = 1;
    }
    if (conn) {
        nsu_secure_zero(conn, sizeof(*conn));
        free(conn);
    }
    if (j) {
        nsu_secure_zero(j, sizeof(*j));
        free(j);
    }
    nsu_secure_zero(encrypted, sizeof(encrypted));
    nsu_secure_zero(body, sizeof(body));
    nsu_secure_zero(qpass, sizeof(qpass));
    return r;
}

/* ------------------------------------------------------------ offline tests */

static int test_progress[8], test_progress_count;
static NsuSessionState test_session;

static void record_progress(int stage) {
    if (test_progress_count < 8)
        test_progress[test_progress_count] = stage;
    test_progress_count++;
}

static int scenario(const NsuConfig *c, const char **actions, const char **replies, int count, int expected) {
    int r;
    test_replies = replies;
    test_actions = actions;
    test_count = count;
    test_index = 0;
    test_mismatch = 0;
    test_clock = 0;
    test_progress_count = 0;
    test_close_ip_expected = NULL;
    r = nsu_connect(c, test_action, record_progress, test_selected, test_wifi, &test_session);
    test_replies = NULL;
    return r == expected && test_index == count && !test_mismatch;
}

static int scan_scenario(const NsuConfig *c, const char **actions, const char **replies, int count,
                         int expected, int exp_n, const char *exp_pkg0, int allow_switch,
                         const char *exp_name) {
    int r, ok, n = -1;
    char pkgs[8][512];
    NsuSessionState st = {-1, -1, {0}, {0}, {0}, 0};
    memset(pkgs, 0, sizeof(pkgs));
    test_replies = replies;
    test_actions = actions;
    test_count = count;
    test_index = 0;
    test_mismatch = 0;
    test_clock = 0;
    r = nsu_login_list_packages(c, pkgs, 8, &n, &st, allow_switch);
    test_replies = NULL;
    ok = (r == expected && test_index == count && !test_mismatch);
    if (ok && expected == NSU_RESULT_OK) {
        if (n != exp_n) ok = 0;
        if (exp_n > 0 && exp_pkg0 && strcmp(pkgs[0], exp_pkg0) != 0) ok = 0;
        if (st.selected != -1 || st.package[0] || !st.fresh_login) ok = 0;
        if (exp_name ? strcmp(st.name, exp_name) != 0 : st.name[0] != '\0') ok = 0;
    }
    memset(pkgs, 0, sizeof(pkgs));
    return ok;
}

int nsu_protocol_tests(void) {
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    NsuConfig c;
    char hex[256], q[128];
    int fail = 0;
    memset(&c, 0, sizeof(c));
    if (!j)
        return 1;
    fail += !nsu_json_parse(j, "{\"Result\":true}") || !nsu_json_success(j);
    fail += !nsu_json_parse(j, "{\"Result\":\"true\"}") || nsu_json_success(j);
    fail += nsu_json_parse(j, "{\"Result\":true}garbage");
    fail += nsu_json_parse(j, "{\"Result\":true,}");
    fail += !nsu_json_parse(j, "{\"Result\":true,\"Result\":false}") || nsu_json_success(j);
    fail += !nsu_json_parse(j, "{\"Message\":\"\\u624b\\u673a\\u9a8c\\u8bc1\"}") || !nsu_phone_message(j);
    fail += !nsu_json_parse(j, "{\"Message\":\"&#25163;&#26426;&nbsp;&#39564;&#35777;\"}") ||
            !nsu_phone_message(j);
    nsu_json_parse(j, "{\"Message\":\"电话验证：请使用绑定手机 13800138000 拨打 <b>028-12345678</b> "
                      "完成验证\"}");
    nsu_phone_guidance(j);
    fail += !nsu_phone_message(j) || !strstr(nsu_error, "02864888500") ||
            strstr(nsu_error, "13800138000") != NULL || strstr(nsu_error, "028-12345678") != NULL;
    nsu_json_parse(j, "{\"Message\":\"phone verification\"}");
    nsu_phone_guidance(j);
    fail += !strstr(nsu_error, "02864888500");
    nsu_json_parse(j, "{\"Message\":\"Please Dial 028-99999999 now\"}");
    nsu_phone_guidance(j);
    fail += !strstr(nsu_error, "02864888500") || strstr(nsu_error, "028-99999999") != NULL;
    fail += !nsu_json_parse(j, "{\"Data\":{\"IP\":\"1\",\"OIA\":[{\"IP\":\"1\"}]}}") ||
            nsu_online(j) != 1;
    fail += !nsu_json_parse(j, "{\"Data\":{\"IP\":\"1\"}}") || nsu_online(j) != -1;
    fail += !nsu_json_quote("\"\\\n", q, sizeof(q)) || strcmp(q, "\"\\u0022\\u005c\\u000a\"") != 0;
    nsu_strlcpy(c.account, "2023123456", sizeof(c.account));
    nsu_strlcpy(c.password, "test123", sizeof(c.password));
    fail += !nsu_des_password_hex(c.account, c.password, hex, sizeof(hex));
    fail += strcmp(hex, "5005012e145e9cfe") != 0;
    {
        const char *yes = "{\"Result\":true}";
        const char *verify = "{\"Result\":false,\"Message\":\"phone verification\"}";
        const char *on = "{\"Result\":true,\"Data\":{\"IP\":\"1\",\"OIA\":[{\"IP\":\"1\"}]}}";
        const char *off = "{\"Result\":true,\"Data\":{\"IP\":\"1\",\"OIA\":[],\"MOC\":2,\"KXTC\":[{"
                          "\"\\u5957\\u9910\\u540d\\u79f0\":\"test\"}]}}";
        const char *a[] = {"Check", "Login", "GetInfo", "OpenNet", "ReConnect", "GetInfo"};
        const char *bl[] = {"Check", "Login"};
        const char *blg[] = {"Check", "Login", "GetInfo"};
        const char *r1l[] = {yes, yes, on};
        const char *r2[] = {"{\"Result\":false}", yes, off, yes, on};
        const char *a2[] = {"Check", "Login", "GetInfo", "OpenNet", "GetInfo"};
        const char *r3[] = {"{\"Result\":false}", yes, off, "{\"Result\":192,\"Token\":\"fixture\",\"Sec\":1}", yes,
                            on};
        const char *r4[] = {verify};
        const char *r5[] = {"{\"Result\":false}", verify};
        const char *r6[] = {yes, verify};
        const char *r7[] = {"{\"Result\":false}", yes, off, verify};
        nsu_strlcpy(c.provider, "test", sizeof(c.provider));
        test_action = NSU_ACTION_CONNECT;
        test_selected = test_wifi = NULL;
        fail += !scenario(&c, blg, r1l, 3, NSU_RESULT_OK);
        fail += test_progress_count != 2 || test_progress[0] != NSU_STAGE_CHECKING ||
                test_progress[1] != NSU_STAGE_READY;
        {
            const char *retry_actions[] = {"Check", "Check", "Check", "Login", "GetInfo", "OpenNet", "GetInfo"};
            const char *retry_replies[] = {NULL, NULL, "{\"Result\":false}", yes, off, yes, on};
            const char *timeout_actions[61];
            const char *timeout_replies[61];
            for (int t = 0; t < 61; t++) {
                timeout_actions[t] = "Check";
                timeout_replies[t] = NULL;
            }
            fail += !scenario(&c, retry_actions, retry_replies, 7, NSU_RESULT_OK);
            fail += test_progress_count != 3 || test_progress[0] != NSU_STAGE_CHECKING ||
                    test_progress[1] != NSU_STAGE_WAITING || test_progress[2] != NSU_STAGE_READY;
            fail += !scenario(&c, timeout_actions, timeout_replies, 61, NSU_RESULT_FAILED);
            fail += test_progress_count != 2 || test_progress[1] != NSU_STAGE_WAITING ||
                    !strstr(nsu_error, "超时");
        }
        fail += !scenario(&c, a2, r2, 5, NSU_RESULT_OK);
        fail += !scenario(&c, a, r3, 6, NSU_RESULT_OK);
        fail += !scenario(&c, a, r4, 1, NSU_RESULT_PHONE);
        fail += !scenario(&c, a, r5, 2, NSU_RESULT_PHONE);
        fail += !scenario(&c, bl, r6, 2, NSU_RESULT_PHONE);
        fail += !scenario(&c, a, r7, 4, NSU_RESULT_PHONE);
        {
            const char *r8[] = {"{\"Result\":false}", "{\"Result\":false}"};
            fail += !scenario(&c, a, r8, 2, NSU_RESULT_FAILED);
        }
        nsu_json_parse(j, off);
        nsu_strlcpy(c.package, "missing", sizeof(c.package));
        fail += nsu_package_name(j, &c, q, sizeof(q));
        c.package[0] = '\0';
        {
            NsuAdapter router_lan;
            memset(&router_lan, 0, sizeof(router_lan));
            router_lan.index = 4;
            nsu_strlcpy(router_lan.name, "en0", sizeof(router_lan.name));
            nsu_strlcpy(router_lan.ip, "192.168.10.102", sizeof(router_lan.ip));
            nsu_strlcpy(router_lan.mac, "aabbccddeeff", sizeof(router_lan.mac));
            /* Portal records router WAN IP/MAC (NAT), not local NIC IP/MAC. */
            const char *router_off = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\","
                                     "\"OIA\":[],\"MOC\":2,\"KXTC\":[{\"套餐名称\":\"test\"}]}}";
            const char *router_on = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\","
                                    "\"OIA\":[{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\"}]}}";
            test_selected = &router_lan;
            test_wifi = NULL;
            test_close_ip_expected = NULL;
            test_action = NSU_ACTION_CONNECT;
            {
                const char *conn_actions[] = {"Check", "Login", "GetInfo", "OpenNet", "GetInfo"};
                const char *conn_replies[] = {yes, yes, router_off, yes, router_on};
                const char *already_actions[] = {"Check", "Login", "GetInfo"};
                const char *already_replies[] = {yes, yes, router_on};
                fail += !scenario(&c, conn_actions, conn_replies, 5, NSU_RESULT_OK) ||
                        test_session.selected != 1 || test_session.other != -1;
                fail += !scenario(&c, already_actions, already_replies, 3, NSU_RESULT_OK);
                /* Wrong password on CONNECT must fail at fresh Login and never CloseNet/OpenNet
                 * the existing online session (item 1 core guarantee). */
                NsuConfig wrong_pw = c;
                nsu_strlcpy(wrong_pw.password, "wrong-password", sizeof(wrong_pw.password));
                const char *wp_actions[] = {"Check", "Login"};
                const char *wp_replies[] = {yes, "{\"Result\":false,\"Message\":\"用户名或密码不正确！\"}"};
                fail += !scenario(&wrong_pw, wp_actions, wp_replies, 2, NSU_RESULT_FAILED) ||
                        strstr(nsu_error, "用户名或密码不正确") == NULL;
                /* Item 3: IP online under another account (package mismatch) -> fresh Login then
                 * forced RELOGIN (CloseNet session Data.IP, fresh Login, OpenNet target package). */
                NsuConfig pkg_c = c;
                nsu_strlcpy(pkg_c.package, "test", sizeof(pkg_c.package));
                const char *other_pkg_on = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"OIA\":[{\"IP\":\"100.64.0.9\",\"YHM\":\"999999\",\"Package\":{\"套餐名称\":\"other\"}}]}}";
                const char *target_pkg_on = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"OIA\":[{\"IP\":\"100.64.0.9\",\"Package\":{\"套餐名称\":\"test\"}}]}}";
                const char *serel_actions[] = {"Check", "Login", "GetInfo", "CloseNet", "Check", "Login", "GetInfo", "OpenNet", "GetInfo"};
                const char *serel_replies[] = {yes, yes, other_pkg_on, yes, yes, yes, router_off, yes, target_pkg_on};
                test_close_ip_expected = "100.64.0.9";
                fail += !scenario(&pkg_c, serel_actions, serel_replies, 9, NSU_RESULT_OK);
                /* Same-account package match with fresh Login online -> no CloseNet, no RELOGIN */
                const char *ok_ser_actions[] = {"Check", "Login", "GetInfo"};
                const char *ok_ser_replies[] = {yes, yes, target_pkg_on};
                test_close_ip_expected = NULL;
                fail += !scenario(&pkg_c, ok_ser_actions, ok_ser_replies, 3, NSU_RESULT_OK) ||
                        test_session.selected != 1;
            }
            test_action = NSU_ACTION_INSPECT;
            {
                const char *insp_actions[] = {"Check", "GetInfo"};
                const char *insp_on[] = {yes, router_on};
                const char *insp_off[] = {yes, router_off};
                fail += !scenario(&c, insp_actions, insp_on, 2, NSU_RESULT_OK) || test_session.selected != 1;
                fail += !scenario(&c, insp_actions, insp_off, 2, NSU_RESULT_OK) || test_session.selected != 0;
                /* Anonymous inspect (empty account/password): Check true or false never triggers Login. */
                NsuConfig saved_c = c;
                memset(&c, 0, sizeof(c));
                const char *anon_off_f[] = {"Check", "GetInfo"};
                const char *anon_off_r[] = {"{\"Result\":false}", router_off};
                fail += !scenario(&c, insp_actions, insp_on, 2, NSU_RESULT_OK) || test_session.selected != 1;
                fail += !scenario(&c, anon_off_f, anon_off_r, 2, NSU_RESULT_OK) || test_session.selected != 0;
                c = saved_c;
                memset(&saved_c, 0, sizeof(saved_c));
            }
            test_action = NSU_ACTION_PHONE_RETRY;
            {
                /* Phone-verify pending retry reuses authenticated session: never sends password Login. */
                const char *pr_wait_a[] = {"Check", "GetInfo", "OpenNet"};
                const char *pr_wait_r[] = {yes, router_off, verify};
                test_close_ip_expected = NULL;
                fail += !scenario(&c, pr_wait_a, pr_wait_r, 3, NSU_RESULT_PHONE) ||
                        !strstr(nsu_error, "02864888500");
                const char *pr_ok_a[] = {"Check", "GetInfo", "OpenNet", "GetInfo"};
                const char *pr_ok_r[] = {yes, router_off, yes, router_on};
                fail += !scenario(&c, pr_ok_a, pr_ok_r, 4, NSU_RESULT_OK) ||
                        test_session.selected != 1;
                const char *pr_already_a[] = {"Check", "GetInfo"};
                const char *pr_already_r[] = {yes, router_on};
                fail += !scenario(&c, pr_already_a, pr_already_r, 2, NSU_RESULT_OK) ||
                        test_session.selected != 1;
            }
            test_action = NSU_ACTION_DISCONNECT;
            {
                const char *disc_actions[] = {"Check", "GetInfo", "CloseNet", "GetInfo"};
                const char *disc_replies[] = {yes, router_on, yes, router_off};
                const char *already_off[] = {yes, router_off};
                test_close_ip_expected = "100.64.0.9"; /* CloseNet must use portal session IP, not local IP */
                fail += !scenario(&c, disc_actions, disc_replies, 4, NSU_RESULT_OK);
                /* Slow offline release: confirm with repeated GetInfo only, no extra Check/Login. */
                const char *disc_slow_a[] = {"Check", "GetInfo", "CloseNet", "GetInfo", "GetInfo"};
                const char *disc_slow_r[] = {yes, router_on, yes, router_on, router_off};
                fail += !scenario(&c, disc_slow_a, disc_slow_r, 5, NSU_RESULT_OK);
                /* Anonymous / no-credential DISCONNECT (empty account & password): never Login, CloseNet Data.IP. */
                NsuConfig anon_c;
                memset(&anon_c, 0, sizeof(anon_c));
                fail += !scenario(&anon_c, disc_actions, disc_replies, 4, NSU_RESULT_OK);
                test_close_ip_expected = NULL;
                /* Multi-device OIA where OIA[0] is another IP: CloseNet must target Data.IP, not OIA[0]. */
                const char *multi_on = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"OIA\":[{\"IP\":\"100.64.0.8\"},{\"IP\":\"100.64.0.9\"}]}}";
                const char *disc_multi_actions[] = {"Check", "GetInfo", "CloseNet", "GetInfo"};
                const char *disc_multi_replies[] = {yes, multi_on, yes, router_off};
                test_close_ip_expected = "100.64.0.9";
                fail += !scenario(&anon_c, disc_multi_actions, disc_multi_replies, 4, NSU_RESULT_OK);
                test_close_ip_expected = NULL;
                const char *already_off_actions[] = {"Check", "GetInfo"};
                fail += !scenario(&c, already_off_actions, already_off, 2, NSU_RESULT_OK);
            }
            /* Kick-on-full switch: OFF must never send CloseNet; ON kicks one OIA device then OpenNet. */
            const char *full_off = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\","
                                   "\"OIA\":[{\"IP\":\"100.64.0.10\",\"MAC\":\"111122223333\"},"
                                   "{\"IP\":\"100.64.0.11\",\"MAC\":\"444455556666\"}],\"MOC\":2,"
                                   "\"KXTC\":[{\"套餐名称\":\"test\"}]}}";
            const char *freed = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\","
                                "\"OIA\":[{\"IP\":\"100.64.0.11\",\"MAC\":\"444455556666\"}],\"MOC\":2,"
                                "\"KXTC\":[{\"套餐名称\":\"test\"}]}}";
            const char *online = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\","
                                 "\"OIA\":[{\"IP\":\"100.64.0.9\",\"MAC\":\"001122334455\"}]}}";
            test_action = NSU_ACTION_CONNECT;
            test_selected = &router_lan;
            nsu_set_kick_on_full(0);
            {
                const char *no_kick_actions[] = {"Check", "Login", "GetInfo"};
                const char *no_kick_replies[] = {yes, yes, full_off};
                fail += !scenario(&c, no_kick_actions, no_kick_replies, 3, NSU_RESULT_FAILED);
            }
            nsu_set_kick_on_full(1);
            {
                const char *kick_actions[] = {"Check", "Login", "GetInfo", "CloseNet", "GetInfo", "OpenNet", "GetInfo"};
                const char *kick_replies[] = {yes, yes, full_off, yes, freed, yes, online};
                test_close_ip_expected = "100.64.0.10"; /* first non-self OIA session IP */
                fail += !scenario(&c, kick_actions, kick_replies, 7, NSU_RESULT_OK) ||
                        test_session.selected != 1;
            }
            {
                const char *kick_fail_actions[] = {"Check", "Login", "GetInfo", "CloseNet"};
                const char *kick_fail_replies[] = {yes, yes, full_off, "{\"Result\":false}"};
                test_close_ip_expected = "100.64.0.10";
                fail += !scenario(&c, kick_fail_actions, kick_fail_replies, 4, NSU_RESULT_FAILED);
            }
            nsu_set_kick_on_full(0);
            test_close_ip_expected = NULL;
            {
                /* Item 20: full OIA with kick off reports device-full reason (never merged package wording) */
                const char *full_a[] = {"Check", "Login", "GetInfo"};
                const char *full_r[] = {yes, yes, full_off};
                if (scenario(&c, full_a, full_r, 3, NSU_RESULT_FAILED) != 1 ||
                    !strstr(nsu_error, "在线设备数已达上限") || strstr(nsu_error, "套餐未唯一匹配")) fail += 1;
                /* Item 20: non-full OIA with ambiguous package reports package-only reason */
                const char *ambig_info = "{\"Result\":true,\"Data\":{\"IP\":\"100.64.0.9\",\"OIA\":[{\"IP\":\"100.64.0.10\"}],\"MOC\":2,"
                                        "\"KXTC\":[{\"套餐名称\":\"pkg-a\"},{\"套餐名称\":\"pkg-b\"}]}}";
                const char *ambig_r[] = {yes, yes, ambig_info};
                char saved_pkg[512], saved_provider[64];
                nsu_strlcpy(saved_pkg, c.package, sizeof(saved_pkg));
                nsu_strlcpy(saved_provider, c.provider, sizeof(saved_provider));
                c.package[0] = '\0';
                nsu_strlcpy(c.provider, "无此运营商", sizeof(c.provider));
                if (scenario(&c, full_a, ambig_r, 3, NSU_RESULT_FAILED) != 1 ||
                    !strstr(nsu_error, "套餐未唯一匹配") || strstr(nsu_error, "设备已满员")) fail += 1;
                nsu_strlcpy(c.package, saved_pkg, sizeof(c.package));
                nsu_strlcpy(c.provider, saved_provider, sizeof(c.provider));
            }
            test_selected = test_wifi = NULL;
            test_close_ip_expected = NULL;
            test_action = NSU_ACTION_CONNECT;
        }
    }
    {
        const char *yes = "{\"Result\":true}";
        const char *pkg_info = "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.5\",\"OIA\":[],\"MOC\":2,"
                               "\"KXTC\":[{\"套餐名称\":\"学生-移动-200M\"},{\"套餐名称\":\"电信-300M\"},"
                               "{\"套餐名称\":\"联通-100M\"}]}}";
        const char *pkg_online = "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.5\","
                                 "\"OIA\":[{\"IP\":\"10.0.0.5\"}],\"MOC\":2,"
                                 "\"KXTC\":[{\"套餐名称\":\"学生-移动-200M\"},{\"套餐名称\":\"电信-300M\"}]}}";
        const char *f[] = {"Check", "Login", "GetInfo"};
        const char *fr[] = {"{\"Result\":false}", yes, pkg_info};
        const char *bad_f[] = {"Check", "Login"};
        const char *bad_fr[] = {"{\"Result\":false}", "{\"Result\":false,\"Message\":\"密码错误\"}"};
        const char *online_f[] = {"Check", "Login", "GetInfo"};
        const char *online_fr[] = {"{\"Result\":true,\"Message\":\"已上线IP，免认证！\"}", yes, pkg_online};
        const char *online_bad_f[] = {"Check", "Login"};
        const char *online_bad_fr[] = {"{\"Result\":true,\"Message\":\"已上线IP，免认证！\"}",
                                      "{\"Result\":false,\"Message\":\"用户名或密码不正确！\"}"};
        nsu_strlcpy(c.account, "2023123456", sizeof(c.account));
        nsu_strlcpy(c.password, "test123", sizeof(c.password));
        fail += !scan_scenario(&c, f, fr, 3, NSU_RESULT_OK, 3, "学生-移动-200M", 1, NULL);
        fail += !scan_scenario(&c, bad_f, bad_fr, 2, NSU_RESULT_FAILED, 0, NULL, 1, NULL) ||
                !strstr(nsu_error, "密码错误");
        /* Same account already online on this IP (allow_switch=0): no CloseNet, keep 3 requests. */
        fail += !scan_scenario(&c, online_f, online_fr, 3, NSU_RESULT_OK, 2, "学生-移动-200M", 0, NULL);
        const char *pkg_xm_empty_oia =
            "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.5\","
            "\"XM\":\"\u6d4b\u8bd5\u59d3\u540d\",\"OIA\":[],\"MOC\":2,"
            "\"KXTC\":[{\"\u5957\u9910\u540d\u79f0\":\"test-pkg\"}]}}";
        const char *xm_fr[] = {"{\"Result\":false}", yes, pkg_xm_empty_oia};
        /* IP offline (OIA empty): verified fresh Login context returns this account's own name. */
        fail += !scan_scenario(&c, f, xm_fr, 3, NSU_RESULT_OK, 1, "test-pkg", 1, "\u6d4b\u8bd5\u59d3\u540d");
        /* Adding B while A is online on this IP: GetInfo initially returns A's KXTC/XM; core must
         * CloseNet Data.IP, confirm offline, re-Login B and return B's own KXTC and name. */
        const char *pkg_a_online =
            "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.5\",\"XM\":\"\u7532\u4e59\u4e59\","
            "\"OIA\":[{\"IP\":\"10.0.0.5\",\"Package\":{\"\u5957\u9910\u540d\u79f0\":\"A-only-plan\"}}],"
            "\"MOC\":1,\"KXTC\":[{\"\u5957\u9910\u540d\u79f0\":\"A-only-plan\"}]}}";
        const char *pkg_b_off =
            "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.5\",\"XM\":\"\u4e19\u4e01\u4e01\","
            "\"OIA\":[],\"MOC\":1,\"KXTC\":[{\"\u5957\u9910\u540d\u79f0\":\"B-only-plan\"}]}}";
        const char *sw_a[] = {"Check", "Login", "GetInfo", "CloseNet", "GetInfo", "Login", "GetInfo"};
        const char *sw_r[] = {yes, yes, pkg_a_online, yes, pkg_b_off, yes, pkg_b_off};
        test_close_ip_expected = "10.0.0.5";
        fail += !scan_scenario(&c, sw_a, sw_r, 7, NSU_RESULT_OK, 1, "B-only-plan", 1, "\u4e19\u4e01\u4e01");
        test_close_ip_expected = NULL;
        /* Also verify a multi-poll release (first GetInfo still online) still ends with B's data. */
        const char *sw_poll_a[] = {"Check", "Login", "GetInfo", "CloseNet", "GetInfo", "GetInfo", "Login", "GetInfo"};
        const char *sw_poll_r[] = {yes, yes, pkg_a_online, yes, pkg_a_online, pkg_b_off, yes, pkg_b_off};
        test_close_ip_expected = "10.0.0.5";
        fail += !scan_scenario(&c, sw_poll_a, sw_poll_r, 8, NSU_RESULT_OK, 1, "B-only-plan", 1, "\u4e19\u4e01\u4e01");
        /* If CloseNet is rejected, must fail cleanly and never leak A's package or A's name. */
        const char *sw_fail_a[] = {"Check", "Login", "GetInfo", "CloseNet"};
        const char *sw_fail_r[] = {yes, yes, pkg_a_online, "{\"Result\":false}"};
        test_close_ip_expected = "10.0.0.5";
        fail += !scan_scenario(&c, sw_fail_a, sw_fail_r, 4, NSU_RESULT_FAILED, 0, NULL, 1, NULL) ||
                !strstr(nsu_error, "下线失败");
        test_close_ip_expected = NULL;
        fail += !scan_scenario(&c, online_bad_f, online_bad_fr, 2, NSU_RESULT_FAILED, 0, NULL, 1, NULL) ||
                !strstr(nsu_error, "用户名或密码不正确");
    }
    /* Item 2: cancel flag aborts an in-flight/pending INSPECT without sending further portal requests,
     * and is automatically cleared so the next normal INSPECT is unaffected. */
    {
        const char *ca[] = {"Check", "GetInfo"};
        const char *cr[] = {"{\"Result\":true}", "{\"Result\":true,\"Data\":{\"IP\":\"1\",\"OIA\":[]}}"};
        NsuConfig cc;
        memset(&cc, 0, sizeof(cc));
        test_actions = ca;
        test_count = 2;
        test_mismatch = 0;
        test_clock = 0;
        test_close_ip_expected = NULL;
        nsu_cancel_inspect();
        test_replies = cr;
        test_index = 0;
        int cr1 = nsu_connect(&cc, NSU_ACTION_INSPECT, NULL, NULL, NULL, &test_session);
        int cr_index = test_index;
        test_index = 0;
        int cr2 = nsu_connect(&cc, NSU_ACTION_INSPECT, NULL, NULL, NULL, &test_session);
        int cr2_index = test_index;
        test_replies = NULL;
        if (!(cr1 == NSU_RESULT_BUSY && cr_index == 0) || !(cr2 == NSU_RESULT_OK && cr2_index == 2)) {
            fprintf(stderr, "cancel test mismatch: cr1=%d cr_index=%d cr2=%d cr2_index=%d\n", cr1, cr_index, cr2, cr2_index);
            fail += 1;
        }
    }
    /* Item 18: connect cancel aborts any nsu_connect action immediately and stays set until reset. */
    {
        const char *ca2[] = {"Check"};
        const char *cr3[] = {"{\"Result\":true}"};
        NsuConfig cc2;
        memset(&cc2, 0, sizeof(cc2));
        test_actions = ca2;
        test_count = 1;
        test_mismatch = 0;
        test_clock = 0;
        test_close_ip_expected = NULL;
        test_replies = cr3;
        test_index = 0;
        nsu_cancel_connect();
        int cc_r1 = nsu_connect(&cc2, NSU_ACTION_CONNECT, NULL, NULL, NULL, &test_session);
        int cc_i1 = test_index;
        nsu_reset_connect_cancel();
        test_index = 0;
        int cc_r2 = nsu_connect(&cc2, NSU_ACTION_CHECK_ONLY, NULL, NULL, NULL, &test_session);
        test_replies = NULL;
        nsu_reset_connect_cancel();
        if (!(cc_r1 == NSU_RESULT_BUSY && cc_i1 == 0) || cc_r2 != NSU_RESULT_OK) {
            fprintf(stderr, "connect cancel mismatch: r1=%d i1=%d r2=%d\n", cc_r1, cc_i1, cc_r2);
            fail += 1;
        }
    }
    nsu_secure_zero(&c, sizeof(c));
    free(j);
    return fail;
}
