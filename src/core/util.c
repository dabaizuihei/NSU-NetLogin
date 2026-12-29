#include "core.h"
#include <ctype.h>

#ifdef _WIN32
#include <direct.h>
#include <shlobj.h>
#include <sys/stat.h>
#else
#include <sys/time.h>
#endif

char nsu_error[NSU_ERROR_CAP];

void nsu_set_error(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(nsu_error, sizeof(nsu_error), fmt, ap);
    va_end(ap);
    nsu_error[sizeof(nsu_error) - 1] = '\0';
}

const char *nsu_version(void) { return NSU_VERSION; }

void nsu_secure_zero(void *p, size_t n) {
    if (!p || !n)
        return;
#if defined(_WIN32)
    SecureZeroMemory(p, n);
#else
    volatile unsigned char *v = (volatile unsigned char *)p;
    while (n--)
        *v++ = 0;
#endif
}

size_t nsu_strlcpy(char *dst, const char *src, size_t cap) {
    size_t n = src ? strlen(src) : 0;
    if (cap) {
        size_t copy = n < cap - 1 ? n : cap - 1;
        if (copy)
            memcpy(dst, src, copy);
        dst[copy] = '\0';
    }
    return n;
}

size_t nsu_strlcat(char *dst, const char *src, size_t cap) {
    size_t d = strlen(dst), s = src ? strlen(src) : 0;
    if (d + 1 >= cap)
        return cap + s;
    size_t copy = cap - d - 1 < s ? cap - d - 1 : s;
    if (copy)
        memcpy(dst + d, src, copy);
    dst[d + copy] = '\0';
    return d + s;
}

/* Decode one UTF-8 scalar; returns 1 on success. Rejects overlong forms and surrogates. */
int nsu_utf8_decode(const char *s, size_t *used, unsigned *cp) {
    const unsigned char *p = (const unsigned char *)s;
    unsigned c = p[0];
    if (!c)
        return 0;
    if (c < 0x80) {
        *cp = c;
        *used = 1;
        return 1;
    }
    if ((c & 0xE0) == 0xC0) {
        if ((p[1] & 0xC0) != 0x80)
            return 0;
        *cp = ((c & 0x1F) << 6) | (p[1] & 0x3F);
        *used = 2;
        return *cp >= 0x80;
    }
    if ((c & 0xF0) == 0xE0) {
        if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80)
            return 0;
        *cp = ((c & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
        *used = 3;
        return *cp >= 0x800 && !(*cp >= 0xD800 && *cp <= 0xDFFF);
    }
    if ((c & 0xF8) == 0xF0) {
        if ((p[1] & 0xC0) != 0x80 || (p[2] & 0xC0) != 0x80 || (p[3] & 0xC0) != 0x80)
            return 0;
        *cp = ((c & 0x07) << 18) | ((p[1] & 0x3F) << 12) | ((p[2] & 0x3F) << 6) | (p[3] & 0x3F);
        *used = 4;
        return *cp >= 0x10000 && *cp <= 0x10FFFF;
    }
    return 0;
}

int nsu_utf8_encode(unsigned cp, char *out, size_t cap) {
    if (cp < 0x80) {
        if (cap < 2)
            return 0;
        out[0] = (char)cp;
        out[1] = '\0';
        return 1;
    }
    if (cp < 0x800) {
        if (cap < 3)
            return 0;
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        out[2] = '\0';
        return 2;
    }
    if (cp < 0x10000) {
        if (cap < 4 || (cp >= 0xD800 && cp <= 0xDFFF))
            return 0;
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        out[3] = '\0';
        return 3;
    }
    if (cp <= 0x10FFFF) {
        if (cap < 5)
            return 0;
        out[0] = (char)(0xF0 | (cp >> 18));
        out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[3] = (char)(0x80 | (cp & 0x3F));
        out[4] = '\0';
        return 4;
    }
    return 0;
}

int nsu_utf8_valid(const char *s) {
    size_t used;
    unsigned cp;
    while (*s) {
        if (!nsu_utf8_decode(s, &used, &cp))
            return 0;
        s += used;
    }
    return 1;
}

char *nsu_trim(char *s) {
    char *end;
    while (*s && isspace((unsigned char)*s))
        s++;
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1]))
        *--end = '\0';
    return s;
}

int nsu_file_exists(const char *path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES;
#else
    struct stat st;
    return stat(path, &st) == 0;
#endif
}

int nsu_mkdir_p(const char *path) {
    char tmp[1024];
    size_t len;
    if (!path || !*path)
        return 0;
    nsu_strlcpy(tmp, path, sizeof(tmp));
    len = strlen(tmp);
    while (len > 1 && (tmp[len - 1] == '/' || tmp[len - 1] == '\\'))
        tmp[--len] = '\0';
    for (char *p = tmp + 1; *p; p++) {
        if (*p == '/' || *p == '\\') {
            char saved = *p;
            *p = '\0';
#ifdef _WIN32
            if (tmp[0] && tmp[1] != ':')
                _mkdir(tmp);
#else
            mkdir(tmp, 0755);
#endif
            *p = saved;
        }
    }
#ifdef _WIN32
    if (len == 2 && tmp[1] == ':')
        return 1;
    if (_mkdir(tmp) == 0 || errno == EEXIST)
        return 1;
    return nsu_file_exists(tmp);
#else
    if (mkdir(tmp, 0755) == 0 || errno == EEXIST)
        return 1;
    return nsu_file_exists(tmp);
#endif
}

int nsu_read_file(const char *path, void *buf, size_t cap, size_t *out_len) {
    FILE *f = fopen(path, "rb");
    size_t n;
    if (!f)
        return 0;
    n = fread(buf, 1, cap, f);
    int extra = fgetc(f);
    fclose(f);
    if (extra != EOF)
        return 0;
    if (out_len)
        *out_len = n;
    return 1;
}

int nsu_write_file_atomic(const char *path, const void *data, size_t len) {
    char tmp[1200];
    FILE *f;
    int ok = 0;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp", path) >= (int)sizeof(tmp))
        return 0;
    f = fopen(tmp, "wb");
    if (!f)
        return 0;
    if (fwrite(data, 1, len, f) == len && fflush(f) == 0) {
#ifdef _WIN32
        ok = _commit(_fileno(f)) == 0;
#else
        ok = fsync(fileno(f)) == 0;
#endif
    }
    fclose(f);
    if (ok) {
#ifdef _WIN32
        ok = MoveFileExA(tmp, path, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0;
#else
        ok = rename(tmp, path) == 0;
#endif
    }
    if (!ok)
        remove(tmp);
    return ok;
}

/* ----------------------------------------------------------------- data dir */

static char g_data_dir[1024];
static int g_data_dir_override;

void nsu_set_data_dir(const char *dir) {
    if (dir && *dir) {
        nsu_strlcpy(g_data_dir, dir, sizeof(g_data_dir));
        g_data_dir_override = 1;
    } else {
        g_data_dir[0] = '\0';
        g_data_dir_override = 0;
    }
}

const char *nsu_data_dir(void) {
    const char *env;
    if (g_data_dir_override)
        return g_data_dir;
    if (g_data_dir[0])
        return g_data_dir;
    env = getenv("NSU_DATA_DIR");
    if (env && *env) {
        nsu_strlcpy(g_data_dir, env, sizeof(g_data_dir));
        return g_data_dir;
    }
#ifdef _WIN32
    {
        const char *base = getenv("LOCALAPPDATA");
        if (!base || !*base)
            base = getenv("APPDATA");
        if (!base || !*base)
            base = getenv("USERPROFILE");
        if (!base || !*base)
            base = ".";
        snprintf(g_data_dir, sizeof(g_data_dir), "%s\\CampusNetworkLogin", base);
    }
#elif defined(__APPLE__)
    {
        const char *home = getenv("HOME");
        snprintf(g_data_dir, sizeof(g_data_dir), "%s/Library/Application Support/CampusNetworkLogin",
                 home && *home ? home : ".");
    }
#else
    {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && *xdg)
            snprintf(g_data_dir, sizeof(g_data_dir), "%s/CampusNetworkLogin", xdg);
        else
            snprintf(g_data_dir, sizeof(g_data_dir), "%s/.local/share/CampusNetworkLogin",
                     home && *home ? home : ".");
    }
#endif
    return g_data_dir;
}

void nsu_data_path(const char *name, char *out, size_t cap) {
    const char *dir = nsu_data_dir();
    nsu_mkdir_p(dir);
#ifdef _WIN32
    snprintf(out, cap, "%s\\%s", dir, name);
#else
    snprintf(out, cap, "%s/%s", dir, name);
#endif
}

/* --------------------------------------------------------------------- log */

void nsu_log_write(const char *message) {
    char path[1200], backup[1220], line[2400];
    time_t now = time(NULL);
    struct tm tmv;
    FILE *f;
    long size;
#ifdef _WIN32
    {
        const struct tm *lt = localtime(&now);
        if (lt) tmv = *lt; else memset(&tmv, 0, sizeof(tmv));
    }
#else
    localtime_r(&now, &tmv);
#endif
    nsu_data_path("CampusLogin.log", path, sizeof(path));
    f = fopen(path, "rb");
    if (f) {
        fseek(f, 0, SEEK_END);
        size = ftell(f);
        fclose(f);
        if (size > 1048576) {
            snprintf(backup, sizeof(backup), "%s.previous", path);
            remove(backup);
            rename(path, backup);
        }
    }
    snprintf(line, sizeof(line), "%04d-%02d-%02d %02d:%02d:%02d %s\n", tmv.tm_year + 1900,
             tmv.tm_mon + 1, tmv.tm_mday, tmv.tm_hour, tmv.tm_min, tmv.tm_sec, message ? message : "");
    f = fopen(path, "ab");
    if (f) {
        fwrite(line, 1, strlen(line), f);
        fclose(f);
    }
}

uint64_t nsu_tick_ms(void) {
#ifdef _WIN32
    return (uint64_t)GetTickCount64();
#else
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
#endif
}

void nsu_sleep_ms(unsigned ms) {
#ifdef _WIN32
    Sleep(ms);
#else
    struct timespec ts;
    ts.tv_sec = ms / 1000;
    ts.tv_nsec = (long)(ms % 1000) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
#endif
}
