#pragma once
#include <stddef.h>
#include <stdint.h>
#ifdef _WIN32
#include "win/posix.h"
#endif
/* A growable byte buffer handed to Blood whole. Numbers are little-endian, as on every target we build for. */
typedef struct { uint8_t *data; size_t len, cap; int32_t code; } kh_result;
kh_result *kh_result_new(void);
void kh_put(kh_result *r, const void *data, size_t n);
void kh_put_u8(kh_result *r, uint8_t v);
void kh_put_u32(kh_result *r, uint32_t v);
void kh_put_i64(kh_result *r, int64_t v);
void kh_put_f32(kh_result *r, float v);
void kh_put_text(kh_result *r, const void *data, size_t n);
int64_t kh_fail(kh_result *r, int32_t code, const char *message);
static inline int64_t kh_done(kh_result *r) { return (int64_t)(intptr_t)r; }
void kh_res_free(int64_t h);
