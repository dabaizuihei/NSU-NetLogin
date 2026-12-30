#include "core.h"

#ifdef _WIN32
#include <wincrypt.h>
#else
#include <sys/stat.h>
#include <dirent.h>
#endif

static int field_ok(const char *s, size_t cap) {
    return memchr(s, '\0', cap) != NULL && nsu_utf8_valid(s);
}

static int config_valid(const NsuConfig *c) {
    return c->version == 1 && c->account[0] && c->password[0] && field_ok(c->account, 256) &&
           field_ok(c->password, 256) && field_ok(c->provider, 16) && field_ok(c->package, 512) &&
           (c->provider[0] == '\0' || !strcmp(c->provider, "移动") || !strcmp(c->provider, "联通") || !strcmp(c->provider, "电信"));
}

static int config_name_ok(const char *name) {
    size_t len, i;
    if (!name) return 0;
    len = strlen(name);
    if (len == 0 || len > 80 || name[0] == '.' || strstr(name, "..")) return 0;
    for (i = 0; i < len; i++) {
        unsigned char ch = (unsigned char)name[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
              (ch >= '0' && ch <= '9') || ch == '_' || ch == '.')) {
            return 0;
        }
    }
    return 1;
}

int nsu_config_save_named(const char *name, const NsuConfig *c) {
    char path[1200];
    NsuConfig copy;
    if (!c || !config_name_ok(name))
        return 0;
    memcpy(&copy, c, sizeof(copy));
    copy.version = 1;
    if (!config_valid(&copy)) {
        nsu_set_error("账号配置不完整或格式无效");
        return 0;
    }
    nsu_data_path(name, path, sizeof(path));
    int ok = 0;
#ifdef _WIN32
    DATA_BLOB in, out;
    in.pbData = (BYTE *)&copy;
    in.cbData = (DWORD)sizeof(copy);
    out.pbData = NULL;
    out.cbData = 0;
    if (CryptProtectData(&in, L"NSU NetLogin config", NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        ok = nsu_write_file_atomic(path, out.pbData, out.cbData);
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
    }
#else
    unsigned char key[32], sealed[sizeof(NsuConfig) + 64], blob[sizeof(NsuConfig) + 96];
    size_t sealed_len = 0;
    if (nsu_machine_key(key)) {
        if (nsu_seal(key, (const unsigned char *)&copy, sizeof(copy), sealed, &sealed_len)) {
            memcpy(blob, "NSUC2", 5);
            memcpy(blob + 5, sealed, sealed_len);
            ok = nsu_write_file_atomic(path, blob, sealed_len + 5);
        }
        nsu_secure_zero(key, sizeof(key));
    }
#endif
    nsu_secure_zero(&copy, sizeof(copy));
    if (!ok)
        nsu_set_error("账号配置保存失败，请检查数据目录权限");
    return ok;
}

int nsu_config_load_named(const char *name, NsuConfig *c) {
    char path[1200];
    unsigned char raw[16384];
    size_t len = 0;
    if (!c)
        return 0;
    memset(c, 0, sizeof(*c));
    if (!config_name_ok(name)) return 0;
    nsu_data_path(name, path, sizeof(path));
#ifndef _WIN32
    /* Tighten permissions of credential files saved by older versions (0644 -> 0600). */
    chmod(path, 0600);
#endif
    if (!nsu_read_file(path, raw, sizeof(raw), &len) || len == 0)
        return 0;
    int ok = 0;
#ifdef _WIN32
    DATA_BLOB in, out;
    in.pbData = raw;
    in.cbData = (DWORD)len;
    out.pbData = NULL;
    out.cbData = 0;
    if (CryptUnprotectData(&in, NULL, NULL, NULL, NULL, CRYPTPROTECT_UI_FORBIDDEN, &out)) {
        if (out.cbData == sizeof(*c)) {
            memcpy(c, out.pbData, sizeof(*c));
            ok = config_valid(c);
        }
        SecureZeroMemory(out.pbData, out.cbData);
        LocalFree(out.pbData);
    }
#else
    if (len > 5 && !memcmp(raw, "NSUC2", 5)) {
        unsigned char key[32], plain[sizeof(NsuConfig) + 16];
        size_t plain_len = 0;
        if (nsu_machine_key(key)) {
            if (nsu_open(key, raw + 5, len - 5, plain, &plain_len) && plain_len == sizeof(*c)) {
                memcpy(c, plain, sizeof(*c));
                ok = config_valid(c);
            }
            nsu_secure_zero(key, sizeof(key));
            nsu_secure_zero(plain, sizeof(plain));
        }
    }
#endif
    nsu_secure_zero(raw, sizeof(raw));
    if (!ok)
        memset(c, 0, sizeof(*c));
    return ok;
}

int nsu_config_remove_named(const char *name) {
    char path[1200];
    int ok = 1;
    if (!config_name_ok(name)) return 0;
    nsu_data_path(name, path, sizeof(path));
    remove(path);
    if (nsu_file_exists(path))
        ok = 0;
    return ok;
}

int nsu_config_save(const NsuConfig *c) {
    return nsu_config_save_named("config.native", c);
}

int nsu_config_load(NsuConfig *c) {
    return nsu_config_load_named("config.native", c);
}

int nsu_config_remove(void) {
    char path[1200];
    int ok = nsu_config_remove_named("config.native");
    nsu_data_path("config.clixml", path, sizeof(path));
    remove(path);
    if (nsu_file_exists(path))
        ok = 0;
    return ok;
}

/* ------------------------------------------------------------ vault index */

#define VAULT_MAX_SLOTS 64
#define VAULT_MAX_NAMES 128

static int vault_slot_id_ok(const char *id) {
    size_t len, i;
    if (!id || !id[0]) return 0;
    len = strlen(id);
    if (len > 20) return 0;
    for (i = 0; i < len; i++) {
        char ch = id[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') || (ch >= '0' && ch <= '9')))
            return 0;
    }
    return 1;
}

static int slot_in_list(char list[][24], int n, const char *id) {
    for (int i = 0; i < n; i++)
        if (strcmp(list[i], id) == 0) return 1;
    return 0;
}

static void add_name_entry(char accounts[][256], char values[][128], int *count,
                           const char *acc, const char *name) {
    if (!acc || !name || !acc[0] || !name[0]) return;
    if (strchr(acc, '\t') || strchr(name, '\t')) return;
    if (strlen(acc) >= 256 || strlen(name) >= 128) return;
    for (int i = 0; i < *count; i++) {
        if (strcmp(accounts[i], acc) == 0) {
            nsu_strlcpy(values[i], name, 128);
            return;
        }
    }
    if (*count >= VAULT_MAX_NAMES) return;
    nsu_strlcpy(accounts[*count], acc, 256);
    nsu_strlcpy(values[*count], name, 128);
    (*count)++;
}

static int slot_file_exists_for(const char *slot_id) {
    char fn[64], path[1200];
    snprintf(fn, sizeof(fn), "acct_%s.native", slot_id);
    nsu_data_path(fn, path, sizeof(path));
    return nsu_file_exists(path);
}

/* Remove acct_<id>.native files not referenced by merged slots, older than 60s so we never delete a
 * slot file that a concurrent process has just written and is about to add to the index. */
static void cleanup_orphan_slot_files(char merged[][24], int merged_n) {
    char idx_path[1200], dir_prefix[1200];
    nsu_data_path("accounts_index.ini", idx_path, sizeof(idx_path));
    nsu_strlcpy(dir_prefix, idx_path, sizeof(dir_prefix));
    char *slash = strrchr(dir_prefix, '/');
    char *bslash = strrchr(dir_prefix, '\\');
    if (bslash && (!slash || bslash > slash)) slash = bslash;
    if (slash) {
        *slash = '\0';
    }
    time_t now = time(NULL);

#ifdef _WIN32
    char pat[1280];
    snprintf(pat, sizeof(pat), "%s\\acct_*.native", dir_prefix[0] ? dir_prefix : ".");
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA(pat, &fd);
    if (h == INVALID_HANDLE_VALUE) return;
    do {
        const char *name = fd.cFileName;
        size_t nl = strlen(name);
        if (nl <= 12 || strncmp(name, "acct_", 5) != 0 || strcmp(name + nl - 7, ".native") != 0)
            continue;
        char id[24];
        size_t il = nl - 12;
        if (il >= sizeof(id)) continue;
        memcpy(id, name + 5, il);
        id[il] = '\0';
        if (!vault_slot_id_ok(id) || slot_in_list(merged, merged_n, id))
            continue;
        ULARGE_INTEGER u;
        u.LowPart = fd.ftLastWriteTime.dwLowDateTime;
        u.HighPart = fd.ftLastWriteTime.dwHighDateTime;
        uint64_t mtime_s = u.QuadPart / 10000000ULL;
        uint64_t now_s = (uint64_t)now + 11644473600ULL;
        if (now_s < mtime_s || (now_s - mtime_s) < 60ULL)
            continue;
        char full[1280];
        snprintf(full, sizeof(full), "%s\\%s", dir_prefix[0] ? dir_prefix : ".", name);
        remove(full);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
#else
    const char *dirpath = dir_prefix[0] ? dir_prefix : ".";
    DIR *d = opendir(dirpath);
    if (!d) return;
    struct dirent *ent;
    while ((ent = readdir(d)) != NULL) {
        const char *name = ent->d_name;
        size_t nl = strlen(name);
        if (nl <= 12 || strncmp(name, "acct_", 5) != 0 || strcmp(name + nl - 7, ".native") != 0)
            continue;
        char id[24];
        size_t il = nl - 12;
        if (il >= sizeof(id)) continue;
        memcpy(id, name + 5, il);
        id[il] = '\0';
        if (!vault_slot_id_ok(id) || slot_in_list(merged, merged_n, id))
            continue;
        char full[1280];
        snprintf(full, sizeof(full), "%s/%s", dirpath, name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        if (st.st_mtime > now || (now - st.st_mtime) < 60) continue;
        remove(full);
    }
    closedir(d);
#endif
}

int nsu_vault_save_index(const char *active_slot,
                         const char *const *slot_ids, int slot_count,
                         const char *const *name_accounts, const char *const *name_values, int name_count) {
    char path[1200], active_out[24];
    char disk_slots[VAULT_MAX_SLOTS][24], merged[VAULT_MAX_SLOTS][24];
    int disk_n = 0, merged_n = 0, i;
    char active_disk[24] = {0};
    char name_accs[VAULT_MAX_NAMES][256], name_vals[VAULT_MAX_NAMES][128];
    int names_n = 0;

    nsu_data_path("accounts_index.ini", path, sizeof(path));

    FILE *f = fopen(path, "rb");
    if (f) {
        char line[1024];
        while (fgets(line, sizeof(line), f)) {
            size_t ll = strlen(line);
            while (ll > 0 && (line[ll - 1] == '\n' || line[ll - 1] == '\r')) line[--ll] = '\0';
            if (strncmp(line, "active=", 7) == 0) {
                nsu_strlcpy(active_disk, line + 7, sizeof(active_disk));
            } else if (strncmp(line, "slot=", 5) == 0) {
                const char *id = line + 5;
                if (vault_slot_id_ok(id) && !slot_in_list(disk_slots, disk_n, id) && disk_n < VAULT_MAX_SLOTS) {
                    nsu_strlcpy(disk_slots[disk_n], id, 24);
                    disk_n++;
                }
            } else if (strncmp(line, "name=", 5) == 0) {
                char body[1024];
                nsu_strlcpy(body, line + 5, sizeof(body));
                char *tab = strchr(body, '\t');
                if (tab) {
                    *tab = '\0';
                    add_name_entry(name_accs, name_vals, &names_n, body, tab + 1);
                }
            }
        }
        fclose(f);
    }

    /* Caller's own slots come first (caller explicitly deleted ones are omitted and their .native gone). */
    for (i = 0; i < slot_count && i < 256; i++) {
        if (slot_ids && vault_slot_id_ok(slot_ids[i]) && !slot_in_list(merged, merged_n, slot_ids[i]) &&
            merged_n < VAULT_MAX_SLOTS) {
            nsu_strlcpy(merged[merged_n], slot_ids[i], 24);
            merged_n++;
        }
    }
    /* Merge concurrently-added on-disk slots (only those whose .native file still exists). */
    for (i = 0; i < disk_n; i++) {
        if (!slot_in_list(merged, merged_n, disk_slots[i]) && merged_n < VAULT_MAX_SLOTS &&
            slot_file_exists_for(disk_slots[i])) {
            nsu_strlcpy(merged[merged_n], disk_slots[i], 24);
            merged_n++;
        }
    }

    /* Merge caller name cache over disk cache. */
    if (name_accounts && name_values) {
        for (i = 0; i < name_count && i < 512; i++)
            add_name_entry(name_accs, name_vals, &names_n, name_accounts[i], name_values[i]);
    }

    /* Collect accounts still referenced by surviving slots so deleted accounts' name cache is pruned. */
    char present_accs[VAULT_MAX_SLOTS][256];
    int present_n = 0;
    for (i = 0; i < merged_n; i++) {
        char fn[64];
        NsuConfig c;
        memset(&c, 0, sizeof(c));
        snprintf(fn, sizeof(fn), "acct_%s.native", merged[i]);
        if (nsu_config_load_named(fn, &c) && c.account[0]) {
            int seen = 0;
            for (int k = 0; k < present_n; k++)
                if (strcmp(present_accs[k], c.account) == 0) seen = 1;
            if (!seen && present_n < VAULT_MAX_SLOTS) {
                nsu_strlcpy(present_accs[present_n], c.account, 256);
                present_n++;
            }
        }
        nsu_secure_zero(&c, sizeof(c));
    }

    /* Choose active slot: prefer caller's valid active, then surviving disk active, then first slot. */
    active_out[0] = '\0';
    if (active_slot && vault_slot_id_ok(active_slot) && slot_in_list(merged, merged_n, active_slot))
        nsu_strlcpy(active_out, active_slot, sizeof(active_out));
    else if (vault_slot_id_ok(active_disk) && slot_in_list(merged, merged_n, active_disk))
        nsu_strlcpy(active_out, active_disk, sizeof(active_out));
    else if (merged_n > 0)
        nsu_strlcpy(active_out, merged[0], sizeof(active_out));

    size_t cap = 256 * 1024;
    char *text = (char *)malloc(cap);
    if (!text) return 0;
    size_t used = 0;
    used += (size_t)snprintf(text + used, cap - used, "active=%s\n", active_out);
    for (i = 0; i < merged_n && used + 40 < cap; i++)
        used += (size_t)snprintf(text + used, cap - used, "slot=%s\n", merged[i]);
    for (i = 0; i < names_n && used + 420 < cap; i++) {
        int keep = 0;
        for (int k = 0; k < present_n; k++)
            if (strcmp(present_accs[k], name_accs[i]) == 0) { keep = 1; break; }
        if (keep)
            used += (size_t)snprintf(text + used, cap - used, "name=%s\t%s\n", name_accs[i], name_vals[i]);
    }

    int ok = nsu_write_file_atomic(path, text, used);
    free(text);
    if (ok)
        cleanup_orphan_slot_files(merged, merged_n);
    return ok;
}
