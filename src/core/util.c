#include "core.h"
#include <ctype.h>
#include <stdint.h>

#ifdef _WIN32
#include <direct.h>
#include <process.h>
#include <shlobj.h>
#include <sys/stat.h>
#else
#include <sys/time.h>
#include <sys/stat.h>
#include <dirent.h>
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
    char tmp[1280];
    FILE *f;
    int ok = 0;
    static volatile unsigned g_atomic_seq = 0;
    unsigned seq;
#ifdef _WIN32
    unsigned long pid = (unsigned long)_getpid();
    InterlockedIncrement((volatile LONG *)&g_atomic_seq);
    seq = (unsigned)g_atomic_seq;
#else
    unsigned long pid = (unsigned long)getpid();
    seq = __atomic_add_fetch(&g_atomic_seq, 1u, __ATOMIC_RELAXED);
#endif
    if (!path || !path[0])
        return 0;
    if (snprintf(tmp, sizeof(tmp), "%s.tmp.%lu.%u", path, pid, seq) >= (int)sizeof(tmp))
        return 0;
    f = fopen(tmp, "wb");
    if (!f)
        return 0;
#ifndef _WIN32
    /* Encrypted account files must be owner-only (0600) regardless of umask. */
    fchmod(fileno(f), 0600);
#endif
    if (len > 0 && fwrite(data, 1, len, f) == len && fflush(f) == 0) {
#ifdef _WIN32
        ok = _commit(_fileno(f)) == 0;
#else
        ok = fsync(fileno(f)) == 0;
#endif
    } else if (len == 0 && fflush(f) == 0) {
        ok = 1;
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


static int util_path_is_dir(const char *path) {
#ifdef _WIN32
    DWORD attr = GetFileAttributesA(path);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
#else
    struct stat st;
    return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
#endif
}

int nsu_migrate_data_dir(const char *old_dir, const char *new_dir) {
    if (!old_dir || !old_dir[0] || !new_dir || !new_dir[0]) return 0;
    /* Never overwrite or merge into an already-existing NSU-NetLogin data directory. */
    if (util_path_is_dir(new_dir)) return 1;
    if (!util_path_is_dir(old_dir)) return 0;
    if (!nsu_mkdir_p(new_dir)) return 0;
#ifndef _WIN32
    chmod(new_dir, 0700);
#endif

    int copied = 1;
#ifdef _WIN32
    char pat[1280];
    if (snprintf(pat, sizeof(pat), "%s\\*", old_dir) >= (int)sizeof(pat)) return 0;
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return 0;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        char src[1300], dst[1300];
        if (snprintf(src, sizeof(src), "%s\\%s", old_dir, fd.cFileName) >= (int)sizeof(src) ||
            snprintf(dst, sizeof(dst), "%s\\%s", new_dir, fd.cFileName) >= (int)sizeof(dst)) continue;
        if (strstr(fd.cFileName, ".tmp.")) continue;
        HANDLE hf = CreateFileA(src, GENERIC_READ, FILE_SHARE_READ, NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
        if (hf == INVALID_HANDLE_VALUE) continue;
        DWORD sz = GetFileSize(hf, NULL);
        if (sz == INVALID_FILE_SIZE || sz > 8u * 1024u * 1024u) { CloseHandle(hf); continue; }
        unsigned char *buf = (unsigned char *)malloc(sz ? (size_t)sz : 1);
        DWORD rd = 0;
        int ok = 0;
        if (buf) {
            if (ReadFile(hf, buf, sz, &rd, NULL) && rd == sz) ok = nsu_write_file_atomic(dst, buf, rd);
            free(buf);
        }
        CloseHandle(hf);
        if (!ok) copied = 0;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    DIR *d = opendir(old_dir);
    if (!d) return 0;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) continue;
        if (strstr(ent->d_name, ".tmp.")) continue;
        char src[1300], dst[1300];
        if (snprintf(src, sizeof(src), "%s/%s", old_dir, ent->d_name) >= (int)sizeof(src) ||
            snprintf(dst, sizeof(dst), "%s/%s", new_dir, ent->d_name) >= (int)sizeof(dst)) continue;
        struct stat st;
        if (stat(src, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0 || st.st_size > 8 * 1024 * 1024) continue;
        size_t want = (size_t)st.st_size;
        unsigned char *buf = (unsigned char *)malloc(want ? want : 1);
        size_t got = 0;
        int ok = 0;
        if (buf) {
            FILE *fp = fopen(src, "rb");
            if (fp) {
                got = fread(buf, 1, want, fp);
                fclose(fp);
                if (got == want) ok = nsu_write_file_atomic(dst, buf, want);
            }
            free(buf);
        }
        if (!ok) copied = 0;
    }
    closedir(d);
#endif
    return copied;
}

static void migrate_legacy_default_dir(const char *new_dir) {
    char old_dir[1200];
    const char *base;
#ifdef _WIN32
    base = getenv("LOCALAPPDATA");
    if (!base || !*base) base = getenv("APPDATA");
    if (!base || !*base) base = getenv("USERPROFILE");
    if (!base || !*base) base = ".";
    snprintf(old_dir, sizeof(old_dir), "%s\\CampusNetworkLogin", base);
#elif defined(__APPLE__)
    base = getenv("HOME");
    snprintf(old_dir, sizeof(old_dir), "%s/Library/Application Support/CampusNetworkLogin",
             base && *base ? base : ".");
#else
    base = getenv("XDG_DATA_HOME");
    if (base && *base)
        snprintf(old_dir, sizeof(old_dir), "%s/CampusNetworkLogin", base);
    else {
        base = getenv("HOME");
        snprintf(old_dir, sizeof(old_dir), "%s/.local/share/CampusNetworkLogin",
                 base && *base ? base : ".");
    }
#endif
    (void)nsu_migrate_data_dir(old_dir, new_dir);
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
        snprintf(g_data_dir, sizeof(g_data_dir), "%s\\NSU-NetLogin", base);
    }
#elif defined(__APPLE__)
    {
        const char *home = getenv("HOME");
        snprintf(g_data_dir, sizeof(g_data_dir), "%s/Library/Application Support/NSU-NetLogin",
                 home && *home ? home : ".");
    }
#else
    {
        const char *xdg = getenv("XDG_DATA_HOME");
        const char *home = getenv("HOME");
        if (xdg && *xdg)
            snprintf(g_data_dir, sizeof(g_data_dir), "%s/NSU-NetLogin", xdg);
        else
            snprintf(g_data_dir, sizeof(g_data_dir), "%s/.local/share/NSU-NetLogin",
                     home && *home ? home : ".");
    }
#endif
    migrate_legacy_default_dir(g_data_dir);
    return g_data_dir;
}

void nsu_data_path(const char *name, char *out, size_t cap) {
    const char *dir = nsu_data_dir();
    nsu_mkdir_p(dir);
#ifdef _WIN32
    snprintf(out, cap, "%s\\%s", dir, name);
#else
    /* Restrict our data directory to the owner (holds encrypted passwords and account index). */
    chmod(dir, 0700);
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
    nsu_data_path("NSU-NetLogin.log", path, sizeof(path));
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

#ifdef _WIN32
static INIT_ONCE g_wsa_once = INIT_ONCE_STATIC_INIT;
static BOOL CALLBACK nsu_wsa_once_cb(PINIT_ONCE once, PVOID param, PVOID *ctx) {
    (void)once; (void)param; (void)ctx;
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0 ? TRUE : FALSE;
}
void nsu_ensure_winsock(void) {
    InitOnceExecuteOnce(&g_wsa_once, nsu_wsa_once_cb, NULL, NULL);
}
#else
void nsu_ensure_winsock(void) {}
#endif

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
