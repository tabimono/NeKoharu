// Windows stub for the Linux-only AMD Vulkan LLM backend (llama_amd.blood).
// Always fails bc_device_open so Tsurugi cleanly falls back to llama.cpp on Windows.
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include "../amd_vk/metal_bridge.h"

uint64_t bc_last_error(uint8_t *buf, size_t len) {
    const char *msg = "AMD Vulkan backend is Linux-only";
    size_t n = strlen(msg);
    if (n > len) n = len;
    if (n > 0) memcpy(buf, msg, n);
    return (uint64_t)n;
}
int32_t  bc_device_open(uint64_t *a, uint64_t *b) { (void)a; (void)b; return -1; }
uint64_t bc_device_info(uint64_t a, uint32_t b) { (void)a; (void)b; return 0; }
int32_t  bc_map_file(uint64_t a, const uint8_t *b, size_t c, uint64_t *d, uint64_t *e) { (void)a;(void)b;(void)c;(void)d;(void)e; return -1; }
int32_t  bc_buffer_new(uint64_t a, uint64_t b, uint64_t *c) { (void)a;(void)b;(void)c; return -1; }
int32_t  bc_buffer_write(uint64_t a, uint64_t b, const uint8_t *c, size_t d) { (void)a;(void)b;(void)c;(void)d; return -1; }
int32_t  bc_buffer_read(uint64_t a, uint64_t b, uint8_t *c, size_t d) { (void)a;(void)b;(void)c;(void)d; return -1; }
int32_t  bc_library_new(uint64_t a, uint64_t *b) { (void)a;(void)b; return -1; }
int32_t  bc_pipeline_new(uint64_t a, uint64_t b, const uint8_t *c, size_t d, const uint32_t *e, size_t f, uint64_t *g) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; return -1; }
uint64_t bc_pipeline_info(uint64_t a, uint32_t b) { (void)a;(void)b; return 0; }
int32_t  bc_residency_new(uint64_t a, uint64_t b, const uint64_t *c, size_t d, uint64_t *e) { (void)a;(void)b;(void)c;(void)d;(void)e; return -1; }
int32_t  bc_cb_begin(uint64_t a, uint64_t *b, uint64_t *c) { (void)a;(void)b;(void)c; return -1; }
int32_t  bc_enc_pipeline(uint64_t a, uint64_t b) { (void)a;(void)b; return -1; }
int32_t  bc_enc_buffer(uint64_t a, uint32_t b, uint64_t c, uint64_t d) { (void)a;(void)b;(void)c;(void)d; return -1; }
int32_t  bc_enc_u32s(uint64_t a, uint32_t b, const uint32_t *c, size_t d) { (void)a;(void)b;(void)c;(void)d; return -1; }
int32_t  bc_enc_threadgroup_mem(uint64_t a, uint32_t b, uint64_t c) { (void)a;(void)b;(void)c; return -1; }
int32_t  bc_enc_dispatch(uint64_t a, uint32_t b, uint32_t c, uint32_t d, uint32_t e, uint32_t f, uint32_t g) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g; return -1; }
int32_t  bc_enc_barrier(uint64_t a) { (void)a; return -1; }
int32_t  bc_cb_commit(uint64_t a, uint64_t b) { (void)a;(void)b; return -1; }
int32_t  bc_cb_wait(uint64_t a, uint64_t *b, uint64_t *c) { (void)a;(void)b;(void)c; return -1; }
void     bc_release(uint64_t a) { (void)a; }
