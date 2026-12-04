/* agent.h - message history + the OpenAI-compatible tool-calling loop. */
#ifndef SA_AGENT_H
#define SA_AGENT_H

#include "config.h"
#include "json.h"
#include "tools.h"

#define SA_MAX_STEPS 40

typedef enum {
    AGENT_EV_ASSISTANT = 1, /* a = assistant text           */
    AGENT_EV_TOOL,          /* a = tool name, b = arguments */
    AGENT_EV_RESULT         /* a = tool name, b = output    */
} AgentEventKind;

typedef struct {
    int kind;
    const char *a;
    const char *b;
} AgentEvent;

typedef void (*AgentEventFn)(void *ud, const AgentEvent *ev);

typedef struct Agent Agent;

Agent *agent_new(const Config *cfg, const char *root, const char *lang,
                 AgentEventFn on_event, void *ud, char **err);
void agent_free(Agent *a);
void agent_reset(Agent *a);
void agent_set_config(Agent *a, const Config *cfg);
void agent_set_stop(Agent *a, int (*stop_fn)(void *), void *ud);
const char *agent_lang(const Agent *a);

/* Runs one user turn until the model stops calling tools.
 * Returns 0 and sets *final_text (malloc'ed, may be ""), or -1 with *err. */
int agent_run_turn(Agent *a, const char *user_text, char **final_text, char **err);

#endif
