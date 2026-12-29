/* Self-contained RFC 3174 SHA-1 implementation for ROM verification. */
#include "srdc_importer.h"

#include <string.h>

static inline uint32_t rol32(uint32_t v, unsigned n) {
    return (v << n) | (v >> (32u - n));
}

static void sha1_transform(uint32_t state[5], const uint8_t block[64]) {
    uint32_t w[80];
    uint32_t a, b, c, d, e;
    int i;

    for (i = 0; i < 16; i++) {
        w[i] = ((uint32_t)block[i * 4 + 0] << 24) |
               ((uint32_t)block[i * 4 + 1] << 16) |
               ((uint32_t)block[i * 4 + 2] << 8)  |
               ((uint32_t)block[i * 4 + 3]);
    }
    for (i = 16; i < 80; i++) {
        w[i] = rol32(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    }

    a = state[0];
    b = state[1];
    c = state[2];
    d = state[3];
    e = state[4];

    for (i = 0; i < 80; i++) {
        uint32_t f, k, tmp;
        if (i < 20) {
            f = (b & c) | ((~b) & d);
            k = 0x5A827999u;
        } else if (i < 40) {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        } else if (i < 60) {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        } else {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        tmp = rol32(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = rol32(b, 30);
        b = a;
        a = tmp;
    }

    state[0] += a;
    state[1] += b;
    state[2] += c;
    state[3] += d;
    state[4] += e;
}

void srdc_sha1_init(SrdcSha1 *ctx) {
    ctx->state[0] = 0x67452301u;
    ctx->state[1] = 0xEFCDAB89u;
    ctx->state[2] = 0x98BADCFEu;
    ctx->state[3] = 0x10325476u;
    ctx->state[4] = 0xC3D2E1F0u;
    ctx->count = 0;
}

void srdc_sha1_update(SrdcSha1 *ctx, const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    size_t idx = (size_t)(ctx->count & 63u);
    ctx->count += (uint64_t)len;

    if (idx > 0) {
        size_t take = 64u - idx;
        if (take > len) take = len;
        memcpy(ctx->buf + idx, p, take);
        p += take;
        len -= take;
        if (idx + take == 64u)
            sha1_transform(ctx->state, ctx->buf);
    }

    while (len >= 64u) {
        sha1_transform(ctx->state, p);
        p += 64u;
        len -= 64u;
    }

    if (len > 0)
        memcpy(ctx->buf, p, len);
}

void srdc_sha1_final(SrdcSha1 *ctx, uint8_t digest[20]) {
    uint64_t bits = ctx->count * 8u;
    uint8_t pad = 0x80u;
    uint8_t zero = 0;
    uint8_t len_be[8];
    int i;

    srdc_sha1_update(ctx, &pad, 1);
    while ((ctx->count & 63u) != 56u)
        srdc_sha1_update(ctx, &zero, 1);

    for (i = 0; i < 8; i++)
        len_be[i] = (uint8_t)(bits >> (56 - i * 8));
    srdc_sha1_update(ctx, len_be, 8);

    for (i = 0; i < 5; i++) {
        digest[i * 4 + 0] = (uint8_t)(ctx->state[i] >> 24);
        digest[i * 4 + 1] = (uint8_t)(ctx->state[i] >> 16);
        digest[i * 4 + 2] = (uint8_t)(ctx->state[i] >> 8);
        digest[i * 4 + 3] = (uint8_t)(ctx->state[i]);
    }
}

void srdc_sha1_hex(const uint8_t digest[20], char out_hex[41]) {
    static const char hex[] = "0123456789abcdef";
    int i;
    for (i = 0; i < 20; i++) {
        out_hex[i * 2 + 0] = hex[digest[i] >> 4];
        out_hex[i * 2 + 1] = hex[digest[i] & 0x0Fu];
    }
    out_hex[40] = '\0';
}
