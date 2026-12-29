#include "core.h"
#include <ctype.h>

static void json_space(NsuJson *j) {
    while (*j->p && strchr(" \r\n\t", *j->p))
        j->p++;
}

static int hexval(char c) {
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

/* Decode a JSON string in place, rejecting invalid escapes, controls and lone surrogates. */
static char *json_string(NsuJson *j) {
    char *start = ++j->p, *out = start;
    while (*j->p && *j->p != '"') {
        unsigned char c = (unsigned char)*j->p++;
        if (c < 32)
            return NULL;
        if (c == '\\') {
            char e = *j->p++;
            if (e == 'u') {
                unsigned v = 0;
                int k;
                for (k = 0; k < 4; k++) {
                    int h = hexval(j->p[k]);
                    if (h < 0)
                        return NULL;
                    v = v * 16 + (unsigned)h;
                }
                j->p += 4;
                if (v == 0)
                    return NULL;
                if (v >= 0xD800 && v <= 0xDBFF) {
                    unsigned low = 0;
                    if (j->p[0] != '\\' || j->p[1] != 'u')
                        return NULL;
                    for (k = 0; k < 4; k++) {
                        int h = hexval(j->p[2 + k]);
                        if (h < 0)
                            return NULL;
                        low = low * 16 + (unsigned)h;
                    }
                    if (low < 0xDC00 || low > 0xDFFF)
                        return NULL;
                    j->p += 6;
                    v = 0x10000 + ((v - 0xD800) << 10) + (low - 0xDC00);
                } else if (v >= 0xDC00 && v <= 0xDFFF) {
                    return NULL;
                }
                size_t need = v < 0x80 ? 1 : (v < 0x800 ? 2 : (v < 0x10000 ? 3 : 4));
                char enc[5];
                if (!nsu_utf8_encode(v, enc, sizeof(enc)))
                    return NULL;
                memcpy(out, enc, need);
                out += need;
                continue;
            } else if (e == 'n')
                c = '\n';
            else if (e == 'r')
                c = '\r';
            else if (e == 't')
                c = '\t';
            else if (e == 'b')
                c = '\b';
            else if (e == 'f')
                c = '\f';
            else if (e != '"' && e != '\\' && e != '/')
                return NULL;
            else
                c = (unsigned char)e;
        }
        *out++ = (char)c;
    }
    if (*j->p != '"')
        return NULL;
    j->p++;
    *out = '\0';
    return start;
}

static int json_value(NsuJson *j, int depth) {
    int id, last = 0;
    char end;
    NsuJsonNode *n;
    json_space(j);
    if (depth > 32 || j->count >= 4095)
        return 0;
    id = ++j->count;
    n = &j->n[id];
    memset(n, 0, sizeof(*n));
    if (*j->p == '"') {
        n->type = NSU_JSON_STR;
        n->s = json_string(j);
        if (!n->s)
            return 0;
    } else if (*j->p == '{' || *j->p == '[') {
        n->type = *j->p == '{' ? NSU_JSON_OBJ : NSU_JSON_ARR;
        end = *j->p++ == '{' ? '}' : ']';
        json_space(j);
        if (*j->p != end) {
            for (;;) {
                int child = json_value(j, depth + 1);
                if (!child)
                    return 0;
                if (last)
                    j->n[last].next = child;
                else
                    n->child = child;
                last = child;
                if (n->type == NSU_JSON_OBJ) {
                    int v;
                    if (j->n[child].type != NSU_JSON_STR)
                        return 0;
                    json_space(j);
                    if (*j->p++ != ':')
                        return 0;
                    v = json_value(j, depth + 1);
                    if (!v)
                        return 0;
                    j->n[child].child = v;
                }
                json_space(j);
                if (*j->p != ',')
                    break;
                j->p++;
                json_space(j);
            }
        }
        if (*j->p++ != end)
            return 0;
    } else if (!strncmp(j->p, "true", 4)) {
        n->type = NSU_JSON_TRUE;
        j->p += 4;
    } else if (!strncmp(j->p, "false", 5)) {
        n->type = NSU_JSON_FALSE;
        j->p += 5;
    } else if (!strncmp(j->p, "null", 4)) {
        n->type = NSU_JSON_NULL;
        j->p += 4;
    } else {
        n->type = NSU_JSON_NUM;
        n->s = j->p;
        if (*j->p == '-')
            j->p++;
        if (*j->p == '0')
            j->p++;
        else {
            if (*j->p < '1' || *j->p > '9')
                return 0;
            while (isdigit((unsigned char)*j->p))
                j->p++;
        }
        if (*j->p == '.') {
            j->p++;
            if (!isdigit((unsigned char)*j->p))
                return 0;
            while (isdigit((unsigned char)*j->p))
                j->p++;
        }
        if (*j->p == 'e' || *j->p == 'E') {
            j->p++;
            if (*j->p == '+' || *j->p == '-')
                j->p++;
            if (!isdigit((unsigned char)*j->p))
                return 0;
            while (isdigit((unsigned char)*j->p))
                j->p++;
        }
    }
    n->end = j->p;
    return id;
}

int nsu_json_parse(NsuJson *j, const char *s) {
    size_t len;
    memset(j, 0, sizeof(*j));
    if (!s || (len = strlen(s)) >= sizeof(j->text))
        return 0;
    if (!nsu_utf8_valid(s))
        return 0;
    memcpy(j->text, s, len + 1);
    j->p = j->text;
    if (json_value(j, 0) != 1 || j->n[1].type != NSU_JSON_OBJ)
        return 0;
    json_space(j);
    return *j->p == '\0';
}

/* Find a unique property, rejecting duplicate keys instead of guessing. */
int nsu_json_prop(NsuJson *j, int obj, const char *key) {
    int i, found = 0;
    if (!obj || j->n[obj].type != NSU_JSON_OBJ)
        return 0;
    for (i = j->n[obj].child; i; i = j->n[i].next) {
        if (!strcmp(j->n[i].s, key)) {
            if (found)
                return 0;
            found = j->n[i].child;
        }
    }
    return found;
}

const char *nsu_json_str(NsuJson *j, int id) {
    return id && j->n[id].type == NSU_JSON_STR ? j->n[id].s : "";
}

int nsu_json_success(NsuJson *j) {
    int r = nsu_json_prop(j, 1, "Result");
    return r && j->n[r].type == NSU_JSON_TRUE;
}

int nsu_json_integer(NsuJson *j, int id) {
    char *p, *end;
    int v = 0;
    if (!id || j->n[id].type != NSU_JSON_NUM)
        return -1;
    p = j->n[id].s;
    end = j->n[id].end;
    if (p == end)
        return -1;
    while (p < end) {
        if (*p < '0' || *p > '9' || v > 1000000)
            return -1;
        v = v * 10 + *p++ - '0';
    }
    return v;
}

/* Quote UTF-8 as \uXXXX escapes of UTF-16 code units, matching the original portal payload. */
int nsu_json_quote(const char *s, char *out, size_t cap) {
    size_t n = 0;
    if (cap < 3)
        return 0;
    out[n++] = '"';
    while (*s) {
        size_t used = 0;
        unsigned cp = 0;
        if (!nsu_utf8_decode(s, &used, &cp))
            return 0;
        s += used;
        if (cp > 0xFFFF) {
            unsigned v = cp - 0x10000;
            unsigned hi = 0xD800 + (v >> 10), lo = 0xDC00 + (v & 0x3FF);
            if (n + 13 >= cap)
                return 0;
            n += (size_t)snprintf(out + n, cap - n, "\\u%04x\\u%04x", hi, lo);
        } else {
            if (n + 7 >= cap)
                return 0;
            n += (size_t)snprintf(out + n, cap - n, "\\u%04x", cp);
        }
    }
    if (n + 2 >= cap)
        return 0;
    out[n++] = '"';
    out[n] = '\0';
    return 1;
}

/* Decode visible portal text, removing HTML while keeping word boundaries and phone digits. */
static void message_text(NsuJson *j, char *s, size_t cap) {
    const char *p = nsu_json_str(j, nsu_json_prop(j, 1, "Message"));
    size_t k = 0;
    int tag = 0;
    while (*p && k + 6 < cap) {
        if (!tag && p[0] == '&' && p[1] == '#') {
            char *end = NULL;
            unsigned long v;
            const char *digits = p + 2;
            int base = 10;
            if (*digits == 'x' || *digits == 'X') {
                digits++;
                base = 16;
            }
            v = strtoul(digits, &end, base);
            if (end > digits && *end == ';' && v > 0 && v <= 0xFFFF) {
                if (v < 0x80) {
                    s[k++] = isspace((int)v) ? ' ' : (char)tolower((int)v);
                } else {
                    /* HTML numeric entities above ASCII are encoded as UTF-8. */
                    char enc[4];
                    if (nsu_utf8_encode((unsigned)v, enc, sizeof(enc)))
                        for (size_t e = 0; enc[e] && k + 2 < cap; e++)
                            s[k++] = enc[e];
                }
                p = end + 1;
                continue;
            }
        }
        if (!tag && !strncmp(p, "&nbsp;", 6)) {
            s[k++] = ' ';
            p += 6;
            continue;
        }
        if (*p == '<')
            tag = 1;
        else if (*p == '>')
            tag = 0;
        else if (!tag) {
            unsigned char c = (unsigned char)*p;
            s[k++] = c < 0x80 ? (char)(isspace(c) ? ' ' : tolower(c)) : (char)c;
        }
        p++;
    }
    s[k] = '\0';
}

/* Normalize markup and spacing, then recognize verification prompts. */
int nsu_phone_message(NsuJson *j) {
    char s[4096], compact[4096];
    size_t out = 0;
    message_text(j, s, sizeof(s));
    for (size_t i = 0; s[i] && out + 1 < sizeof(compact); i++)
        if (!isspace((unsigned char)s[i]))
            compact[out++] = s[i];
    compact[out] = '\0';
    return ((strstr(compact, "电话") || strstr(compact, "手机") || strstr(compact, "短信") ||
             strstr(compact, "语音")) &&
            (strstr(compact, "验证") || strstr(compact, "认证") || strstr(compact, "拨打"))) ||
           strstr(compact, "phoneverification") || strstr(compact, "voicecode");
}

static int starts_with_ci(const char *s, const char *prefix) {
    return nsu_strncasecmp(s, prefix, strlen(prefix)) == 0;
}

/* Extract only a number following a dialing instruction; never echo an unrelated phone number. */
void nsu_phone_guidance(NsuJson *j) {
    static const char *cues[] = {"拨打", "致电", "呼叫", "dial", "call"};
    char message[4096], number[48];
    const char *cue = NULL;
    size_t n = 0, digits = 0;
    message_text(j, message, sizeof(message));
    for (int i = 0; i < 5 && !cue; i++) {
        const char *f = message;
        while ((f = strstr(f, cues[i])) != NULL) {
            if (i >= 3) { /* ASCII cues are case-insensitive */
                if (starts_with_ci(f, cues[i]))
                    break;
                f++;
                continue;
            }
            cue = f;
            break;
        }
    }
    if (cue) {
        const char *p = cue;
        int distance = 0;
        while (*p && !isdigit((unsigned char)*p) && distance++ < 100)
            p++;
        while (*p && n < 47 && (isdigit((unsigned char)*p) || strchr(" -()+", *p))) {
            if (isdigit((unsigned char)*p))
                digits++;
            number[n++] = *p++;
        }
        while (n && number[n - 1] == ' ')
            n--;
        number[n] = '\0';
        if (digits < 5 || digits > 15 || isdigit((unsigned char)*p))
            number[0] = '\0';
    } else {
        number[0] = '\0';
    }
    if (number[0])
        nsu_set_error("需要电话验证，请拨打：%s\r\n\r\n按校园网网页提示完成验证后，再点击“上线”。", number);
    else
        nsu_set_error("校园网要求电话验证，但未返回可识别的拨号号码。\r\n\r\n请点击“打开验证网页”查看号码并完成验证，再点击“上线”。");
}

/* Validate the IP and online-device array before deciding whether this device is online. */
int nsu_online(NsuJson *j) {
    int data = nsu_json_prop(j, 1, "Data"), arr = nsu_json_prop(j, data, "OIA"), i;
    const char *ip = nsu_json_str(j, nsu_json_prop(j, data, "IP"));
    if (!*ip || j->n[arr].type != NSU_JSON_ARR)
        return -1;
    for (i = j->n[arr].child; i; i = j->n[i].next)
        if (!strcmp(ip, nsu_json_str(j, nsu_json_prop(j, i, "IP"))))
            return 1;
    return 0;
}

/* Match one and only one configured package and enforce the device limit. */
int nsu_package_name(NsuJson *j, const NsuConfig *c, char *out, size_t cap) {
    int d = nsu_json_prop(j, 1, "Data"), a = nsu_json_prop(j, d, "KXTC"),
        o = nsu_json_prop(j, d, "OIA"), m = nsu_json_prop(j, d, "MOC"), i, count = 0, matches = 0;
    if (j->n[a].type != NSU_JSON_ARR || j->n[o].type != NSU_JSON_ARR || nsu_json_integer(j, m) <= 0)
        return 0;
    for (i = j->n[o].child; i; i = j->n[i].next)
        count++;
    if (count >= nsu_json_integer(j, m))
        return 0;
    for (i = j->n[a].child; i; i = j->n[i].next) {
        const char *s = nsu_json_str(j, nsu_json_prop(j, i, "套餐名称"));
        if (*s && (c->package[0] ? !strcmp(c->package, s)
                                 : strstr(s, c->provider) != NULL)) {
            if (strlen(s) >= cap)
                return 0;
            nsu_strlcpy(out, s, cap);
            matches++;
        }
    }
    return matches == 1;
}

int nsu_mac_matches(const char *portal, const char *local) {
    char normalized[13];
    int n = 0;
    for (; *portal; portal++) {
        if (strchr(":- .", *portal))
            continue;
        if (!isxdigit((unsigned char)*portal) || n == 12)
            return 0;
        normalized[n++] = (char)tolower((unsigned char)*portal);
    }
    normalized[n] = '\0';
    return n == 12 && nsu_strcasecmp(normalized, local) == 0;
}

int nsu_adapter_online(NsuJson *j, const NsuAdapter *a) {
    int data = nsu_json_prop(j, 1, "Data"), arr = nsu_json_prop(j, data, "OIA");
    if (!a || !a->index || j->n[arr].type != NSU_JSON_ARR)
        return 0;
    for (int i = j->n[arr].child; i; i = j->n[i].next)
        if (!strcmp(a->ip, nsu_json_str(j, nsu_json_prop(j, i, "IP"))) &&
            nsu_mac_matches(nsu_json_str(j, nsu_json_prop(j, i, "MAC")), a->mac))
            return 1;
    return 0;
}

/* Require selected IP; empty MAC is accepted only when the portal confirms this IP is offline. */
int nsu_selected_identity(NsuJson *j, const NsuAdapter *selected) {
    int data = nsu_json_prop(j, 1, "Data"), mac = nsu_json_prop(j, data, "MAC");
    const char *portal_mac = nsu_json_str(j, mac);
    if (strcmp(selected->ip, nsu_json_str(j, nsu_json_prop(j, data, "IP"))) ||
        j->n[mac].type != NSU_JSON_STR)
        return 0;
    return *portal_mac ? nsu_mac_matches(portal_mac, selected->mac) : nsu_online(j) == 0;
}
