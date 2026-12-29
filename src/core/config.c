#include "core.h"

#ifdef _WIN32
#include <wincrypt.h>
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
