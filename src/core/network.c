#include "core.h"
#include <ctype.h>

static NsuTransport cached_portal;
static int cached_portal_valid;
static char cached_account[256];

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
static uint64_t test_clock;

/* Route offline self-tests through fixed fixtures; normal execution uses the bound socket transport. */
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
            const NsuAdapter *target = test_action == NSU_ACTION_DISCONNECT ? test_selected : test_wifi;
            if (!sent || !target || !nsu_json_parse(sent, body) ||
                strcmp(nsu_json_str(sent, nsu_json_prop(sent, 1, "IP")), target->ip))
                test_mismatch = 1;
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

static void pause_ms(unsigned ms) {
    if (!test_replies)
        nsu_sleep_ms(ms);
    else
        test_clock += ms;
}

static uint64_t network_ticks(void) { return test_replies ? test_clock : nsu_tick_ms(); }

/* Run the bounded login protocol, stopping immediately for additional verification. */
int nsu_connect(const NsuConfig *c, int action, NsuProgress progress, const NsuAdapter *selected,
                const NsuAdapter *old_wifi, NsuSessionState *status) {
    NsuTransport *conn = (NsuTransport *)calloc(1, sizeof(NsuTransport));
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    int r = NSU_RESULT_FAILED, i, state;
    int waiting = 0, removed_wifi = 0, disconnect_sent = 0;
    int check_only = action == NSU_ACTION_CHECK_ONLY;
    int inspect_only = action == NSU_ACTION_INSPECT, authenticated = 0;
    int offline_checks = 0;
    NsuAdapter wifi;
    uint64_t until;
    char encrypted[4096], qname[1600], qpass[25000], body[30000], package[512], qpackage[3100],
        token[4096], qtoken[25000];
    memset(&wifi, 0, sizeof(wifi));
    nsu_set_error("无法连接校园网，请检查学校 Wi-Fi、账号及套餐配置。");
    if (status)
        status->selected = status->other = -1;
    if (!j || !conn)
        goto done;
    if (selected)
        conn->adapter = *selected;
    if (!test_replies && cached_portal_valid && !strcmp(cached_account, c->account) &&
        nsu_same_adapter(&cached_portal.adapter, &conn->adapter)) {
        nsu_secure_zero(conn, sizeof(*conn));
        *conn = cached_portal;
    }
    if (old_wifi)
        wifi = *old_wifi;
    if ((action == NSU_ACTION_DISCONNECT || inspect_only) && !conn->adapter.index) {
        nsu_strlcpy(nsu_error, "所选网卡尚未连接，无法确认下线目标。", NSU_ERROR_CAP);
        goto done;
    }
    if (!check_only && progress)
        progress(NSU_STAGE_CHECKING);
    until = network_ticks() + (check_only || inspect_only ? 0 : 180000);
authenticate:
    do {
        if (!test_replies && !conn->adapter.index) {
            NsuLinks links;
            if (nsu_network_links(&links)) {
                conn->adapter = links.wired.index ? links.wired : links.wifi;
                if (links.wired.index && links.wifi.index)
                    wifi = links.wifi;
            }
        }
        r = (!test_replies && !conn->adapter.index) ? NSU_RESULT_FAILED
                                                     : request(conn, "{\"DoWhat\":\"Check\"}", j);
        if (r != NSU_RESULT_FAILED)
            break;
        if (!check_only && !inspect_only && !waiting) {
            waiting = 1;
            if (progress)
                progress(NSU_STAGE_WAITING);
        }
        if (network_ticks() >= until) {
            if (!check_only && !inspect_only)
                nsu_strlcpy(nsu_error, "等待校园网连接超时。请连接 NSU-SDN Wi-Fi 或网线后，再点击“上线”。",
                            NSU_ERROR_CAP);
            goto done;
        }
        pause_ms(3000);
    } while (1);
    if (r)
        goto done;
    if (check_only)
        goto done;
    if (progress)
        progress(NSU_STAGE_READY);
    if (!nsu_json_success(j)) {
        if (!strcmp(nsu_json_str(j, nsu_json_prop(j, 1, "Result")), "needQRLogin")) {
            nsu_strlcpy(nsu_error, "校园网要求扫码验证，请打开 http://2.2.2.2/ 手动完成。", NSU_ERROR_CAP);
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
            r = NSU_RESULT_FAILED;
            goto done;
        }
    }
    authenticated = 1;
    r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
    if (r)
        goto done;
    state = nsu_online(j);
    if (!nsu_json_success(j) || state < 0) {
        r = NSU_RESULT_FAILED;
        goto done;
    }
    if (conn->adapter.index && !nsu_selected_identity(j, &conn->adapter)) {
        nsu_strlcpy(nsu_error,
                    "校园网返回的 IP / MAC 与所选网卡不一致，已停止切换。请确认网线或 Wi-Fi 直接连接校园网。",
                    NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    if (conn->adapter.index && state == 1 && !nsu_adapter_online(j, &conn->adapter)) {
        nsu_strlcpy(nsu_error, "在线记录的 MAC 与所选网卡不符，已停止操作。", NSU_ERROR_CAP);
        r = NSU_RESULT_FAILED;
        goto done;
    }
    if (status) {
        status->selected = state;
        status->other = wifi.index ? (nsu_adapter_online(j, &wifi) ? 1 : 0) : -1;
    }
    /* Status inspection authenticates the portal if needed, but never changes network sessions. */
    if (inspect_only)
        goto done;
    if (action == NSU_ACTION_DISCONNECT) {
        if (state == 0)
            goto done;
        if (disconnect_sent) {
            if (++offline_checks >= 5) {
                nsu_strlcpy(nsu_error, "校园网尚未确认下线，请在网页检查后重试。", NSU_ERROR_CAP);
                r = NSU_RESULT_FAILED;
                goto done;
            }
            pause_ms(1000);
            goto authenticate;
        }
        {
            char quoted_ip[128];
            if (!nsu_json_quote(conn->adapter.ip, quoted_ip, sizeof(quoted_ip))) {
                r = NSU_RESULT_FAILED;
                goto done;
            }
            snprintf(body, sizeof(body), "{\"DoWhat\":\"CloseNet\",\"IP\":%s}", quoted_ip);
        }
        r = request(conn, body, j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            nsu_strlcpy(nsu_error, "校园网拒绝下线，请在网页检查后重试。", NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        disconnect_sent = 1;
        pause_ms(1000);
        goto authenticate;
    }
    if (wifi.index && !nsu_same_adapter(&wifi, &conn->adapter) && nsu_adapter_online(j, &wifi)) {
        char quoted_ip[128];
        if (removed_wifi) {
            nsu_strlcpy(nsu_error, "校园网尚未确认另一网卡的本机会话下线，已停止切换，请稍后重试。",
                        NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        if (!nsu_json_quote(wifi.ip, quoted_ip, sizeof(quoted_ip))) {
            r = NSU_RESULT_FAILED;
            goto done;
        }
        snprintf(body, sizeof(body), "{\"DoWhat\":\"CloseNet\",\"IP\":%s}", quoted_ip);
        r = request(conn, body, j);
        if (r)
            goto done;
        if (!nsu_json_success(j)) {
            nsu_strlcpy(nsu_error, "另一网卡的本机会话下线失败，已停止切换。请在校园网网页检查后重试。",
                        NSU_ERROR_CAP);
            r = NSU_RESULT_FAILED;
            goto done;
        }
        removed_wifi = 1;
        pause_ms(1000);
        goto authenticate;
    }
    if (state == 1)
        goto done;
    if (!nsu_package_name(j, c, package, sizeof(package))) {
        nsu_strlcpy(nsu_error, "套餐未唯一匹配或设备达到上限。请调整完整套餐名，或在网页检查在线设备。",
                    NSU_ERROR_CAP);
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
            pause_ms(1000);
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
        r = NSU_RESULT_FAILED;
        goto done;
    }
    for (i = 0; i < 10; i++) {
        r = request(conn, "{\"DoWhat\":\"GetInfo\"}", j);
        if (r)
            goto done;
        if (nsu_json_success(j) && nsu_online(j) == 1 &&
            (!conn->adapter.index ||
             (nsu_selected_identity(j, &conn->adapter) && nsu_adapter_online(j, &conn->adapter)))) {
            if (status) {
                status->selected = 1;
                status->other = wifi.index ? (nsu_adapter_online(j, &wifi) ? 1 : 0) : -1;
            }
            goto done;
        }
        pause_ms(2000);
    }
    r = NSU_RESULT_FAILED;
    nsu_strlcpy(nsu_error, "校园网尚未确认本机上线，请在网页检查后重试。", NSU_ERROR_CAP);
done:
    if (status && r)
        status->selected = status->other = -1;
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
    r = nsu_connect(c, test_action, record_progress, test_selected, test_wifi, &test_session);
    test_replies = NULL;
    return r == expected && test_index == count && !test_mismatch;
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
    fail += !nsu_phone_message(j) || !strstr(nsu_error, "028-12345678") || strstr(nsu_error, "13800138000") != NULL;
    nsu_json_parse(j, "{\"Message\":\"phone verification\"}");
    nsu_phone_guidance(j);
    fail += !strstr(nsu_error, "未返回");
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
        const char *b[] = {"Check", "GetInfo"};
        const char *r1[] = {yes, on};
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
        fail += !scenario(&c, b, r1, 2, NSU_RESULT_OK);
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
        fail += !scenario(&c, b, r6, 2, NSU_RESULT_PHONE);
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
            NsuAdapter wired, wifi;
            memset(&wired, 0, sizeof(wired));
            memset(&wifi, 0, sizeof(wifi));
            wired.index = 1;
            wifi.index = 2;
            nsu_strlcpy(wired.ip, "10.0.0.2", sizeof(wired.ip));
            nsu_strlcpy(wired.mac, "001122334455", sizeof(wired.mac));
            nsu_strlcpy(wifi.ip, "10.0.0.1", sizeof(wifi.ip));
            nsu_strlcpy(wifi.mac, "aabbccddeeff", sizeof(wifi.mac));
            const char *both = "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.2\",\"MAC\":\"00-11-22-33-44-55\","
                               "\"OIA\":[{\"IP\":\"10.0.0.1\",\"MAC\":\"aabbccddeeff\"}]}}";
            const char *wired_off = "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.2\",\"MAC\":\"\",\"OIA\":[],"
                                    "\"MOC\":2,\"KXTC\":[{\"套餐名称\":\"test\"}]}}";
            const char *wired_on = "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.2\",\"MAC\":\"001122334455\","
                                   "\"OIA\":[{\"IP\":\"10.0.0.2\",\"MAC\":\"001122334455\"}]}}";
            const char *switch_actions[] = {"Check", "GetInfo", "CloseNet", "Check", "GetInfo", "OpenNet",
                                            "GetInfo"};
            const char *switched[] = {yes, both, yes, yes, wired_off, yes, wired_on};
            test_selected = &wired;
            test_wifi = &wifi;
            fail += !scenario(&c, switch_actions, switched, 7, NSU_RESULT_OK);
            {
                const char *resume_actions[] = {"Check", "GetInfo", "OpenNet", "GetInfo"};
                const char *resumed[] = {yes, wired_off, yes, wired_on};
                fail += !scenario(&c, resume_actions, resumed, 4, NSU_RESULT_OK);
            }
            {
                const char *unsafe_identity[] = {
                    "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.9\",\"MAC\":\"\",\"OIA\":[]}}",
                    "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.2\",\"MAC\":\"aabbccddeeff\",\"OIA\":[]}}",
                    ("{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.2\",\"MAC\":\"\",\"OIA\":[{\"IP\":\"10.0.0.2\","
                     "\"MAC\":\"001122334455\"}]}}")};
                for (int t = 0; t < 3; t++) {
                    const char *rejected[] = {yes, unsafe_identity[t]};
                    fail += !scenario(&c, b, rejected, 2, NSU_RESULT_FAILED);
                }
            }
            {
                const char *close_failure[] = {yes, both, "{\"Result\":false}"};
                const char *close_verify[] = {yes, both, verify};
                const char *not_offline[] = {yes, both, yes, yes, both};
                const char *mismatch[] = {yes, on};
                const char *already_wired[] = {yes, wired_on};
                fail += !scenario(&c, switch_actions, close_failure, 3, NSU_RESULT_FAILED);
                fail += !scenario(&c, switch_actions, close_verify, 3, NSU_RESULT_PHONE);
                fail += !scenario(&c, switch_actions, not_offline, 5, NSU_RESULT_FAILED);
                fail += !scenario(&c, b, mismatch, 2, NSU_RESULT_FAILED);
                nsu_json_parse(j, both);
                wifi.mac[0] = '0';
                fail += nsu_adapter_online(j, &wifi);
                fail += !scenario(&c, b, already_wired, 2, NSU_RESULT_OK);
                wifi.mac[0] = 'a';
            }
            test_action = NSU_ACTION_INSPECT;
            {
                const char *inspect_off[] = {yes, wired_off};
                const char *inspect_other[] = {yes, both};
                const char *inspect_auth_replies[] = {"{\"Result\":false}", yes, wired_on};
                const char *inspect_actions[] = {"Check", "Login", "GetInfo"};
                fail += !scenario(&c, b, inspect_off, 2, NSU_RESULT_OK) || test_session.selected != 0 ||
                        test_session.other != 0;
                fail += !scenario(&c, b, inspect_other, 2, NSU_RESULT_OK) || test_session.selected != 0 ||
                        test_session.other != 1;
                fail += !scenario(&c, inspect_actions, inspect_auth_replies, 3, NSU_RESULT_OK) ||
                        test_session.selected != 1;
            }
            test_action = NSU_ACTION_DISCONNECT;
            {
                const char *disconnected[] = {yes, wired_on, yes, yes, wired_off};
                const char *offline_already[] = {yes, wired_off};
                const char *disconnect_failed[] = {yes, wired_on, "{\"Result\":false}"};
                const char *disconnect_phone[] = {yes, wired_on, verify};
                const char *mismatch[] = {yes, on};
                fail += !scenario(&c, switch_actions, disconnected, 5, NSU_RESULT_OK);
                fail += !scenario(&c, b, offline_already, 2, NSU_RESULT_OK);
                fail += !scenario(&c, switch_actions, disconnect_failed, 3, NSU_RESULT_FAILED);
                fail += !scenario(&c, switch_actions, disconnect_phone, 3, NSU_RESULT_PHONE);
                fail += !scenario(&c, b, mismatch, 2, NSU_RESULT_FAILED);
            }
            test_action = NSU_ACTION_CONNECT;
            wifi.mac[0] = 'a';
            test_selected = &wifi;
            test_wifi = &wired;
            {
                const char *wifi_switch[] = {
                    yes,
                    "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.1\",\"MAC\":\"aabbccddeeff\",\"OIA\":[{\"IP\":"
                    "\"10.0.0.2\",\"MAC\":\"001122334455\"}]}}",
                    yes,
                    yes,
                    "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.1\",\"MAC\":\"aabbccddeeff\",\"OIA\":[],"
                    "\"MOC\":2,\"KXTC\":[{\"套餐名称\":\"test\"}]}}",
                    yes,
                    "{\"Result\":true,\"Data\":{\"IP\":\"10.0.0.1\",\"MAC\":\"aabbccddeeff\",\"OIA\":[{\"IP\":"
                    "\"10.0.0.1\",\"MAC\":\"aabbccddeeff\"}]}}"};
                fail += !scenario(&c, switch_actions, wifi_switch, 7, NSU_RESULT_OK);
            }
            test_selected = test_wifi = NULL;
        }
    }
    nsu_secure_zero(&c, sizeof(c));
    free(j);
    return fail;
}
