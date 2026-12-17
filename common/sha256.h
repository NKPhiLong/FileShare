/*
 * sha256.h - SHA-256 (FIPS 180-4), dùng cho:
 *   - băm mật khẩu (có salt + lặp nhiều vòng)
 *   - kiểm tra toàn vẹn file sau khi truyền qua mạng
 */
#ifndef FS_SHA256_H
#define FS_SHA256_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint32_t state[8];
    uint64_t bitlen;
    uint8_t  buf[64];
    size_t   buflen;
} sha256_ctx;

void sha256_init(sha256_ctx *c);
void sha256_update(sha256_ctx *c, const void *data, size_t len);
void sha256_final(sha256_ctx *c, uint8_t out[32]);
void sha256_final_hex(sha256_ctx *c, char out[65]);
void sha256_hex(const void *data, size_t len, char out[65]);

#endif
