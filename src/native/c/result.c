#include "result.h"
#include <stdlib.h>
#include <string.h>

kh_result *kh_result_new(void) {
  kh_result *r = calloc(1, sizeof *r);
  if (!r) abort();
  return r;
}
void kh_put(kh_result *r, const void *data, size_t n) {
  if (n > SIZE_MAX / 2 - r->len) abort();
  if (r->len + n > r->cap) {
    size_t cap = r->cap ? r->cap : 256;
    while (cap < r->len + n) cap *= 2;
    uint8_t *grown = realloc(r->data, cap);
    if (!grown) abort();
    r->data = grown;
    r->cap = cap;
  }
  if (n) memcpy(r->data + r->len, data, n);
  r->len += n;
}
void kh_put_u8(kh_result *r, uint8_t v) { kh_put(r, &v, 1); }
void kh_put_u32(kh_result *r, uint32_t v) { kh_put(r, &v, 4); }
void kh_put_i64(kh_result *r, int64_t v) { kh_put(r, &v, 8); }
void kh_put_f32(kh_result *r, float v) { kh_put(r, &v, 4); }
void kh_put_text(kh_result *r, const void *data, size_t n) {
  if (n > UINT32_MAX) abort();
  kh_put_u32(r, (uint32_t)n);
  kh_put(r, data, n);
}
int64_t kh_fail(kh_result *r, int32_t code, const char *message) {
  r->code = code ? code : -1;
  r->len = 0;
  kh_put(r, message, strlen(message));
  return kh_done(r);
}
static kh_result *res(int64_t h) { return (kh_result *)(intptr_t)h; }
int32_t kh_res_code(int64_t h) { return res(h)->code; }
int64_t kh_res_len(int64_t h) { return (int64_t)res(h)->len; }
void kh_res_copy(int64_t h, uint8_t *out, size_t n) {
  if (n > res(h)->len) n = res(h)->len;
  if (n) memcpy(out, res(h)->data, n);
}
void kh_res_free(int64_t h) { free(res(h)->data); free(res(h)); }
