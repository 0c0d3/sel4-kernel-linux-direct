/*
 * Minimal HTTP/1.0 GET builder/parser (host-runnable demo).
 *
 * Honest scope: plain-text HTTP parsing helpers for a minimal browser demo.
 * No TLS, no chunked decoding, no compression, no JS. Integration-ready as a
 * small protocol helper on top of a future TCP/IP stack.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_NET_HTTP_GET_H
#define LFS_NET_HTTP_GET_H

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

struct tcpip_stack;

/* Return true if URL is https (TLS required, not supported). */
bool lfs_http_url_is_https(const char *url);

typedef struct lfs_http_response {
    int status_code;
    char status_text[64];
    char content_type[64];
    size_t content_length; /* 0 if unknown */
    bool headers_complete;
    size_t header_bytes;
    const char *body;      /* points into provided buffer */
    size_t body_len;
} lfs_http_response_t;

/* Build a minimal HTTP/1.0 GET request. Returns bytes written (excl NUL) or 0 on error. */
size_t lfs_http_build_get(char *out, size_t out_cap, const char *host, const char *path);

/* Parse a raw HTTP response buffer. body points into `buf` (NUL not required).
 * Returns true if a status line and complete headers were parsed. */
bool lfs_http_parse_response(const char *buf, size_t len, lfs_http_response_t *resp);

/* Convenience: extract "Host" + path from a simple http://host/path URL.
 * Returns false on parse failure. path_out will always be '/'-prefixed. */
bool lfs_http_parse_url(const char *url, char *host_out, size_t host_cap,
                        char *path_out, size_t path_cap);

/*
 * Honest HTTPS rejection: returns false and writes a clear "TLS NOT IMPLEMENTED"
 * message. Never performs TLS.
 */
bool lfs_http_reject_https(const char *url, char *err_out, size_t err_cap);

/*
 * Perform HTTP/1.0 GET using the minimal tcpip stack.
 * - Only http:// is supported. https:// is detected and rejected explicitly.
 * - dns_ip is used when host is not a numeric IPv4 literal (pass 0 to disable DNS).
 * Returns HTTP status code (>0) on success, or negative on error.
 */
int lfs_http_get_url(struct tcpip_stack *st, const char *url,
                     uint32_t dns_ip,
                     int (*tx)(const uint8_t *frame, size_t len, void *ctx),
                     int (*rx)(uint8_t *frame, size_t cap, void *ctx),
                     void *io_ctx,
                     char *body_out, size_t body_cap, size_t *body_len_out,
                     int max_rounds);

#endif /* LFS_NET_HTTP_GET_H */
