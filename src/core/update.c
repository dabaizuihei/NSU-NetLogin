#include "core.h"

#ifdef _WIN32
#include <shellapi.h>
#endif

#include <ctype.h>
#include <stdint.h>

#ifndef _WIN32
#include <unistd.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <errno.h>
#endif

#ifndef NSU_UPDATE_ASSET_KEY
#define NSU_UPDATE_ASSET_KEY "unknown-package"
#endif

#define NSU_UPDATE_API_URL "https://api.github.com/repos/dabaizuihei/NSU-NetLogin/releases/latest"

/* Only allow update packages and metadata coming from our own GitHub repository. */
#define NSU_UPDATE_REPO_PREFIX NSU_REPOSITORY_URL "/"

/* ------------------------------------------------------------- version compare */
int nsu_version_compare(const char *a, const char *b) {
    for (int part = 0; part < 3; part++) {
        while (*a == ' ' || *a == '\t' || *a == 'v' || *a == 'V' || *a == '.') a++;
        while (*b == ' ' || *b == '\t' || *b == 'v' || *b == 'V' || *b == '.') b++;
        char *ea = NULL, *eb = NULL;
        long na = strtol(a, &ea, 10);
        long nb = strtol(b, &eb, 10);
        if (ea) a = ea;
        if (eb) b = eb;
        if (na < 0) na = 0;
        if (nb < 0) nb = 0;
        if (na > nb) return 1;
        if (na < nb) return -1;
    }
    return 0;
}

static void copy_str(char *dst, size_t cap, const char *src) {
    if (!dst || !cap) return;
    if (!src) src = "";
    size_t n = strlen(src);
    if (n >= cap) n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static int is_own_repo_url(const char *url) {
    return url && strncmp(url, NSU_UPDATE_REPO_PREFIX, strlen(NSU_UPDATE_REPO_PREFIX)) == 0;
}

int nsu_update_parse_release(const char *json_text, const char *asset_key, NsuUpdateInfo *info) {
    if (!info) return 0;
    memset(info, 0, sizeof(*info));
    if (!json_text || strlen(json_text) >= 65000) {
        nsu_set_error("更新信息为空或过大");
        return 0;
    }
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    if (!j) return 0;
    int ok = 0;
    if (!nsu_json_parse(j, json_text)) {
        nsu_set_error("更新信息解析失败");
        goto done;
    }
    const char *tag = nsu_json_str(j, nsu_json_prop(j, 1, "tag_name"));
    if (!tag || !*tag) {
        nsu_set_error("更新信息缺少版本号");
        goto done;
    }
    copy_str(info->tag, sizeof(info->tag), tag);
    const char *vp = tag;
    while (*vp == 'v' || *vp == 'V') vp++;
    /* Extract numeric X.Y.Z portion for strict version matching. */
    size_t vi = 0;
    while (vp[vi] && (isdigit((unsigned char)vp[vi]) || vp[vi] == '.') && vi + 1 < sizeof(info->version)) {
        info->version[vi] = vp[vi];
        vi++;
    }
    info->version[vi] = '\0';
    if (!isdigit((unsigned char)info->version[0]) || !strchr(info->version, '.')) {
        nsu_set_error("版本号格式无效");
        goto done;
    }
    info->available = nsu_version_compare(info->version, NSU_VERSION) > 0;

    int assets = nsu_json_prop(j, 1, "assets");
    if (assets > 0 && assets < j->count && j->n[assets].type == NSU_JSON_ARR) {
        for (int a = j->n[assets].child; a > 0 && a < j->count; a = j->n[a].next) {
            const char *name = nsu_json_str(j, nsu_json_prop(j, a, "name"));
            const char *url = nsu_json_str(j, nsu_json_prop(j, a, "browser_download_url"));
            if (!name || !*name || !is_own_repo_url(url)) continue;
            if (strcmp(name, "SHA256SUMS.txt") == 0) {
                copy_str(info->sums_url, sizeof(info->sums_url), url);
            } else if (asset_key && *asset_key &&
                       strstr(name, "NSU-NetLogin") != NULL &&
                       info->version[0] && strstr(name, info->version) != NULL &&
                       strstr(name, asset_key) != NULL) {
                /* Strictly match both release version number and target platform package suffix. */
                copy_str(info->asset_name, sizeof(info->asset_name), name);
                copy_str(info->asset_url, sizeof(info->asset_url), url);
            }
        }
    }

    if (info->available && (!info->asset_name[0] || !info->asset_url[0])) {
        nsu_set_error("未找到与当前平台和版本号匹配的更新包");
        goto done;
    }
    ok = 1;
done:
    free(j);
    return ok;
}

/* ------------------------------------------------------------- SHA-256 (pure C, FIPS 180-4) */
typedef struct {
    uint32_t state[8];
    uint64_t total;
    unsigned char block[64];
    size_t used;
} Sha256Ctx;

static const uint32_t SHA_K[64] = {
    0x428a2f98u,0x71374491u,0xb5c0fbcfu,0xe9b5dba5u,0x3956c25bu,0x59f111f1u,0x923f82a4u,0xab1c5ed5u,
    0xd807aa98u,0x12835b01u,0x243185beu,0x550c7dc3u,0x72be5d74u,0x80deb1feu,0x9bdc06a7u,0xc19bf174u,
    0xe49b69c1u,0xefbe4786u,0x0fc19dc6u,0x240ca1ccu,0x2de92c6fu,0x4a7484aau,0x5cb0a9dcu,0x76f988dau,
    0x983e5152u,0xa831c66du,0xb00327c8u,0xbf597fc7u,0xc6e00bf3u,0xd5a79147u,0x06ca6351u,0x14292967u,
    0x27b70a85u,0x2e1b2138u,0x4d2c6dfcu,0x53380d13u,0x650a7354u,0x766a0abbu,0x81c2c92eu,0x92722c85u,
    0xa2bfe8a1u,0xa81a664bu,0xc24b8b70u,0xc76c51a3u,0xd192e819u,0xd6990624u,0xf40e3585u,0x106aa070u,
    0x19a4c116u,0x1e376c08u,0x2748774cu,0x34b0bcb5u,0x391c0cb3u,0x4ed8aa4au,0x5b9cca4fu,0x682e6ff3u,
    0x748f82eeu,0x78a5636fu,0x84c87814u,0x8cc70208u,0x90befffau,0xa4506cebu,0xbef9a3f7u,0xc67178f2u
};

static uint32_t rotr32(uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); }

static void sha256_transform(Sha256Ctx *ctx, const unsigned char *p) {
    uint32_t w[64];
    for (int i = 0; i < 16; i++)
        w[i] = ((uint32_t)p[i*4] << 24) | ((uint32_t)p[i*4+1] << 16) | ((uint32_t)p[i*4+2] << 8) | p[i*4+3];
    for (int i = 16; i < 64; i++) {
        uint32_t s0 = rotr32(w[i-15], 7) ^ rotr32(w[i-15], 18) ^ (w[i-15] >> 3);
        uint32_t s1 = rotr32(w[i-2], 17) ^ rotr32(w[i-2], 19) ^ (w[i-2] >> 10);
        w[i] = w[i-16] + s0 + w[i-7] + s1;
    }
    uint32_t a=ctx->state[0], b=ctx->state[1], c=ctx->state[2], d=ctx->state[3],
             e=ctx->state[4], f=ctx->state[5], g=ctx->state[6], h=ctx->state[7];
    for (int i = 0; i < 64; i++) {
        uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
        uint32_t ch = (e & f) ^ ((~e) & g);
        uint32_t t1 = h + S1 + ch + SHA_K[i] + w[i];
        uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
        uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
        uint32_t t2 = S0 + maj;
        h = g; g = f; f = e; e = d + t1; d = c; c = b; b = a; a = t1 + t2;
    }
    ctx->state[0]+=a; ctx->state[1]+=b; ctx->state[2]+=c; ctx->state[3]+=d;
    ctx->state[4]+=e; ctx->state[5]+=f; ctx->state[6]+=g; ctx->state[7]+=h;
}

static void sha256_init(Sha256Ctx *ctx) {
    static const uint32_t iv[8] = {0x6a09e667u,0xbb67ae85u,0x3c6ef372u,0xa54ff53au,
                                   0x510e527fu,0x9b05688cu,0x1f83d9abu,0x5be0cd19u};
    memcpy(ctx->state, iv, sizeof(iv));
    ctx->total = 0;
    ctx->used = 0;
}

static void sha256_update(Sha256Ctx *ctx, const unsigned char *data, size_t len) {
    ctx->total += (uint64_t)len * 8u;
    while (len > 0) {
        size_t take = 64 - ctx->used;
        if (take > len) take = len;
        memcpy(ctx->block + ctx->used, data, take);
        ctx->used += take;
        data += take;
        len -= take;
        if (ctx->used == 64) {
            sha256_transform(ctx, ctx->block);
            ctx->used = 0;
        }
    }
}

static void sha256_final(Sha256Ctx *ctx, unsigned char out[32]) {
    uint64_t bit_len = ctx->total;
    unsigned char pad = 0x80u;
    sha256_update(ctx, &pad, 1);
    unsigned char zero = 0x00u;
    while (ctx->used != 56) sha256_update(ctx, &zero, 1);
    unsigned char lenb[8];
    for (int i = 0; i < 8; i++) lenb[7 - i] = (unsigned char)(bit_len >> (i * 8));
    memcpy(ctx->block + 56, lenb, 8);
    sha256_transform(ctx, ctx->block);
    ctx->used = 0;
    for (int i = 0; i < 8; i++) {
        out[i*4]   = (unsigned char)(ctx->state[i] >> 24);
        out[i*4+1] = (unsigned char)(ctx->state[i] >> 16);
        out[i*4+2] = (unsigned char)(ctx->state[i] >> 8);
        out[i*4+3] = (unsigned char)(ctx->state[i]);
    }
}

static void digest_to_hex(const unsigned char digest[32], char out_hex[65]) {
    static const char hex[] = "0123456789abcdef";
    for (int i = 0; i < 32; i++) {
        out_hex[i*2] = hex[digest[i] >> 4];
        out_hex[i*2+1] = hex[digest[i] & 15];
    }
    out_hex[64] = '\0';
}

int nsu_file_sha256_hex(const char *path, char out_hex[65]) {
    FILE *fp = fopen(path, "rb");
    if (!fp) return 0;
    unsigned char *buf = (unsigned char *)malloc(65536);
    if (!buf) { fclose(fp); return 0; }
    Sha256Ctx ctx;
    sha256_init(&ctx);
    size_t n;
    while ((n = fread(buf, 1, 65536, fp)) > 0) sha256_update(&ctx, buf, n);
    int err = ferror(fp);
    free(buf);
    fclose(fp);
    if (err) return 0;
    unsigned char digest[32];
    sha256_final(&ctx, digest);
    digest_to_hex(digest, out_hex);
    return 1;
}

/* ------------------------------------------------------------- update check & download */

static int find_expected_sha256(const char *sums_text, const char *filename, char expected_hex[65]) {
    const char *p = sums_text;
    size_t name_len = strlen(filename);
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t line_len = nl ? (size_t)(nl - p) : strlen(p);
        while (line_len > 0 && (p[line_len - 1] == '\r' || p[line_len - 1] == ' ' || p[line_len - 1] == '\t'))
            line_len--;
        const char *end = p + line_len;
        const char *q = p;
        while (q < end && (*q == ' ' || *q == '\t')) q++;
        if (end - q >= 64) {
            int hex_ok = 1;
            for (int i = 0; i < 64; i++) {
                char ch = q[i];
                if (!((ch >= '0' && ch <= '9') || (ch >= 'a' && ch <= 'f') || (ch >= 'A' && ch <= 'F'))) {
                    hex_ok = 0;
                    break;
                }
            }
            if (hex_ok) {
                const char *rest = q + 64;
                while (rest < end && (*rest == ' ' || *rest == '\t')) rest++;
                if (rest < end && *rest == '*') rest++;
                while (rest < end && (*rest == ' ' || *rest == '\t')) rest++;
                size_t fn_len = (size_t)(end - rest);
                /* Match exact filename (also tolerate leading ./ or directory path suffix). */
                if (fn_len == name_len && strncmp(rest, filename, name_len) == 0) {
                    memcpy(expected_hex, q, 64);
                    expected_hex[64] = '\0';
                    for (int i = 0; i < 64; i++) expected_hex[i] = (char)tolower((unsigned char)expected_hex[i]);
                    return 1;
                }
            }
        }
        p = nl ? nl + 1 : end;
        if (p <= sums_text || p > sums_text + strlen(sums_text)) break;
    }
    return 0;
}


int nsu_update_parse_tag_url(const char *final_url, NsuUpdateInfo *info) {
    const char *mark = NSU_REPOSITORY_URL "/releases/tag/";
    const char *p;
    char tag[64], ver[32], expected_asset[128];
    size_t i, n;
    if (!final_url || !info) return 0;
    p = strstr(final_url, mark);
    if (!p) return 0;
    p += strlen(mark);
    n = 0;
    while (p[n] && p[n] != '?' && p[n] != '#' && p[n] != '/') {
        if (n >= sizeof(tag) - 1) return 0;
        tag[n] = p[n];
        n++;
    }
    tag[n] = 0;
    if (n < 2 || (tag[0] != 'v' && tag[0] != 'V')) return 0;
    p = tag + 1;
    for (i = 0; p[i]; i++) {
        if ((p[i] < '0' || p[i] > '9') && p[i] != '.') return 0;
    }
    if (i < 3 || i >= sizeof(ver)) return 0;
    snprintf(ver, sizeof(ver), "%s", p);
    snprintf(expected_asset, sizeof(expected_asset), "NSU-NetLogin-v%s-%s", ver, NSU_UPDATE_ASSET_KEY);
    memset(info, 0, sizeof(*info));
    info->available = nsu_version_compare(ver, NSU_VERSION) > 0 ? 1 : 0;
    snprintf(info->version, sizeof(info->version), "%s", ver);
    snprintf(info->tag, sizeof(info->tag), "%s", tag);
    snprintf(info->asset_name, sizeof(info->asset_name), "%s", expected_asset);
    snprintf(info->asset_url, sizeof(info->asset_url), "%sreleases/download/%s/%s",
             NSU_UPDATE_REPO_PREFIX, tag, info->asset_name);
    snprintf(info->sums_url, sizeof(info->sums_url), "%sreleases/download/%s/SHA256SUMS.txt",
             NSU_UPDATE_REPO_PREFIX, tag);
    return 1;
}

int nsu_update_check(NsuUpdateInfo *info) {
    if (!info) return 0;
    nsu_set_error("");
    memset(info, 0, sizeof(*info));
    char tmp[1200], json_buf[65500], final_url[2048];
    /* Primary: GitHub Releases HTML redirect (not subject to REST API anonymous rate limits). */
    final_url[0] = 0;
    snprintf(tmp, sizeof(tmp), "%s/update-latest.html", nsu_data_dir());
    remove(tmp);
    if (nsu_https_download_file(NSU_REPOSITORY_URL "/releases/latest", tmp, 20, NULL, final_url, sizeof(final_url))) {
        remove(tmp);
        if (nsu_update_parse_tag_url(final_url, info)) return 1;
    } else {
        remove(tmp);
    }
    nsu_set_error("");
    /* Fallback: REST latest release JSON */
    snprintf(tmp, sizeof(tmp), "%s/update-latest.json", nsu_data_dir());
    remove(tmp);
    if (!nsu_https_download_file(NSU_UPDATE_API_URL, tmp, 20, NULL, NULL, 0)) {
        remove(tmp);
        if (!nsu_error[0]) nsu_set_error("无法连接 GitHub 检查更新");
        return 0;
    }
    size_t len = 0;
    int read_ok = nsu_read_file(tmp, json_buf, sizeof(json_buf), &len);
    remove(tmp);
    if (!read_ok || len == 0) {
        nsu_set_error("读取更新信息失败");
        return 0;
    }
    if (len >= sizeof(json_buf)) json_buf[sizeof(json_buf) - 1] = '\0';
    else json_buf[len] = '\0';
    if (len >= 64999) {
        nsu_set_error("更新信息过大");
        return 0;
    }
    return nsu_update_parse_release(json_buf, NSU_UPDATE_ASSET_KEY, info);
}

int nsu_update_download(const NsuUpdateInfo *info, char *out_path, size_t out_cap, volatile int *cancel_flag) {
    if (!info || !out_path || out_cap == 0 || !info->asset_url[0]) {
        nsu_set_error("更新参数无效");
        return 0;
    }
    if (!is_own_repo_url(info->asset_url) || !is_own_repo_url(info->sums_url) || !info->sums_url[0]) {
        nsu_set_error("更新包必须来自本仓库 GitHub Release 且附带 SHA256 校验文件");
        return 0;
    }
    if (strchr(info->asset_name, '/') || strchr(info->asset_name, '\\') || !info->asset_name[0]) {
        nsu_set_error("更新包文件名无效");
        return 0;
    }

    char dir[1200], pkg_path[1400], sums_path[1400];
    snprintf(dir, sizeof(dir), "%s/updates", nsu_data_dir());
    nsu_mkdir_p(dir);
    snprintf(pkg_path, sizeof(pkg_path), "%s/%s", dir, info->asset_name);
    snprintf(sums_path, sizeof(sums_path), "%s/SHA256SUMS.txt", dir);

    nsu_set_error("");
    remove(sums_path);
    if (!nsu_https_download_file(info->sums_url, sums_path, 20, cancel_flag, NULL, 0)) {
        remove(sums_path);
        if (cancel_flag && *cancel_flag) nsu_set_error("更新下载已取消");
        else if (!nsu_error[0]) nsu_set_error("下载 SHA256 校验文件失败");
        return 0;
    }
    char *sums = (char *)calloc(65537, 1);
    if (!sums) { remove(sums_path); return 0; }
    size_t sums_len = 0;
    if (!nsu_read_file(sums_path, sums, 65536, &sums_len) || sums_len == 0) {
        free(sums);
        remove(sums_path);
        nsu_set_error("读取 SHA256 校验文件失败");
        return 0;
    }
    sums[sums_len] = '\0';
    char expected[65];
    int has_hash = find_expected_sha256(sums, info->asset_name, expected);
    free(sums);
    remove(sums_path);
    if (!has_hash) {
        nsu_set_error("校验文件中没有该更新包的 SHA256 条目");
        return 0;
    }

    nsu_set_error("");
    remove(pkg_path);
    if (!nsu_https_download_file(info->asset_url, pkg_path, 300, cancel_flag, NULL, 0)) {
        remove(pkg_path);
        if (cancel_flag && *cancel_flag) nsu_set_error("更新下载已取消");
        else nsu_set_error("下载更新包失败，请检查网络连接");
        return 0;
    }
    char actual[65];
    if (!nsu_file_sha256_hex(pkg_path, actual) || nsu_strcasecmp(actual, expected) != 0) {
        remove(pkg_path);
        nsu_set_error("更新包 SHA256 校验不一致，已删除损坏文件");
        return 0;
    }

    copy_str(out_path, out_cap, pkg_path);
    return 1;
}

int nsu_update_apply(const char *pkg_path) {
    if (!pkg_path || !nsu_file_exists(pkg_path)) {
        nsu_set_error("更新包文件不存在");
        return 0;
    }
#ifdef _WIN32
    INT_PTR rc = (INT_PTR)ShellExecuteA(NULL, "open", pkg_path, NULL, NULL, SW_SHOWNORMAL);
    if (rc > 32) return 1;
    nsu_set_error("无法启动安装程序");
    return 0;
#elif defined(__APPLE__)
    pid_t pid = fork();
    if (pid == 0) {
        execl("/usr/bin/open", "open", pkg_path, (char *)NULL);
        _exit(127);
    }
    if (pid < 0) {
        nsu_set_error("无法打开 DMG 安装包");
        return 0;
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    if (WIFEXITED(status) && WEXITSTATUS(status) == 0) return 2;
    nsu_set_error("打开 DMG 失败");
    return 0;
#else
    const char *appimage = getenv("APPIMAGE");
    if (appimage && *appimage) {
        char tmp[1400];
        snprintf(tmp, sizeof(tmp), "%s.nsu-update.tmp", appimage);
        FILE *in = fopen(pkg_path, "rb"), *out = fopen(tmp, "wb");
        if (!in || !out) {
            if (in) fclose(in);
            if (out) fclose(out);
            remove(tmp);
            nsu_set_error("当前位置不可写，无法直接替换 AppImage，请手动替换更新包");
            return 0;
        }
        unsigned char buf[65536];
        size_t n;
        int io_err = 0;
        while ((n = fread(buf, 1, sizeof(buf), in)) > 0) {
            if (fwrite(buf, 1, n, out) != n) { io_err = 1; break; }
        }
        if (ferror(in)) io_err = 1;
        fclose(in);
        if (fclose(out) != 0) io_err = 1;
        if (io_err || rename(tmp, appimage) != 0 || chmod(appimage, 0755) != 0) {
            remove(tmp);
            nsu_set_error("替换 AppImage 失败，请手动替换下载的更新包");
            return 0;
        }
        return 3;
    }
    chmod(pkg_path, 0755);
    return 4;
#endif
}
