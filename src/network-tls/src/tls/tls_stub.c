/*
 * tls_stub.c - Honest TLS status stub (NO TLS IMPLEMENTATION).
 * SPDX-License-Identifier: MIT
 */
#include "tls_stub.h"

#include <stdio.h>
#include <string.h>

static const tls_stub_status_t g_tls_status = {
    .implemented = false,
    .name = "tls_stub",
    .reason = "TLS/HTTPS is not implemented in this repo (no TLS backend, no cert store, no entropy integration).",
    .recommendation = "Use plain HTTP (http://) for demos, or integrate a TLS backend (BearSSL/mbedTLS/wolfSSL) and wire it to tcpip_min."
};

const tls_stub_status_t *tls_stub_get_status(void)
{
    return &g_tls_status;
}

void tls_stub_describe(char *out, size_t out_cap)
{
    if (!out || out_cap == 0) return;
    snprintf(out, out_cap,
             "TLS: NOT IMPLEMENTED (%s). %s %s",
             g_tls_status.name, g_tls_status.reason, g_tls_status.recommendation);
}

bool tls_stub_connect(const char *host, unsigned short port, char *err_out, size_t err_cap)
{
    if (err_out && err_cap > 0) {
        snprintf(err_out, err_cap,
                 "TLS not implemented - cannot connect to https://%s:%u. Use HTTP or provide a TLS backend.",
                 host ? host : "(null)", (unsigned)port);
    }
    return false;
}
