#ifndef VIGIL_NET_H
#define VIGIL_NET_H

#include "util.h"

#define NET_ERR_NONE 0
#define NET_ERR_ARGS -1
#define NET_ERR_CONNECT -2
#define NET_ERR_TLS -3
#define NET_ERR_IO -4
#define NET_ERR_PROTO -5
#define NET_ERR_TOO_BIG -6
#define NET_ERR_TIMEOUT -7

/* Parse "http(s)://host[:port][/prefix]" into connection globals. Returns 0 on success. */
int net_set_host(const char *url);
const char *net_host_url(void);
void net_set_insecure(int insecure);

/*
 * Perform an HTTP(S) request using the configured host.
 *  method: "GET" | "POST" | "PATCH" | "PUT" | "DELETE"
 *  path:   starts with '/', may include a query string
 *  body:   JSON body or NULL
 *  token:  bearer token or NULL
 *  resp:   receives response body (sb_reset'd first)
 *  status: HTTP status code out (may be NULL)
 * Returns NET_ERR_* (0 on success; transport-level success even for 4xx/5xx).
 */
int net_request(const char *method, const char *path, const char *body, const char *token, sb_t *resp, int *status);

#endif