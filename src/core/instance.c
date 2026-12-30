#include "core.h"
#include <stdio.h>
#include <stdint.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <sys/select.h>
#include <sys/time.h>
#include <fcntl.h>
#include <errno.h>
#endif

/* Single-instance local IPC on 127.0.0.1. Never blocks the UI thread: every socket is non-blocking
 * and all recv waits are bounded by a shared per-poll time budget. Only messages carrying our
 * NSUIPC1 magic prefix are accepted (plus PING health probes which get an OK reply). */

#define NSU_IPC_MAGIC "NSUIPC1 "
#define NSU_IPC_MAGIC_LEN 8
#define NSU_IPC_ACK "NSUIPC1 OK\n"
#define NSU_IPC_CANDIDATES 16
#define NSU_IPC_ACK_WAIT_MS 1400

#ifdef _WIN32
typedef SOCKET nsu_sock_t;
#define NSU_INVALID_SOCKET INVALID_SOCKET
#else
typedef int nsu_sock_t;
#define NSU_INVALID_SOCKET (-1)
#endif

static nsu_sock_t g_listen = NSU_INVALID_SOCKET;
static int g_port = 0;

static unsigned hash_key(const char *s) {
    unsigned h = 5381u;
    while (*s) h = h * 33u ^ (unsigned char)*s++;
    return h;
}

static int candidate_port(const char *key, int idx) {
    /* Spread the candidate ports across a wide span instead of consecutive ports, so a single
     * OS reserved port block (e.g. Windows Hyper-V/WinNAT excluded ranges) cannot knock out
     * all candidates at once. Deterministic per (key, idx) for primary/secondary agreement. */
    unsigned h = hash_key(key ? key : "");
    unsigned idx_mix = (unsigned)(idx % NSU_IPC_CANDIDATES) * 2654435761u;
    unsigned off = ((h ^ (idx_mix >> 16)) ^ (idx_mix >> 3)) % 28000u;
    return 31000 + (int)off;
}

static int set_nonblock(nsu_sock_t s, int on) {
#ifdef _WIN32
    u_long mode = on ? 1u : 0u;
    return ioctlsocket(s, FIONBIO, &mode) == 0 ? 1 : 0;
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags < 0) return 0;
    return fcntl(s, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK)) == 0 ? 1 : 0;
#endif
}

static void close_sock(nsu_sock_t s) {
    if (s == NSU_INVALID_SOCKET) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

static int in_progress_err(void) {
#ifdef _WIN32
    int e = WSAGetLastError();
    return e == WSAEWOULDBLOCK || e == WSAEINPROGRESS;
#else
    return errno == EINPROGRESS || errno == EWOULDBLOCK || errno == EAGAIN;
#endif
}

static int send_flags(void) {
#ifdef MSG_NOSIGNAL
    return MSG_NOSIGNAL;
#else
    return 0;
#endif
}

static void set_nosigpipe(nsu_sock_t s) {
#if defined(SO_NOSIGPIPE) && !defined(_WIN32)
    int one = 1;
    (void)setsockopt(s, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)s;
#endif
}

/* Select with remaining ms on read or write readiness. Returns >0 when ready, 0 timeout, <0 error. */
static int wait_fd(nsu_sock_t s, int writing, uint64_t timeout_ms) {
    fd_set rfds, wfds;
    struct timeval tv;
    FD_ZERO(&rfds);
    FD_ZERO(&wfds);
    FD_SET(s, &rfds);
    FD_SET(s, &wfds);
    if (timeout_ms > 3600000u) timeout_ms = 3600000u;
    tv.tv_sec = (long)(timeout_ms / 1000u);
    tv.tv_usec = (long)((timeout_ms % 1000u) * 1000u);
    return select((int)(s + 1), writing ? NULL : &rfds, writing ? &wfds : NULL, NULL, &tv);
}

static nsu_sock_t connect_local(int port, uint64_t timeout_ms) {
    nsu_ensure_winsock();
    nsu_sock_t s = (nsu_sock_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == NSU_INVALID_SOCKET) return NSU_INVALID_SOCKET;
    set_nonblock(s, 1);
    set_nosigpipe(s);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_port = htons((unsigned short)port);
    addr.sin_addr.s_addr = htonl(0x7f000001u); /* 127.0.0.1 only */
    int rc = connect(s, (struct sockaddr *)&addr, sizeof(addr));
    if (rc == 0) return s;
    if (!in_progress_err()) {
        close_sock(s);
        return NSU_INVALID_SOCKET;
    }
    uint64_t deadline = nsu_tick_ms() + timeout_ms;
    while (1) {
        uint64_t now = nsu_tick_ms();
        if (now >= deadline) break;
        rc = wait_fd(s, 1, deadline - now);
        if (rc < 0) break;
        if (rc == 0) break;
        int soerr = 0;
        socklen_t slen = (socklen_t)sizeof(soerr);
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char *)&soerr, &slen) != 0 || soerr != 0)
            break;
        return s;
    }
    close_sock(s);
    return NSU_INVALID_SOCKET;
}

static int send_all_nb(nsu_sock_t s, const char *data, size_t len, uint64_t budget_ms) {
    size_t off = 0;
    uint64_t deadline = nsu_tick_ms() + budget_ms;
    while (off < len) {
        uint64_t now = nsu_tick_ms();
        if (now >= deadline) return 0;
        int rc = wait_fd(s, 1, deadline - now);
        if (rc <= 0) return 0;
        int n = (int)send(s, data + off, (int)(len - off), send_flags());
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n == 0 || !in_progress_err()) return 0;
    }
    return 1;
}

/* Receive one newline-terminated line within absolute deadline_ms. Returns line length or -1 on timeout/no data. */
static long recv_line_nb(nsu_sock_t s, char *buf, size_t cap, uint64_t deadline_ms) {
    if (cap < 2) return -1;
    size_t n = 0;
    buf[0] = '\0';
    while (nsu_tick_ms() < deadline_ms) {
        uint64_t now = nsu_tick_ms();
        if (now >= deadline_ms) break;
        int rc = wait_fd(s, 0, deadline_ms - now);
        if (rc < 0) return -1;
        if (rc == 0) continue;
        int got = (int)recv(s, buf + n, (int)(cap - 1 - n), 0);
        if (got > 0) {
            n += (size_t)got;
            buf[n] = '\0';
            char *nl = strchr(buf, '\n');
            if (nl) {
                *nl = '\0';
                size_t len = (size_t)(nl - buf);
                while (len > 0 && buf[len - 1] == '\r') buf[--len] = '\0';
                return (long)len;
            }
            if (n + 1 >= cap) break; /* line too long: reject */
        } else if (got == 0) {
            break; /* peer closed */
        } else if (!in_progress_err()) {
            return -1;
        }
    }
    return -1;
}

/* 1 = an NSU primary is listening and answered PING; 0 = port closed; 2 = port open by other service. */
static int probe_port(int port, uint64_t ack_wait_ms) {
    nsu_sock_t s = connect_local(port, 120);
    if (s == NSU_INVALID_SOCKET) return 0;
    int result = 2;
    if (send_all_nb(s, NSU_IPC_MAGIC "PING\n", NSU_IPC_MAGIC_LEN + 5, 200)) {
        char line[128];
        long n = recv_line_nb(s, line, sizeof(line), nsu_tick_ms() + ack_wait_ms);
        if (n == NSU_IPC_MAGIC_LEN + 2 && strcmp(line, NSU_IPC_MAGIC "OK") == 0)
            result = 1;
    }
    close_sock(s);
    return result;
}

int nsu_instance_claim(const char *key) {
    if (g_listen != NSU_INVALID_SOCKET) return 0;
    int nonclosed[NSU_IPC_CANDIDATES];
    /* Probe candidates in ascending order. Any live NSU primary (identified by NSUIPC1 PING/OK)
     * wins; non-NSU listeners on candidate ports are skipped rather than falsely treated as NSU. */
    for (int i = 0; i < NSU_IPC_CANDIDATES; i++) {
        int st = probe_port(candidate_port(key, i), NSU_IPC_ACK_WAIT_MS);
        if (st == 1) return 0;
        nonclosed[i] = (st == 2) ? 1 : 0;
    }
    for (int i = 0; i < NSU_IPC_CANDIDATES; i++) {
        if (nonclosed[i]) continue;
        int port = candidate_port(key, i);
        nsu_ensure_winsock();
        nsu_sock_t s = (nsu_sock_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (s == NSU_INVALID_SOCKET) continue;
        int one = 1;
#ifdef _WIN32
        setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof(one));
#else
        setsockopt(s, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
#endif
        set_nosigpipe(s);
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((unsigned short)port);
        addr.sin_addr.s_addr = htonl(0x7f000001u);
        if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(s, 8) != 0) {
            close_sock(s);
            continue;
        }
        set_nonblock(s, 1);
        g_listen = s;
        g_port = port;
        return 1;
    }
    /* Never refuse to start the app just because local IPC ports are unavailable. */
    g_listen = NSU_INVALID_SOCKET;
    g_port = 0;
    return 1;
}

int nsu_instance_notify(const char *key, const char *message) {
    char line[512];
    int n = snprintf(line, sizeof(line), "%s%s\n", NSU_IPC_MAGIC, message ? message : "show");
    if (n <= 0 || n >= (int)sizeof(line)) return 0;
    int delivered = 0;
    /* Deliver the magic-prefixed message to every candidate port that accepts connections, so the
     * primary is reached regardless of which fallback port it bound (unrelated services ignore it). */
    for (int i = 0; i < NSU_IPC_CANDIDATES; i++) {
        int port = candidate_port(key, i);
        nsu_sock_t s = connect_local(port, 80);
        if (s == NSU_INVALID_SOCKET) continue;
        if (send_all_nb(s, line, (size_t)n, 150)) delivered = 1;
        close_sock(s);
    }
    return delivered;
}

int nsu_instance_poll(char *message, size_t cap) {
    if (message && cap) message[0] = '\0';
    if (g_listen == NSU_INVALID_SOCKET) return 0;
    uint64_t budget_end = nsu_tick_ms() + 50; /* hard cap: never block UI more than 50ms per poll */
    int result = 0;
    for (int i = 0; i < 8; i++) {
        uint64_t now = nsu_tick_ms();
        if (now >= budget_end) break;
        nsu_sock_t c = accept(g_listen, NULL, NULL);
        if (c == NSU_INVALID_SOCKET) break;
        set_nonblock(c, 1);
        set_nosigpipe(c);
        uint64_t per_end = budget_end - now;
        char line[256];
        long n = recv_line_nb(c, line, sizeof(line), nsu_tick_ms() + (per_end < 30 ? per_end : 30));
        if (n > 0 && strncmp(line, NSU_IPC_MAGIC, NSU_IPC_MAGIC_LEN) == 0) {
            const char *cmd = line + NSU_IPC_MAGIC_LEN;
            if (*cmd && !strchr(cmd, '\n')) {
                send_all_nb(c, NSU_IPC_ACK, sizeof(NSU_IPC_ACK) - 1, 10);
                close_sock(c);
                if (strcmp(cmd, "PING") != 0 && message && cap > 0) {
                    nsu_strlcpy(message, cmd, cap);
                    result = 1;
                    break;
                }
                continue;
            }
        }
        close_sock(c);
    }
    return result;
}

void nsu_instance_release(void) {
    close_sock(g_listen);
    g_listen = NSU_INVALID_SOCKET;
    g_port = 0;
}

/* Offline unit tests for item 6 (no UI, loopback only, all waits bounded by timeouts). */
#define IPC_TEST_CHECK(cond) do { \
    if (!(cond)) { \
        fprintf(stderr, "instance ipc test failed at line %d (port=%d)\n", __LINE__, g_port); \
        ok = 0; \
    } \
} while (0)

int nsu_instance_tests(void) {
    char keybuf[64];
#ifdef _WIN32
    snprintf(keybuf, sizeof(keybuf), "nsu-self-test-ipc-key-%lu", (unsigned long)GetCurrentProcessId());
#else
    snprintf(keybuf, sizeof(keybuf), "nsu-self-test-ipc-key-%ld", (long)getpid());
#endif
    const char *key = keybuf;
    int ok = 1;
    nsu_sock_t decoy = NSU_INVALID_SOCKET;
    nsu_sock_t client = NSU_INVALID_SOCKET;
    int p0 = candidate_port(key, 0);

    nsu_instance_release();

    /* Squat the first candidate port with a non-NSU listener so claim must skip it cleanly. */
    nsu_ensure_winsock();
    decoy = (nsu_sock_t)socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (decoy != NSU_INVALID_SOCKET) {
        int one = 1;
#ifdef _WIN32
        setsockopt(decoy, SOL_SOCKET, SO_EXCLUSIVEADDRUSE, (const char *)&one, sizeof(one));
#else
        setsockopt(decoy, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
#endif
        struct sockaddr_in addr;
        memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_port = htons((unsigned short)p0);
        addr.sin_addr.s_addr = htonl(0x7f000001u);
        if (bind(decoy, (struct sockaddr *)&addr, sizeof(addr)) != 0 || listen(decoy, 4) != 0) {
            close_sock(decoy);
            decoy = NSU_INVALID_SOCKET;
        }
    }

    IPC_TEST_CHECK(nsu_instance_claim(key) != 0);
    IPC_TEST_CHECK(g_listen != NSU_INVALID_SOCKET);
    IPC_TEST_CHECK(decoy == NSU_INVALID_SOCKET || g_port != p0);
    IPC_TEST_CHECK(nsu_instance_claim(key) == 0); /* already claimed in this process */
    /* Port 0 decoy is open but never answers NSU PING: probe_port must classify it as non-NSU (2). */
    IPC_TEST_CHECK(decoy == NSU_INVALID_SOCKET || probe_port(p0, 200) == 2);

    /* PING on the actual NSU listener receives OK without surfacing a UI command. */
    client = connect_local(g_port, 200);
    IPC_TEST_CHECK(client != NSU_INVALID_SOCKET);
    if (client != NSU_INVALID_SOCKET) {
        IPC_TEST_CHECK(send_all_nb(client, NSU_IPC_MAGIC "PING\n", NSU_IPC_MAGIC_LEN + 5, 100) != 0);
        char m[64];
        nsu_instance_poll(m, sizeof(m));
        char ack[64];
        long an = recv_line_nb(client, ack, sizeof(ack), nsu_tick_ms() + 500);
        IPC_TEST_CHECK(an == NSU_IPC_MAGIC_LEN + 2 && strcmp(ack, NSU_IPC_MAGIC "OK") == 0);
        close_sock(client);
        client = NSU_INVALID_SOCKET;
    }

    /* Garbage message from a non-NSU client is ignored (never surfaces as a UI command). */
    client = connect_local(g_port, 200);
    IPC_TEST_CHECK(client != NSU_INVALID_SOCKET);
    if (client != NSU_INVALID_SOCKET) {
        const char *garbage = "not-a-valid-message\n";
        send_all_nb(client, garbage, strlen(garbage), 100);
        char m[64];
        IPC_TEST_CHECK(nsu_instance_poll(m, sizeof(m)) == 0);
        close_sock(client);
        client = NSU_INVALID_SOCKET;
    }

    nsu_instance_release();
    if (decoy != NSU_INVALID_SOCKET) close_sock(decoy);

    /* Re-claim on any candidate port (decoy port may sit in TIME_WAIT); notify broadcasts. */
    IPC_TEST_CHECK(nsu_instance_claim(key) != 0 && g_port != 0);
    IPC_TEST_CHECK(nsu_instance_notify(key, "show") != 0);
    int got_show = 0;
    for (int t = 0; t < 50 && !got_show; t++) {
        char m[64] = {0};
        if (nsu_instance_poll(m, sizeof(m))) {
            if (strcmp(m, "show") == 0) got_show = 1;
            else IPC_TEST_CHECK(0);
        } else {
            nsu_sleep_ms(5);
        }
    }
    IPC_TEST_CHECK(got_show == 1);
    nsu_instance_release();
    return ok;
}
