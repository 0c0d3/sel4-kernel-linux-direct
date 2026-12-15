/*
 * Minimal HTTP/1.0 GET builder/parser (host-runnable demo).
 * SPDX-License-Identifier: MIT
 */
#include "http_get.h"
#include "tcpip_min.h"
#include "dns_min.h"
#include "tls_stub.h"

#include <stdio.h>
#include <string.h>
#include <stdlib.h>
/* Freestanding note (F5): glibc <ctype.h> lowers tolower()/isdigit() to
 * __ctype_b_loc/__ctype_tolower_loc, absent in a Microkit PD. Tiny local
 * replacements keep host and PD builds identical. */
static int f5_tolower(int c){ return (c>='A'&&c<='Z')?c+32:c; }
static int f5_isdigit(int c){ return c>='0'&&c<='9'; }

size_t lfs_http_build_get(char *out, size_t out_cap, const char *host, const char *path)
{
    int n;
    if (!out || out_cap == 0 || !host || !host[0]) return 0;
    if (!path || !path[0]) path = "/";
    n = snprintf(out, out_cap,
                 "GET %s HTTP/1.0\r\n"
                 "Host: %s\r\n"
                 "User-Agent: lfs-on-sel4-mini/0.1\r\n"
                 "Accept: text/plain,text/html\r\n"
                 "Connection: close\r\n"
                 "\r\n",
                 path, host);
    if (n <= 0 || (size_t)n >= out_cap) return 0;
    return (size_t)n;
}

static const char *find_header_end(const char *buf, size_t len)
{
    if (!buf || len < 4) return NULL;
    for (size_t i = 0; i + 3 < len; i++) {
        if (buf[i] == '\r' && buf[i + 1] == '\n' && buf[i + 2] == '\r' && buf[i + 3] == '\n')
            return buf + i + 4;
    }
    /* Also accept LF-only. */
    for (size_t i = 0; i + 1 < len; i++) {
        if (buf[i] == '\n' && buf[i + 1] == '\n') return buf + i + 2;
    }
    return NULL;
}

static void copy_token(const char *src, size_t n, char *dst, size_t cap)
{
    size_t i = 0;
    if (!dst || cap == 0) return;
    if (!src) { dst[0] = '\0'; return; }
    while (i + 1 < cap && i < n && src[i] && src[i] != '\r' && src[i] != '\n') {
        dst[i] = src[i];
        i++;
    }
    dst[i] = '\0';
}

static bool ieq_prefix(const char *line, const char *key)
{
    while (*key && *line) {
        if (f5_tolower((unsigned char)*line) != f5_tolower((unsigned char)*key)) return false;
        line++; key++;
    }
    return *key == '\0';
}

bool lfs_http_parse_response(const char *buf, size_t len, lfs_http_response_t *resp)
{
    if (!buf || !resp) return false;
    memset(resp, 0, sizeof(*resp));
    resp->status_code = 0;
    resp->content_length = 0;
    resp->body = NULL;
    resp->body_len = 0;

    /* Status line: HTTP/1.x NNN reason */
    const char *line_end = NULL;
    for (size_t i = 0; i < len; i++) { if (buf[i] == '\n') { line_end = buf + i; break; } }
    if (!line_end) return false;
    const char *p = buf;
    /* skip "HTTP/..." */
    while (p < line_end && *p != ' ') p++;
    while (p < line_end && *p == ' ') p++;
    if (p >= line_end || !f5_isdigit((unsigned char)*p)) return false;
    resp->status_code = atoi(p);
    while (p < line_end && f5_isdigit((unsigned char)*p)) p++;
    while (p < line_end && *p == ' ') p++;
    size_t reason_len = (size_t)(line_end - p);
    if (reason_len > 0 && p[reason_len - 1] == '\r') reason_len--;
    copy_token(p, reason_len, resp->status_text, sizeof(resp->status_text));

    const char *body = find_header_end(buf, len);
    if (!body) {
        resp->headers_complete = false;
        return true; /* status line parsed, headers incomplete */
    }
    resp->headers_complete = true;
    resp->header_bytes = (size_t)(body - buf);
    resp->body = body;
    resp->body_len = len - resp->header_bytes;

    /* Parse a few headers. */
    const char *cur = line_end + 1;
    while (cur < body) {
        const char *e = cur;
        while (e < body && *e != '\n') e++;
        size_t l = (size_t)(e - cur);
        if (l > 0 && cur[l - 1] == '\r') l--;
        if (l == 0) break;
        if (ieq_prefix(cur, "Content-Type:")) {
            const char *v = cur + strlen("Content-Type:");
            while (v < cur + l && *v == ' ') v++;
            copy_token(v, (size_t)(cur + l - v), resp->content_type, sizeof(resp->content_type));
        } else if (ieq_prefix(cur, "Content-Length:")) {
            const char *v = cur + strlen("Content-Length:");
            while (v < cur + l && *v == ' ') v++;
            resp->content_length = (size_t)strtoul(v, NULL, 10);
        }
        cur = (e < body) ? e + 1 : body;
    }
    if (resp->content_length > 0 && resp->content_length < resp->body_len)
        resp->body_len = resp->content_length;
    return true;
}

bool lfs_http_url_is_https(const char *url)
{
    if (!url) return false;
    return strncmp(url, "https://", 8) == 0;
}

bool lfs_http_parse_url(const char *url, char *host_out, size_t host_cap,
                        char *path_out, size_t path_cap)
{
    const char *p;
    size_t host_len;
    if (!url || !host_out || !path_out || host_cap == 0 || path_cap == 0) return false;
    host_out[0] = '\0';
    path_out[0] = '\0';
    p = url;
    if (strncmp(p, "http://", 7) == 0) p += 7;
    else if (strncmp(p, "https://", 8) == 0) p += 8; /* parsed, but no TLS support */
    else return false; /* require explicit scheme */
    /* host up to / : or end */
    const char *slash = strchr(p, '/');
    const char *colon = strchr(p, ':');
    const char *host_end = slash ? slash : (p + strlen(p));
    if (colon && colon < host_end) host_end = colon;
    host_len = (size_t)(host_end - p);
    if (host_len == 0 || host_len + 1 > host_cap) return false;
    memcpy(host_out, p, host_len);
    host_out[host_len] = '\0';

    if (slash) {
        size_t path_len = strlen(slash);
        if (path_len + 1 > path_cap) path_len = path_cap - 1;
        memcpy(path_out, slash, path_len);
        path_out[path_len] = '\0';
    } else {
        if (path_cap < 2) return false;
        path_out[0] = '/';
        path_out[1] = '\0';
    }
    return true;
}

bool lfs_http_reject_https(const char *url, char *err_out, size_t err_cap)
{
    char host[128];
    char path[128];
    if (!lfs_http_url_is_https(url)) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "not an https URL");
        return false;
    }
    /* extract host for message */
    host[0] = '\0'; path[0] = '\0';
    lfs_http_parse_url(url, host, sizeof(host), path, sizeof(path));
    tls_stub_connect(host[0] ? host : "(unknown)", 443, err_out, err_cap);
    return false;
}

int lfs_http_get_url(struct tcpip_stack *st, const char *url,
                     uint32_t dns_ip,
                     int (*tx)(const uint8_t *frame, size_t len, void *ctx),
                     int (*rx)(uint8_t *frame, size_t cap, void *ctx),
                     void *io_ctx,
                     char *body_out, size_t body_cap, size_t *body_len_out,
                     int max_rounds)
{
    char host[128];
    char path[256];
    uint32_t ip;
    if (body_out && body_cap) body_out[0] = '\0';
    if (body_len_out) *body_len_out = 0;
    if (!st || !url) return -10;

    if (lfs_http_url_is_https(url)) {
        /* honest explicit rejection */
        char err[256];
        lfs_http_reject_https(url, err, sizeof(err));
        if (body_out && body_cap) {
            snprintf(body_out, body_cap, "%s", err);
            if (body_len_out) *body_len_out = strlen(body_out);
        }
        return -2; /* TLS not implemented */
    }

    if (!lfs_http_parse_url(url, host, sizeof(host), path, sizeof(path))) {
        if (body_out && body_cap) snprintf(body_out, body_cap, "bad URL (expected http://host/path)");
        return -11;
    }

    /* numeric IP or DNS */
    ip = tcpip_parse_ipv4(host);
    if (ip == 0) {
        dns_a_result_t dr;
        if (dns_ip == 0) {
            if (body_out && body_cap) snprintf(body_out, body_cap, "hostname requires DNS but no dns_ip provided");
            return -12;
        }
        if (!dns_resolve_a(st, host, dns_ip, tx, rx, io_ctx, &ip, max_rounds, &dr)) {
            if (body_out && body_cap) snprintf(body_out, body_cap, "DNS resolve failed: %s", dr.error[0] ? dr.error : "unknown");
            return -13;
        }
    }

    return tcpip_http_get(st, ip, 80, host, path, tx, rx, io_ctx, body_out, body_cap, body_len_out, max_rounds);
}
