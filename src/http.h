/* http.h - HTTPS POST via WinHTTP (no third-party TLS library needed). */
#ifndef SA_HTTP_H
#define SA_HTTP_H

#include <stddef.h>

/* POSTs `body` to `url` as application/json.
 *
 * Returns 0 when the exchange completed (even for HTTP 4xx/5xx: check *status),
 * -1 on transport problems with *err set.  *resp is malloc'ed and NUL-terminated.
 */
int http_post_json(const char *url, const char *api_key, const char *body,
                   size_t body_len, int timeout_sec, char **resp,
                   size_t *resp_len, int *status, char **err);

#endif
