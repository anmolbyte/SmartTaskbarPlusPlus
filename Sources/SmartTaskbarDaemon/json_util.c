#define _CRT_SECURE_NO_WARNINGS
#include "json_util.h"
#include <math.h>
#include <ctype.h>
#include <locale.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *dup_str_n(const char *s, size_t n) {
    char *out = (char *)malloc(n + 1);
    if (!out) return NULL;
    if (n > 0 && s) memcpy(out, s, n);
    out[n] = '\0';
    return out;
}

JsonValue *json_new_null(void) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) v->type = JSON_NULL;
    return v;
}

JsonValue *json_new_bool(bool b) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) {
        v->type = JSON_BOOL;
        v->u.bool_val = b;
    }
    return v;
}

JsonValue *json_new_number(double num) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) {
        v->type = JSON_NUMBER;
        v->u.num_val = num;
    }
    return v;
}

JsonValue *json_new_string(const char *s) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (!v) return NULL;
    v->type = JSON_STRING;
    v->u.str_val = s ? dup_str_n(s, strlen(s)) : dup_str_n("", 0);
    if (!v->u.str_val) {
        free(v);
        return NULL;
    }
    return v;
}

JsonValue *json_new_array(void) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) v->type = JSON_ARRAY;
    return v;
}

JsonValue *json_new_object(void) {
    JsonValue *v = (JsonValue *)calloc(1, sizeof(JsonValue));
    if (v) v->type = JSON_OBJECT;
    return v;
}

void json_free(JsonValue *v) {
    if (!v) return;
    switch (v->type) {
        case JSON_STRING:
            free(v->u.str_val);
            break;
        case JSON_ARRAY:
            for (size_t i = 0; i < v->u.arr.count; i++) {
                json_free(v->u.arr.items[i]);
            }
            free(v->u.arr.items);
            break;
        case JSON_OBJECT:
            for (size_t i = 0; i < v->u.obj.count; i++) {
                free(v->u.obj.members[i].key);
                json_free(v->u.obj.members[i].value);
            }
            free(v->u.obj.members);
            break;
        default:
            break;
    }
    free(v);
}

JsonValue *json_object_get(const JsonValue *obj, const char *key) {
    if (!obj || obj->type != JSON_OBJECT || !key) return NULL;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.members[i].key, key) == 0) {
            return obj->u.obj.members[i].value;
        }
    }
    return NULL;
}

bool json_object_set(JsonValue *obj, const char *key, JsonValue *val) {
    if (!obj || obj->type != JSON_OBJECT || !key || !val) return false;
    for (size_t i = 0; i < obj->u.obj.count; i++) {
        if (strcmp(obj->u.obj.members[i].key, key) == 0) {
            if (obj->u.obj.members[i].value == val) return true;
            json_free(obj->u.obj.members[i].value);
            obj->u.obj.members[i].value = val;
            return true;
        }
    }
    if (obj->u.obj.count == obj->u.obj.cap) {
        size_t new_cap = obj->u.obj.cap ? obj->u.obj.cap * 2 : 8;
        if (new_cap < obj->u.obj.cap || new_cap > SIZE_MAX / sizeof(JsonMember)) return false;
        JsonMember *nm = (JsonMember *)realloc(obj->u.obj.members, new_cap * sizeof(JsonMember));
        if (!nm) return false;
        obj->u.obj.members = nm;
        obj->u.obj.cap = new_cap;
    }
    char *kdup = dup_str_n(key, strlen(key));
    if (!kdup) return false;
    obj->u.obj.members[obj->u.obj.count].key = kdup;
    obj->u.obj.members[obj->u.obj.count].value = val;
    obj->u.obj.count++;
    return true;
}

bool json_array_append(JsonValue *arr, JsonValue *val) {
    if (!arr || arr->type != JSON_ARRAY || !val) return false;
    if (arr->u.arr.count == arr->u.arr.cap) {
        size_t new_cap = arr->u.arr.cap ? arr->u.arr.cap * 2 : 8;
        if (new_cap < arr->u.arr.cap || new_cap > SIZE_MAX / sizeof(JsonValue *)) return false;
        JsonValue **ni = (JsonValue **)realloc(arr->u.arr.items, new_cap * sizeof(JsonValue *));
        if (!ni) return false;
        arr->u.arr.items = ni;
        arr->u.arr.cap = new_cap;
    }
    arr->u.arr.items[arr->u.arr.count++] = val;
    return true;
}

bool json_get_bool_member(const JsonValue *obj, const char *key, bool def_val) {
    JsonValue *v = json_object_get(obj, key);
    if (!v) return def_val;
    if (v->type == JSON_BOOL) return v->u.bool_val;
    if (v->type == JSON_NUMBER) return v->u.num_val != 0.0;
    return def_val;
}

double json_get_number_member(const JsonValue *obj, const char *key, double def_val) {
    JsonValue *v = json_object_get(obj, key);
    if (!v || v->type != JSON_NUMBER) return def_val;
    return v->u.num_val;
}

const char *json_get_string_member(const JsonValue *obj, const char *key, const char *def_val) {
    JsonValue *v = json_object_get(obj, key);
    if (!v || v->type != JSON_STRING || !v->u.str_val) return def_val;
    return v->u.str_val;
}

/* ---- Parser ---- */

typedef struct {
    const char *p;
    int depth;
} Parser;

static void skip_ws(Parser *ps) {
    while (*ps->p == ' ' || *ps->p == '\t' || *ps->p == '\r' || *ps->p == '\n') {
        ps->p++;
    }
}

static bool parse_hex4(const char *p, unsigned int *out) {
    unsigned int val = 0;
    for (int i = 0; i < 4; i++) {
        char c = p[i];
        val <<= 4;
        if (c >= '0' && c <= '9') val |= (unsigned int)(c - '0');
        else if (c >= 'a' && c <= 'f') val |= (unsigned int)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F') val |= (unsigned int)(c - 'A' + 10);
        else return false;
    }
    *out = val;
    return true;
}

static bool append_utf8(char **buf, size_t *len, size_t *cap, unsigned int cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
        return false;
    }
    char tmp[4];
    size_t n = 0;
    if (cp <= 0x7F) {
        tmp[0] = (char)cp;
        n = 1;
    } else if (cp <= 0x7FF) {
        tmp[0] = (char)(0xC0 | ((cp >> 6) & 0x1F));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        n = 2;
    } else if (cp <= 0xFFFF) {
        tmp[0] = (char)(0xE0 | ((cp >> 12) & 0x0F));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        n = 3;
    } else {
        tmp[0] = (char)(0xF0 | ((cp >> 18) & 0x07));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        n = 4;
    }
    if (*len > SIZE_MAX - n - 1) return false;
    size_t needed = *len + n + 1;
    if (needed > *cap) {
        size_t nc = *cap ? *cap : 64;
        while (nc < needed) {
            if (nc > SIZE_MAX / 2) {
                nc = needed;
                break;
            }
            nc *= 2;
        }
        char *nb = (char *)realloc(*buf, nc);
        if (!nb) return false;
        *buf = nb;
        *cap = nc;
    }
    memcpy(*buf + *len, tmp, n);
    *len += n;
    return true;
}

static char *parse_raw_string(Parser *ps) {
    if (*ps->p != '\"') return NULL;
    ps->p++;

    size_t cap = 64;
    size_t len = 0;
    char *buf = (char *)malloc(cap);
    if (!buf) return NULL;

    while (*ps->p && *ps->p != '\"') {
        unsigned char c = (unsigned char)*ps->p;
        if (c < 0x20) {
            free(buf);
            return NULL;
        }
        if (c == '\\') {
            ps->p++;
            char esc = *ps->p;
            if (!esc) {
                free(buf);
                return NULL;
            }
            unsigned int cp = 0;
            if (esc == '\"' || esc == '\\' || esc == '/') {
                cp = (unsigned char)esc;
                ps->p++;
            } else if (esc == 'b') {
                cp = '\b';
                ps->p++;
            } else if (esc == 'f') {
                cp = '\f';
                ps->p++;
            } else if (esc == 'n') {
                cp = '\n';
                ps->p++;
            } else if (esc == 'r') {
                cp = '\r';
                ps->p++;
            } else if (esc == 't') {
                cp = '\t';
                ps->p++;
            } else if (esc == 'u') {
                unsigned int u1 = 0;
                if (!parse_hex4(ps->p + 1, &u1)) {
                    free(buf);
                    return NULL;
                }
                ps->p += 5;
                if (u1 >= 0xD800 && u1 <= 0xDBFF) {
                    if (ps->p[0] != '\\' || ps->p[1] != 'u') {
                        free(buf);
                        return NULL;
                    }
                    unsigned int u2 = 0;
                    if (!parse_hex4(ps->p + 2, &u2) || u2 < 0xDC00 || u2 > 0xDFFF) {
                        free(buf);
                        return NULL;
                    }
                    u1 = 0x10000 + (((u1 - 0xD800) << 10) | (u2 - 0xDC00));
                    ps->p += 6;
                } else if (u1 >= 0xDC00 && u1 <= 0xDFFF) {
                    free(buf);
                    return NULL;
                }
                cp = u1;
            } else {
                free(buf);
                return NULL;
            }
            if (!append_utf8(&buf, &len, &cap, cp)) {
                free(buf);
                return NULL;
            }
        } else {
            if (len + 2 > cap) {
                if (cap > SIZE_MAX / 2) {
                    free(buf);
                    return NULL;
                }
                size_t nc = cap * 2;
                char *nb = (char *)realloc(buf, nc);
                if (!nb) {
                    free(buf);
                    return NULL;
                }
                buf = nb;
                cap = nc;
            }
            buf[len++] = (char)c;
            ps->p++;
        }
    }

    if (*ps->p != '\"') {
        free(buf);
        return NULL;
    }
    ps->p++;
    buf[len] = '\0';
    return buf;
}

static JsonValue *parse_value(Parser *ps);

static JsonValue *parse_array(Parser *ps) {
    if (*ps->p != '[') return NULL;
    ps->p++;
    skip_ws(ps);

    JsonValue *arr = json_new_array();
    if (!arr) return NULL;

    if (*ps->p == ']') {
        ps->p++;
        return arr;
    }

    while (*ps->p) {
        skip_ws(ps);
        JsonValue *item = parse_value(ps);
        if (!item) {
            json_free(arr);
            return NULL;
        }
        if (!json_array_append(arr, item)) {
            json_free(item);
            json_free(arr);
            return NULL;
        }
        skip_ws(ps);
        if (*ps->p == ',') {
            ps->p++;
        } else if (*ps->p == ']') {
            ps->p++;
            return arr;
        } else {
            json_free(arr);
            return NULL;
        }
    }
    json_free(arr);
    return NULL;
}

static JsonValue *parse_object(Parser *ps) {
    if (*ps->p != '{') return NULL;
    ps->p++;
    skip_ws(ps);

    JsonValue *obj = json_new_object();
    if (!obj) return NULL;

    if (*ps->p == '}') {
        ps->p++;
        return obj;
    }

    while (*ps->p) {
        skip_ws(ps);
        char *key = parse_raw_string(ps);
        if (!key) {
            json_free(obj);
            return NULL;
        }
        skip_ws(ps);
        if (*ps->p != ':') {
            free(key);
            json_free(obj);
            return NULL;
        }
        ps->p++;
        skip_ws(ps);
        JsonValue *val = parse_value(ps);
        if (!val) {
            free(key);
            json_free(obj);
            return NULL;
        }
        if (!json_object_set(obj, key, val)) {
            free(key);
            json_free(val);
            json_free(obj);
            return NULL;
        }
        free(key);
        skip_ws(ps);
        if (*ps->p == ',') {
            ps->p++;
        } else if (*ps->p == '}') {
            ps->p++;
            return obj;
        } else {
            json_free(obj);
            return NULL;
        }
    }
    json_free(obj);
    return NULL;
}

static JsonValue *parse_value(Parser *ps) {
    if (ps->depth > 64) return NULL;
    ps->depth++;

    skip_ws(ps);
    JsonValue *res = NULL;
    char c = *ps->p;
    if (c == '{') {
        res = parse_object(ps);
    } else if (c == '[') {
        res = parse_array(ps);
    } else if (c == '\"') {
        char *s = parse_raw_string(ps);
        if (s) {
            res = (JsonValue *)calloc(1, sizeof(JsonValue));
            if (res) {
                res->type = JSON_STRING;
                res->u.str_val = s;
            } else {
                free(s);
            }
        }
    } else if (strncmp(ps->p, "true", 4) == 0 && !isalnum((unsigned char)ps->p[4])) {
        ps->p += 4;
        res = json_new_bool(true);
    } else if (strncmp(ps->p, "false", 5) == 0 && !isalnum((unsigned char)ps->p[5])) {
        ps->p += 5;
        res = json_new_bool(false);
    } else if (strncmp(ps->p, "null", 4) == 0 && !isalnum((unsigned char)ps->p[4])) {
        ps->p += 4;
        res = json_new_null();
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        const char *start = ps->p;
        const char *q = start;
        if (*q == '-') q++;
        if (*q == '0') {
            q++;
            if (*q >= '0' && *q <= '9') { ps->depth--; return NULL; }
        } else if (*q >= '1' && *q <= '9') {
            while (*q >= '0' && *q <= '9') q++;
        } else {
            ps->depth--;
            return NULL;
        }
        const char *dot_pos = NULL;
        if (*q == '.') {
            dot_pos = q++;
            if (*q < '0' || *q > '9') { ps->depth--; return NULL; }
            while (*q >= '0' && *q <= '9') q++;
        }
        if (*q == 'e' || *q == 'E') {
            q++;
            if (*q == '+' || *q == '-') q++;
            if (*q < '0' || *q > '9') { ps->depth--; return NULL; }
            while (*q >= '0' && *q <= '9') q++;
        }

        size_t num_len = (size_t)(q - start);
        const struct lconv *lc = localeconv();
        char dec_pt = (lc && lc->decimal_point && lc->decimal_point[0]) ? lc->decimal_point[0] : '.';
        double d = 0.0;
        char *endptr = NULL;
        if (dec_pt == '.' || !dot_pos) {
            d = strtod(start, &endptr);
            if (endptr == q && isfinite(d)) {
                ps->p = q;
                res = json_new_number(d);
            }
        } else {
            char tmp_stack[128];
            char *tmp_num = (num_len < sizeof(tmp_stack)) ? tmp_stack : (char *)malloc(num_len + 1);
            if (tmp_num) {
                memcpy(tmp_num, start, num_len);
                tmp_num[num_len] = '\0';
                tmp_num[(size_t)(dot_pos - start)] = dec_pt;
                d = strtod(tmp_num, &endptr);
                if (endptr == tmp_num + num_len && isfinite(d)) {
                    ps->p = q;
                    res = json_new_number(d);
                }
                if (tmp_num != tmp_stack) free(tmp_num);
            }
        }
    }

    ps->depth--;
    return res;
}

JsonValue *json_parse(const char *text) {
    if (!text) return NULL;
    /* Skip UTF-8 BOM if present */
    if ((unsigned char)text[0] == 0xEF && (unsigned char)text[1] == 0xBB && (unsigned char)text[2] == 0xBF) {
        text += 3;
    }
    Parser ps;
    ps.p = text;
    ps.depth = 0;
    JsonValue *root = parse_value(&ps);
    if (!root) return NULL;
    skip_ws(&ps);
    if (*ps.p != '\0') {
        json_free(root);
        return NULL;
    }
    return root;
}

/* ---- Serializer ---- */

typedef struct {
    char *buf;
    size_t len;
    size_t cap;
    bool err;
} StrBuf;

static void sb_append_n(StrBuf *sb, const char *s, size_t n) {
    if (sb->err || n == 0) return;
    if (n > SIZE_MAX - sb->len - 1) {
        sb->err = true;
        return;
    }
    size_t needed = sb->len + n + 1;
    if (needed > sb->cap) {
        size_t nc = sb->cap ? sb->cap : 256;
        while (nc < needed) {
            if (nc > SIZE_MAX / 2) {
                nc = needed;
                break;
            }
            nc *= 2;
        }
        char *nb = (char *)realloc(sb->buf, nc);
        if (!nb) {
            sb->err = true;
            return;
        }
        sb->buf = nb;
        sb->cap = nc;
    }
    memcpy(sb->buf + sb->len, s, n);
    sb->len += n;
    sb->buf[sb->len] = '\0';
}

static void sb_append(StrBuf *sb, const char *s) {
    sb_append_n(sb, s, strlen(s));
}

static void sb_indent(StrBuf *sb, int level, bool pretty) {
    if (!pretty) return;
    for (int i = 0; i < level; i++) {
        sb_append_n(sb, "  ", 2);
    }
}

static void sb_append_json_string(StrBuf *sb, const char *s) {
    sb_append_n(sb, "\"", 1);
    if (s) {
        for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
            unsigned char c = *p;
            if (c == '\"') sb_append_n(sb, "\\\"", 2);
            else if (c == '\\') sb_append_n(sb, "\\\\", 2);
            else if (c == '\b') sb_append_n(sb, "\\b", 2);
            else if (c == '\f') sb_append_n(sb, "\\f", 2);
            else if (c == '\n') sb_append_n(sb, "\\n", 2);
            else if (c == '\r') sb_append_n(sb, "\\r", 2);
            else if (c == '\t') sb_append_n(sb, "\\t", 2);
            else if (c < 0x20) {
                char hex[8];
                snprintf(hex, sizeof(hex), "\\u%04x", (unsigned int)c);
                sb_append(sb, hex);
            } else {
                sb_append_n(sb, (const char *)p, 1);
            }
        }
    }
    sb_append_n(sb, "\"", 1);
}

static void serialize_val(StrBuf *sb, const JsonValue *v, int level, bool pretty) {
    if (!v || v->type == JSON_NULL) {
        sb_append(sb, "null");
        return;
    }
    switch (v->type) {
        case JSON_BOOL:
            sb_append(sb, v->u.bool_val ? "true" : "false");
            break;
        case JSON_NUMBER: {
            char num[64];
            double d = v->u.num_val;
            if (!isfinite(d)) {
                sb_append(sb, "null");
            } else if (d >= -1e15 && d <= 1e15 && d == (double)(long long)d) {
                snprintf(num, sizeof(num), "%lld", (long long)d);
                sb_append(sb, num);
            } else {
                snprintf(num, sizeof(num), "%.15g", d);
                const struct lconv *lc = localeconv();
                char dec_pt = (lc && lc->decimal_point && lc->decimal_point[0]) ? lc->decimal_point[0] : '.';
                if (dec_pt != '.') {
                    for (char *p = num; *p; p++) {
                        if (*p == dec_pt) {
                            *p = '.';
                            break;
                        }
                    }
                }
                sb_append(sb, num);
            }
            break;
        }
        case JSON_STRING:
            sb_append_json_string(sb, v->u.str_val);
            break;
        case JSON_ARRAY:
            if (v->u.arr.count == 0) {
                sb_append(sb, "[]");
                break;
            }
            sb_append_n(sb, "[", 1);
            if (pretty) sb_append_n(sb, "\n", 1);
            for (size_t i = 0; i < v->u.arr.count; i++) {
                sb_indent(sb, level + 1, pretty);
                serialize_val(sb, v->u.arr.items[i], level + 1, pretty);
                if (i + 1 < v->u.arr.count) sb_append_n(sb, ",", 1);
                if (pretty) sb_append_n(sb, "\n", 1);
            }
            sb_indent(sb, level, pretty);
            sb_append_n(sb, "]", 1);
            break;
        case JSON_OBJECT:
            if (v->u.obj.count == 0) {
                sb_append(sb, "{}");
                break;
            }
            sb_append_n(sb, "{", 1);
            if (pretty) sb_append_n(sb, "\n", 1);
            for (size_t i = 0; i < v->u.obj.count; i++) {
                sb_indent(sb, level + 1, pretty);
                sb_append_json_string(sb, v->u.obj.members[i].key);
                sb_append(sb, pretty ? ": " : ":");
                serialize_val(sb, v->u.obj.members[i].value, level + 1, pretty);
                if (i + 1 < v->u.obj.count) sb_append_n(sb, ",", 1);
                if (pretty) sb_append_n(sb, "\n", 1);
            }
            sb_indent(sb, level, pretty);
            sb_append_n(sb, "}", 1);
            break;
        default:
            sb_append(sb, "null");
            break;
    }
}

char *json_serialize(const JsonValue *v, bool pretty) {
    StrBuf sb;
    memset(&sb, 0, sizeof(sb));
    sb.cap = 512;
    sb.buf = (char *)malloc(sb.cap);
    if (!sb.buf) return NULL;
    sb.buf[0] = '\0';
    serialize_val(&sb, v, 0, pretty);
    if (sb.err) {
        free(sb.buf);
        return NULL;
    }
    return sb.buf;
}
