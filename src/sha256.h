#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t data[64];
    size_t datalen;
} pb_sha256_ctx;

void pb_sha256_init(pb_sha256_ctx *ctx);
void pb_sha256_update(pb_sha256_ctx *ctx, const uint8_t *data, size_t len);
void pb_sha256_final(pb_sha256_ctx *ctx, uint8_t hash[32]);
void pb_sha256(const uint8_t *data, size_t len, uint8_t hash[32]);
