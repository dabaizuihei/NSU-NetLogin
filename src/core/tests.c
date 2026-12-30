#include "core.h"
#ifndef _WIN32
#include <sys/time.h>
#endif
#include <ctype.h>

int nsu_protocol_tests(void);
int nsu_instance_tests(void);
int nsu_autostart_tests(void);

int nsu_print_des_vector(void) {
    char hex[256];
    if (!nsu_des_password_hex("2023123456", "test123", hex, sizeof(hex)))
        return 0;
    printf("%s", hex);
    fflush(stdout);
    return 1;
}

static int config_tests(void) {
    char root[512], path[600];
    NsuConfig a, b;
    int ok = 0;
    const char *tmp = getenv("TMPDIR");
#ifdef _WIN32
    if (!tmp || !*tmp)
        tmp = getenv("TEMP");
    if (!tmp || !*tmp)
        tmp = ".";
    snprintf(root, sizeof(root), "%s\\nsu-core-test-%lu", tmp, (unsigned long)GetCurrentProcessId());
#else
    if (!tmp || !*tmp)
        tmp = "/tmp";
    snprintf(root, sizeof(root), "%s/nsu-core-test-%ld", tmp, (long)getpid());
#endif
    nsu_set_data_dir(root);
    memset(&a, 0, sizeof(a));
    memset(&b, 0, sizeof(b));
    a.version = 1;
    nsu_strlcpy(a.account, "fictional-account", sizeof(a.account));
    nsu_strlcpy(a.password, "fictional-password", sizeof(a.password));
    nsu_strlcpy(a.provider, "移动", sizeof(a.provider));
    nsu_strlcpy(a.package, "学生-移动-200M", sizeof(a.package));
    if (!nsu_config_save(&a))
        goto done;
#ifndef _WIN32
    {
        struct stat st;
        nsu_data_path("config.native", path, sizeof(path));
        if (stat(path, &st) != 0 || (st.st_mode & 0777) != 0600) goto done;
        if (stat(root, &st) != 0 || (st.st_mode & 0777) != 0700) goto done;
    }
#endif
    if (!nsu_config_load(&b))
        goto done;
    if (memcmp(&a, &b, sizeof(a)) != 0)
        goto done;
    nsu_strlcpy(a.password, "updated-password", sizeof(a.password));
    if (!nsu_config_save(&a) || !nsu_config_load(&b) || memcmp(&a, &b, sizeof(a)) != 0)
        goto done;
    nsu_data_path("config.native", path, sizeof(path));
    {
        unsigned char junk[20];
        memset(junk, 0x5A, sizeof(junk));
        if (!nsu_write_file_atomic(path, junk, sizeof(junk)))
            goto done;
    }
    if (nsu_config_load(&b) || b.account[0])
        goto done;
    ok = nsu_config_remove() && nsu_config_remove();
    if (nsu_file_exists(path))
        ok = 0;
    if (ok) {
        /* Item 12: nsu_vault_save_index merges concurrent disk slots, never resurrects deleted slots,
         * prunes name cache of removed accounts, and cleans stale orphan acct_*.native files. */
        NsuConfig ca, cb, co;
        memset(&ca, 0, sizeof(ca)); memset(&cb, 0, sizeof(cb)); memset(&co, 0, sizeof(co));
        ca.version = cb.version = co.version = 1;
        nsu_strlcpy(ca.account, "acc-alpha", sizeof(ca.account)); nsu_strlcpy(ca.password, "pw1", sizeof(ca.password));
        nsu_strlcpy(ca.provider, "移动", sizeof(ca.provider)); nsu_strlcpy(ca.package, "p1", sizeof(ca.package));
        cb = ca; co = ca;
        nsu_strlcpy(cb.account, "acc-beta", sizeof(cb.account));
        nsu_strlcpy(co.account, "acc-orphan", sizeof(co.account));
        if (!nsu_config_save_named("acct_a1.native", &ca) || !nsu_config_save_named("acct_b2.native", &cb) ||
            !nsu_config_save_named("acct_z9.native", &co)) goto done;
        const char *s1[] = {"a1"};
        const char *na1[] = {"acc-alpha"}, *nv1[] = {"Alice"};
        if (!nsu_vault_save_index("a1", s1, 1, na1, nv1, 1)) goto done;

        /* Simulate another process adding slot b2 on disk while caller still holds stale [a1] list. */
        const char *s2[] = {"a1", "b2"};
        const char *na2[] = {"acc-beta"}, *nv2[] = {"Bob"};
        if (!nsu_vault_save_index("b2", s2, 2, na2, nv2, 1)) goto done;
        const char *na_stale[] = {"acc-alpha"}, *nv_stale[] = {"Alice"};
        if (!nsu_vault_save_index("a1", s1, 1, na_stale, nv_stale, 1)) goto done;

        char idxpath[600], body[4096];
        nsu_data_path("accounts_index.ini", idxpath, sizeof(idxpath));
        FILE *ifh = fopen(idxpath, "rb");
        size_t nr = ifh ? fread(body, 1, sizeof(body) - 1, ifh) : 0;
        if (ifh) fclose(ifh);
        body[nr] = '\0';
        if (!strstr(body, "slot=a1\n") || !strstr(body, "slot=b2\n") || !strstr(body, "name=acc-beta\tBob\n")) goto done;

        /* Simulate deleting slot a1 (its .native removed) then saving stale caller list that still omits b2:
         * deleted a1 must NOT be resurrected from disk index; b2 must survive merge. */
        if (!nsu_config_remove_named("acct_a1.native")) goto done;
        if (!nsu_vault_save_index("b2", NULL, 0, NULL, NULL, 0)) goto done;
        ifh = fopen(idxpath, "rb");
        nr = ifh ? fread(body, 1, sizeof(body) - 1, ifh) : 0;
        if (ifh) fclose(ifh);
        body[nr] = '\0';
        if (strstr(body, "slot=a1\n") || !strstr(body, "slot=b2\n") || strstr(body, "acc-alpha")) goto done;

#ifndef _WIN32
        /* Backdate orphan acct_z9.native by 120s so cleanup removes it; fresh orphans are kept. */
        {
            struct stat st;
            if (stat(root, &st) != 0) goto done;
            char zpath[600];
            nsu_data_path("acct_z9.native", zpath, sizeof(zpath));
            struct timeval tv[2];
            gettimeofday(&tv[0], NULL);
            tv[1] = tv[0];
            tv[0].tv_sec -= 120;
            if (utimes(zpath, tv) != 0) goto done;
            if (!nsu_vault_save_index("b2", NULL, 0, NULL, NULL, 0)) goto done;
            if (nsu_file_exists(zpath)) goto done;
            /* And a freshly created unindexed slot file is NOT deleted (concurrent writer protection). */
            if (!nsu_config_save_named("acct_c3.native", &cb)) goto done;
            if (!nsu_vault_save_index("b2", NULL, 0, NULL, NULL, 0)) goto done;
            nsu_data_path("acct_c3.native", path, sizeof(path));
            if (!nsu_file_exists(path)) goto done;
            remove(path);
        }
#endif
        nsu_config_remove_named("acct_b2.native");
        nsu_config_remove_named("acct_z9.native");
        remove(idxpath);
        /* Data dir rename: legacy CampusNetworkLogin contents copied into fresh NSU-NetLogin dir only when
         * the new dir does not yet exist; existing new dir is never overwritten. */
        {
            char ldir[600], ndir[600], lfile[660], nfile[660];
            snprintf(ldir, sizeof(ldir), "%s/LegacyCampusData", root);
            snprintf(ndir, sizeof(ndir), "%s/NewNsuData", root);
            snprintf(lfile, sizeof(lfile), "%s/config.native", ldir);
            snprintf(nfile, sizeof(nfile), "%s/config.native", ndir);
            nsu_mkdir_p(ldir);
            if (!nsu_write_file_atomic(lfile, "legacy-data", 11)) goto done;
            if (!nsu_migrate_data_dir(ldir, ndir)) goto done;
            FILE *mf = fopen(nfile, "rb");
            char mbuf[32] = {0};
            size_t mn = mf ? fread(mbuf, 1, sizeof(mbuf), mf) : 0;
            if (mf) fclose(mf);
            if (mn != 11 || strcmp(mbuf, "legacy-data") != 0) goto done;
            /* Existing new dir: second migration must be a no-op and must not overwrite. */
            if (!nsu_write_file_atomic(nfile, "new-data-keep", 13)) goto done;
            if (!nsu_migrate_data_dir(ldir, ndir)) goto done;
            mf = fopen(nfile, "rb");
            memset(mbuf, 0, sizeof(mbuf));
            mn = mf ? fread(mbuf, 1, sizeof(mbuf), mf) : 0;
            if (mf) fclose(mf);
            if (mn != 13 || strcmp(mbuf, "new-data-keep") != 0) goto done;
            remove(nfile);
            remove(lfile);
            rmdir(ndir);
            rmdir(ldir);
        }
    }
done:
    remove(path);
    nsu_data_path("config.native", path, sizeof(path));
    remove(path);
    nsu_data_path("config.native.tmp", path, sizeof(path));
    remove(path);
#ifdef _WIN32
    _rmdir(root);
#else
    rmdir(root);
#endif
    nsu_set_data_dir(NULL);
    nsu_secure_zero(&a, sizeof(a));
    nsu_secure_zero(&b, sizeof(b));
    return ok;
}

static int json_extra_tests(void) {
    NsuJson *j = (NsuJson *)calloc(1, sizeof(NsuJson));
    char out[64];
    int ok = 1;
    if (!j)
        return 0;
    ok &= nsu_json_parse(j, "{\"Message\":\"\\u624b\\u673a\\u9a8c\\u8bc1 \\ud83d\\ude00\"}");
    ok &= !strcmp(nsu_json_str(j, nsu_json_prop(j, 1, "Message")), "手机验证 😀");
    ok &= !nsu_json_parse(j, "{\"a\":\"\\ud83d\"}"); /* lone surrogate rejected */
    ok &= nsu_json_quote("测A", out, sizeof(out));
    ok &= !strcmp(out, "\"\\u6d4b\\u0041\"");
    ok &= nsu_mac_matches("00-11-22-33-44-55", "001122334455");
    ok &= nsu_mac_matches("aa:bb:cc:dd:ee:ff", "aabbccddeeff");
    ok &= !nsu_mac_matches("00:11:22:33:44:56", "001122334455");
    ok &= !nsu_mac_matches("zz:11:22:33:44:55", "001122334455");
    free(j);
    return ok;
}

static int update_tests(void) {
    int ok = 1;
    if (nsu_version_compare("2.1.0", "2.0.0") != 1) ok = 0;
    if (nsu_version_compare("v2.1.0", "2.1.0") != 0) ok = 0;
    if (nsu_version_compare("2.0.10", "2.0.9") != 1) ok = 0;
    if (nsu_version_compare("2.9.9", "2.10.0") != -1) ok = 0;

    const char *json_new =
        "{\"tag_name\":\"v9.9.9\",\"assets\":["
        "{\"name\":\"NSU-NetLogin-v9.9.9-windows-x64-setup.exe\",\"browser_download_url\":\"https://github.com/dabaizuihei/NSU-NetLogin/releases/download/v9.9.9/NSU-NetLogin-v9.9.9-windows-x64-setup.exe\"},"
        "{\"name\":\"NSU-NetLogin-v9.9.9-macos-universal.dmg\",\"browser_download_url\":\"https://github.com/dabaizuihei/NSU-NetLogin/releases/download/v9.9.9/NSU-NetLogin-v9.9.9-macos-universal.dmg\"},"
        "{\"name\":\"SHA256SUMS.txt\",\"browser_download_url\":\"https://github.com/dabaizuihei/NSU-NetLogin/releases/download/v9.9.9/SHA256SUMS.txt\"}]}";
    NsuUpdateInfo info;
    if (!nsu_update_parse_release(json_new, "macos-universal.dmg", &info)) ok = 0;
    if (!info.available || strcmp(info.version, "9.9.9") != 0) ok = 0;
    if (strcmp(info.asset_name, "NSU-NetLogin-v9.9.9-macos-universal.dmg") != 0) ok = 0;
    if (strcmp(info.sums_url, "https://github.com/dabaizuihei/NSU-NetLogin/releases/download/v9.9.9/SHA256SUMS.txt") != 0) ok = 0;

    /* Platform mismatch asset must not match. */
    if (nsu_update_parse_release(json_new, "linux-x86_64.AppImage", &info)) ok = 0;

    /* Non-newer tag compares available=0 and still succeeds without package match. */
    const char *json_same = "{\"tag_name\":\"0.0.1\",\"assets\":[]}";
    if (!nsu_update_parse_release(json_same, "windows-x64-setup.exe", &info)) ok = 0;
    if (info.available) ok = 0;

    /* Off-repo URL must never be accepted as an update package source. */
    const char *json_evil = "{\"tag_name\":\"v9.9.9\",\"assets\":[{\"name\":\"NSU-NetLogin-v9.9.9-windows-x64-setup.exe\",\"browser_download_url\":\"https://evil.example.com/pkg.exe\"}]}";
    if (nsu_update_parse_release(json_evil, "windows-x64-setup.exe", &info)) ok = 0;

    /* SHA-256 known vector for "abc" and padding boundary lengths. */
    char tmp[1200], hex[65];
    nsu_mkdir_p(nsu_data_dir());
    snprintf(tmp, sizeof(tmp), "%s/sha256-selftest.bin", nsu_data_dir());
    FILE *f = fopen(tmp, "wb");
    if (!f) return 0;
    fwrite("abc", 1, 3, f);
    fclose(f);
    if (!nsu_file_sha256_hex(tmp, hex) ||
        strcmp(hex, "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad") != 0) ok = 0;
    remove(tmp);
    return ok;
}

int nsu_core_tests(void) {
    int fail = 0;
    nsu_reset_session();
    fail += nsu_protocol_tests() != 0;
    if (!nsu_transport_tests()) {
        fprintf(stderr, "transport tests failed\n");
        fail++;
    }
    if (!config_tests()) {
        fprintf(stderr, "config tests failed\n");
        fail++;
    }
    if (!json_extra_tests()) {
        fprintf(stderr, "json/mac tests failed\n");
        fail++;
    }
    if (!nsu_instance_tests()) {
        fprintf(stderr, "instance ipc tests failed\n");
        fail++;
    }
    if (!nsu_autostart_tests()) {
        fprintf(stderr, "autostart tests failed\n");
        fail++;
    }
    {
        NsuLinks links;
        NsuAdapter ad;
        int rok = 1;
        memset(&links, 0, sizeof(links));
        links.wired.index = 10; nsu_strlcpy(links.wired.ip, "10.0.0.2", sizeof(links.wired.ip));
        links.wifi.index = 20; nsu_strlcpy(links.wifi.ip, "192.168.1.8", sizeof(links.wifi.ip));
        links.wired_connected = 1; links.wifi_connected = 1;
        rok &= nsu_pick_route_from_ip(&links, "192.168.1.8", &ad) == 1 && ad.index == 20;
        rok &= nsu_pick_route_from_ip(&links, "10.0.0.2", &ad) == 1 && ad.index == 10;
        rok &= nsu_pick_route_from_ip(&links, "198.18.0.1", &ad) == 1 && ad.ip[0] != 0;
        memset(&links, 0, sizeof(links));
        rok &= nsu_pick_route_from_ip(&links, "10.0.0.2", &ad) == 0;
        rok &= nsu_pick_route_adapter(&links, &ad) == 0;
        if (!rok) { fprintf(stderr, "route adapter tests failed\n"); return 1; }
    }
    if (!update_tests()) {
        fprintf(stderr, "update tests failed\n");
        fail++;
    }
    return fail ? 1 : 0;
}
