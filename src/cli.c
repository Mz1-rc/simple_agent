#include "cli.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <windows.h>

#include "agent.h"
#include "config.h"
#include "util.h"

static void print_help(void)
{
    puts("commands:");
    puts("  /help              show this help");
    puts("  /clear             forget the conversation (tools stay sandboxed)");
    puts("  /workspace <dir>   change workspace and reset the conversation");
    puts("  /lang zh|en        switch reply language (also saves .env)");
    puts("  /exit              quit");
    puts("");
}

/* Reads one UTF-8 line from stdin; returns NULL on EOF. */
static char *read_line(StrBuf *b)
{
    sb_reset(b);
    char chunk[4096];
    for (;;) {
        if (!fgets(chunk, sizeof(chunk), stdin))
            return b->len ? sb_take(b) : NULL;
        sb_puts(b, chunk);
        size_t n = b->len;
        if (n && b->data[n - 1] == '\n')
            break;
        if (feof(stdin))
            break;
    }
    while (b->len && (b->data[b->len - 1] == '\n' || b->data[b->len - 1] == '\r'))
        b->data[--b->len] = '\0';
    return sb_take(b);
}

static void console_event(void *ud, const AgentEvent *ev)
{
    (void)ud;
    switch (ev->kind) {
    case AGENT_EV_ASSISTANT:
        printf("\n%s\n", ev->a ? ev->a : "");
        break;
    case AGENT_EV_TOOL:
        printf("\n-> %s  %s\n", ev->a ? ev->a : "", ev->b ? ev->b : "");
        break;
    case AGENT_EV_RESULT: {
        const char *text = ev->b ? ev->b : "";
        char *shown = utf8_prefix(text, 2000);
        printf("%s\n", shown);
        if (utf8_len(text) > 2000)
            puts("[… truncated in console]");
        free(shown);
        break;
    }
    default:
        break;
    }
    fflush(stdout);
}

static int save_lang(const Config *cfg, const char *dotenv)
{
    char *err = NULL;
    Config copy = *cfg;
    if (config_save(&copy, dotenv, &err)) {
        printf("[warning] cannot write %s: %s\n", dotenv, err ? err : "?");
        free(err);
        return -1;
    }
    return 0;
}

int cli_main(int argc, char **argv)
{
    const char *workspace = ".";
    const char *env_override = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--workspace") == 0 && i + 1 < argc) {
            workspace = argv[++i];
        } else if (strncmp(argv[i], "--workspace=", 12) == 0) {
            workspace = argv[i] + 12;
        } else if (strcmp(argv[i], "--env") == 0 && i + 1 < argc) {
            env_override = argv[++i];
        } else if (strncmp(argv[i], "--env=", 6) == 0) {
            env_override = argv[i] + 6;
        } else if (strcmp(argv[i], "--help") == 0 || strcmp(argv[i], "-h") == 0) {
            puts("usage: simple-agent-cli [--workspace DIR] [--env FILE]");
            puts("       simple-agent-cli --selftest");
            return 0;
        }
    }

    char *dir = app_dir();
    StrBuf dotenv;
    sb_init(&dotenv);
    if (env_override)
        sb_puts(&dotenv, env_override);
    else
        sb_printf(&dotenv, "%s\\.env", dir);

    char *abs_workspace = path_absolute(workspace);

    Config cfg;
    config_load(&cfg, sb_cstr(&dotenv));
    char *lang = xstrdup(cfg.lang);

    printf("simple agent (C) · workspace: %s\n", abs_workspace);
    printf("model: %s  ·  api: %s\n", cfg.model, cfg.base_url);
    if (cfg.api_key[0] == '\0')
        printf("no API key — write %s or set OPENAI_API_KEY\n", sb_cstr(&dotenv));
    puts("type /help for commands, /exit to quit");
    puts("");

    char *err = NULL;
    Agent *agent = agent_new(&cfg, abs_workspace, lang, console_event, NULL, &err);
    if (!agent) {
        printf("[error] %s\n", err);
        free(err);
        free(lang);
        free(abs_workspace);
        sb_free(&dotenv);
        free(dir);
        return 1;
    }

    StrBuf input;
    sb_init(&input);
    int exit_code = 0;

    for (;;) {
        fputs("> ", stdout);
        fflush(stdout);
        char *line = read_line(&input);
        if (!line)
            break;
        char *text = str_trim_dup(line);
        free(line);

        if (text[0] == '\0') {
            free(text);
            continue;
        }

        if (strcmp(text, "/exit") == 0 || strcmp(text, "/quit") == 0) {
            free(text);
            break;
        }
        if (strcmp(text, "/help") == 0) {
            print_help();
            free(text);
            continue;
        }
        if (strcmp(text, "/clear") == 0) {
            agent_reset(agent);
            puts("conversation cleared\n");
            free(text);
            continue;
        }
        if (str_starts_with(text, "/workspace ")) {
            char *dir_arg = str_trim_dup(text + strlen("/workspace"));
            char *abs = path_absolute(dir_arg);
            if (!path_is_dir(abs)) {
                printf("[error] not a directory: %s\n\n", dir_arg);
            } else {
                Agent *fresh = agent_new(&cfg, abs, lang, console_event, NULL, &err);
                if (!fresh) {
                    printf("[error] %s\n\n", err);
                    free(err);
                } else {
                    agent_free(agent);
                    agent = fresh;
                    free(abs_workspace);
                    abs_workspace = abs;
                    abs = NULL;
                    puts("workspace changed, conversation reset\n");
                }
            }
            free(abs);
            free(dir_arg);
            free(text);
            continue;
        }
        if (str_starts_with(text, "/lang ")) {
            char *arg = str_trim_dup(text + strlen("/lang"));
            str_tolower(arg);
            if (strcmp(arg, "zh") != 0 && strcmp(arg, "en") != 0) {
                printf("usage: /lang zh|en\n\n");
            } else {
                free(lang);
                lang = xstrdup(arg);
                snprintf(cfg.lang, sizeof(cfg.lang), "%s", arg);
                agent_free(agent);
                agent = agent_new(&cfg, abs_workspace, lang, console_event, NULL, &err);
                if (!agent) {
                    printf("[error] %s\n", err);
                    free(err);
                    exit_code = 1;
                    free(arg);
                    free(text);
                    break;
                }
                save_lang(&cfg, sb_cstr(&dotenv));
                puts("language switched, conversation reset\n");
            }
            free(arg);
            free(text);
            continue;
        }
        if (text[0] == '/') {
            printf("unknown command: %s (try /help)\n\n", text);
            free(text);
            continue;
        }

        agent_set_config(agent, &cfg);
        char *final_text = NULL;
        if (agent_run_turn(agent, text, &final_text, &err) != 0) {
            printf("\n[error] %s\n\n", err ? err : "unknown error");
            free(err);
            err = NULL;
        } else {
            puts("");
        }
        free(final_text);
        free(text);
    }

    sb_free(&input);
    agent_free(agent);
    free(lang);
    free(abs_workspace);
    sb_free(&dotenv);
    free(dir);
    return exit_code;
}
