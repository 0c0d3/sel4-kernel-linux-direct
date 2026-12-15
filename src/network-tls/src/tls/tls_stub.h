/*
 * tls_stub.h - Honest TLS status stub (NO TLS IMPLEMENTATION).
 *
 * This file intentionally does NOT implement TLS. It exists so the codebase
 * can report a clear, honest status when HTTPS/TLS is requested.
 *
 * To support real TLS you would need to integrate a TLS backend such as
 * BearSSL, mbedTLS, or wolfSSL (and provide entropy/time/certs/storage) and
 * wire it to the tcpip_min TCP socket. That is not done here.
 *
 * SPDX-License-Identifier: MIT
 */
#ifndef LFS_NET_TLS_STUB_H
#define LFS_NET_TLS_STUB_H

#include <stddef.h>
#include <stdbool.h>

typedef struct tls_stub_status {
    bool implemented;
    const char *name;
    const char *reason;
    const char *recommendation;
} tls_stub_status_t;

/* Returns static status describing the lack of TLS support. */
const tls_stub_status_t *tls_stub_get_status(void);

/* Write a human-readable status string. */
void tls_stub_describe(char *out, size_t out_cap);

/* Returns false and fills out with an error message. Never performs TLS. */
bool tls_stub_connect(const char *host, unsigned short port, char *err_out, size_t err_cap);

#endif /* LFS_NET_TLS_STUB_H */
