#include "json.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Json *node_new(JsonType t)
{
    Json *v = xcalloc(1, sizeof(*v));
    v->type = t;
    return v;
}

void json_free(Json *v)
{
    while (v) {
        Json *next = v->next;
        json_free(v->child);
        free(v->str);
        free(v->key);
        free(v);
        v = next;
    }
}

/* ------------------------------------------------------------------ parser */

typedef struct {
    const char *s;
    size_t n;
    size_t i;
    int depth;
    char *err;
} Parser;

static void fail(Parser *p, const char *msg)
{
    if (p->err)
        return;
    StrBuf b;
    sb_init(&b);
    sb_printf(&b, "%s at offset %zu", msg, p->i);
    p->err = sb_take(&b);
}

static void skip_ws(Parser *p)
{
    while (p->i < p->n) {
        char c = p->s[p->i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
            p->i++;
        else
            break;
    }
}

static int parse_hex4(Parser *p, unsigned *out)
{
    if (p->i + 4 > p->n) {
        fail(p, "truncated \\u escape");
        return -1;
    }
    unsigned v = 0;
    for (int k = 0; k < 4; k++) {
        char c = p->s[p->i + (size_t)k];
        v <<= 4;
        if (c >= '0' && c <= '9')
            v |= (unsigned)(c - '0');
        else if (c >= 'a' && c <= 'f')
            v |= (unsigned)(c - 'a' + 10);
        else if (c >= 'A' && c <= 'F')
            v |= (unsigned)(c - 'A' + 10);
        else {
            fail(p, "bad hex digit in \\u escape");
            return -1;
        }
    }
    p->i += 4;
    *out = v;
    return 0;
}

static void utf8_put(StrBuf *b, unsigned cp)
{
    char tmp[4];
    if (cp < 0x80) {
        tmp[0] = (char)cp;
        sb_add(b, tmp, 1);
    } else if (cp < 0x800) {
        tmp[0] = (char)(0xC0 | (cp >> 6));
        tmp[1] = (char)(0x80 | (cp & 0x3F));
        sb_add(b, tmp, 2);
    } else if (cp < 0x10000) {
        tmp[0] = (char)(0xE0 | (cp >> 12));
        tmp[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[2] = (char)(0x80 | (cp & 0x3F));
        sb_add(b, tmp, 3);
    } else {
        tmp[0] = (char)(0xF0 | (cp >> 18));
        tmp[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
        tmp[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
        tmp[3] = (char)(0x80 | (cp & 0x3F));
        sb_add(b, tmp, 4);
    }
}

static char *parse_string_raw(Parser *p, size_t *out_len)
{
    StrBuf b;
    sb_init(&b);
    /* caller consumed the opening quote */
    while (p->i < p->n) {
        unsigned char c = (unsigned char)p->s[p->i];
        if (c == '"') {
            p->i++;
            char *raw = sb_take(&b);
            size_t n = strlen(raw);
            size_t bad = 0;
            if (!utf8_valid(raw, n, &bad)) {
                size_t fixed_len = 0;
                char *fixed = utf8_sanitize(raw, n, &fixed_len);
                free(raw);
                if (out_len)
                    *out_len = fixed_len;
                return fixed;
            }
            if (out_len)
                *out_len = n;
            return raw;
        }
        if (c == '\\') {
            p->i++;
            if (p->i >= p->n) {
                fail(p, "truncated escape");
                sb_free(&b);
                return NULL;
            }
            char e = p->s[p->i++];
            switch (e) {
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
                if (parse_hex4(p, &cp) != 0) {
                    sb_free(&b);
                    return NULL;
                }
                if (cp >= 0xD800 && cp <= 0xDBFF && p->i + 6 <= p->n &&
                    p->s[p->i] == '\\' && p->s[p->i + 1] == 'u') {
                    size_t save = p->i;
                    p->i += 2;
                    unsigned lo = 0;
                    if (parse_hex4(p, &lo) == 0 && lo >= 0xDC00 && lo <= 0xDFFF) {
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    } else {
                        p->i = save;
                        cp = 0xFFFD;
                    }
                } else if (cp >= 0xD800 && cp <= 0xDFFF) {
                    cp = 0xFFFD; /* lone surrogate */
                }
                utf8_put(&b, cp);
                break;
            }
            default:
                fail(p, "invalid escape");
                sb_free(&b);
                return NULL;
            }
            continue;
        }
        if (c < 0x20) {
            fail(p, "raw control character in string");
            sb_free(&b);
            return NULL;
        }
        sb_putc(&b, (char)c);
        p->i++;
    }
    fail(p, "unterminated string");
    sb_free(&b);
    return NULL;
}

static Json *parse_value(Parser *p);

static Json *parse_object(Parser *p)
{
    Json *obj = node_new(JSON_OBJECT);
    Json **tail = &obj->child;
    p->i++; /* '{' */
    skip_ws(p);
    if (p->i < p->n && p->s[p->i] == '}') {
        p->i++;
        return obj;
    }
    for (;;) {
        skip_ws(p);
        if (p->i >= p->n || p->s[p->i] != '"') {
            fail(p, "expected object key string");
            json_free(obj);
            return NULL;
        }
        p->i++;
        size_t klen = 0;
        char *key = parse_string_raw(p, &klen);
        if (!key) {
            json_free(obj);
            return NULL;
        }
        skip_ws(p);
        if (p->i >= p->n || p->s[p->i] != ':') {
            free(key);
            fail(p, "expected ':' after object key");
            json_free(obj);
            return NULL;
        }
        p->i++;
        Json *val = parse_value(p);
        if (!val) {
            free(key);
            json_free(obj);
            return NULL;
        }
        val->key = key;
        val->keylen = klen;
        *tail = val;
        tail = &val->next;
        skip_ws(p);
        if (p->i < p->n && p->s[p->i] == ',') {
            p->i++;
            continue;
        }
        if (p->i < p->n && p->s[p->i] == '}') {
            p->i++;
            return obj;
        }
        fail(p, "expected ',' or '}' in object");
        json_free(obj);
        return NULL;
    }
}

static Json *parse_array(Parser *p)
{
    Json *arr = node_new(JSON_ARRAY);
    Json **tail = &arr->child;
    p->i++; /* '[' */
    skip_ws(p);
    if (p->i < p->n && p->s[p->i] == ']') {
        p->i++;
        return arr;
    }
    for (;;) {
        Json *val = parse_value(p);
        if (!val) {
            json_free(arr);
            return NULL;
        }
        *tail = val;
        tail = &val->next;
        skip_ws(p);
        if (p->i < p->n && p->s[p->i] == ',') {
            p->i++;
            continue;
        }
        if (p->i < p->n && p->s[p->i] == ']') {
            p->i++;
            return arr;
        }
        fail(p, "expected ',' or ']' in array");
        json_free(arr);
        return NULL;
    }
}

static Json *parse_number(Parser *p)
{
    size_t start = p->i;
    if (p->i < p->n && (p->s[p->i] == '-' || p->s[p->i] == '+'))
        p->i++;
    while (p->i < p->n) {
        char c = p->s[p->i];
        if ((c >= '0' && c <= '9') || c == '.' || c == 'e' || c == 'E' || c == '+' ||
            c == '-')
            p->i++;
        else
            break;
    }
    if (p->i == start) {
        fail(p, "invalid number");
        return NULL;
    }
    char *tmp = xstrndup(p->s + start, p->i - start);
    char *end = NULL;
    double d = strtod(tmp, &end);
    if (end == tmp || *end != '\0') {
        free(tmp);
        fail(p, "invalid number");
        return NULL;
    }
    free(tmp);
    Json *v = node_new(JSON_NUMBER);
    v->num = d;
    return v;
}

static Json *parse_value(Parser *p)
{
    skip_ws(p);
    if (p->i >= p->n) {
        fail(p, "unexpected end of input");
        return NULL;
    }
    if (p->depth++ > 200) {
        fail(p, "nesting too deep");
        return NULL;
    }
    Json *result = NULL;
    char c = p->s[p->i];
    if (c == '{') {
        result = parse_object(p);
    } else if (c == '[') {
        result = parse_array(p);
    } else if (c == '"') {
        p->i++;
        size_t len = 0;
        char *str = parse_string_raw(p, &len);
        if (str) {
            result = node_new(JSON_STRING);
            result->str = str;
            result->len = len;
        }
    } else if (c == 't' && p->i + 4 <= p->n &&
               memcmp(p->s + p->i, "true", 4) == 0) {
        p->i += 4;
        result = node_new(JSON_BOOL);
        result->boolean = 1;
    } else if (c == 'f' && p->i + 5 <= p->n &&
               memcmp(p->s + p->i, "false", 5) == 0) {
        p->i += 5;
        result = node_new(JSON_BOOL);
        result->boolean = 0;
    } else if (c == 'n' && p->i + 4 <= p->n &&
               memcmp(p->s + p->i, "null", 4) == 0) {
        p->i += 4;
        result = node_new(JSON_NULL);
    } else if (c == '-' || (c >= '0' && c <= '9')) {
        result = parse_number(p);
    } else {
        fail(p, "unexpected character");
    }
    p->depth--;
    return result;
}

Json *json_parse(const char *text, size_t len, char **err)
{
    Parser p;
    memset(&p, 0, sizeof(p));
    p.s = text;
    p.n = len;
    Json *v = parse_value(&p);
    if (v) {
        skip_ws(&p);
        if (p.i != p.n) {
            fail(&p, "trailing data after JSON value");
            json_free(v);
            v = NULL;
        }
    }
    if (!v) {
        if (err)
            *err = p.err ? p.err : xstrdup("invalid JSON");
        else
            free(p.err);
    } else if (err) {
        *err = NULL;
    }
    return v;
}

/* -------------------------------------------------------------- accessors */

Json *json_get(Json *obj, const char *key)
{
    if (!obj || obj->type != JSON_OBJECT)
        return NULL;
    for (Json *c = obj->child; c; c = c->next) {
        if (c->key && strcmp(c->key, key) == 0)
            return c;
    }
    return NULL;
}

size_t json_len(Json *arr)
{
    if (!arr || (arr->type != JSON_ARRAY && arr->type != JSON_OBJECT))
        return 0;
    size_t n = 0;
    for (Json *c = arr->child; c; c = c->next)
        n++;
    return n;
}

Json *json_at(Json *arr, size_t index)
{
    if (!arr || arr->type != JSON_ARRAY)
        return NULL;
    size_t i = 0;
    for (Json *c = arr->child; c; c = c->next, i++)
        if (i == index)
            return c;
    return NULL;
}

const char *json_str(Json *v)
{
    return (v && v->type == JSON_STRING && v->str) ? v->str : "";
}

double json_num(Json *v, double fallback)
{
    if (!v)
        return fallback;
    if (v->type == JSON_NUMBER)
        return v->num;
    if (v->type == JSON_BOOL)
        return v->boolean;
    return fallback;
}

int json_bool(Json *v, int fallback)
{
    if (!v)
        return fallback;
    if (v->type == JSON_BOOL)
        return v->boolean;
    if (v->type == JSON_NUMBER)
        return v->num != 0;
    return fallback;
}

int json_is_int(Json *v, long long *out)
{
    if (!v || v->type != JSON_NUMBER || !isfinite(v->num) ||
        v->num != floor(v->num))
        return 0;
    if (out)
        *out = (long long)v->num;
    return 1;
}

/* --------------------------------------------------------------- serializer */

static void dump_string(StrBuf *out, const char *s, size_t len)
{
    sb_putc(out, '"');
    size_t i = 0;
    while (i < len) {
        unsigned char c = (unsigned char)s[i];
        switch (c) {
        case '"': sb_puts(out, "\\\""); i++; continue;
        case '\\': sb_puts(out, "\\\\"); i++; continue;
        case '\b': sb_puts(out, "\\b"); i++; continue;
        case '\f': sb_puts(out, "\\f"); i++; continue;
        case '\n': sb_puts(out, "\\n"); i++; continue;
        case '\r': sb_puts(out, "\\r"); i++; continue;
        case '\t': sb_puts(out, "\\t"); i++; continue;
        default: break;
        }
        if (c < 0x20) {
            sb_printf(out, "\\u%04x", (unsigned)c);
            i++;
            continue;
        }
        /* keep raw UTF-8 bytes; they are valid if the source was valid */
        int len_seq = 1;
        if (c >= 0xF0)
            len_seq = 4;
        else if (c >= 0xE0)
            len_seq = 3;
        else if (c >= 0xC0)
            len_seq = 2;
        if (i + (size_t)len_seq > len)
            len_seq = 1;
        sb_add(out, s + i, (size_t)len_seq);
        i += (size_t)len_seq;
    }
    sb_putc(out, '"');
}

void json_quote(StrBuf *out, const char *s, size_t len)
{
    dump_string(out, s ? s : "", s ? len : 0);
}

void json_dump(const Json *v, StrBuf *out)
{
    if (!v) {
        sb_puts(out, "null");
        return;
    }
    switch (v->type) {
    case JSON_NULL:
        sb_puts(out, "null");
        break;
    case JSON_BOOL:
        sb_puts(out, v->boolean ? "true" : "false");
        break;
    case JSON_NUMBER:
        if (isfinite(v->num) && v->num == floor(v->num) && fabs(v->num) < 1e15)
            sb_printf(out, "%.0f", v->num);
        else if (isfinite(v->num))
            sb_printf(out, "%.17g", v->num);
        else
            sb_puts(out, "null");
        break;
    case JSON_STRING:
        dump_string(out, v->str ? v->str : "", v->len);
        break;
    case JSON_ARRAY: {
        sb_putc(out, '[');
        int first = 1;
        for (Json *c = v->child; c; c = c->next) {
            if (!first)
                sb_putc(out, ',');
            first = 0;
            json_dump(c, out);
        }
        sb_putc(out, ']');
        break;
    }
    case JSON_OBJECT: {
        sb_putc(out, '{');
        int first = 1;
        for (Json *c = v->child; c; c = c->next) {
            if (!first)
                sb_putc(out, ',');
            first = 0;
            dump_string(out, c->key ? c->key : "", c->keylen);
            sb_putc(out, ':');
            json_dump(c, out);
        }
        sb_putc(out, '}');
        break;
    }
    }
}
