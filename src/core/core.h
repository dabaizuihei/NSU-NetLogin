/* Internal declarations shared by the portable core modules. */
#ifndef NSU_CORE_H
#define NSU_CORE_H

#include "nsu.h"
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <winsock2.h>
#include <direct.h>
#include <errno.h>
#include <time.h>
#include <ws2tcpip.h>
#include <io.h>
#define nsu_strcasecmp _stricmp
#define nsu_strncasecmp _strnicmp
#define nsu_strdup _strdup
#else
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <poll.h>
#include <time.h>
#include <strings.h>
#define nsu_strcasecmp strcasecmp
#define nsu_strncasecmp strncasecmp
#endif

/* utf8 / util helpers (util.c) */
size_t nsu_strlcpy(char *dst, const char *src, size_t cap);
size_t nsu_strlcat(char *dst, const char *src, size_t cap);
int nsu_utf8_valid(const char *s);
int nsu_utf8_decode(const char *s, size_t *used, unsigned *cp);
int nsu_utf8_encode(unsigned cp, char *out, size_t cap);
char *nsu_trim(char *s);
int nsu_mkdir_p(const char *path);
/* One-time copy of regular files from legacy data dir to a brand-new NSU-NetLogin data dir. */
int nsu_migrate_data_dir(const char *old_dir, const char *new_dir);
int nsu_file_exists(const char *path);
int nsu_read_file(const char *path, void *buf, size_t cap, size_t *out_len);
int nsu_write_file_atomic(const char *path, const void *data, size_t len);
int nsu_https_download_file(const char *url, const char *dest_path, unsigned timeout_sec, volatile int *cancel_flag, char *final_url, size_t final_url_cap);
int nsu_update_parse_tag_url(const char *final_url, NsuUpdateInfo *info);
int nsu_file_sha256_hex(const char *path, char out_hex[65]);

/* json (json.c) */
typedef struct NsuJsonNode {
    int type, next, child;
    char *s, *end;
} NsuJsonNode;

typedef struct NsuJson {
    char text[65536];
    NsuJsonNode n[4096];
    int count;
    char *p;
} NsuJson;

enum { NSU_JSON_OBJ = 1, NSU_JSON_ARR, NSU_JSON_STR, NSU_JSON_NUM, NSU_JSON_TRUE, NSU_JSON_FALSE,
       NSU_JSON_NULL };

int nsu_json_parse(NsuJson *j, const char *s);
int nsu_json_prop(NsuJson *j, int obj, const char *key);
const char *nsu_json_str(NsuJson *j, int id);
int nsu_json_success(NsuJson *j);
int nsu_json_integer(NsuJson *j, int id);
int nsu_json_quote(const char *s, char *out, size_t cap);
int nsu_phone_message(NsuJson *j);
void nsu_phone_guidance(NsuJson *j);
int nsu_online(NsuJson *j);
int nsu_package_name(NsuJson *j, const NsuConfig *c, char *out, size_t cap);
int nsu_adapter_online(NsuJson *j, const NsuAdapter *a);
int nsu_selected_identity(NsuJson *j, const NsuAdapter *selected);

/* crypto (crypto.c) */
int nsu_des_password_hex(const char *account, const char *password, char *out, size_t cap);
int nsu_seal(const unsigned char key[32], const unsigned char *plain, size_t len, unsigned char *out,
             size_t *out_len); /* format: nonce(12) || ciphertext || tag(16) */
int nsu_open(const unsigned char key[32], const unsigned char *in, size_t len, unsigned char *plain,
             size_t *plain_len);
int nsu_machine_key(unsigned char key[32]);
int nsu_random_bytes(unsigned char *out, size_t n);
void nsu_sha256(const unsigned char *data, size_t len, unsigned char out[32]);

/* transport (transport.c) */
typedef struct {
    NsuAdapter adapter;
    char cookies[16][2048];
    int cookie_count;
} NsuTransport;

int nsu_portal_post(NsuTransport *t, const char *body, char *reply, size_t cap);
int nsu_transport_tests(void);

/* system / platform (autostart_*.c) */
int nsu_autostart_impl_status(void);
int nsu_autostart_impl_set(int install);
int nsu_platform_executable_path(char *out, size_t cap);

/* instance (instance.c) */
int nsu_instance_impl_claim(const char *key, char *err, size_t cap);
int nsu_instance_impl_notify(const char *key, const char *message);

/* Test hooks */
void nsu_test_only_reset_session(void);

int nsu_pick_route_from_ip(const NsuLinks *links, const char *src_ip, NsuAdapter *out);

void nsu_ensure_winsock(void); /* Lazy WSAStartup(2.2) for raw sockets in CLI/GUI/tests; no-op elsewhere. */
#endif
