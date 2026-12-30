#include "core.h"
#include <winhttp.h>

int nsu_https_download_file(const char *url, const char *dest_path, unsigned timeout_sec, volatile int *cancel_flag, char *final_url, size_t final_url_cap) {
    if (final_url && final_url_cap) final_url[0] = 0;
    nsu_set_error("");
    if (!url || strncmp(url, "https://", 8) != 0 || !dest_path) {
        nsu_set_error("非法的下载地址");
        return 0;
    }
    const char *host_start = url + 8;
    const char *slash = strchr(host_start, '/');
    const char *host_end = slash ? slash : url + strlen(url);
    size_t host_len = (size_t)(host_end - host_start);
    if (host_len == 0 || host_len >= 255 || strchr(host_start, ':')) {
        nsu_set_error("下载主机格式无效");
        return 0;
    }
    char host_a[256], path_a[2048];
    memcpy(host_a, host_start, host_len);
    host_a[host_len] = '\0';
    snprintf(path_a, sizeof(path_a), "%s", slash ? slash : "/");

    WCHAR host_w[256], path_w[2048];
    if (!MultiByteToWideChar(CP_UTF8, 0, host_a, -1, host_w, 256) ||
        !MultiByteToWideChar(CP_UTF8, 0, path_a, -1, path_w, 2048)) {
        nsu_set_error("URL 编码转换失败");
        return 0;
    }

#ifdef WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY
    DWORD access_type = WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY;
#else
    DWORD access_type = WINHTTP_ACCESS_TYPE_DEFAULT_PROXY;
#endif
    HINTERNET hSession = WinHttpOpen(L"NSU-NetLogin Update Agent", access_type,
                                     WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!hSession) {
        nsu_set_error("初始化 WinHTTP 失败");
        return 0;
    }
    int ok = 0, cancelled = 0;
    HINTERNET hConn = NULL, hReq = NULL;
    FILE *fp = NULL;
    if (timeout_sec < 10) timeout_sec = 10;
    if (timeout_sec > 600) timeout_sec = 600;
    WinHttpSetTimeouts(hSession, 10000, 15000, (int)timeout_sec * 1000, (int)timeout_sec * 1000);

    hConn = WinHttpConnect(hSession, host_w, INTERNET_DEFAULT_HTTPS_PORT, 0);
    if (!hConn) goto done;
    hReq = WinHttpOpenRequest(hConn, L"GET", path_w, NULL, WINHTTP_NO_REFERER,
                              WINHTTP_DEFAULT_ACCEPT_TYPES, WINHTTP_FLAG_SECURE);
    if (!hReq) goto done;
    {
        DWORD redir = WINHTTP_OPTION_REDIRECT_POLICY_ALWAYS;
        WinHttpSetOption(hReq, WINHTTP_OPTION_REDIRECT_POLICY, &redir, sizeof(redir));
    }
    if (!WinHttpSendRequest(hReq, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) ||
        !WinHttpReceiveResponse(hReq, NULL)) goto done;
    if (final_url && final_url_cap > 1) {
        WCHAR wurl[2048];
        DWORD ulen = sizeof(wurl);
        memset(wurl, 0, sizeof(wurl));
        if (WinHttpQueryOption(hReq, WINHTTP_OPTION_URL, wurl, &ulen) && wurl[0]) {
            WideCharToMultiByte(CP_UTF8, 0, wurl, -1, final_url, (int)final_url_cap, NULL, NULL);
        }
    }

    DWORD status = 0, st_size = sizeof(status);
    if (!WinHttpQueryHeaders(hReq, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                             WINHTTP_HEADER_NAME_BY_INDEX, &status, &st_size, WINHTTP_NO_HEADER_INDEX) ||
        status != 200) {
        nsu_set_error("下载请求返回非 200 状态码");
        goto done;
    }

    fp = fopen(dest_path, "wb");
    if (!fp) {
        nsu_set_error("无法写入下载文件");
        goto done;
    }
    {
        unsigned char *buf = (unsigned char *)malloc(65536);
        if (!buf) goto done;
        while (1) {
            if (cancel_flag && *cancel_flag) { cancelled = 1; break; }
            DWORD avail = 0;
            if (!WinHttpQueryDataAvailable(hReq, &avail)) break;
            if (avail == 0) { ok = 1; break; }
            DWORD to_read = avail > 65536 ? 65536 : avail, got = 0;
            if (!WinHttpReadData(hReq, buf, to_read, &got)) break;
            if (got == 0) { ok = 1; break; }
            if (fwrite(buf, 1, got, fp) != got) { ok = 0; break; }
        }
        free(buf);
        if (fclose(fp) != 0) ok = 0;
        fp = NULL;
    }
done:
    if (fp) fclose(fp);
    if (hReq) WinHttpCloseHandle(hReq);
    if (hConn) WinHttpCloseHandle(hConn);
    if (hSession) WinHttpCloseHandle(hSession);
    if (!ok || cancelled) {
        remove(dest_path);
        if (cancelled) nsu_set_error("下载已取消");
        else if (!nsu_error[0]) nsu_set_error("HTTPS 下载失败");
        return 0;
    }
    return 1;
}
