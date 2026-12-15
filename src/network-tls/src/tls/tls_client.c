/*
 * tls_client.c - see tls_client.h. Memory-BIO pump edition.
 * SPDX-License-Identifier: MIT (glue only)
 */
#include "tls_client.h"
#include <string.h>
#include <stdio.h>
#if F5_HAVE_OPENSSL
#include <openssl/err.h>
#include <openssl/x509.h>
#include <openssl/pem.h>
#endif

#if !F5_HAVE_OPENSSL
int tls_client_handshake(tls_stream_t *t, net_conn_t *net, const char *sni_host,
                         const char *ca_pem, size_t ca_len, bool verify_peer)
{
    (void)net; (void)sni_host; (void)ca_pem; (void)ca_len; (void)verify_peer;
    memset(t, 0, sizeof(*t));
    snprintf(t->err, sizeof(t->err), "OpenSSL not compiled in (no headers / F5_TLS_NO_OPENSSL)");
    return -100;
}
int tls_client_write_all(tls_stream_t *t, const void *b, size_t l) { (void)t;(void)b;(void)l; return -100; }
int tls_client_read(tls_stream_t *t, uint8_t *b, size_t c) { (void)t;(void)b;(void)c; return -100; }
int tls_client_close(tls_stream_t *t) { (void)t; return 0; }
const char *tls_client_error(const tls_stream_t *t) { return t ? t->err : "null"; }
const char *tls_client_version(const tls_stream_t *t) { (void)t; return ""; }
int tls_http_get(net_conn_t *n, const char *s, const char *ca, size_t cl, bool v,
                 const char *h, const char *p, char *o, size_t oc, size_t *ol,
                 char *e, size_t ec)
{
    (void)n;(void)s;(void)ca;(void)cl;(void)v;(void)h;(void)p; if(o&&oc)o[0]=0; if(ol)*ol=0;
    if (e && ec) snprintf(e, ec, "OpenSSL not compiled in");
    return -100;
}
#else

#ifdef F5_TLS_DEBUG_LOG
extern void f5_tls_debug(const char *s);
#define TLOG(s) f5_tls_debug(s)
#else
#define TLOG(s) do { (void)sizeof(s); } while (0)
#endif

static void set_ssl_err(tls_stream_t *t, const char *what)
{
    unsigned long ec = ERR_get_error();
    char buf[160];
    if (ec) ERR_error_string_n(ec, buf, sizeof(buf));
    else snprintf(buf, sizeof(buf), "no openssl error queued");
    snprintf(t->err, sizeof(t->err), "%s: %s", what, buf);
    ERR_clear_error();
}

/* Flush everything OpenSSL has written to bio_out onto the wire. */
static int flush_out(tls_stream_t *t)
{
    uint8_t buf[4096];
    for (;;) {
        int n = BIO_read(t->bio_out, buf, sizeof(buf));
        if (n <= 0) return 0;
        { char _lb[64]; snprintf(_lb, sizeof(_lb), "flush_out %dB", n); TLOG(_lb); }
        if (net_send_all(t->net, buf, (size_t)n) < 0) {
            snprintf(t->err, sizeof(t->err), "net_send_all failed: %s", net_conn_error(t->net));
            return -1;
        }
    }
}

/* Pull one network chunk into bio_in. Returns bytes, 0 EOF, -2 timeout. */
static int fill_in(tls_stream_t *t)
{
    uint8_t buf[4096];
    int n = net_recv(t->net, buf, sizeof(buf));
    { char _lb[64]; snprintf(_lb, sizeof(_lb), "fill_in net_recv=%d", n); TLOG(_lb); }
    if (n > 0) { BIO_write(t->bio_in, buf, n); return n; }
    return n; /* 0 EOF, -2 timeout, -1 error */
}

int tls_client_handshake(tls_stream_t *t, net_conn_t *net,
                         const char *sni_host,
                         const char *ca_pem, size_t ca_len,
                         bool verify_peer)
{
    TLOG("handshake entry");
    memset(t, 0, sizeof(*t));
    t->net = net;
    TLOG("handshake: ERR_clear begin");
    ERR_clear_error();
    TLOG("handshake: ERR_clear done");

    TLOG("handshake: SSL_CTX_new begin");
    t->ctx = SSL_CTX_new(TLS_client_method());
    TLOG("handshake: SSL_CTX_new done");
    if (!t->ctx) { set_ssl_err(t, "SSL_CTX_new"); return -1; }
    SSL_CTX_set_min_proto_version(t->ctx, TLS1_2_VERSION);
    SSL_CTX_set_mode(t->ctx, SSL_MODE_AUTO_RETRY);

    if (verify_peer) {
        SSL_CTX_set_verify(t->ctx, SSL_VERIFY_PEER, NULL);
        if (ca_pem && ca_len > 0) {
            /* OpenSSL 3.0 has no public SSL_CTX_load_verify_mem; parse the
             * PEM blob from memory and add each cert to the store. This
             * also works freestanding (no filesystem needed). */
            BIO *mb = BIO_new_mem_buf(ca_pem, (int)ca_len);
            int added = 0;
            if (!mb) { set_ssl_err(t, "BIO_new_mem_buf(ca)"); return -1; }
            for (;;) {
                X509 *cert = PEM_read_bio_X509(mb, NULL, NULL, NULL);
                if (!cert) break;
                if (X509_STORE_add_cert(SSL_CTX_get_cert_store(t->ctx), cert) != 1) {
                    X509_free(cert); BIO_free(mb); set_ssl_err(t, "X509_STORE_add_cert"); return -1;
                }
                X509_free(cert); added++;
            }
            BIO_free(mb);
            ERR_clear_error(); /* PEM EOF error after last cert is expected */
            if (added == 0) { snprintf(t->err, sizeof(t->err), "no certs parsed from CA PEM"); return -1; }
        } else if (SSL_CTX_set_default_verify_paths(t->ctx) != 1) {
            set_ssl_err(t, "SSL_CTX_set_default_verify_paths"); return -1;
        }
    } else {
        SSL_CTX_set_verify(t->ctx, SSL_VERIFY_NONE, NULL);
        snprintf(t->err, sizeof(t->err), "WARNING verify_peer=false (insecure)");
    }

    TLOG("handshake: SSL_new begin");
    t->ssl = SSL_new(t->ctx);
    TLOG("handshake: SSL_new done");
    t->bio_in = BIO_new(BIO_s_mem());
    t->bio_out = BIO_new(BIO_s_mem());
    if (!t->ssl || !t->bio_in || !t->bio_out) { set_ssl_err(t, "SSL_new/BIO_new"); return -1; }
    SSL_set_bio(t->ssl, t->bio_in, t->bio_out);
    SSL_set_connect_state(t->ssl);
    if (sni_host) {
        SSL_set_tlsext_host_name(t->ssl, sni_host);
        if (verify_peer) SSL_set1_host(t->ssl, sni_host);
    }

    for (int iter = 0; iter < 500; iter++) {
        TLOG("handshake: SSL_connect iter");
        int r = SSL_connect(t->ssl);
        if (r == 1) { t->established = true; return flush_out(t); }
        int want = SSL_get_error(t->ssl, r);
        if (want == SSL_ERROR_WANT_WRITE) {
            if (flush_out(t) < 0) return -1;
        } else if (want == SSL_ERROR_WANT_READ) {
            /* flush any pending first (peer may expect our flight) */
            if (BIO_pending(t->bio_out) > 0 && flush_out(t) < 0) return -1;
            int n = fill_in(t);
            if (n == -2) { snprintf(t->err, sizeof(t->err), "handshake recv idle timeout"); return -2; }
            if (n <= 0) { set_ssl_err(t, "handshake: peer EOF/error"); return -1; }
        } else {
            set_ssl_err(t, "SSL_connect");
            return -1;
        }
    }
    snprintf(t->err, sizeof(t->err), "handshake iteration limit");
    return -2;
}

int tls_client_write_all(tls_stream_t *t, const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;
    while (off < len) {
        int n = SSL_write(t->ssl, p + off, (int)(len - off));
        if (n <= 0) {
            int want = SSL_get_error(t->ssl, n);
            if (want == SSL_ERROR_WANT_WRITE) { if (flush_out(t) < 0) return -1; continue; }
            if (want == SSL_ERROR_WANT_READ) {
                if (BIO_pending(t->bio_out) > 0 && flush_out(t) < 0) return -1;
                int rn = fill_in(t);
                if (rn <= 0) { set_ssl_err(t, "SSL_write want_read fill"); return -1; }
                continue;
            }
            set_ssl_err(t, "SSL_write"); return -1;
        }
        off += (size_t)n;
        if (flush_out(t) < 0) return -1;
    }
    return (int)len;
}

int tls_client_read(tls_stream_t *t, uint8_t *buf, size_t cap)
{
    for (int iter = 0; iter < 1000; iter++) {
        int n = SSL_read(t->ssl, buf, (int)cap);
        if (n > 0) return n;
        int e = SSL_get_error(t->ssl, n);
        if (e == SSL_ERROR_ZERO_RETURN) return 0;
        if (e == SSL_ERROR_WANT_READ) {
            if (BIO_pending(t->bio_out) > 0 && flush_out(t) < 0) return -1;
            int rn = fill_in(t);
            if (rn == 0) return 0; /* transport EOF treated as EOF (no close_notify) */
            if (rn == -2) return -2;
            if (rn < 0) { set_ssl_err(t, "read fill"); return -1; }
            continue;
        }
        if (e == SSL_ERROR_WANT_WRITE) { if (flush_out(t) < 0) return -1; continue; }
        if (e == SSL_ERROR_SYSCALL && BIO_pending(t->bio_in) == 0) return 0;
        set_ssl_err(t, "SSL_read");
        return -1;
    }
    return -2;
}

int tls_client_close(tls_stream_t *t)
{
    if (t->ssl) {
        for (int i = 0; i < 20; i++) {
            int r = SSL_shutdown(t->ssl);
            if (r >= 0) break;
            int want = SSL_get_error(t->ssl, r);
            if (want == SSL_ERROR_WANT_WRITE) { if (flush_out(t) < 0) break; }
            else if (want == SSL_ERROR_WANT_READ) { if (fill_in(t) <= 0) break; }
            else break;
        }
        flush_out(t);
        SSL_free(t->ssl); t->ssl = NULL;
    }
    if (t->ctx) { SSL_CTX_free(t->ctx); t->ctx = NULL; }
    t->bio_in = t->bio_out = NULL; /* owned/freed by SSL_free */
    t->established = false;
    return 0;
}

const char *tls_client_error(const tls_stream_t *t) { return t ? t->err : "null"; }
const char *tls_client_version(const tls_stream_t *t)
{
    if (!t || !t->ssl) return "";
    const char *v = SSL_get_version(t->ssl);
    return v ? v : "";
}

int tls_http_get(net_conn_t *net, const char *sni_host,
                 const char *ca_pem, size_t ca_len, bool verify_peer,
                 const char *host_header, const char *path,
                 char *body_out, size_t body_cap, size_t *body_len_out,
                 char *err_out, size_t err_cap)
{
    tls_stream_t t;
    char req[512];
    int n = snprintf(req, sizeof(req),
                     "GET %s HTTP/1.0\r\nHost: %s\r\nUser-Agent: f5-tls/0.1\r\nAccept: */*\r\nConnection: close\r\n\r\n",
                     path ? path : "/", host_header ? host_header : "");
    if (n <= 0 || (size_t)n >= sizeof(req)) return -10;
    TLOG("tls_http_get: calling handshake");
    if (body_out && body_cap) body_out[0] = '\0';
    if (body_len_out) *body_len_out = 0;
    if (err_out && err_cap) err_out[0] = '\0';

    int hr = tls_client_handshake(&t, net, sni_host, ca_pem, ca_len, verify_peer);
    if (hr != 0) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "handshake: %s", t.err);
        tls_client_close(&t);
        return hr < 0 ? hr : -1;
    }
    if (tls_client_write_all(&t, req, (size_t)n) < 0) {
        if (err_out && err_cap) snprintf(err_out, err_cap, "write: %s", t.err);
        tls_client_close(&t); return -11;
    }
    char all[8192]; size_t all_len = 0;
    for (;;) {
        uint8_t chunk[1024];
        int rn = tls_client_read(&t, chunk, sizeof(chunk));
        if (rn == 0) break;
        if (rn < 0) {
            if (err_out && err_cap) snprintf(err_out, err_cap, "read: %s", t.err);
            tls_client_close(&t); return rn;
        }
        size_t take = (size_t)rn;
        if (all_len + take >= sizeof(all)) take = sizeof(all) - 1 - all_len;
        if (take) { memcpy(all + all_len, chunk, take); all_len += take; all[all_len] = '\0'; }
    }
    tls_client_close(&t);
    if (!all_len) return -12;
    /* parse status + body */
    int status = atoi(all + (strchr(all, ' ') ? (strchr(all, ' ') - all) + 1 : 0));
    const char *hdr_end = strstr(all, "\r\n\r\n");
    const char *body = hdr_end ? hdr_end + 4 : all;
    size_t blen = (size_t)((all + all_len) - body);
    if (body_cap && blen >= body_cap) blen = body_cap - 1;
    if (body_out && body_cap) { memcpy(body_out, body, blen); body_out[blen] = '\0'; }
    if (body_len_out) *body_len_out = blen;
    return status;
}
#endif
