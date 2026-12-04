#include "tools.h"

#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

/* ----------------------------------------------------------------- helpers */

static const char *base_name(const char *path)
{
    const char *slash = strrchr(path, '\\');
    const char *fwd = strrchr(path, '/');
    if (fwd && (!slash || fwd > slash))
        slash = fwd;
    return slash ? slash + 1 : path;
}

/* printf into a fresh buffer, prefixed with "error: " when wanted. */
static char *fmt_alloc(const char *prefix, const char *fmt, va_list ap)
{
    va_list ap2;
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap2);
    va_end(ap2);
    StrBuf b;
    sb_init(&b);
    if (prefix)
        sb_puts(&b, prefix);
    if (n > 0) {
        char *tmp = xmalloc((size_t)n + 1);
        vsnprintf(tmp, (size_t)n + 1, fmt, ap);
        sb_add(&b, tmp, (size_t)n);
        free(tmp);
    }
    return sb_take(&b);
}

static char *ok(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *s = fmt_alloc(NULL, fmt, ap);
    va_end(ap);
    return s;
}

static char *errorf(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    char *s = fmt_alloc("error: ", fmt, ap);
    va_end(ap);
    return s;
}

static char *clip_text(const char *text, size_t len, size_t limit)
{
    if (len <= limit)
        return xstrndup(text, len);
    size_t cut = limit;
    while (cut > 0 && ((unsigned char)text[cut] & 0xC0) == 0x80)
        cut--; /* never split a UTF-8 sequence */
    StrBuf b;
    sb_init(&b);
    sb_add(&b, text, cut);
    sb_printf(&b, "\n[... truncated %zu chars]", len - cut);
    return sb_take(&b);
}

static int arg_is_unknown(const char *name, const char *const *allowed)
{
    for (size_t i = 0; allowed[i]; i++)
        if (strcmp(name, allowed[i]) == 0)
            return 0;
    return 1;
}

static char *check_args(Json *args, const char *const *allowed)
{
    if (!args || args->type != JSON_OBJECT)
        return xstrdup("error: bad arguments: arguments must be a JSON object");
    for (Json *c = args->child; c; c = c->next) {
        if (!c->key || arg_is_unknown(c->key, allowed))
            return errorf("bad arguments: unexpected keyword argument '%s'",
                          c->key ? c->key : "");
    }
    return NULL;
}

/* NULL on success; error text (without "error: " prefix) on failure. */
static char *get_string(Json *args, const char *name, int required, const char **out)
{
    Json *v = json_get(args, name);
    if (!v) {
        if (required)
            return errorf("bad arguments: missing required argument '%s'", name);
        *out = NULL;
        return NULL;
    }
    if (v->type != JSON_STRING)
        return errorf("bad arguments: '%s' must be a string", name);
    *out = v->str ? v->str : "";
    return NULL;
}

static char *get_int(Json *args, const char *name, long long fallback, long long *out)
{
    Json *v = json_get(args, name);
    if (!v) {
        *out = fallback;
        return NULL;
    }
    long long n = 0;
    if (json_is_int(v, &n)) {
        *out = n;
        return NULL;
    }
    if (v->type == JSON_NUMBER) {
        *out = (long long)v->num;
        return NULL;
    }
    return errorf("bad arguments: '%s' must be an integer", name);
}

static int path_is_absolute_u8(const char *p)
{
    if (p[0] == '\\' || p[0] == '/')
        return 1;
    if (isalpha((unsigned char)p[0]) && p[1] == ':')
        return 1;
    return 0;
}

static wchar_t *join_wide(const wchar_t *a, const wchar_t *b)
{
    size_t n = wcslen(a) + 1 + wcslen(b) + 1;
    wchar_t *out = xmalloc(n * sizeof(wchar_t));
    _snwprintf(out, n, L"%ls\\%ls", a, b);
    out[n - 1] = L'\0';
    return out;
}

/* Sandboxed resolution: returns a malloc'ed absolute UTF-8 path, or NULL and
 * *err = message when the path leaves the workspace / cannot be resolved. */
static char *resolve_abs(Tools *t, const char *path, char **err)
{
    *err = NULL;
    wchar_t *joined = NULL;
    if (path_is_absolute_u8(path)) {
        joined = u8_to_wide(path);
    } else {
        wchar_t *wroot = u8_to_wide(t->root);
        wchar_t *wpath = u8_to_wide(path);
        joined = join_wide(wroot, wpath);
        free(wpath);
        free(wroot);
    }

    wchar_t *full = NULL;
    DWORD cap = MAX_PATH;
    for (;;) {
        full = xrealloc(full, (size_t)cap * sizeof(wchar_t));
        DWORD got = GetFullPathNameW(joined, cap, full, NULL);
        if (got == 0) {
            free(joined);
            free(full);
            *err = xstrdup("cannot resolve path");
            return NULL;
        }
        if (got < cap) {
            full[got] = L'\0';
            break;
        }
        cap = got + 1;
    }
    free(joined);

    size_t len = wcslen(full);
    while (len > 3 && (full[len - 1] == L'\\' || full[len - 1] == L'/'))
        full[--len] = L'\0';

    wchar_t *root = u8_to_wide(t->root);
    size_t rlen = wcslen(root);
    int inside = 0;
    if (_wcsicmp(full, root) == 0) {
        inside = 1;
    } else if (_wcsnicmp(full, root, rlen) == 0) {
        if (rlen > 0 && (root[rlen - 1] == (wchar_t)92 ||
                         root[rlen - 1] == (wchar_t)47)) {
            inside = 1; /* workspace is a drive/share root */
        } else if (full[rlen] == (wchar_t)92 || full[rlen] == (wchar_t)47) {
            inside = 1;
        }
    }
    free(root);
    if (!inside) {
        free(full);
        *err = errorf("path escapes workspace: %s", path);
        return NULL;
    }
    char *abs = wide_to_u8(full);
    free(full);
    return abs;
}

/* Returns 1 when `abs` is a regular (non-directory) existing file. */
static int is_file(const char *abs)
{
    wchar_t *w = u8_to_wide(abs);
    DWORD attr = GetFileAttributesW(w);
    free(w);
    return attr != INVALID_FILE_ATTRIBUTES && !(attr & FILE_ATTRIBUTE_DIRECTORY);
}

/* ------------------------------------------------------------------- read */

static char *tool_read(Tools *t, Json *args)
{
    static const char *const allowed[] = {"path", "offset", "limit", NULL};
    char *e = check_args(args, allowed);
    if (e)
        return e;

    const char *path = NULL;
    if ((e = get_string(args, "path", 1, &path)))
        return e;
    long long offset = 1, limit = 400;
    if ((e = get_int(args, "offset", 1, &offset)))
        return e;
    if ((e = get_int(args, "limit", 400, &limit)))
        return e;
    if (offset < 1)
        offset = 1;
    if (limit < 1)
        limit = 1;

    char *err = NULL;
    char *abs = resolve_abs(t, path, &err);
    if (!abs)
        return ok("%s", err);

    if (!is_file(abs)) {
        free(abs);
        return ok("error: no such file: %s", path);
    }

    char *data = NULL;
    size_t len = 0;
    if (read_file_all(abs, &data, &len, &err)) {
        free(abs);
        char *msg = ok("error: %s", err);
        free(err);
        return msg;
    }
    free(abs);

    size_t bad = 0;
    if (!utf8_valid(data, len, &bad)) {
        char *msg = errorf("%s is not valid UTF-8 (invalid byte at offset %zu)",
                           base_name(path), bad);
        free(data);
        return msg;
    }

    size_t count = 0;
    Line *lines = split_lines(data, len, &count);
    size_t begin = (unsigned long long)(offset - 1) > count ? count
                                                           : (size_t)(offset - 1);
    size_t end = (unsigned long long)limit > count - begin ? count
                                                           : begin + (size_t)limit;

    StrBuf out;
    sb_init(&out);
    if (begin >= end) {
        sb_printf(&out, "(empty range; file has %zu lines)", count);
    } else {
        sb_printf(&out, "%s (lines %zu-%zu of %zu)\n", path, begin + 1, end, count);
        for (size_t i = begin; i < end; i++) {
            sb_printf(&out, "%6zu  ", i + 1);
            sb_add(&out, data + lines[i].off, lines[i].len);
            if (i + 1 < end)
                sb_putc(&out, '\n');
        }
    }
    free(lines);
    free(data);
    char *result = clip_text(sb_cstr(&out), out.len, SA_MAX_TOOL_OUTPUT);
    sb_free(&out);
    return result;
}

/* ------------------------------------------------------------------ write */

static char *tool_write(Tools *t, Json *args)
{
    static const char *const allowed[] = {"path", "content", NULL};
    char *e = check_args(args, allowed);
    if (e)
        return e;

    const char *path = NULL, *content = NULL;
    if ((e = get_string(args, "path", 1, &path)))
        return e;
    if ((e = get_string(args, "content", 1, &content)))
        return e;

    char *err = NULL;
    char *abs = resolve_abs(t, path, &err);
    if (!abs)
        return ok("%s", err);

    if (mkdirs_for_file(abs, &err)) {
        free(abs);
        char *msg = ok("error: %s", err);
        free(err);
        return msg;
    }
    if (write_file_all(abs, content, strlen(content), &err)) {
        free(abs);
        char *msg = ok("error: %s", err);
        free(err);
        return msg;
    }
    free(abs);
    return ok("ok: wrote %zu chars to %s", utf8_len(content), path);
}

/* ------------------------------------------------------------------- edit */

static char *tool_edit(Tools *t, Json *args)
{
    static const char *const allowed[] = {"path", "old_text", "new_text",
                                          "replace_all", NULL};
    char *e = check_args(args, allowed);
    if (e)
        return e;

    const char *path = NULL, *old_text = NULL, *new_text = NULL;
    if ((e = get_string(args, "path", 1, &path)))
        return e;
    if ((e = get_string(args, "old_text", 1, &old_text)))
        return e;
    if ((e = get_string(args, "new_text", 1, &new_text)))
        return e;
    Json *ra = json_get(args, "replace_all");
    int replace_all = ra ? json_bool(ra, 0) : 0;

    char *err = NULL;
    char *abs = resolve_abs(t, path, &err);
    if (!abs)
        return ok("%s", err);

    if (!is_file(abs)) {
        free(abs);
        return ok("error: no such file: %s", path);
    }
    if (old_text[0] == '\0') {
        free(abs);
        return xstrdup("error: old_text must not be empty");
    }

    char *data = NULL;
    size_t len = 0;
    if (read_file_all(abs, &data, &len, &err)) {
        free(abs);
        char *msg = ok("error: %s", err);
        free(err);
        return msg;
    }

    size_t bad = 0;
    if (!utf8_valid(data, len, &bad)) {
        char *msg = errorf("%s is not valid UTF-8 (invalid byte at offset %zu)",
                           base_name(path), bad);
        free(data);
        free(abs);
        return msg;
    }

    size_t hits = str_count(data, len, old_text);
    if (hits == 0) {
        free(data);
        free(abs);
        return xstrdup(
            "error: old_text not found in file (must match exactly, including "
            "whitespace)");
    }
    if (hits > 1 && !replace_all) {
        char *msg = errorf(
            "old_text appears %zu times; add context or pass replace_all=true", hits);
        free(data);
        free(abs);
        return msg;
    }

    size_t out_len = 0;
    char *updated = str_replace(data, len, old_text, new_text, replace_all, &out_len);
    free(data);
    if (write_file_all(abs, updated, out_len, &err)) {
        free(updated);
        free(abs);
        char *msg = ok("error: %s", err);
        free(err);
        return msg;
    }
    free(updated);
    free(abs);
    return ok("ok: replaced %zu occurrence(s) in %s", replace_all ? hits : 1, path);
}

/* ------------------------------------------------------------------- exec */

/* Child stdout/stderr is in the console/ANSI code page (cp936 on a Chinese
 * Windows, cp1252 in the West), not necessarily UTF-8.  Prefer UTF-8 when the
 * bytes are valid, otherwise translate via GetACP().  Newlines are normalized
 * to "\n".
 */
static void normalize_newlines(StrBuf *b)
{
    size_t o = 0;
    for (size_t i = 0; i < b->len; i++) {
        char c = b->data[i];
        if (c == '\r') {
            if (i + 1 < b->len && b->data[i + 1] == '\n')
                i++;
            b->data[o++] = '\n';
        } else {
            b->data[o++] = c;
        }
    }
    b->len = o;
    if (b->data)
        b->data[o] = '\0';
}

static char *decode_child_output(const char *data, size_t len)
{
    StrBuf out;
    sb_init(&out);
    if (utf8_valid(data, len, NULL)) {
        sb_add(&out, data, len);
    } else {
        UINT cp = GetACP();
        int need = MultiByteToWideChar(cp, 0, data, (int)len, NULL, 0);
        if (need > 0) {
            wchar_t *w = xmalloc(((size_t)need + 1) * sizeof(wchar_t));
            MultiByteToWideChar(cp, 0, data, (int)len, w, need);
            w[need] = L'\0';
            char *u8 = wide_to_u8_n(w, (size_t)need);
            sb_puts(&out, u8);
            free(u8);
            free(w);
        } else {
            size_t fixed_len = 0;
            char *fixed = utf8_sanitize(data, len, &fixed_len);
            sb_add(&out, fixed, fixed_len);
            free(fixed);
        }
    }
    normalize_newlines(&out);
    return sb_take(&out);
}

typedef struct {
    HANDLE pipe;
    StrBuf out;
} Reader;

static DWORD WINAPI reader_thread(LPVOID param)
{
    Reader *r = (Reader *)param;
    char buf[8192];
    for (;;) {
        DWORD got = 0;
        if (!ReadFile(r->pipe, buf, sizeof(buf), &got, NULL) || got == 0)
            break;
        if (r->out.len < 512u * 1024u) /* output is clipped to 20k anyway */
            sb_add(&r->out, buf, got);
    }
    return 0;
}

static char *rstrip_dup(const char *s, size_t len)
{
    while (len > 0) {
        char c = s[len - 1];
        if (c != ' ' && c != '\t' && c != '\r' && c != '\n' && c != '\v' && c != '\f')
            break;
        len--;
    }
    return xstrndup(s, len);
}

static char *tool_exec(Tools *t, Json *args)
{
    static const char *const allowed[] = {"command", "timeout", NULL};
    char *e = check_args(args, allowed);
    if (e)
        return e;

    const char *command = NULL;
    if ((e = get_string(args, "command", 1, &command)))
        return e;
    long long timeout = 120;
    if ((e = get_int(args, "timeout", 120, &timeout)))
        return e;
    if (timeout < 1)
        timeout = 1;

    StrBuf cmdline;
    sb_init(&cmdline);
    sb_puts(&cmdline, "cmd.exe /c ");
    sb_puts(&cmdline, command);
    wchar_t *wcmd = u8_to_wide(sb_cstr(&cmdline));
    sb_free(&cmdline);
    wchar_t *cwd = u8_to_wide(t->root);

    HANDLE out_r = NULL, out_w = NULL, err_r = NULL, err_w = NULL, nul = NULL;
    SECURITY_ATTRIBUTES sa;
    sa.nLength = sizeof(sa);
    sa.lpSecurityDescriptor = NULL;
    sa.bInheritHandle = TRUE;

    char *result = NULL;
    PROCESS_INFORMATION pi;
    ZeroMemory(&pi, sizeof(pi));
    Reader *rout = NULL, *rerr = NULL;
    HANDLE th_out = NULL, th_err = NULL;

    if (!CreatePipe(&out_r, &out_w, &sa, 0) ||
        !CreatePipe(&err_r, &err_w, &sa, 0)) {
        char *detail = win32_error_text(GetLastError());
        result = ok("error: cannot create pipe: %s", detail);
        free(detail);
        goto done;
    }
    SetHandleInformation(out_r, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_r, HANDLE_FLAG_INHERIT, 0);

    nul = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, &sa,
                      OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);

    STARTUPINFOW si;
    ZeroMemory(&si, sizeof(si));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = nul;
    si.hStdOutput = out_w;
    si.hStdError = err_w;

    if (!CreateProcessW(NULL, wcmd, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, cwd,
                        &si, &pi)) {
        char *detail = win32_error_text(GetLastError());
        result = ok("error: cannot start command: %s", detail);
        free(detail);
        goto done;
    }
    CloseHandle(out_w);
    out_w = NULL;
    CloseHandle(err_w);
    err_w = NULL;

    rout = xcalloc(1, sizeof(*rout));
    rout->pipe = out_r;
    sb_init(&rout->out);
    rerr = xcalloc(1, sizeof(*rerr));
    rerr->pipe = err_r;
    sb_init(&rerr->out);
    th_out = CreateThread(NULL, 0, reader_thread, rout, 0, NULL);
    th_err = CreateThread(NULL, 0, reader_thread, rerr, 0, NULL);

    unsigned long long ms = (unsigned long long)timeout * 1000ull;
    if (ms > 0x7FFFFFFFull)
        ms = 0x7FFFFFFFull;
    DWORD wait = WaitForSingleObject(pi.hProcess, (DWORD)ms);
    int timed_out = wait == WAIT_TIMEOUT;
    if (timed_out) {
        TerminateProcess(pi.hProcess, 1);
        WaitForSingleObject(pi.hProcess, 5000);
    }
    DWORD exit_code = 0;
    GetExitCodeProcess(pi.hProcess, &exit_code);
    if (th_out)
        WaitForSingleObject(th_out, 5000);
    if (th_err)
        WaitForSingleObject(th_err, 5000);

    if (timed_out) {
        result = ok("error: command timed out after %llds", timeout);
        goto done;
    }

    {
        char *out_u8 = decode_child_output(rout->out.data ? rout->out.data : "",
                                           rout->out.len);
        char *err_u8 = decode_child_output(rerr->out.data ? rerr->out.data : "",
                                           rerr->out.len);
        char *out_rst = rstrip_dup(out_u8, strlen(out_u8));
        char *err_rst = rstrip_dup(err_u8, strlen(err_u8));
        StrBuf body;
        sb_init(&body);
        if (out_rst[0])
            sb_puts(&body, out_rst);
        if (err_rst[0]) {
            if (body.len)
                sb_putc(&body, '\n');
            sb_puts(&body, "[stderr]\n");
            sb_puts(&body, err_rst);
        }
        if (!body.len)
            sb_puts(&body, "(no output)");

        StrBuf full;
        sb_init(&full);
        sb_printf(&full, "exit=%lu\n", (unsigned long)exit_code);
        sb_add(&full, body.data, body.len);
        result = clip_text(sb_cstr(&full), full.len, SA_MAX_TOOL_OUTPUT);
        sb_free(&full);
        sb_free(&body);
        free(out_u8);
        free(err_u8);
        free(out_rst);
        free(err_rst);
    }

done:
    if (rout)
        sb_free(&rout->out);
    if (rerr)
        sb_free(&rerr->out);
    free(rout);
    free(rerr);
    if (th_out)
        CloseHandle(th_out);
    if (th_err)
        CloseHandle(th_err);
    if (out_r)
        CloseHandle(out_r);
    if (err_r)
        CloseHandle(err_r);
    if (out_w)
        CloseHandle(out_w);
    if (err_w)
        CloseHandle(err_w);
    if (nul)
        CloseHandle(nul);
    if (pi.hProcess)
        CloseHandle(pi.hProcess);
    if (pi.hThread)
        CloseHandle(pi.hThread);
    free(wcmd);
    free(cwd);
    return result;
}

/* --------------------------------------------------------------- dispatch */

int tools_init(Tools *t, const char *root, char **err)
{
    *err = NULL;
    t->root = path_absolute(root);
    if (!path_is_dir(t->root)) {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "workspace is not a directory: %s", t->root);
        *err = sb_take(&b);
        free(t->root);
        t->root = NULL;
        return -1;
    }
    return 0;
}

void tools_free(Tools *t)
{
    free(t->root);
    t->root = NULL;
}

char *tools_call(Tools *t, const char *name, Json *args)
{
    if (!name)
        return xstrdup("error: missing tool name");
    if (strcmp(name, "read") == 0)
        return tool_read(t, args);
    if (strcmp(name, "write") == 0)
        return tool_write(t, args);
    if (strcmp(name, "edit") == 0)
        return tool_edit(t, args);
    if (strcmp(name, "exec") == 0)
        return tool_exec(t, args);
    return ok("error: unknown tool '%s'", name);
}
