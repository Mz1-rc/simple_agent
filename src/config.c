#include "config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "util.h"

void config_defaults(Config *c)
{
    memset(c, 0, sizeof(*c));
    snprintf(c->base_url, sizeof(c->base_url), "%s", "https://api.openai.com/v1");
    snprintf(c->model, sizeof(c->model), "%s", "gpt-4o-mini");
    snprintf(c->lang, sizeof(c->lang), "%s", "zh");
}

static void copy_trunc(char *dst, size_t cap, const char *src)
{
    if (!src)
        src = "";
    size_t n = strlen(src);
    if (n >= cap)
        n = cap - 1;
    memcpy(dst, src, n);
    dst[n] = '\0';
}

static char *env_get(const char *name)
{
    wchar_t *wname = u8_to_wide(name);
    DWORD cap = 256;
    wchar_t *buf = NULL;
    for (;;) {
        buf = xrealloc(buf, (size_t)cap * sizeof(wchar_t));
        DWORD got = GetEnvironmentVariableW(wname, buf, cap);
        if (got == 0) {
            free(buf);
            free(wname);
            return NULL;
        }
        if (got < cap) {
            buf[got] = L'\0';
            break;
        }
        cap = got + 1;
    }
    free(wname);
    char *out = wide_to_u8(buf);
    free(buf);
    return out;
}

static int env_has(const char *name)
{
    char *v = env_get(name);
    free(v);
    return v != NULL;
}

static void env_set(const char *name, const char *value)
{
    wchar_t *wname = u8_to_wide(name);
    wchar_t *wvalue = u8_to_wide(value ? value : "");
    SetEnvironmentVariableW(wname, wvalue);
    free(wname);
    free(wvalue);
}

static char *unquote_trim(const char *s)
{
    char *t = str_trim_dup(s);
    size_t n = strlen(t);
    if (n >= 2 && ((t[0] == '"' && t[n - 1] == '"') || (t[0] == '\'' && t[n - 1] == '\''))) {
        memmove(t, t + 1, n - 2);
        t[n - 2] = '\0';
    }
    return t;
}

static void load_dotenv(const char *path)
{
    if (!path || !path_exists(path) || path_is_dir(path))
        return;
    char *data = NULL;
    size_t len = 0;
    char *err = NULL;
    if (read_file_all(path, &data, &len, &err)) {
        free(err);
        return;
    }
    size_t count = 0;
    Line *lines = split_lines(data, len, &count);
    for (size_t i = 0; i < count; i++) {
        char *raw = xstrndup(data + lines[i].off, lines[i].len);
        char *line = str_trim_dup(raw);
        free(raw);
        if (line[0] == '\0' || line[0] == '#') {
            free(line);
            continue;
        }
        char *eq = strchr(line, '=');
        if (!eq) {
            free(line);
            continue;
        }
        *eq = '\0';
        char *key = str_trim_dup(line);
        char *value = unquote_trim(eq + 1);
        if (!env_has(key))
            env_set(key, value);
        free(key);
        free(value);
        free(line);
    }
    free(lines);
    free(data);
}

void config_load(Config *c, const char *dotenv)
{
    config_defaults(c);
    load_dotenv(dotenv);

    char *v = env_get("OPENAI_API_KEY");
    if (v) {
        copy_trunc(c->api_key, sizeof(c->api_key), v);
        free(v);
    }
    v = env_get("OPENAI_BASE_URL");
    if (v) {
        char *t = str_trim_dup(v);
        if (t[0])
            copy_trunc(c->base_url, sizeof(c->base_url), t);
        free(t);
        free(v);
    }
    v = env_get("AGENT_MODEL");
    if (v) {
        char *t = str_trim_dup(v);
        if (t[0])
            copy_trunc(c->model, sizeof(c->model), t);
        free(t);
        free(v);
    }
    v = env_get("UI_LANG");
    if (v) {
        char *t = str_trim_dup(v);
        str_tolower(t);
        if (strcmp(t, "en") == 0)
            copy_trunc(c->lang, sizeof(c->lang), "en");
        else
            copy_trunc(c->lang, sizeof(c->lang), "zh");
        free(t);
        free(v);
    }
}

int config_save(const Config *c, const char *dotenv, char **err)
{
    StrBuf b;
    sb_init(&b);
    sb_printf(&b, "OPENAI_API_KEY=%s\n", c->api_key);
    sb_printf(&b, "OPENAI_BASE_URL=%s\n", c->base_url);
    sb_printf(&b, "AGENT_MODEL=%s\n", c->model);
    sb_printf(&b, "UI_LANG=%s\n", c->lang);
    int rc = write_file_all(dotenv, b.data, b.len, err);
    sb_free(&b);
    if (rc == 0) {
        env_set("OPENAI_API_KEY", c->api_key);
        env_set("OPENAI_BASE_URL", c->base_url);
        env_set("AGENT_MODEL", c->model);
        env_set("UI_LANG", c->lang);
    }
    return rc;
}
