#include "agent.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "http.h"
#include "util.h"

/* --------------------------------------------------------------- prompts */

static const char *SYSTEM_PROMPT_EN =
    "You are a minimal coding agent working inside a single workspace folder.\n"
    "\n"
    "You have exactly four tools:\n"
    "- read:  read a text file (returns numbered lines)\n"
    "- write: create or overwrite a file\n"
    "- edit:  replace an exact snippet inside a file\n"
    "- exec:  run a shell command inside the workspace\n"
    "\n"
    "Rules:\n"
    "- Read a file before you change it. Never guess its content.\n"
    "- Prefer edit over write on existing files.\n"
    "- Paths are relative to the workspace root; do not use absolute paths.\n"
    "- Work in small steps and verify with exec when useful.\n"
    "- Keep replies short. When finished, summarize what changed.\n"
    "- Always reply in English.";

static const char *SYSTEM_PROMPT_ZH =
    "你是一个极简的编程 agent，只在一个工作目录内工作。\n"
    "\n"
    "你只有四个工具：\n"
    "- read：读取文本文件（返回带行号的内容）\n"
    "- write：新建或覆盖文件\n"
    "- edit：在文件中精确替换一段文本\n"
    "- exec：在工作目录内执行 shell 命令\n"
    "\n"
    "要求：\n"
    "- 改动文件前先 read，不要凭空猜测内容。\n"
    "- 已存在的文件优先用 edit，而不是 write。\n"
    "- 路径相对工作目录，不要使用绝对路径。\n"
    "- 小步推进，需要时用 exec 验证结果。\n"
    "- 回答简洁，完成后总结改了哪些文件。\n"
    "- 始终用中文回答。";

static const char *TOOLS_JSON =
    "[{\"type\":\"function\",\"function\":{\"name\":\"read\",\"description\":"
    "\"Read a text file and return its lines with line numbers.\",\"parameters\":"
    "{\"type\":\"object\",\"properties\":{\"path\":{\"type\":\"string\","
    "\"description\":\"File path inside the workspace.\"},\"offset\":{\"type\":"
    "\"integer\",\"description\":\"First line to return (1-based). Default 1.\"},"
    "\"limit\":{\"type\":\"integer\",\"description\":\"Maximum number of lines. "
    "Default 400.\"}},\"required\":[\"path\"]}}},{\"type\":\"function\","
    "\"function\":{\"name\":\"write\",\"description\":\"Create or overwrite a "
    "file with the given content.\",\"parameters\":{\"type\":\"object\","
    "\"properties\":{\"path\":{\"type\":\"string\",\"description\":\"File path "
    "inside the workspace.\"},\"content\":{\"type\":\"string\",\"description\":"
    "\"Full file content.\"}},\"required\":[\"path\",\"content\"]}}},"
    "{\"type\":\"function\",\"function\":{\"name\":\"edit\",\"description\":"
    "\"Replace an exact snippet in an existing file. old_text must match the "
    "file byte-for-byte and be unique, otherwise the edit is rejected.\","
    "\"parameters\":{\"type\":\"object\",\"properties\":{\"path\":{\"type\":"
    "\"string\",\"description\":\"File path inside the workspace.\"},\"old_text\":"
    "{\"type\":\"string\",\"description\":\"Exact text to find.\"},\"new_text\":"
    "{\"type\":\"string\",\"description\":\"Replacement text (empty string "
    "deletes).\"},\"replace_all\":{\"type\":\"boolean\",\"description\":"
    "\"Replace every occurrence. Default false.\"}},\"required\":[\"path\","
    "\"old_text\",\"new_text\"]}}},{\"type\":\"function\",\"function\":{\"name\":"
    "\"exec\",\"description\":\"Run a shell command in the workspace and return "
    "exit code, stdout and stderr.\",\"parameters\":{\"type\":\"object\","
    "\"properties\":{\"command\":{\"type\":\"string\",\"description\":"
    "\"Shell command line.\"},\"timeout\":{\"type\":\"integer\",\"description\":"
    "\"Seconds before the command is killed. Default 120.\"}},\"required\":"
    "[\"command\"]}}}]";

/* --------------------------------------------------------------- messages */

typedef struct {
    char *role;
    char *content;
    char *tool_calls;   /* raw JSON array text, or NULL */
    char *tool_call_id; /* only for role == "tool" */
} Msg;

struct Agent {
    Config cfg;
    char *root;
    char lang[8];
    Tools tools;
    Msg *msgs;
    size_t nmsgs, cap;
    AgentEventFn on_event;
    void *event_ud;
    int (*stop_fn)(void *);
    void *stop_ud;
};

static void msg_free(Msg *m)
{
    free(m->role);
    free(m->content);
    free(m->tool_calls);
    free(m->tool_call_id);
    memset(m, 0, sizeof(*m));
}

static void agent_clear_messages(Agent *a)
{
    for (size_t i = 0; i < a->nmsgs; i++)
        msg_free(&a->msgs[i]);
    a->nmsgs = 0;
}

static const char *system_prompt(const char *lang)
{
    return (lang && strcmp(lang, "en") == 0) ? SYSTEM_PROMPT_EN : SYSTEM_PROMPT_ZH;
}

static Msg *msg_push(Agent *a)
{
    if (a->nmsgs == a->cap) {
        a->cap = a->cap ? a->cap * 2 : 8;
        a->msgs = xrealloc(a->msgs, a->cap * sizeof(*a->msgs));
    }
    Msg *m = &a->msgs[a->nmsgs++];
    memset(m, 0, sizeof(*m));
    return m;
}

static void msg_push_simple(Agent *a, const char *role, const char *content)
{
    Msg *m = msg_push(a);
    m->role = xstrdup(role);
    m->content = xstrdup(content ? content : "");
}

static void agent_seed(Agent *a)
{
    agent_clear_messages(a);
    msg_push_simple(a, "system", system_prompt(a->lang));
}

/* --------------------------------------------------------------- helpers */

static void dump_message(StrBuf *out, const Msg *m)
{
    sb_puts(out, "{\"role\":");
    json_quote(out, m->role, strlen(m->role));
    sb_puts(out, ",\"content\":");
    json_quote(out, m->content ? m->content : "", strlen(m->content ? m->content : ""));
    if (m->tool_calls) {
        sb_puts(out, ",\"tool_calls\":");
        sb_puts(out, m->tool_calls);
    }
    if (m->tool_call_id) {
        sb_puts(out, ",\"tool_call_id\":");
        json_quote(out, m->tool_call_id, strlen(m->tool_call_id));
    }
    sb_putc(out, '}');
}

static char *first_chars(const char *s, size_t chars)
{
    return utf8_prefix(s, chars);
}

/* Formats tool arguments as key=value pairs on one line, 60 chars each. */
static char *format_args(Json *args)
{
    if (!args)
        return xstrdup("{}");
    if (args->type != JSON_OBJECT) {
        StrBuf dump;
        sb_init(&dump);
        json_dump(args, &dump);
        char *short_text = first_chars(sb_cstr(&dump), 120);
        sb_free(&dump);
        return short_text;
    }
    StrBuf out;
    sb_init(&out);
    int first = 1;
    for (Json *c = args->child; c; c = c->next) {
        if (!first)
            sb_puts(&out, ", ");
        first = 0;
        sb_puts(&out, c->key ? c->key : "");
        sb_putc(&out, '=');

        StrBuf v;
        sb_init(&v);
        if (c->type == JSON_STRING) {
            sb_puts(&v, c->str ? c->str : "");
        } else if (c->type == JSON_BOOL) {
            sb_puts(&v, c->boolean ? "True" : "False");
        } else if (c->type == JSON_NULL) {
            sb_puts(&v, "None");
        } else {
            json_dump(c, &v);
        }
        /* newlines become " \n " so a multi-line snippet stays on one line */
        StrBuf one;
        sb_init(&one);
        const char *vs = sb_cstr(&v);
        for (const char *p = vs; *p; p++) {
            if (*p == '\n')
                sb_puts(&one, " \\n ");
            else
                sb_putc(&one, *p);
        }
        char *short_text = first_chars(sb_cstr(&one), 60);
        size_t shown = utf8_len(short_text);
        sb_puts(&out, short_text);
        if (shown >= 60 && utf8_len(vs) > 60)
            sb_puts(&out, "\xE2\x80\xA6"); /* … */
        free(short_text);
        sb_free(&one);
        sb_free(&v);
    }
    return sb_take(&out);
}

static void emit(Agent *a, int kind, const char *x, const char *y)
{
    if (!a->on_event)
        return;
    AgentEvent ev;
    ev.kind = kind;
    ev.a = x;
    ev.b = y;
    a->on_event(a->event_ud, &ev);
}

static int is_stopped(Agent *a)
{
    return a->stop_fn && a->stop_fn(a->stop_ud);
}

/* ---------------------------------------------------------------- network */

static char *endpoint(const Agent *a)
{
    char *base = xstrdup(a->cfg.base_url);
    size_t n = strlen(base);
    while (n > 0 && base[n - 1] == '/')
        base[--n] = '\0';
    StrBuf b;
    sb_init(&b);
    sb_printf(&b, "%s/chat/completions", base);
    free(base);
    return sb_take(&b);
}

/* One POST /chat/completions. Returns the "message" object inside *doc
 * (caller frees *doc) or -1 with *err. */
static int chat_call(Agent *a, Json **doc, char **err)
{
    *doc = NULL;
    *err = NULL;
    char *url = endpoint(a);

    StrBuf body;
    sb_init(&body);
    sb_puts(&body, "{\"model\":");
    json_quote(&body, a->cfg.model, strlen(a->cfg.model));
    sb_puts(&body, ",\"messages\":[");
    for (size_t i = 0; i < a->nmsgs; i++) {
        if (i)
            sb_putc(&body, ',');
        dump_message(&body, &a->msgs[i]);
    }
    sb_puts(&body, "],\"tools\":");
    sb_puts(&body, TOOLS_JSON);
    sb_puts(&body, ",\"tool_choice\":\"auto\"}");

    char *resp = NULL;
    size_t resp_len = 0;
    int status = 0;
    int rc = http_post_json(url, a->cfg.api_key, sb_cstr(&body), body.len, 300, &resp,
                            &resp_len, &status, err);
    sb_free(&body);
    if (rc != 0) {
        free(url);
        return -1;
    }

    if (status >= 400) {
        char *detail = first_chars(resp ? resp : "", 1000);
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "HTTP %d from %s\n%s", status, url, detail);
        *err = sb_take(&b);
        free(detail);
        free(resp);
        free(url);
        return -1;
    }

    char *perr = NULL;
    Json *root = json_parse(resp ? resp : "", resp_len, &perr);
    if (!root) {
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "invalid JSON from %s: %s", url, perr ? perr : "parse error");
        *err = sb_take(&b);
        free(perr);
        free(resp);
        free(url);
        return -1;
    }
    free(resp);

    Json *choices = json_get(root, "choices");
    Json *choice = json_at(choices, 0);
    Json *message = choice ? json_get(choice, "message") : NULL;
    if (!message || message->type != JSON_OBJECT) {
        StrBuf dump;
        sb_init(&dump);
        json_dump(root, &dump);
        char *short_text = first_chars(sb_cstr(&dump), 1000);
        StrBuf b;
        sb_init(&b);
        sb_printf(&b, "unexpected response: %s", short_text);
        *err = sb_take(&b);
        free(short_text);
        sb_free(&dump);
        json_free(root);
        free(url);
        return -1;
    }

    free(url);
    *doc = root;
    return 0;
}

/* ------------------------------------------------------------- turn logic */

int agent_run_turn(Agent *a, const char *user_text, char **final_text, char **err)
{
    *final_text = NULL;
    *err = NULL;

    msg_push_simple(a, "user", user_text);
    char *last_text = xstrdup("");
    int completed = 0;

    for (int step = 0; step < SA_MAX_STEPS; step++) {
        if (is_stopped(a)) {
            *err = xstrdup("stopped by user");
            goto fail;
        }

        Json *doc = NULL;
        if (chat_call(a, &doc, err))
            goto fail;

        Json *choices = json_get(doc, "choices");
        Json *choice = json_at(choices, 0);
        Json *message = choice ? json_get(choice, "message") : NULL;

        Json *content_v = json_get(message, "content");
        const char *content = json_str(content_v); /* "" for null/non-string */
        Json *calls = json_get(message, "tool_calls");
        size_t ncalls = json_len(calls);

        Msg *am = msg_push(a);
        am->role = xstrdup("assistant");
        am->content = xstrdup(content);
        if (ncalls > 0) {
            StrBuf raw;
            sb_init(&raw);
            json_dump(calls, &raw);
            am->tool_calls = sb_take(&raw);
        }

        char *trimmed = str_trim_dup(content);
        if (trimmed[0]) {
            free(last_text);
            last_text = xstrdup(content);
            emit(a, AGENT_EV_ASSISTANT, content, NULL);
        }
        free(trimmed);

        if (ncalls == 0) {
            json_free(doc);
            completed = 1;
            break;
        }

        for (size_t i = 0; i < ncalls; i++) {
            if (is_stopped(a)) {
                json_free(doc);
                *err = xstrdup("stopped by user");
                goto fail;
            }
            Json *call = json_at(calls, i);
            Json *fn = json_get(call, "function");
            const char *name = json_str(json_get(fn, "name"));
            Json *args_v = json_get(fn, "arguments");
            const char *raw_args = "";
            if (args_v && args_v->type == JSON_STRING)
                raw_args = args_v->str ? args_v->str : "";
            else if (args_v)
                raw_args = "";

            char *result = NULL;
            Json *args = NULL;
            char *perr = NULL;
            if (raw_args[0] == '\0') {
                args = json_parse("{}", 2, &perr);
            } else {
                args = json_parse(raw_args, strlen(raw_args), &perr);
            }

            if (!args || args->type != JSON_OBJECT) {
                StrBuf b;
                sb_init(&b);
                sb_printf(&b, "error: invalid JSON arguments: %s",
                          perr ? perr : "arguments must be a JSON object");
                result = sb_take(&b);
                char *shown = first_chars(raw_args, 120);
                emit(a, AGENT_EV_TOOL, name, shown);
                free(shown);
            } else {
                char *shown = format_args(args);
                emit(a, AGENT_EV_TOOL, name, shown);
                free(shown);
                result = tools_call(&a->tools, name, args);
            }
            emit(a, AGENT_EV_RESULT, name, result);

            Json *id_v = json_get(call, "id");
            Msg *tm = msg_push(a);
            tm->role = xstrdup("tool");
            tm->tool_call_id = xstrdup(json_str(id_v));
            tm->content = result;
            json_free(args);
            free(perr);
        }

        json_free(doc);
    }

    if (!completed) {
        if (!last_text[0]) {
            free(last_text);
            StrBuf b;
            sb_init(&b);
            sb_printf(&b, "(stopped after %d steps)", SA_MAX_STEPS);
            last_text = sb_take(&b);
        }
    }

    *final_text = last_text;
    return 0;

fail:
    free(last_text);
    return -1;
}

/* --------------------------------------------------------------- lifecycle */

Agent *agent_new(const Config *cfg, const char *root, const char *lang,
                 AgentEventFn on_event, void *ud, char **err)
{
    char *tools_err = NULL;
    Agent *a = xcalloc(1, sizeof(*a));
    a->cfg = *cfg;
    a->root = path_absolute(root);
    snprintf(a->lang, sizeof(a->lang), "%s",
             (lang && strcmp(lang, "en") == 0) ? "en" : "zh");
    a->on_event = on_event;
    a->event_ud = ud;
    if (tools_init(&a->tools, a->root, &tools_err)) {
        *err = tools_err;
        free(a->root);
        free(a);
        return NULL;
    }
    agent_seed(a);
    return a;
}

void agent_free(Agent *a)
{
    if (!a)
        return;
    agent_clear_messages(a);
    free(a->msgs);
    tools_free(&a->tools);
    free(a->root);
    free(a);
}

void agent_reset(Agent *a)
{
    agent_seed(a);
}

void agent_set_config(Agent *a, const Config *cfg)
{
    a->cfg = *cfg;
}

void agent_set_stop(Agent *a, int (*stop_fn)(void *), void *ud)
{
    a->stop_fn = stop_fn;
    a->stop_ud = ud;
}

const char *agent_lang(const Agent *a)
{
    return a->lang;
}
