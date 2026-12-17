#include "util.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

/* ================= string builder ================= */

void sb_init(sb_t *b) {
    b->cap = 64;
    b->len = 0;
    b->s = malloc(b->cap);
    if (b->s) b->s[0] = 0;
}

void sb_free(sb_t *b) {
    free(b->s);
    b->s = NULL;
    b->len = b->cap = 0;
}

void sb_reset(sb_t *b) {
    b->len = 0;
    if (b->s) b->s[0] = 0;
}

static void sb_grow(sb_t *b, size_t need) {
    if (b->len + need + 1 <= b->cap) return;
    size_t nc = b->cap ? b->cap : 64;
    while (nc < b->len + need + 1) nc *= 2;
    char *ns = realloc(b->s, nc);
    if (!ns) return;
    b->s = ns;
    b->cap = nc;
}

void sb_putc(sb_t *b, char c) {
    sb_grow(b, 1);
    b->s[b->len++] = c;
    b->s[b->len] = 0;
}

void sb_addn(sb_t *b, const char *s, size_t n) {
    sb_grow(b, n);
    memcpy(b->s + b->len, s, n);
    b->len += n;
    b->s[b->len] = 0;
}

void sb_adds(sb_t *b, const char *s) {
    if (!s) return;
    sb_addn(b, s, strlen(s));
}

void sb_addf(sb_t *b, const char *fmt, ...) {
    char tmp[1024];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(tmp, sizeof tmp, fmt, ap);
    va_end(ap);
    if (n > 0) sb_addn(b, tmp, (size_t)(n < (int)sizeof tmp ? n : (int)sizeof tmp - 1));
}

const char *sb_str(sb_t *b) { return b->s ? b->s : ""; }

/* ================= JSON DOM ================= */

typedef struct {
    const char *p;
    int depth;
} jp_t;

static void jp_ws(jp_t *p) {
    while (*p->p == ' ' || *p->p == '\n' || *p->p == '\r' || *p->p == '\t') p->p++;
}

static jv_t *jv_new(jv_type_t t) {
    jv_t *v = calloc(1, sizeof(jv_t));
    if (!v) return NULL;
    v->type = t;
    return v;
}

void jv_free(jv_t *v) {
    if (!v) return;
    if (v->type == JV_STR) free(v->str);
    for (int i = 0; i < v->n; i++) {
        jv_free(v->items[i]);
        if (v->keys) free(v->keys[i]);
    }
    free(v->items);
    free(v->keys);
    free(v);
}

static void jv_push(jv_t *v, char *key, jv_t *item) {
    if (v->n == v->cap) {
        int nc = v->cap ? v->cap * 2 : 4;
        v->items = realloc(v->items, sizeof(jv_t *) * nc);
        if (v->keys) v->keys = realloc(v->keys, sizeof(char *) * nc);
        v->cap = nc;
    }
    v->items[v->n] = item;
    if (v->keys) v->keys[v->n] = key;
    v->n++;
}

static jv_t *jp_value(jp_t *p);

static int hexv(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static void put_utf8(sb_t *b, unsigned cp) {
    if (cp < 0x80) sb_putc(b, (char)cp);
    else if (cp < 0x800) {
        sb_putc(b, (char)(0xC0 | (cp >> 6)));
        sb_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        sb_putc(b, (char)(0xE0 | (cp >> 12)));
        sb_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_putc(b, (char)(0x80 | (cp & 0x3F)));
    } else {
        sb_putc(b, (char)(0xF0 | (cp >> 18)));
        sb_putc(b, (char)(0x80 | ((cp >> 12) & 0x3F)));
        sb_putc(b, (char)(0x80 | ((cp >> 6) & 0x3F)));
        sb_putc(b, (char)(0x80 | (cp & 0x3F)));
    }
}

static char *jp_string_raw(jp_t *p) {
    if (*p->p != '"') return NULL;
    p->p++;
    sb_t b;
    sb_init(&b);
    while (*p->p && *p->p != '"') {
        char c = *p->p++;
        if (c == '\\') {
            c = *p->p++;
            switch (c) {
                case '"': sb_putc(&b, '"'); break;
                case '\\': sb_putc(&b, '\\'); break;
                case '/': sb_putc(&b, '/'); break;
                case 'b': sb_putc(&b, '\b'); break;
                case 'f': sb_putc(&b, '\f'); break;
                case 'n': sb_putc(&b, '\n'); break;
                case 'r': sb_putc(&b, '\r'); break;
                case 't': sb_putc(&b, '\t'); break;
                case 'u': {
                    unsigned cp = 0;
                    for (int i = 0; i < 4 && *p->p; i++) {
                        int h = hexv(*p->p++);
                        if (h < 0) h = 0;
                        cp = (cp << 4) | (unsigned)h;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && p->p[0] == '\\' && p->p[1] == 'u') {
                        p->p += 2;
                        unsigned lo = 0;
                        for (int i = 0; i < 4 && *p->p; i++) {
                            int h = hexv(*p->p++);
                            if (h < 0) h = 0;
                            lo = (lo << 4) | (unsigned)h;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    put_utf8(&b, cp);
                    break;
                }
                default: sb_putc(&b, c); break;
            }
        } else {
            sb_putc(&b, c);
        }
    }
    if (*p->p == '"') p->p++;
    return b.s ? b.s : xstrdup("");
}

static jv_t *jp_value(jp_t *p) {
    if (p->depth > 60) return NULL;
    jp_ws(p);
    char c = *p->p;
    if (c == '{') {
        p->p++;
        p->depth++;
        jv_t *o = jv_new(JV_OBJ);
        o->keys = calloc(4, sizeof(char *));
        jp_ws(p);
        if (*p->p == '}') { p->p++; p->depth--; return o; }
        while (*p->p) {
            jp_ws(p);
            char *key = jp_string_raw(p);
            if (!key) { jv_free(o); p->depth--; return NULL; }
            jp_ws(p);
            if (*p->p == ':') p->p++;
            jv_t *val = jp_value(p);
            if (!val) { free(key); jv_free(o); p->depth--; return NULL; }
            jv_push(o, key, val);
            jp_ws(p);
            if (*p->p == ',') { p->p++; continue; }
            if (*p->p == '}') { p->p++; break; }
            jv_free(o);
            p->depth--;
            return NULL;
        }
        p->depth--;
        return o;
    }
    if (c == '[') {
        p->p++;
        p->depth++;
        jv_t *a = jv_new(JV_ARR);
        jp_ws(p);
        if (*p->p == ']') { p->p++; p->depth--; return a; }
        while (*p->p) {
            jv_t *val = jp_value(p);
            if (!val) { jv_free(a); p->depth--; return NULL; }
            jv_push(a, NULL, val);
            jp_ws(p);
            if (*p->p == ',') { p->p++; continue; }
            if (*p->p == ']') { p->p++; break; }
            jv_free(a);
            p->depth--;
            return NULL;
        }
        p->depth--;
        return a;
    }
    if (c == '"') {
        jv_t *s = jv_new(JV_STR);
        s->str = jp_string_raw(p);
        if (!s->str) { jv_free(s); return NULL; }
        return s;
    }
    if (!strncmp(p->p, "true", 4)) { p->p += 4; jv_t *v = jv_new(JV_BOOL); v->b = 1; return v; }
    if (!strncmp(p->p, "false", 5)) { p->p += 5; jv_t *v = jv_new(JV_BOOL); v->b = 0; return v; }
    if (!strncmp(p->p, "null", 4)) { p->p += 4; return jv_new(JV_NULL); }
    {
        char *end = NULL;
        double d = strtod(p->p, &end);
        if (end == p->p) return NULL;
        p->p = end;
        jv_t *v = jv_new(JV_NUM);
        v->num = d;
        return v;
    }
}

jv_t *jv_parse(const char *s) {
    if (!s) return NULL;
    jp_t p = { s, 0 };
    return jp_value(&p);
}

const jv_t *jv_get(const jv_t *o, const char *key) {
    if (!o || o->type != JV_OBJ || !o->keys) return NULL;
    for (int i = 0; i < o->n; i++) {
        if (o->keys[i] && !strcmp(o->keys[i], key)) return o->items[i];
    }
    return NULL;
}

const char *jv_str(const jv_t *o, const char *key, const char *def) {
    const jv_t *v = jv_get(o, key);
    if (!v) return def;
    if (v->type == JV_STR) return v->str ? v->str : def;
    return def;
}

double jv_num(const jv_t *o, const char *key, double def) {
    const jv_t *v = jv_get(o, key);
    if (!v) return def;
    if (v->type == JV_NUM) return v->num;
    if (v->type == JV_STR) return atof(v->str);
    return def;
}

int jv_bool(const jv_t *o, const char *key, int def) {
    const jv_t *v = jv_get(o, key);
    if (!v) return def;
    if (v->type == JV_BOOL) return v->b;
    if (v->type == JV_NUM) return v->num != 0;
    return def;
}

const jv_t *jv_at(const jv_t *arr, int i) {
    if (!arr || arr->type != JV_ARR || i < 0 || i >= arr->n) return NULL;
    return arr->items[i];
}

int jv_len(const jv_t *arr) {
    if (!arr || (arr->type != JV_ARR && arr->type != JV_OBJ)) return 0;
    return arr->n;
}

/* ================= misc ================= */

char *xstrdup(const char *s) {
    if (!s) s = "";
    size_t n = strlen(s);
    char *d = malloc(n + 1);
    if (d) memcpy(d, s, n + 1);
    return d;
}

void str_copy(char *dst, size_t n, const char *src) {
    if (!dst || !n) return;
    if (!src) src = "";
    size_t l = strlen(src);
    if (l >= n) l = n - 1;
    memcpy(dst, src, l);
    dst[l] = 0;
}

void str_to_lower(char *s) {
    for (; s && *s; s++) *s = (char)tolower((unsigned char)*s);
}

int str_contains_ci(const char *hay, const char *needle) {
    if (!hay || !needle) return 0;
    size_t nl = strlen(needle);
    if (!nl) return 1;
    for (; *hay; hay++) {
        size_t i = 0;
        while (i < nl && hay[i] && tolower((unsigned char)hay[i]) == tolower((unsigned char)needle[i])) i++;
        if (i == nl) return 1;
    }
    return 0;
}

void ts_time_part(const char *ts, char *out, size_t n) {
    if (!out || !n) return;
    out[0] = 0;
    if (!ts) return;
    const char *t = strchr(ts, 'T');
    if (t) t++;
    else {
        /* plain "YYYY-MM-DD HH:MM:SS" */
        const char *sp = strchr(ts, ' ');
        t = sp ? sp + 1 : ts;
    }
    str_copy(out, n, t);
    char *dot = strchr(out, '.');
    if (dot) *dot = 0;
    char *z = strchr(out, 'Z');
    if (z) *z = 0;
    char *plus = strchr(out, '+');
    if (plus && plus - out >= 8) *plus = 0;
}

long long parse_unix(const jv_t *o, const char *key) {
    const jv_t *v = jv_get(o, key);
    if (!v) return 0;
    if (v->type == JV_NUM) return (long long)v->num;
    if (v->type == JV_STR && v->str && *v->str) {
        struct tm tm;
        memset(&tm, 0, sizeof tm);
        if (strptime(v->str, "%Y-%m-%dT%H:%M:%S", &tm)) return (long long)timegm(&tm);
        if (strptime(v->str, "%Y-%m-%d %H:%M:%S", &tm)) return (long long)timegm(&tm);
    }
    return 0;
}

void json_escape(sb_t *b, const char *s) {
    if (!s) return;
    for (; *s; s++) {
        unsigned char c = (unsigned char)*s;
        switch (c) {
            case '"': sb_adds(b, "\\\""); break;
            case '\\': sb_adds(b, "\\\\"); break;
            case '\n': sb_adds(b, "\\n"); break;
            case '\r': sb_adds(b, "\\r"); break;
            case '\t': sb_adds(b, "\\t"); break;
            default:
                if (c < 0x20) sb_addf(b, "\\u%04x", c);
                else sb_putc(b, (char)c);
        }
    }
}