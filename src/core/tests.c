#include "core.h"
#include <ctype.h>

int nsu_protocol_tests(void);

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
done:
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
    return fail ? 1 : 0;
}
