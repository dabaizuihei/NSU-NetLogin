#include "core.h"

#ifdef _WIN32
typedef SOCKET nsu_sock_t;
#define NSU_INVALID_SOCKET INVALID_SOCKET
#else
typedef int nsu_sock_t;
#define NSU_INVALID_SOCKET (-1)
#endif

static nsu_sock_t g_listen = NSU_INVALID_SOCKET;
static int g_port;

static int instance_port(const char *key) {
    unsigned long h = 2166136261u;
    for (const unsigned char *p = (const unsigned char *)(key ? key : ""); *p; p++) {
        h ^= *p;
        h *= 16777619u;
    }
    return 47100 + (int)(h % 500u);
}

static void set_nonblock(nsu_sock_t s) {
#ifdef _WIN32
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
#else
    int flags = fcntl(s, F_GETFL, 0);
    if (flags >= 0)
        fcntl(s, F_SETFL, flags | O_NONBLOCK);
#endif
}

int nsu_instance_claim(const char *key) {
    struct sockaddr_in addr;
    nsu_sock_t s;
    int port = instance_port(key);
    int yes = 1;
    if (g_listen != NSU_INVALID_SOCKET)
        return 1;
    s = socket(AF_INET, SOCK_STREAM, 0);
    if (s == NSU_INVALID_SOCKET)
        return 1; /* never block startup just because local IPC is unavailable */
#ifndef _WIN32
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes));
#else
    (void)yes;
#endif
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(0x7F000001u);
    addr.sin_port = htons((unsigned short)port);
    if (bind(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return 0;
    }
    listen(s, 4);
    set_nonblock(s);
    g_listen = s;
    g_port = port;
    return 1;
}

int nsu_instance_notify(const char *key, const char *message) {
    struct sockaddr_in addr;
    nsu_sock_t s = socket(AF_INET, SOCK_STREAM, 0);
    int port = instance_port(key);
    char line[128];
    size_t len;
    if (s == NSU_INVALID_SOCKET)
        return 0;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(0x7F000001u);
    addr.sin_port = htons((unsigned short)port);
    if (connect(s, (struct sockaddr *)&addr, sizeof(addr)) != 0) {
#ifdef _WIN32
        closesocket(s);
#else
        close(s);
#endif
        return 0;
    }
    snprintf(line, sizeof(line), "%s\n", message ? message : "show");
    len = strlen(line);
    (void)send(s, line, (int)len, 0);
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
    return 1;
}

int nsu_instance_poll(char *message, size_t cap) {
    nsu_sock_t client;
    struct sockaddr_in addr;
#ifdef _WIN32
    int alen = sizeof(addr);
#else
    socklen_t alen = sizeof(addr);
#endif
    char buf[128];
    int n;
    if (g_listen == NSU_INVALID_SOCKET)
        return 0;
    client = accept(g_listen, (struct sockaddr *)&addr, &alen);
    if (client == NSU_INVALID_SOCKET)
        return 0;
    n = (int)recv(client, buf, sizeof(buf) - 1, 0);
#ifdef _WIN32
    closesocket(client);
#else
    close(client);
#endif
    if (n <= 0)
        return 0;
    buf[n] = '\0';
    char *nl = strchr(buf, '\n');
    if (nl)
        *nl = '\0';
    nsu_strlcpy(message, buf, cap);
    return 1;
}

void nsu_instance_release(void) {
    if (g_listen != NSU_INVALID_SOCKET) {
#ifdef _WIN32
        closesocket(g_listen);
#else
        close(g_listen);
#endif
        g_listen = NSU_INVALID_SOCKET;
    }
}
