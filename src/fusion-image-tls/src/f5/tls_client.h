/*
 * tls_client.h - Real TLS client over net_api (OpenSSL, custom mem-BIO pump).
 *
 * This REPLACES tls_stub.{c,h} for actual HTTPS work (stub kept only as a
 * historical status reporter; nothing in the HTTPS path calls it).
 *
 * Transport: an already-connected net_conn_t (see ../net/net_api.h).
 * Crypto: OpenSSL 3 (host has headers + libssl.a/libcrypto.a; see RESULT.md
 * for the freestanding-PD link attempt and its exact blockers). The glue
 * itself (this file) is transport-only: memory BIOs are pumped explicitly
 * BIO<->net_conn, so it can sit on any stream transport once OpenSSL is
 * ported to the PD libc.
 *
 * Verification: if ca_pem/ca_len given, SSL_CTX_load_verify_mem() trust
 * anchors + hostname check vs sni_host; else if verify_peer, default paths.
 * verify_peer=false is an explicit insecure mode and is logged in err.
 *
 * SPDX-License-Identifier: MIT (glue; OpenSSL Apache-2.0 applies to lib)
 */
#ifndef F5_TLS_CLIENT_H
#define F5_TLS_CLIENT_H

#include "net_api.h" /* W2 sandbox flatten */
#include <stddef.h>
#include <stdbool.h>

#if defined(__has_include) && __has_include(<openssl/ssl.h>) && !defined(F5_TLS_NO_OPENSSL)
#define F5_HAVE_OPENSSL 1
#include <openssl/ssl.h>
#else
#define F5_HAVE_OPENSSL 0
typedef struct ssl_st SSL; typedef struct ssl_ctx_st SSL_CTX; typedef struct bio_st BIO;
#endif

typedef struct tls_stream {
    net_conn_t *net;
#if F5_HAVE_OPENSSL
    SSL_CTX *ctx;
    SSL *ssl;
    BIO *bio_in;
    BIO *bio_out;
#endif
    char err[256];
    bool established;
} tls_stream_t;

/* Handshake over an already net_connect_tcp()'d connection. Returns 0 ok.
 * ca_pem : PEM trust anchors (may be NULL). sni_host may be NULL.
 * verify_peer: enforce chain+hostname (requires ca_pem or default paths). */
int tls_client_handshake(tls_stream_t *t, net_conn_t *net,
                         const char *sni_host,
                         const char *ca_pem, size_t ca_len,
                         bool verify_peer);
int tls_client_write_all(tls_stream_t *t, const void *buf, size_t len);
/* >0 bytes, 0 clean EOF (close_notify), -1 error, -2 idle timeout */
int tls_client_read(tls_stream_t *t, uint8_t *buf, size_t cap);
int tls_client_close(tls_stream_t *t);
const char *tls_client_error(const tls_stream_t *t);
const char *tls_client_version(const tls_stream_t *t); /* "TLSv1.3" etc or "" */

/* Convenience: handshake + HTTP/1.0 GET + read-all until EOF.
 * Returns HTTP status or negative; body copied (NUL-terminated). */
int tls_http_get(net_conn_t *net, const char *sni_host,
                 const char *ca_pem, size_t ca_len, bool verify_peer,
                 const char *host_header, const char *path,
                 char *body_out, size_t body_cap, size_t *body_len_out,
                 char *err_out, size_t err_cap);

#endif
