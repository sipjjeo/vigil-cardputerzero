#include "net.h"

#include <string.h>

static char g_url[256] = "demo";

int net_set_host(const char *url) {
    str_copy(g_url, sizeof g_url, url ? url : "");
    return 0;
}
const char *net_host_url(void) { return g_url; }
void net_set_insecure(int insecure) { (void)insecure; }
int net_request(const char *method, const char *path, const char *body, const char *token, sb_t *resp, int *status) {
    (void)method; (void)path; (void)body; (void)token; (void)resp;
    if (status) *status = 0;
    return NET_ERR_CONNECT;
}