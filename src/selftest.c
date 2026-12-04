#include "selftest.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "json.h"
#include "tools.h"
#include "util.h"

static int g_checks;
static int g_fails;

static void check(int ok, const char *fmt, ...)
{
    g_checks++;
    if (ok)
        return;
    g_fails++;
    va_list ap;
    va_start(ap, fmt);
    fputs("FAIL: ", stdout);
    vprintf(fmt, ap);
    fputc('\n', stdout);
    va_end(ap);
}

static void check_contains(const char *what, const char *hay, const char *needle)
{
    int ok = hay && strstr(hay, needle) != NULL;
    check(ok, "%s: expected to contain %s\n      got: %.300s", what, needle,
          hay ? hay : "(null)");
}

static Json *parse_or_null(const char *text)
{
    char *err = NULL;
    Json *v = json_parse(text, strlen(text), &err);
    free(err);
    return v;
}

/* --------------------------------------------------------------- json ---- */

static void test_json(void)
{
    Json *v = parse_or_null("{\"a\":[1,2,\"x\\n\\u4e2d\"],\"b\":true,\"c\":null}");
    check(v != NULL, "json: valid object parses");
    if (v) {
        Json *a = json_get(v, "a");
        check(json_len(a) == 3, "json: array length");
        check(strcmp(json_str(json_at(a, 0)), "") == 0, "json: number is not a string");
        check(strcmp(json_str(json_at(a, 2)), "x\n\xE4\xB8\xAD") == 0,
              "json: escapes and \\u decoding");
        check(json_bool(json_get(v, "b"), 0) == 1, "json: true");
        check(json_get(v, "c") && json_get(v, "c")->type == JSON_NULL, "json: null");

        StrBuf dump;
        sb_init(&dump);
        json_dump(v, &dump);
        Json *again = parse_or_null(sb_cstr(&dump));
        check(again != NULL, "json: dump reparses (%s)", sb_cstr(&dump));
        if (again) {
            StrBuf dump2;
            sb_init(&dump2);
            json_dump(again, &dump2);
            check(strcmp(sb_cstr(&dump), sb_cstr(&dump2)) == 0, "json: dump stable");
            sb_free(&dump2);
            json_free(again);
        }
        sb_free(&dump);
        json_free(v);
    }

    char *err = NULL;
    Json *bad = json_parse("{", 1, &err);
    check(bad == NULL && err != NULL, "json: invalid input rejected");
    free(err);

    bad = json_parse("{\"a\":1,}", 8, &err);
    check(bad == NULL, "json: trailing comma rejected");
    free(err);

    v = parse_or_null("3");
    long long n = 0;
    check(json_is_int(v, &n) && n == 3, "json: integer detection");
    json_free(v);

    v = parse_or_null("1.5");
    check(v && v->num == 1.5, "json: float");
    json_free(v);

    v = parse_or_null("\"\\ud83d\\ude00\"");
    check(v && strcmp(json_str(v), "\xF0\x9F\x98\x80") == 0,
          "json: surrogate pair -> UTF-8");
    json_free(v);

    StrBuf q;
    sb_init(&q);
    json_quote(&q, "a\"b\\c\nd", 7);
    check(strcmp(q.data, "\"a\\\"b\\\\c\\nd\"") == 0, "json: quote escapes (%s)",
          q.data);
    sb_free(&q);
}

/* --------------------------------------------------------------- text ---- */

static void test_text(void)
{
    const char *text = "a\r\nb\nc";
    size_t count = 0;
    Line *lines = split_lines(text, strlen(text), &count);
    check(count == 3, "lines: 3 lines, got %zu", count);
    if (count == 3) {
        check(strncmp(text + lines[0].off, "a", lines[0].len) == 0 &&
                  lines[0].len == 1,
              "lines: first");
        check(strncmp(text + lines[1].off, "b", lines[1].len) == 0,
              "lines: second");
        check(strncmp(text + lines[2].off, "c", lines[2].len) == 0,
              "lines: third");
    }
    free(lines);

    lines = split_lines("", 0, &count);
    check(count == 0, "lines: empty file has 0 lines");
    free(lines);

    check(utf8_len("\xE4\xB8\xADz") == 2, "utf8: code point count");
    check(utf8_valid("\xE4\xB8\xAD", 3, NULL) == 1, "utf8: valid");
    check(utf8_valid("\xFF", 1, NULL) == 0, "utf8: invalid byte");
    char *p = utf8_prefix("\xE4\xB8\xADz", 1);
    check(strcmp(p, "\xE4\xB8\xAD") == 0, "utf8: prefix");
    free(p);

    check(str_count("abcabc", 6, "bc") == 2, "str: count");
    size_t out_len = 0;
    char *rep = str_replace("abcabc", 6, "bc", "X", 1, &out_len);
    check(strcmp(rep, "aXaX") == 0 && out_len == 4, "str: replace all");
    free(rep);

    char *t = str_trim_dup("  hi \r\n");
    check(strcmp(t, "hi") == 0, "str: trim");
    free(t);
}

/* -------------------------------------------------------------- tools ---- */

static int file_contains(const char *path, const char *needle)
{
    char *data = NULL;
    size_t len = 0;
    char *err = NULL;
    if (read_file_all(path, &data, &len, &err)) {
        free(err);
        return 0;
    }
    size_t nlen = strlen(needle);
    int ok = 0;
    for (size_t i = 0; nlen > 0 && i + nlen <= len; i++) {
        if (memcmp(data + i, needle, nlen) == 0) {
            ok = 1;
            break;
        }
    }
    free(data);
    return ok;
}

static char *call(Tools *t, const char *tool, const char *json)
{
    Json *args = parse_or_null(json);
    char *result = tools_call(t, tool, args);
    json_free(args);
    return result;
}

static void test_tools(const char *root)
{
    Tools t;
    char *err = NULL;
    if (tools_init(&t, root, &err) != 0) {
        check(0, "tools: init failed: %s", err);
        free(err);
        return;
    }

    StrBuf path;
    sb_init(&path);
    sb_printf(&path, "%s\\sub\\hello.txt", root);
    const char *hello_path = sb_cstr(&path);

    char *r = call(&t, "write",
                   "{\"path\":\"sub/hello.txt\",\"content\":\"hello\\nworld\\n\"}");
    check_contains("tools.write", r, "ok: wrote 12 chars");
    check(path_exists(hello_path), "tools.write: file created (with parents)");
    free(r);

    r = call(&t, "read", "{\"path\":\"sub/hello.txt\"}");
    check_contains("tools.read", r, "lines 1-2 of 2");
    check_contains("tools.read", r, "     1  hello");
    free(r);

    r = call(&t, "read", "{\"path\":\"sub/hello.txt\",\"offset\":2,\"limit\":1}");
    check_contains("tools.read offset", r, "lines 2-2 of 2");
    check_contains("tools.read offset", r, "world");
    free(r);

    r = call(&t, "read", "{\"path\":\"sub/hello.txt\",\"offset\":9}");
    check_contains("tools.read empty range", r, "empty range; file has 2 lines");
    free(r);

    r = call(&t, "read", "{\"path\":\"missing.txt\"}");
    check_contains("tools.read missing", r, "error: no such file: missing.txt");
    free(r);

    r = call(&t, "edit",
             "{\"path\":\"sub/hello.txt\",\"old_text\":\"world\",\"new_text\":"
             "\"there\"}");
    check_contains("tools.edit", r, "ok: replaced 1 occurrence(s)");
    check(file_contains(hello_path, "hello\nthere\n"), "tools.edit: bytes rewritten");
    free(r);

    r = call(&t, "edit", "{\"path\":\"sub/hello.txt\",\"old_text\":\"nope\","
                         "\"new_text\":\"x\"}");
    check_contains("tools.edit missing old_text", r, "error: old_text not found");
    free(r);

    r = call(&t, "edit",
             "{\"path\":\"sub/hello.txt\",\"old_text\":\"\",\"new_text\":\"x\"}");
    check_contains("tools.edit empty old_text", r, "old_text must not be empty");
    free(r);

    char *multi_path = NULL;
    {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "%s\\multi.txt", root);
        multi_path = sb_take(&b);
    }
    r = call(&t, "write", "{\"path\":\"multi.txt\",\"content\":\"x x\"}");
    free(r);
    r = call(&t, "edit",
             "{\"path\":\"multi.txt\",\"old_text\":\"x\",\"new_text\":\"y\"}");
    check_contains("tools.edit ambiguous", r, "appears 2 times");
    free(r);
    r = call(&t, "edit", "{\"path\":\"multi.txt\",\"old_text\":\"x\",\"new_text\":"
                         "\"y\",\"replace_all\":true}");
    check_contains("tools.edit replace_all", r, "ok: replaced 2 occurrence(s)");
    check(file_contains(multi_path, "y y"), "tools.edit: replace_all bytes");
    free(r);

    r = call(&t, "write", "{\"path\":\"cn.txt\",\"content\":\"你好\"}");
    check_contains("tools.write utf8 char count", r, "ok: wrote 2 chars");
    free(r);
    {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "%s\\cn.txt", root);
        check(file_contains(sb_cstr(&b), "你好"), "tools.write: utf8 bytes");
        sb_free(&b);
    }

    r = call(&t, "write", "{\"path\":\"../escape.txt\",\"content\":\"x\"}");
    check_contains("tools: sandbox relative", r, "error: path escapes workspace");
    free(r);

    r = call(&t, "read", "{\"path\":\"C:\\\\Windows\\\\win.ini\"}");
    check_contains("tools: sandbox absolute", r, "error: path escapes workspace");
    free(r);

    r = call(&t, "read", "{}");
    check_contains("tools: missing arg", r, "missing required argument 'path'");
    free(r);

    r = call(&t, "read", "{\"pth\":\"x\"}");
    check_contains("tools: unknown keyword", r, "unexpected keyword argument 'pth'");
    free(r);

    r = call(&t, "read", "[]");
    check_contains("tools: args must be object", r, "arguments must be a JSON object");
    free(r);

    r = call(&t, "nope", "{}");
    check_contains("tools: unknown tool", r, "error: unknown tool 'nope'");
    free(r);

    r = call(&t, "exec", "{\"command\":\"echo hi\"}");
    check_contains("tools.exec", r, "exit=0");
    check_contains("tools.exec", r, "hi");
    free(r);

    r = call(&t, "exec", "{\"command\":\"exit /b 3\"}");
    check_contains("tools.exec exit code", r, "exit=3");
    free(r);

    if (GetACP() == 936) {
        r = call(&t, "exec", "{\"command\":\"echo 中文\"}");
        check_contains("tools.exec native codepage", r, "中文");
        free(r);
    }

    r = call(&t, "exec", "{\"command\":\"echo oops 1>&2\"}");
    check_contains("tools.exec stderr", r, "[stderr]");
    check_contains("tools.exec stderr", r, "oops");
    free(r);

    r = call(&t, "exec",
             "{\"command\":\"ping -n 10 127.0.0.1 >nul\",\"timeout\":1}");
    check_contains("tools.exec timeout", r, "timed out after 1s");
    free(r);

    /* a non-UTF-8 file must be refused by read and edit */
    {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "%s\\bad.bin", root);
        char byte = (char)0xFF;
        char *werr = NULL;
        if (write_file_all(sb_cstr(&b), &byte, 1, &werr) == 0) {
            r = call(&t, "read", "{\"path\":\"bad.bin\"}");
            check_contains("tools.read non-utf8", r, "is not valid UTF-8");
            free(r);
        }
        free(werr);
        sb_free(&b);
    }

    /* clean up */
    char *files[] = {(char *)hello_path, multi_path};
    for (size_t i = 0; i < 2; i++)
        DeleteFileW(u8_to_wide(files[i]));
    {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "%s\\cn.txt", root);
        DeleteFileW(u8_to_wide(sb_cstr(&b)));
        sb_reset(&b);
        sb_printf(&b, "%s\\bad.bin", root);
        DeleteFileW(u8_to_wide(sb_cstr(&b)));
        sb_reset(&b);
        sb_printf(&b, "%s\\sub", root);
        RemoveDirectoryW(u8_to_wide(sb_cstr(&b)));
        sb_free(&b);
    }
    free(multi_path);
    sb_free(&path);
    tools_free(&t);
}

/* ----------------------------------------------------------------- run ---- */

int selftest_run(void)
{
    wchar_t tmp[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, tmp);
    if (n == 0 || n >= MAX_PATH) {
        puts("cannot locate temp directory");
        return 1;
    }
    wchar_t *root_w = xmalloc((wcslen(tmp) + 64) * sizeof(wchar_t));
    _snwprintf(root_w, wcslen(tmp) + 64, L"%lsagent_selftest_%lu", tmp,
               (unsigned long)GetCurrentProcessId());
    CreateDirectoryW(root_w, NULL);
    char *root = wide_to_u8(root_w);

    test_json();
    test_text();
    test_tools(root);

    RemoveDirectoryW(root_w);
    free(root_w);
    free(root);

    printf("\n%d checks, %d failure(s)\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
