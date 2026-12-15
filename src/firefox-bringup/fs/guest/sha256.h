/* sha256.h -- minimal SHA-256 for the FF-FS guest test (no deps). */
#pragma once
#include <stdint.h>
#include <stddef.h>

struct sha256_ctx {
    uint32_t h[8];
    uint64_t total;
    unsigned char buf[64];
    uint32_t used;
};

void sha256_init(struct sha256_ctx *c);
void sha256_update(struct sha256_ctx *c, const void *data, size_t len);
void sha256_final(struct sha256_ctx *c, unsigned char out[32]);
void sha256_hex(const unsigned char digest[32], char out[65]);
