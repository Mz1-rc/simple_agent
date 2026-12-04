/* tools.h - the four sandboxed tools: read / write / edit / exec. */
#ifndef SA_TOOLS_H
#define SA_TOOLS_H

#include "json.h"

#define SA_MAX_TOOL_OUTPUT 20000

typedef struct {
    char *root; /* absolute UTF-8 path without trailing separator */
} Tools;

int tools_init(Tools *t, const char *root, char **err);
void tools_free(Tools *t);

/* Dispatches one tool call. Always returns a malloc'ed string; failures are
 * reported inside it, the way the model sees them ("error: ..."). */
char *tools_call(Tools *t, const char *name, Json *args);

#endif
