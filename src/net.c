#include "net.h"

#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

#include <mbedtls/ssl.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/entropy.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/x509_crt.h>
#include <mbedtls/error.h>

static char g_scheme[8] = "http";
static char g_host[128] = "";
static int g_port = 8787;
static char g_prefix[96] = "";
static char g_url[256] = "";
static int g_insecure = 0;

int net_set_host(const char *url) {
    if (!url) return -1;
    while (*url == ' ') url++;
    const char *p = url;
    if (!strncmp(p, "https://", 8)) { strcpy(g_scheme, "https"); p += 8; }
    else if (!strncmp(p, "http://", 7)) { strcpy(g_scheme, "http"); p += 7; }
    else { strcpy(g_scheme, "http"); }
    const char *slash = strchr(p, '/');
    size_t hostlen = slash ? (size_t)(slash - p) : strlen(p);
    if (hostlen == 0 || hostlen >= sizeof g_host) return -1;
    memcpy(g_host, p, hostlen);
    g_host[hostlen] = 0;
    g_port = strcmp(g_scheme, "https") ? 80 : 443;
    char *colon = strchr(g_host, ':');
    if (colon) {
        *colon = 0;
        g_port = atoi(colon + 1);
        if (g_port <= 0 || g_port > 65535) g_port = 8787;
    }
    g_prefix[0] = 0;
    if (slash) {
        size_t pl = strlen(slash);
        if (pl > 1) {
            /* strip trailing '/' */
            while (pl > 1 && slash[pl - 1] == '/') pl--;
            if (pl >= sizeof g_prefix) pl = sizeof g_prefix - 1;
            memcpy(g_prefix, slash, pl);
            g_prefix[pl] = 0;
        }
    }
    str_copy(g_url, sizeof g_url, url);
    return 0;
}

const char *net_host_url(void) { return g_url; }
void net_set_insecure(int insecure) { g_insecure = insecure; }

typedef struct {
    int fd;
    int tls;
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_entropy_context entropy;
    mbedtls_ctr_drbg_context ctr_drbg;
    mbedtls_x509_crt cacert;
    int tls_inited;
    int tls_ready;
} conn_t;

static int wait_fd(int fd, int for_write, int timeout_ms) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(fd, &fds);
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;
    int r = select(fd + 1, for_write ? NULL : &fds, for_write ? &fds : NULL, NULL, &tv);
    if (r <= 0) return -1;
    return 0;
}

static int tcp_connect(const char *host, int port, int timeout_ms) {
    char portstr[16];
    snprintf(portstr, sizeof portstr, "%d", port);
    struct addrinfo hints;
    memset(&hints, 0, sizeof hints);
    hints.ai_family = AF_UNSPEC;
    hints.ai_socktype = SOCK_STREAM;
    struct addrinfo *res = NULL;
    if (getaddrinfo(host, portstr, &hints, &res) != 0 || !res) return -1;
    int fd = -1;
    for (struct addrinfo *ai = res; ai; ai = ai->ai_next) {
        fd = socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol);
        if (fd < 0) continue;
        int flags = fcntl(fd, F_GETFL, 0);
        fcntl(fd, F_SETFL, flags | O_NONBLOCK);
        int r = connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (r < 0 && errno == EINPROGRESS) {
            if (wait_fd(fd, 1, timeout_ms) == 0) {
                int err = 0;
                socklen_t el = sizeof err;
                getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &el);
                r = err ? -1 : 0;
            } else r = -1;
        }
        if (r == 0) {
            fcntl(fd, F_SETFL, flags);
            int one = 1;
            setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &one, sizeof one);
            break;
        }
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);
    return fd;
}

static int conn_open(conn_t *c) {
    memset(c, 0, sizeof *c);
    c->fd = -1;
    c->tls = !strcmp(g_scheme, "https");
    c->fd = tcp_connect(g_host, g_port, 6000);
    if (c->fd < 0) return NET_ERR_CONNECT;
    if (!c->tls) return NET_ERR_NONE;

    mbedtls_ssl_init(&c->ssl);
    mbedtls_ssl_config_init(&c->conf);
    mbedtls_entropy_init(&c->entropy);
    mbedtls_ctr_drbg_init(&c->ctr_drbg);
    mbedtls_x509_crt_init(&c->cacert);
    c->tls_inited = 1;
    const char *pers = "vigil";
    if (mbedtls_ctr_drbg_seed(&c->ctr_drbg, mbedtls_entropy_func, &c->entropy, (const unsigned char *)pers, strlen(pers)) != 0)
        return NET_ERR_TLS;
    if (mbedtls_ssl_config_defaults(&c->conf, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT) != 0)
        return NET_ERR_TLS;
    mbedtls_ssl_conf_rng(&c->conf, mbedtls_ctr_drbg_random, &c->ctr_drbg);
    if (g_insecure) {
        mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
    } else {
        const char *ca_paths[] = {
            "/etc/ssl/certs/ca-certificates.crt",
            "/etc/ssl/cert.pem",
            "/usr/share/ca-certificates/cacert.pem",
            NULL
        };
        int loaded = 0;
        for (int i = 0; ca_paths[i]; i++) {
            if (mbedtls_x509_crt_parse_file(&c->cacert, ca_paths[i]) == 0) { loaded = 1; break; }
        }
        if (!loaded) {
            /* fall back to /etc/ssl/certs directory if available */
            if (mbedtls_x509_crt_parse_path(&c->cacert, "/etc/ssl/certs") != 0) loaded = 0;
            else loaded = 1;
        }
        if (loaded) {
            mbedtls_ssl_conf_ca_chain(&c->conf, &c->cacert, NULL);
            mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_REQUIRED);
        } else {
            mbedtls_ssl_conf_authmode(&c->conf, MBEDTLS_SSL_VERIFY_NONE);
        }
    }
    mbedtls_ssl_conf_read_timeout(&c->conf, 10000);
    if (mbedtls_ssl_setup(&c->ssl, &c->conf) != 0) return NET_ERR_TLS;
    if (mbedtls_ssl_set_hostname(&c->ssl, g_host) != 0) return NET_ERR_TLS;
    mbedtls_ssl_set_bio(&c->ssl, &c->fd, mbedtls_net_send, mbedtls_net_recv_timeout, NULL);
    int r;
    while ((r = mbedtls_ssl_handshake(&c->ssl)) != 0) {
        if (r != MBEDTLS_ERR_SSL_WANT_READ && r != MBEDTLS_ERR_SSL_WANT_WRITE) return NET_ERR_TLS;
    }
    c->tls_ready = 1;
    return NET_ERR_NONE;
}

static void conn_close(conn_t *c) {
    if (c->tls_inited) {
        if (c->tls_ready) mbedtls_ssl_close_notify(&c->ssl);
        mbedtls_ssl_free(&c->ssl);
        mbedtls_ssl_config_free(&c->conf);
        mbedtls_ctr_drbg_free(&c->ctr_drbg);
        mbedtls_entropy_free(&c->entropy);
        mbedtls_x509_crt_free(&c->cacert);
    }
    if (c->fd >= 0) close(c->fd);
    c->fd = -1;
}

static int conn_write(conn_t *c, const char *buf, size_t len) {
    size_t off = 0;
    while (off < len) {
        int n;
        if (c->tls) n = mbedtls_ssl_write(&c->ssl, (const unsigned char *)buf + off, len - off);
        else n = (int)write(c->fd, buf + off, len - off);
        if (n <= 0) {
            if (c->tls && (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE)) continue;
            if (!c->tls && errno == EINTR) continue;
            return NET_ERR_IO;
        }
        off += (size_t)n;
    }
    return NET_ERR_NONE;
}

static int conn_read_some(conn_t *c, char *buf, size_t max, int timeout_ms) {
    if (!c->tls) {
        if (timeout_ms > 0 && wait_fd(c->fd, 0, timeout_ms) != 0) return NET_ERR_TIMEOUT;
    }
    int n;
    if (c->tls) {
        n = mbedtls_ssl_read(&c->ssl, (unsigned char *)buf, max);
        if (n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE) return NET_ERR_TIMEOUT;
        if (n == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) return 0;
        if (n < 0) return NET_ERR_IO;
        return n;
    }
    n = (int)read(c->fd, buf, max);
    if (n < 0) return errno == EINTR ? NET_ERR_TIMEOUT : NET_ERR_IO;
    return n;
}

typedef struct {
    conn_t *c;
    char buf[2048];
    size_t pos, len;
    int eof;
} rd_t;

/* returns 1 if line read (without CRLF), 0 on EOF, <0 on error */
static int rd_line(rd_t *r, char *out, size_t outsz, int timeout_ms) {
    size_t o = 0;
    for (;;) {
        if (r->pos >= r->len) {
            int n = conn_read_some(r->c, r->buf, sizeof r->buf, timeout_ms);
            if (n == 0) { r->eof = 1; out[o] = 0; return o ? 1 : 0; }
            if (n < 0) return n;
            r->pos = 0;
            r->len = (size_t)n;
        }
        char ch = r->buf[r->pos++];
        if (ch == '\n') {
            if (o && out[o - 1] == '\r') o--;
            out[o] = 0;
            return 1;
        }
        if (o + 1 < outsz) out[o++] = ch;
    }
}

static int rd_exact(rd_t *r, char *out, size_t n, int timeout_ms) {
    size_t o = 0;
    while (o < n) {
        if (r->pos >= r->len) {
            int k = conn_read_some(r->c, r->buf, sizeof r->buf, timeout_ms);
            if (k <= 0) return k == 0 ? -1 : k;
            r->pos = 0;
            r->len = (size_t)k;
        }
        size_t take = r->len - r->pos;
        if (take > n - o) take = n - o;
        if (out) memcpy(out + o, r->buf + r->pos, take);
        r->pos += take;
        o += take;
    }
    return 0;
}

/* read a CRLF-terminated line from stream (body chunks) */
static int rd_line_s(rd_t *r, char *out, size_t outsz, int timeout_ms) {
    return rd_line(r, out, outsz, timeout_ms);
}

int net_request(const char *method, const char *path, const char *body, const char *token, sb_t *resp, int *status) {
    if (!g_host[0] || !path) return NET_ERR_ARGS;
    if (status) *status = 0;
    if (resp) { if (!resp->s) sb_init(resp); else sb_reset(resp); }

    conn_t c;
    int rc = conn_open(&c);
    if (rc != NET_ERR_NONE) { conn_close(&c); return rc; }

    size_t bodylen = body ? strlen(body) : 0;
    sb_t req;
    sb_init(&req);
    sb_addf(&req, "%s %s%s HTTP/1.1\r\n", method, g_prefix, path);
    if (g_port == (strcmp(g_scheme, "https") ? 80 : 443)) sb_addf(&req, "Host: %s\r\n", g_host);
    else sb_addf(&req, "Host: %s:%d\r\n", g_host, g_port);
    sb_adds(&req, "Connection: close\r\nAccept: application/json\r\nUser-Agent: vigil/1.0\r\n");
    if (token && *token) sb_addf(&req, "Authorization: Bearer %s\r\n", token);
    if (body) {
        sb_adds(&req, "Content-Type: application/json\r\n");
        sb_addf(&req, "Content-Length: %zu\r\n", bodylen);
    }
    sb_adds(&req, "\r\n");
    if (body) sb_addn(&req, body, bodylen);

    rc = conn_write(&c, sb_str(&req), req.len);
    sb_free(&req);
    if (rc != NET_ERR_NONE) { conn_close(&c); return rc; }

    rd_t rd;
    memset(&rd, 0, sizeof rd);
    rd.c = &c;

    char line[1024];
    int hr = rd_line(&rd, line, sizeof line, 10000);
    if (hr <= 0) { conn_close(&c); return hr == 0 ? NET_ERR_IO : hr; }
    int code = 0;
    if (sscanf(line, "HTTP/%*s %d", &code) != 1) { conn_close(&c); return NET_ERR_PROTO; }
    if (status) *status = code;

    long content_length = -1;
    int chunked = 0;
    for (;;) {
        hr = rd_line(&rd, line, sizeof line, 10000);
        if (hr <= 0) break;
        if (!line[0]) break;
        char *colon = strchr(line, ':');
        if (!colon) continue;
        *colon = 0;
        char *val = colon + 1;
        while (*val == ' ' || *val == '\t') val++;
        if (!strcasecmp(line, "Content-Length")) content_length = atol(val);
        else if (!strcasecmp(line, "Transfer-Encoding") && str_contains_ci(val, "chunked")) chunked = 1;
    }

    const size_t MAX_BODY = 1024 * 1024;
    if (chunked) {
        for (;;) {
            hr = rd_line_s(&rd, line, sizeof line, 10000);
            if (hr <= 0) break;
            long sz = strtol(line, NULL, 16);
            if (sz <= 0) break;
            if (resp && resp->len + (size_t)sz > MAX_BODY) { rc = NET_ERR_TOO_BIG; break; }
            char tmp[1024];
            long left = sz;
            while (left > 0) {
                size_t take = left > (long)sizeof tmp ? sizeof tmp : (size_t)left;
                int rr = rd_exact(&rd, tmp, take, 10000);
                if (rr < 0) { rc = NET_ERR_IO; break; }
                if (resp) sb_addn(resp, tmp, take);
                left -= (long)take;
            }
            if (rc != NET_ERR_NONE) break;
            rd_line_s(&rd, line, sizeof line, 10000); /* trailing CRLF */
        }
    } else {
        long left = content_length;
        char tmp[2048];
        if (left < 0) {
            /* read until close */
            for (;;) {
                int rr = rd_exact(&rd, NULL, 0, 10000); (void)rr;
                if (rd.pos >= rd.len) {
                    int n = conn_read_some(&c, tmp, sizeof tmp, 10000);
                    if (n == 0) break;
                    if (n < 0) { rc = (n == NET_ERR_TIMEOUT) ? NET_ERR_NONE : n; break; }
                    if (resp && resp->len + (size_t)n > MAX_BODY) { rc = NET_ERR_TOO_BIG; break; }
                    if (resp) sb_addn(resp, tmp, (size_t)n);
                } else {
                    size_t take = rd.len - rd.pos;
                    if (resp && resp->len + take > MAX_BODY) { rc = NET_ERR_TOO_BIG; break; }
                    if (resp) sb_addn(resp, rd.buf + rd.pos, take);
                    rd.pos = rd.len;
                }
            }
        } else {
            while (left > 0) {
                int rr = rd_exact(&rd, tmp, (size_t)(left > (long)sizeof tmp ? (long)sizeof tmp : left), 10000);
                if (rr < 0) { rc = NET_ERR_IO; break; }
                long take = left > (long)sizeof tmp ? (long)sizeof tmp : left;
                if (resp) sb_addn(resp, tmp, (size_t)take);
                left -= take;
            }
        }
    }
    conn_close(&c);
    return rc;
}