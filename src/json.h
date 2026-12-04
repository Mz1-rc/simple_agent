/* json.h - tiny DOM JSON parser/serializer (RFC 8259 subset, no comments). */
#ifndef SA_JSON_H
#define SA_JSON_H

#include <stddef.h>

#include "util.h"

typedef enum {
    JSON_NULL,
    JSON_BOOL,
    JSON_NUMBER,
    JSON_STRING,
    JSON_ARRAY,
    JSON_OBJECT
} JsonType;

typedef struct Json Json;

struct Json {
    JsonType type;
    double num;
    int boolean;
    char *str; /* string value, or object member name */
    size_t len;
    char *key; /* object member name */
    size_t keylen;
    Json *child; /* first array element / object member */
    Json *next;  /* next sibling */
};

/* Returns NULL and sets *err (malloc'ed) on failure. */
Json *json_parse(const char *text, size_t len, char **err);
void json_free(Json *v);

Json *json_get(Json *obj, const char *key);
size_t json_len(Json *arr);
Json *json_at(Json *arr, size_t index);
const char *json_str(Json *v); /* "" for non-strings */
double json_num(Json *v, double fallback);
int json_bool(Json *v, int fallback);
int json_is_int(Json *v, long long *out);

void json_dump(const Json *v, StrBuf *out);
void json_quote(StrBuf *out, const char *s, size_t len);

#endif
