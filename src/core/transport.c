#include "core.h"
#include <ctype.h>

#ifdef _WIN32
#include <iphlpapi.h>
#else
#include <net/if.h>
#endif

/* Keep only bounded cookie name/value pairs; replace rotated cookies within this login attempt. */
static int save_cookie(NsuTransport *t, const char *value, size_t length) {
    size_t n = 0, key;
    int slot;
    const char *eq;
    while (n < length && value[n] != ';')
        n++;
    eq = (const char *)memchr(value, '=', n);
    if (!eq || eq == value || n >= sizeof(t->cookies[0]))
        return 0;
    key = (size_t)(eq - value) + 1;
    for (slot = 0; slot < t->cookie_count; slot++)
        if (!strncmp(t->cookies[slot], value, key))
            break;
    if (slot == 16)
        return 0;
    if (slot == t->cookie_count)
        t->cookie_count++;
    memcpy(t->cookies[slot], value, n);
    t->cookies[slot][n] = '\0';
    return 1;
}

/* Decode bounded HTTP framing and session cookies without accepting redirects or compressed bodies. */
static int decode_response(NsuTransport *t, char *raw, size_t length, char *out, size_t cap) {
    char *header_end = strstr(raw, "\r\n\r\n"), *line = strstr(raw, "\r\n");
    size_t content_length = 0, used = 0;
    int has_length = 0, chunked = 0;
    if (!header_end || !line || line > header_end ||
        (strncmp(raw, "HTTP/1.1 200 ", 13) && strncmp(raw, "HTTP/1.0 200 ", 13)))
        return 0;
    line += 2;
    while (line < header_end) {
        char *end = strstr(line, "\r\n"), *value = strchr(line, ':');
        size_t key;
        if (!end || !value || value >= end)
            return 0;
        key = (size_t)(value - line);
        for (value++; value < end && (*value == ' ' || *value == '\t'); value++) {
        }
        if (key == 10 && !nsu_strncasecmp(line, "Set-Cookie", key)) {
            if (!save_cookie(t, value, (size_t)(end - value)))
                return 0;
        } else if (key == 14 && !nsu_strncasecmp(line, "Content-Length", key)) {
            char *tail = NULL;
            unsigned long parsed;
            if (has_length || value == end)
                return 0;
            parsed = strtoul(value, &tail, 10);
            if (tail != end || parsed >= cap)
                return 0;
            content_length = parsed;
            has_length = 1;
        } else if (key == 17 && !nsu_strncasecmp(line, "Transfer-Encoding", key)) {
            if (end - value != 7 || nsu_strncasecmp(value, "chunked", 7))
                return 0;
            chunked = 1;
        } else if (key == 16 && !nsu_strncasecmp(line, "Content-Encoding", key)) {
            return 0;
        }
        line = end + 2;
    }
    char *body = header_end + 4, *limit = raw + length;
    if (chunked) {
        if (has_length)
            return 0;
        while (body < limit) {
            char *tail = NULL, *end = strstr(body, "\r\n");
            unsigned long n;
            if (!end || end - body > 16 || !isxdigit((unsigned char)*body))
                return 0;
            n = strtoul(body, &tail, 16);
            if (tail != end || n >= cap - used)
                return 0;
            body = end + 2;
            if (!n) {
                out[used] = '\0';
                return 1;
            }
            if ((size_t)(limit - body) < (size_t)n + 2 || memcmp(body + n, "\r\n", 2))
                return 0;
            memcpy(out + used, body, n);
            used += n;
            body += n + 2;
        }
        return 0;
    }
    used = (size_t)(limit - body);
    if (used >= cap || (has_length && used != content_length))
        return 0;
    memcpy(out, body, used);
    out[used] = '\0';
    return 1;
}

/* Wait within a total request deadline (milliseconds). */
static int socket_ready(
#ifdef _WIN32
    SOCKET sock
#else
    int sock
#endif
    , int writing, uint64_t deadline) {
    uint64_t now = nsu_tick_ms();
    if (now >= deadline)
        return 0;
#ifndef _WIN32
    struct pollfd pfd;
    pfd.fd = sock;
    pfd.events = writing ? POLLOUT : POLLIN;
    pfd.revents = 0;
    for (;;) {
        int r = poll(&pfd, 1, (int)(deadline - now));
        if (r > 0)
            return 1;
        if (r < 0 && errno == EINTR) {
            now = nsu_tick_ms();
            if (now >= deadline)
                return 0;
            continue;
        }
        return 0;
    }
#else
    fd_set set;
    struct timeval timeout;
    uint64_t remaining = deadline - now;
    FD_ZERO(&set);
    FD_SET(sock, &set);
    timeout.tv_sec = (long)(remaining / 1000);
    timeout.tv_usec = (long)(remaining % 1000) * 1000;
    return select(0, writing ? NULL : &set, writing ? &set : NULL, NULL, &timeout) > 0;
#endif
}

static int set_nonblocking(
#ifdef _WIN32
    SOCKET sock
#else
    int sock
#endif
) {
#ifdef _WIN32
    u_long on = 1;
    return ioctlsocket(sock, FIONBIO, &on) == 0;
#else
    int flags = fcntl(sock, F_GETFL, 0);
    return flags >= 0 && fcntl(sock, F_SETFL, flags | O_NONBLOCK) == 0;
#endif
}

/* POST to the fixed portal through the selected NIC; never alter system routes or adapter MACs. */
int nsu_portal_post(NsuTransport *t, const char *body, char *reply, size_t cap) {
#ifdef _WIN32
    SOCKET sock = INVALID_SOCKET;
    int error = 0, error_size = sizeof(error), n;
#else
    int sock = -1, n;
#endif
    struct sockaddr_in local, remote;
    char *request = NULL, *raw = NULL;
    size_t body_len = strlen(body), req_len = 0;
    int ok = 0, connected = 0;
    uint64_t deadline = nsu_tick_ms() + 12000;
    /* Adapter index/IP are optional socket routing hints (bypass Clash TUN when present); never required. */
    request = (char *)calloc(200000, 1);
    raw = (char *)calloc(98304, 1);
    if (!request || !raw)
        goto done;
    req_len = (size_t)snprintf(request, 200000,
                               "POST /Auth.ashx HTTP/1.0\r\nHost: 2.2.2.2\r\n"
                               "User-Agent: NSU-NetLogin/%s\r\nContent-Type: application/json; charset=utf-8\r\n"
                               "Connection: close\r\nContent-Length: %lu\r\n",
                               NSU_VERSION, (unsigned long)body_len);
    if (t->cookie_count) {
        req_len += (size_t)snprintf(request + req_len, 200000 - req_len, "Cookie: ");
        for (int i = 0; i < t->cookie_count; i++)
            req_len += (size_t)snprintf(request + req_len, 200000 - req_len, "%s%s", i ? "; " : "",
                                        t->cookies[i]);
        req_len += (size_t)snprintf(request + req_len, 200000 - req_len, "\r\n");
    }
    req_len += (size_t)snprintf(request + req_len, 200000 - req_len, "\r\n%s", body);
    if (req_len >= 199990)
        goto done;

    /*
     * Direct TCP connection to the campus portal 2.2.2.2:80.
     * Never uses libcurl, HTTP_PROXY/HTTPS_PROXY/ALL_PROXY or system (Clash/WinINET/CFNetwork) proxy.
     * Bind to the physical adapter's source IP and interface index so Clash TUN / virtual NICs
     * cannot hijack authentication traffic.
     */
    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = inet_addr(t->adapter.ip);
    remote.sin_family = AF_INET;
    remote.sin_port = htons(80);
    remote.sin_addr.s_addr = inet_addr("2.2.2.2");

#ifdef _WIN32
#ifndef IP_UNICAST_IF
#define IP_UNICAST_IF 31
#endif
    nsu_ensure_winsock();
    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET)
        goto done;
    if (t->adapter.index) {
        uint32_t index = htonl((uint32_t)t->adapter.index);
        (void)setsockopt(sock, IPPROTO_IP, IP_UNICAST_IF, (const char *)&index, sizeof(index));
    }
#else
    nsu_ensure_winsock();
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        goto done;
    if (t->adapter.index) {
        unsigned int index = (unsigned int)t->adapter.index;
#if defined(__APPLE__)
        int ifindex = (int)index;
        (void)setsockopt(sock, IPPROTO_IP, IP_BOUND_IF, &ifindex, sizeof(ifindex));
#else
        uint32_t net_index = htonl((uint32_t)index);
#ifdef IP_UNICAST_IF
        (void)setsockopt(sock, IPPROTO_IP, IP_UNICAST_IF, &net_index, sizeof(net_index));
#endif
        if (t->adapter.name[0]) {
            (void)setsockopt(sock, SOL_SOCKET, SO_BINDTODEVICE, t->adapter.name,
                             (socklen_t)strlen(t->adapter.name));
        }
#endif
    }
#endif
    if (local.sin_addr.s_addr != INADDR_ANY &&
        bind(sock, (struct sockaddr *)&local, sizeof(local)) != 0)
        goto done;
    if (!set_nonblocking(sock))
        goto done;
    n = connect(sock, (struct sockaddr *)&remote, sizeof(remote));
#ifdef _WIN32
    if (n != 0 && WSAGetLastError() != WSAEWOULDBLOCK)
        goto done;
#else
    if (n != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK)
        goto done;
#endif
    if (!socket_ready(sock, 1, deadline))
        goto done;
#ifdef _WIN32
    if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&error, &error_size) != 0 || error)
        goto done;
#else
    {
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err)
            goto done;
    }
#endif
    connected = 1;
    (void)connected;
    {
        size_t sent = 0;
        while (sent < req_len) {
            if (!socket_ready(sock, 1, deadline))
                goto done;
#ifdef _WIN32
            n = send(sock, request + sent, (int)(req_len - sent), 0);
            if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
                continue;
#else
            n = (int)send(sock, request + sent, req_len - sent, 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                continue;
#endif
            if (n <= 0)
                goto done;
            sent += (size_t)n;
        }
    }
    {
        size_t received = 0;
        while (received < 98303) {
            if (!socket_ready(sock, 0, deadline))
                goto done;
#ifdef _WIN32
            n = recv(sock, raw + received, (int)(98303 - received), 0);
            if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
                continue;
#else
            n = (int)recv(sock, raw + received, 98303 - received, 0);
            if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
                continue;
#endif
            if (n < 0)
                goto done;
            if (n == 0) {
                ok = decode_response(t, raw, received, reply, cap);
                break;
            }
            received += (size_t)n;
        }
    }
done:
#ifdef _WIN32
    if (sock != INVALID_SOCKET)
        closesocket(sock);
#else
    if (sock >= 0)
        close(sock);
#endif
    if (request) {
        nsu_secure_zero(request, 200000);
        free(request);
    }
    if (raw) {
        nsu_secure_zero(raw, 98304);
        free(raw);
    }
    return ok;
}

/* Direct HTTP GET of http://2.2.2.2/ to verify the campus WebCC portal page; never uses any proxy. */
static int raw_contains_ci(const char *hay, const char *needle) {
    size_t nl = strlen(needle);
    const char *p;
    for (p = hay; *p; p++) {
        if (nsu_strncasecmp(p, needle, nl) == 0)
            return 1;
    }
    return 0;
}

int nsu_campus_probe(const NsuAdapter *adapter) {
#ifdef _WIN32
    SOCKET sock = INVALID_SOCKET;
    int n;
#else
    int sock = -1, n;
#endif
    struct sockaddr_in local, remote;
    char request[256];
    int req_len;
    char *raw = NULL;
    size_t received = 0, sent = 0, req_size;
    uint64_t deadline = nsu_tick_ms() + 4000;
    int found = 0;

    raw = (char *)calloc(65537, 1);
    if (!raw)
        return 0;

    req_len = snprintf(request, sizeof(request),
                       "GET / HTTP/1.0\r\nHost: 2.2.2.2\r\nUser-Agent: NSU-NetLogin/%s\r\nConnection: close\r\n\r\n",
                       NSU_VERSION);
    if (req_len <= 0 || (size_t)req_len >= sizeof(request))
        goto done;
    req_size = (size_t)req_len;

    memset(&local, 0, sizeof(local));
    memset(&remote, 0, sizeof(remote));
    local.sin_family = AF_INET;
    if (adapter && adapter->ip[0])
        local.sin_addr.s_addr = inet_addr(adapter->ip);
    remote.sin_family = AF_INET;
    remote.sin_port = htons(80);
    remote.sin_addr.s_addr = inet_addr("2.2.2.2");

#ifdef _WIN32
#ifndef IP_UNICAST_IF
#define IP_UNICAST_IF 31
#endif
    nsu_ensure_winsock();
    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET)
        goto done;
    if (adapter && adapter->index) {
        uint32_t index = htonl((uint32_t)adapter->index);
        (void)setsockopt(sock, IPPROTO_IP, IP_UNICAST_IF, (const char *)&index, sizeof(index));
    }
#else
    nsu_ensure_winsock();
    sock = socket(AF_INET, SOCK_STREAM, 0);
    if (sock < 0)
        goto done;
    if (adapter && adapter->index) {
#if defined(__APPLE__)
        int ifindex = (int)adapter->index;
        (void)setsockopt(sock, IPPROTO_IP, IP_BOUND_IF, &ifindex, sizeof(ifindex));
#else
        uint32_t net_index = htonl((uint32_t)adapter->index);
#ifdef IP_UNICAST_IF
        (void)setsockopt(sock, IPPROTO_IP, IP_UNICAST_IF, &net_index, sizeof(net_index));
#endif
        if (adapter->name[0])
            (void)setsockopt(sock, SOL_SOCKET, SO_BINDTODEVICE, adapter->name,
                             (socklen_t)strlen(adapter->name));
#endif
    }
#endif
    if (local.sin_addr.s_addr)
        (void)bind(sock, (struct sockaddr *)&local, sizeof(local));
    if (!set_nonblocking(sock))
        goto done;
    n = connect(sock, (struct sockaddr *)&remote, sizeof(remote));
#ifdef _WIN32
    if (n != 0 && WSAGetLastError() != WSAEWOULDBLOCK)
        goto done;
#else
    if (n != 0 && errno != EINPROGRESS && errno != EWOULDBLOCK)
        goto done;
#endif
    if (!socket_ready(sock, 1, deadline))
        goto done;
    {
#ifdef _WIN32
        int error = 0, error_size = sizeof(error);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&error, &error_size) != 0 || error)
            goto done;
#else
        int err = 0;
        socklen_t elen = sizeof(err);
        if (getsockopt(sock, SOL_SOCKET, SO_ERROR, &err, &elen) != 0 || err)
            goto done;
#endif
    }
    while (sent < req_size) {
        if (!socket_ready(sock, 1, deadline))
            goto done;
#ifdef _WIN32
        n = send(sock, request + sent, (int)(req_size - sent), 0);
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
            continue;
#else
        n = (int)send(sock, request + sent, req_size - sent, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
#endif
        if (n <= 0)
            goto done;
        sent += (size_t)n;
    }
    while (received < 65536) {
        char *he, *body;
        if (!socket_ready(sock, 0, deadline)) {
            /* Evaluate whatever arrived before timeout. */
            break;
        }
#ifdef _WIN32
        n = recv(sock, raw + received, (int)(65536 - received), 0);
        if (n < 0 && WSAGetLastError() == WSAEWOULDBLOCK)
            continue;
#else
        n = (int)recv(sock, raw + received, 65536 - received, 0);
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR))
            continue;
#endif
        if (n < 0)
            goto done;
        received += (size_t)n;
        raw[received] = '\0';
        he = strstr(raw, "\r\n\r\n");
        if (he) {
            body = he + 4;
            if ((strncmp(raw, "HTTP/1.1 200 ", 13) == 0 || strncmp(raw, "HTTP/1.0 200 ", 13) == 0) &&
                raw_contains_ci(body, "WebCC")) {
                found = 1;
                goto done;
            }
        }
        if (n == 0)
            break;
    }
done:
#ifdef _WIN32
    if (sock != INVALID_SOCKET)
        closesocket(sock);
#else
    if (sock >= 0)
        close(sock);
#endif
    free(raw);
    return found;
}

int nsu_transport_tests(void) {
    NsuTransport t;
    char output[64];
    char fixed[] = "HTTP/1.1 200 OK\r\nSet-Cookie: sid=one; Path=/\r\nContent-Length: 2\r\n\r\n{}";
    char chunked[] = "HTTP/1.1 200 OK\r\nSet-Cookie: sid=two; Path=/\r\nTransfer-Encoding: chunked\r\n\r\n"
                     "2\r\n{}\r\n0\r\n\r\n";
    int ok;
    memset(&t, 0, sizeof(t));
    ok = decode_response(&t, fixed, sizeof(fixed) - 1, output, sizeof(output)) && !strcmp(output, "{}");
    ok = ok && decode_response(&t, chunked, sizeof(chunked) - 1, output, sizeof(output)) &&
         !strcmp(output, "{}") && t.cookie_count == 1 && !strcmp(t.cookies[0], "sid=two");
    ok = ok && !decode_response(&t, fixed, sizeof(fixed) - 2, output, sizeof(output));
    {
        NsuAdapter a, b;
        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        ok = ok && nsu_same_adapter(&a, &b);
        b.index = 1;
        ok = ok && !nsu_same_adapter(&a, &b);
    }
    return ok;
}
