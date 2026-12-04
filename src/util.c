#include "util.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ memory */

static void oom(void)
{
    fputs("fatal: out of memory\n", stderr);
    exit(1);
}

void *xmalloc(size_t n)
{
    void *p = malloc(n ? n : 1);
    if (!p)
        oom();
    return p;
}

void *xcalloc(size_t n, size_t size)
{
    void *p = calloc(n ? n : 1, size ? size : 1);
    if (!p)
        oom();
    return p;
}

void *xrealloc(void *p, size_t n)
{
    void *q = realloc(p, n ? n : 1);
    if (!q)
        oom();
    return q;
}

char *xstrdup(const char *s)
{
    if (!s)
        s = "";
    return xstrndup(s, strlen(s));
}

char *xstrndup(const char *s, size_t n)
{
    char *p = xmalloc(n + 1);
    if (n)
        memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* -------------------------------------------------------------- StrBuf --- */

void sb_init(StrBuf *b)
{
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

void sb_free(StrBuf *b)
{
    free(b->data);
    sb_init(b);
}

void sb_reset(StrBuf *b)
{
    b->len = 0;
    if (b->data)
        b->data[0] = '\0';
}

static void sb_grow(StrBuf *b, size_t extra)
{
    if (b->len + extra + 1 <= b->cap)
        return;
    size_t cap = b->cap ? b->cap : 64;
    while (cap < b->len + extra + 1)
        cap *= 2;
    b->data = xrealloc(b->data, cap);
    b->cap = cap;
}

void sb_add(StrBuf *b, const void *data, size_t n)
{
    if (!n)
        return;
    sb_grow(b, n);
    memcpy(b->data + b->len, data, n);
    b->len += n;
    b->data[b->len] = '\0';
}

void sb_puts(StrBuf *b, const char *s)
{
    sb_add(b, s, strlen(s));
}

void sb_putc(StrBuf *b, char c)
{
    sb_add(b, &c, 1);
}

void sb_printf(StrBuf *b, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n < 0) {
        va_end(ap2);
        return;
    }
    sb_grow(b, (size_t)n);
    vsnprintf(b->data + b->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    b->len += (size_t)n;
}

const char *sb_cstr(StrBuf *b)
{
    if (!b->data)
        sb_grow(b, 0);
    b->data[b->len] = '\0';
    return b->data;
}

char *sb_take(StrBuf *b)
{
    if (!b->data)
        return xstrdup("");
    char *p = b->data;
    sb_init(b);
    return p;
}

/* ------------------------------------------------------------------ UTF-8 */

static int utf8_seq_len(unsigned char c)
{
    if (c < 0x80)
        return 1;
    if (c >= 0xC2 && c <= 0xDF)
        return 2;
    if (c >= 0xE0 && c <= 0xEF)
        return 3;
    if (c >= 0xF0 && c <= 0xF4)
        return 4;
    return 0;
}

int utf8_valid(const char *s, size_t n, size_t *bad_off)
{
    size_t i = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        int len = utf8_seq_len(c);
        if (len == 0) {
            if (bad_off)
                *bad_off = i;
            return 0;
        }
        if (i + (size_t)len > n) {
            if (bad_off)
                *bad_off = i;
            return 0;
        }
        if (len == 2) {
            if (((unsigned char)s[i + 1] & 0xC0) != 0x80) {
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
        } else if (len == 3) {
            unsigned char c1 = (unsigned char)s[i + 1];
            unsigned char c2 = (unsigned char)s[i + 2];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80) {
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
            if (c == 0xE0 && c1 < 0xA0) { /* overlong */
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
            if (c == 0xED && c1 >= 0xA0) { /* surrogate */
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
        } else if (len == 4) {
            unsigned char c1 = (unsigned char)s[i + 1];
            unsigned char c2 = (unsigned char)s[i + 2];
            unsigned char c3 = (unsigned char)s[i + 3];
            if ((c1 & 0xC0) != 0x80 || (c2 & 0xC0) != 0x80 || (c3 & 0xC0) != 0x80) {
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
            if (c == 0xF0 && c1 < 0x90) { /* overlong */
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
            if (c == 0xF4 && c1 >= 0x90) { /* > U+10FFFF */
                if (bad_off)
                    *bad_off = i;
                return 0;
            }
        }
        i += (size_t)len;
    }
    return 1;
}

size_t utf8_off(const char *s, size_t chars)
{
    size_t i = 0, seen = 0;
    size_t n = strlen(s);
    while (i < n && seen < chars) {
        unsigned char c = (unsigned char)s[i];
        int len = utf8_seq_len(c);
        if (len == 0 || i + (size_t)len > n)
            len = 1;
        i += (size_t)len;
        seen++;
    }
    return i;
}

size_t utf8_len(const char *s)
{
    size_t i = 0, seen = 0;
    size_t n = strlen(s);
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        int len = utf8_seq_len(c);
        if (len == 0 || i + (size_t)len > n)
            len = 1;
        i += (size_t)len;
        seen++;
    }
    return seen;
}

char *utf8_prefix(const char *s, size_t chars)
{
    return xstrndup(s, utf8_off(s, chars));
}

static size_t put_replacement(char *out)
{
    out[0] = (char)0xEF;
    out[1] = (char)0xBF;
    out[2] = (char)0xBD;
    return 3;
}

char *utf8_sanitize(const char *s, size_t n, size_t *out_len)
{
    char *out = xmalloc(n * 3 + 1);
    size_t i = 0, o = 0;
    while (i < n) {
        unsigned char c = (unsigned char)s[i];
        int len = utf8_seq_len(c);
        int ok = len > 0 && i + (size_t)len <= n;
        if (ok && len > 1) {
            for (int k = 1; k < len; k++) {
                if (((unsigned char)s[i + (size_t)k] & 0xC0) != 0x80) {
                    ok = 0;
                    break;
                }
            }
        }
        if (ok && len == 3) {
            unsigned char c1 = (unsigned char)s[i + 1];
            if ((c == 0xE0 && c1 < 0xA0) || (c == 0xED && c1 >= 0xA0))
                ok = 0;
        }
        if (ok && len == 4) {
            unsigned char c1 = (unsigned char)s[i + 1];
            if ((c == 0xF0 && c1 < 0x90) || (c == 0xF4 && c1 >= 0x90))
                ok = 0;
        }
        if (!ok) {
            o += put_replacement(out + o);
            i++;
            continue;
        }
        memcpy(out + o, s + i, (size_t)len);
        o += (size_t)len;
        i += (size_t)len;
    }
    out[o] = '\0';
    if (out_len)
        *out_len = o;
    return out;
}

/* ------------------------------------------------------------ split lines */

static int line_break_len(const unsigned char *p, size_t left, size_t *consumed)
{
    unsigned char c = p[0];
    if (c == '\n') {
        *consumed = 1;
        return 1;
    }
    if (c == '\r') {
        *consumed = (left > 1 && p[1] == '\n') ? 2 : 1;
        return 1;
    }
    if (c == '\v' || c == '\f') {
        *consumed = 1;
        return 1;
    }
    if (c == 0x1c || c == 0x1d || c == 0x1e) {
        *consumed = 1;
        return 1;
    }
    if (c == 0xC2 && left > 1 && p[1] == 0x85) { /* U+0085 */
        *consumed = 2;
        return 1;
    }
    if (c == 0xE2 && left > 2 && p[1] == 0x80 &&
        (p[2] == 0xA8 || p[2] == 0xA9)) { /* U+2028 / U+2029 */
        *consumed = 3;
        return 1;
    }
    return 0;
}

Line *split_lines(const char *s, size_t n, size_t *count)
{
    Line *lines = NULL;
    size_t used = 0, cap = 0, start = 0, i = 0;
    const unsigned char *p = (const unsigned char *)s;

    while (i < n) {
        size_t consumed = 0;
        if (!line_break_len(p + i, n - i, &consumed)) {
            i++;
            continue;
        }
        if (used == cap) {
            cap = cap ? cap * 2 : 16;
            lines = xrealloc(lines, cap * sizeof(*lines));
        }
        lines[used].off = start;
        lines[used].len = i - start;
        used++;
        i += consumed;
        start = i;
    }
    if (start < n) {
        if (used == cap) {
            cap = cap ? cap * 2 : 16;
            lines = xrealloc(lines, cap * sizeof(*lines));
        }
        lines[used].off = start;
        lines[used].len = n - start;
        used++;
    }
    *count = used;
    return lines;
}

/* --------------------------------------------------------------- strings */

int str_starts_with(const char *s, const char *prefix)
{
    size_t n = strlen(prefix);
    return strncmp(s, prefix, n) == 0;
}

int str_ends_with(const char *s, const char *suffix)
{
    size_t ls = strlen(s), lp = strlen(suffix);
    return ls >= lp && memcmp(s + ls - lp, suffix, lp) == 0;
}

int str_ieq(const char *a, const char *b)
{
    return _stricmp(a, b) == 0;
}

char *str_trim_dup(const char *s)
{
    while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n' || *s == '\v' || *s == '\f')
        s++;
    size_t n = strlen(s);
    while (n > 0) {
        char c = s[n - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\v' && c != '\f')
            break;
        n--;
    }
    return xstrndup(s, n);
}

size_t str_count(const char *hay, size_t hay_len, const char *needle)
{
    size_t nlen = strlen(needle);
    if (nlen == 0)
        return 0;
    size_t hits = 0, i = 0;
    while (i + nlen <= hay_len) {
        if (memcmp(hay + i, needle, nlen) == 0) {
            hits++;
            i += nlen;
        } else {
            i++;
        }
    }
    return hits;
}

char *str_replace(const char *hay, size_t hay_len, const char *needle,
                  const char *repl, int all, size_t *out_len)
{
    size_t nlen = strlen(needle), rlen = strlen(repl);
    StrBuf out;
    sb_init(&out);
    if (nlen == 0) {
        if (out_len)
            *out_len = hay_len;
        return xstrndup(hay, hay_len);
    }
    size_t i = 0;
    int done = 0;
    while (i < hay_len) {
        if (!done && i + nlen <= hay_len && memcmp(hay + i, needle, nlen) == 0) {
            if (rlen)
                sb_puts(&out, repl);
            i += nlen;
            if (!all)
                done = 1;
            continue;
        }
        sb_putc(&out, hay[i]);
        i++;
    }
    if (out_len)
        *out_len = out.len;
    return sb_take(&out);
}

void str_tolower(char *s)
{
    for (; *s; s++) {
        if (*s >= 'A' && *s <= 'Z')
            *s = (char)(*s - 'A' + 'a');
    }
}

/* ------------------------------------------------------------- Win32 glue */

#ifdef _WIN32

wchar_t *u8_to_wide_n(const char *s, size_t n)
{
    if (!s)
        s = "";
    int need = MultiByteToWideChar(CP_UTF8, 0, s, (int)n, NULL, 0);
    wchar_t *w = xmalloc(((size_t)need + 1) * sizeof(wchar_t));
    if (need > 0)
        MultiByteToWideChar(CP_UTF8, 0, s, (int)n, w, need);
    w[need] = L'\0';
    return w;
}

wchar_t *u8_to_wide(const char *s)
{
    return u8_to_wide_n(s, s ? strlen(s) : 0);
}

char *wide_to_u8_n(const wchar_t *w, size_t n)
{
    if (!w)
        w = L"";
    int need = WideCharToMultiByte(CP_UTF8, 0, w, (int)n, NULL, 0, NULL, NULL);
    char *s = xmalloc((size_t)need + 1);
    if (need > 0)
        WideCharToMultiByte(CP_UTF8, 0, w, (int)n, s, need, NULL, NULL);
    s[need] = '\0';
    return s;
}

char *wide_to_u8(const wchar_t *w)
{
    return wide_to_u8_n(w, w ? wcslen(w) : 0);
}

char *app_dir(void)
{
    wchar_t *buf = NULL;
    DWORD cap = MAX_PATH;
    for (;;) {
        buf = xrealloc(buf, (size_t)cap * sizeof(wchar_t));
        DWORD n = GetModuleFileNameW(NULL, buf, cap);
        if (n == 0) {
            free(buf);
            return xstrdup(".");
        }
        if (n < cap - 1)
            break;
        cap *= 2;
    }
    wchar_t *slash = wcsrchr(buf, L'\\');
    if (slash)
        *slash = L'\0';
    char *out = wide_to_u8(buf);
    free(buf);
    return out;
}

char *win32_error_text(DWORD code)
{
    wchar_t *msg = NULL;
    DWORD n = FormatMessageW(
        FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
            FORMAT_MESSAGE_IGNORE_INSERTS,
        NULL, code, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT),
        (LPWSTR)&msg, 0, NULL);
    StrBuf out;
    sb_init(&out);
    if (n && msg) {
        while (n > 0 && (msg[n - 1] == L'\r' || msg[n - 1] == L'\n' ||
                         msg[n - 1] == L' ' || msg[n - 1] == L'.'))
            n--;
        char *u = wide_to_u8_n(msg, n);
        sb_puts(&out, u);
        free(u);
        sb_printf(&out, " (code %lu)", (unsigned long)code);
    } else {
        sb_printf(&out, "Windows error %lu", (unsigned long)code);
    }
    if (msg)
        LocalFree(msg);
    return sb_take(&out);
}

double now_seconds(void)
{
    return (double)GetTickCount64() / 1000.0;
}

/* ------------------------------------------------------------------ files */

int path_exists(const char *path)
{
    wchar_t *w = u8_to_wide(path);
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES;
}

int path_is_dir(const char *path)
{
    wchar_t *w = u8_to_wide(path);
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY);
}

static char *last_error_text(void)
{
    return win32_error_text(GetLastError());
}

static int read_file_wide(const wchar_t *path, char **out, size_t *len, char **err)
{
    HANDLE h = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                           NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        *err = last_error_text();
        return -1;
    }
    StrBuf b;
    sb_init(&b);
    char chunk[65536];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(h, chunk, sizeof(chunk), &got, NULL)) {
            *err = last_error_text();
            CloseHandle(h);
            sb_free(&b);
            return -1;
        }
        if (got == 0)
            break;
        sb_add(&b, chunk, got);
    }
    CloseHandle(h);
    *len = b.len;
    *out = sb_take(&b);
    return 0;
}

int read_file_all(const char *path, char **out, size_t *len, char **err)
{
    wchar_t *w = u8_to_wide(path);
    int rc = read_file_wide(w, out, len, err);
    free(w);
    return rc;
}

int write_file_all(const char *path, const char *data, size_t len, char **err)
{
    if (path_is_dir(path)) {
        *err = xstrdup("is a directory");
        return -1;
    }
    wchar_t *w = u8_to_wide(path);
    HANDLE h = CreateFileW(w, GENERIC_WRITE, FILE_SHARE_READ, NULL,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (h == INVALID_HANDLE_VALUE) {
        *err = last_error_text();
        free(w);
        return -1;
    }
    size_t off = 0;
    while (off < len) {
        DWORD chunk = (DWORD)((len - off) > 0x40000000 ? 0x40000000 : (len - off));
        DWORD wrote = 0;
        if (!WriteFile(h, data + off, chunk, &wrote, NULL) || wrote == 0) {
            *err = last_error_text();
            CloseHandle(h);
            free(w);
            return -1;
        }
        off += wrote;
    }
    CloseHandle(h);
    free(w);
    return 0;
}

int mkdirs_for_file(const char *path, char **err)
{
    wchar_t *w = u8_to_wide(path);
    size_t n = wcslen(w);
    /* skip a drive prefix ("C:") or the UNC "\\server\share" part */
    size_t start = 0;
    if (n >= 2 && w[1] == (wchar_t)58) { /* ':' */
        start = 2;
    } else if (n >= 2 && w[0] == (wchar_t)92 && w[1] == (wchar_t)92) {
        int seps = 0;
        for (size_t i = 2; i < n && seps < 2; i++) {
            if (w[i] == (wchar_t)92 || w[i] == (wchar_t)47) {
                seps++;
                start = i;
            }
        }
    }
    for (size_t i = start + 1; i < n; i++) {
        if (w[i] != (wchar_t)92 && w[i] != (wchar_t)47)
            continue;
        wchar_t saved = w[i];
        w[i] = L'\0';
        if (w[0] && !CreateDirectoryW(w, NULL) && GetLastError() != ERROR_ALREADY_EXISTS &&
            GetFileAttributesW(w) == INVALID_FILE_ATTRIBUTES) {
            *err = last_error_text();
            free(w);
            return -1;
        }
        w[i] = saved;
    }
    free(w);
    return 0;
}

char *path_absolute(const char *path)
{
    wchar_t *w = u8_to_wide(path && *path ? path : ".");
    wchar_t *buf = NULL;
    DWORD cap = MAX_PATH;
    for (;;) {
        buf = xrealloc(buf, (size_t)cap * sizeof(wchar_t));
        DWORD n = GetFullPathNameW(w, cap, buf, NULL);
        if (n == 0) {
            free(buf);
            free(w);
            return xstrdup("");
        }
        if (n < cap) {
            buf[n] = L'\0';
            break;
        }
        cap = n + 1;
    }
    free(w);
    /* strip trailing separators (keep a bare drive root such as "C:\") */
    size_t len = wcslen(buf);
    while (len > 3 && (buf[len - 1] == L'\\' || buf[len - 1] == L'/'))
        buf[--len] = L'\0';
    char *out = wide_to_u8(buf);
    free(buf);
    return out;
}

#endif /* _WIN32 */
