/* libtorch, through the C functions the koharu-rs/torch shim gives each ATen operator and libtorch's own C API, both looked up
 * by name in the libraries the runtime loads. A failed call keeps its message and turns every later one of the run into
 * nothing, so a network runs without a check at each operator; `kh_torch_end` reports it. */
#define _GNU_SOURCE
#include "result.h"
#include <dlfcn.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef void *tensor;
typedef const char *name;
typedef struct { int32_t type; union { bool b; int64_t i; double f; struct { double re, im; } c; } value; } scalar;
static void *aten, *torch;
/* An element's bytes by its kind. */
static const size_t sizes_of[] = {1, 1, 2, 4, 8, 2, 4, 8, 0, 0, 0, 1, 0, 0, 0, 2};

/* The run under way on this thread: the tensors it made and hasn't let go of. */
static _Thread_local struct { tensor *held; size_t n, cap; char *failed; void *guard; } run;

static void fail(const char *message) { if (!run.failed) run.failed = strdup(message); }
static void *find(void *library, const char *symbol) {
  void *f = library ? dlsym(library, symbol) : NULL;
  if (!f) fail(symbol);
  return f;
}
static void *operator_of(name op) {
  char symbol[96] = "aten_";
  strncat(symbol, op, sizeof symbol - 6);
  return find(aten, symbol);
}
static void check(int32_t code) {
  if (!code) return;
  const char *(*what)(void) = find(torch, "torch_exception_get_what_without_backtrace");
  fail(what ? what() : "libtorch failed");
}
static int64_t held(tensor t) {
  if (run.failed) return 0;
  if (run.n == run.cap) {
    run.cap = run.cap ? 2 * run.cap : 256;
    run.held = realloc(run.held, run.cap * sizeof(tensor));
    if (!run.held) abort();
  }
  run.held[run.n++] = t;
  return (int64_t)(intptr_t)t;
}
static tensor T(int64_t t) { return (tensor)(intptr_t)t; }
static void release(tensor t) {
  int32_t (*f)(tensor) = find(torch, "aoti_torch_delete_tensor_object");
  if (f && t) f(t);
}
static scalar number(double value, uint8_t whole) {
  scalar s = {.type = whole ? 1 : 2};
  if (whole) s.value.i = (int64_t)value; else s.value.f = value;
  return s;
}
/* Calls `lookup`'s function of the type `int32_t(__VA_OPT__...)`, whose last argument is where its tensor goes. */
#define CALL(op, types, ...) \
  do { if (run.failed) return 0; \
    int32_t (*f) types = operator_of(op); \
    if (!f) return 0; \
    tensor out = NULL; \
    check(f(__VA_ARGS__, &out)); \
    return held(out); } while (0)
#define AT(function, types, ...) \
  do { int32_t (*f) types = find(torch, function); if (f) check(f(__VA_ARGS__)); } while (0)

/* Loads a library for the life of the process; 0, or a result holding why it couldn't. */
int64_t kh_library(const char *path, uint8_t global) {
  if (dlopen(path, RTLD_NOW | (global ? RTLD_GLOBAL : RTLD_LOCAL))) return 0;
  return kh_fail(kh_result_new(), 1, dlerror());
}
/* Points the calls at the shim and at libtorch's own C functions, both already loaded, and sets libtorch's cuDNN switch. */
int64_t kh_torch_load(const char *shim, const char *library, uint8_t cudnn) {
  aten = dlopen(shim, RTLD_NOW | RTLD_LOCAL);
  torch = dlopen(library, RTLD_NOW | RTLD_LOCAL);
  if (!aten || !torch) return kh_fail(kh_result_new(), 1, dlerror());
  int32_t (*set)(int32_t, int64_t) = dlsym(aten, "aten_set_setting");
  if (!set || set(2, cudnn)) return kh_fail(kh_result_new(), 1, "libtorch has no cuDNN setting");
  return 0;
}
void kh_torch_threads(int64_t n) {
  int32_t (*set)(int32_t, int64_t) = dlsym(aten, "aten_set_setting");
  if (set) set(0, n);
}

/* Starts a run on this thread, in inference mode. */
void kh_torch_begin(void) {
  int32_t (*f)(void **) = find(aten, "aten_create_inference_mode");
  if (f) check(f(&run.guard));
}
/* Ends it: frees its tensors, and gives what failed. */
int64_t kh_torch_end(void) {
  while (run.n) release(run.held[--run.n]);
  if (run.guard) {
    int32_t (*f)(void *) = dlsym(aten, "aten_delete_inference_mode");
    if (f) f(run.guard);
    run.guard = NULL;
  }
  if (!run.failed) return 0;
  int64_t r = kh_fail(kh_result_new(), 1, run.failed);
  free(run.failed);
  run.failed = NULL;
  return r;
}
void kh_torch_fail(const char *message) { fail(message); }
uint8_t kh_torch_failed(void) { return run.failed != NULL; }
int64_t kh_torch_mark(void) { return (int64_t)run.n; }
/* Frees what the run made since `mark` but `kept`. */
void kh_torch_keep(int64_t mark, const int64_t *kept, size_t n) {
  size_t to = (size_t)mark;
  for (size_t i = to; i < run.n; i++) {
    bool keep = false;
    for (size_t k = 0; k < n; k++) keep |= T(kept[k]) == run.held[i];
    if (keep) run.held[to++] = run.held[i]; else release(run.held[i]);
  }
  run.n = to;
}
/* Takes a tensor out of the run, to outlive it until it's dropped. */
void kh_torch_own(int64_t t) {
  for (size_t i = run.n; i-- > 0;)
    if (run.held[i] == T(t)) { memmove(run.held + i, run.held + i + 1, (--run.n - i) * sizeof(tensor)); return; }
}
void kh_torch_drop(int64_t t) { release(T(t)); }

/* A tensor of `kind` filled by `data`'s bytes, or else by the file's from where it stands, then moved to a device and kind. */
static int64_t filled(const uint8_t *data, FILE *file, size_t n, const int64_t *dims, size_t rank, int32_t kind, int32_t device, int32_t index, int32_t as) {
  if (run.failed) return 0;
  int32_t (*empty)(const int64_t *, int64_t, int32_t *, int32_t *, int32_t *, int32_t, int32_t *, int32_t *, tensor *) = operator_of("empty_memory_format");
  int32_t (*move)(tensor, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t *, tensor *) = operator_of("to_device");
  int32_t (*pointer)(tensor, void **) = find(torch, "aoti_torch_get_data_ptr");
  if (!empty || !move || !pointer) return 0;
  size_t need = sizes_of[kind];
  for (size_t i = 0; i < rank; i++) need *= (size_t)dims[i];
  if (need != n) { fail("a tensor's data isn't as long as its shape"); return 0; }
  tensor host = NULL, there = NULL;
  int32_t cpu = 0;
  check(empty(dims, (int64_t)rank, &kind, NULL, &cpu, -1, NULL, NULL, &host));
  if (run.failed) return 0;
  void *to = NULL;
  check(pointer(host, &to));
  if (n && data) memcpy(to, data, n);
  if (n && file && fread(to, 1, n, file) != n) fail("a weights file ends early");
  if (run.failed) { release(host); return 0; }
  if (device == 0 && as == kind) return held(host);
  check(move(host, device, index, as, 0, 0, NULL, &there));
  release(host);
  return held(there);
}
int64_t kh_torch_from(const uint8_t *data, size_t n, const int64_t *dims, size_t rank, int32_t kind, int32_t device, int32_t index, int32_t as) {
  return filled(data, NULL, n, dims, rank, kind, device, index, as);
}

/* A `.safetensors` file: its handle and then its header, which is JSON. */
int64_t kh_torch_file(const char *path) {
  kh_result *r = kh_result_new();
  FILE *f = fopen(path, "rb");
  if (!f) return kh_fail(r, 1, "the weights can't be opened");
  uint64_t n = 0;
  char *header = NULL;
  if (fread(&n, 8, 1, f) == 1 && n < 100000000 && (header = malloc(n)) && fread(header, 1, n, f) == n) {
    kh_put_i64(r, (int64_t)(intptr_t)f);
    kh_put_text(r, header, n);
  } else { fclose(f); kh_fail(r, 1, "the weights have no header"); }
  free(header);
  return kh_done(r);
}
int64_t kh_torch_file_tensor(int64_t file, int64_t at, int64_t n, const int64_t *dims, size_t rank, int32_t kind, int32_t device, int32_t index, int32_t as) {
  FILE *f = (FILE *)(intptr_t)file;
  if (fseeko(f, at, SEEK_SET)) { fail("a weights file ends early"); return 0; }
  return filled(NULL, f, (size_t)n, dims, rank, kind, device, index, as);
}
void kh_torch_file_close(int64_t file) { fclose((FILE *)(intptr_t)file); }

/* The tensor's numbers in `kind`, row by row, or nothing of a failed run. */
int64_t kh_torch_read(int64_t t, int32_t kind) {
  kh_result *r = kh_result_new();
  if (run.failed) return kh_done(r);
  int32_t (*move)(tensor, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t *, tensor *) = operator_of("to_device");
  int32_t (*rows)(tensor, int32_t, tensor *) = operator_of("contiguous");
  if (!move || !rows) return kh_done(r);
  tensor host = NULL, flat = NULL;
  check(move(T(t), 0, -1, kind, 0, 0, NULL, &host));
  if (run.failed) return kh_done(r);
  check(rows(host, 0, &flat));
  if (!run.failed) {
    int64_t n = 0;
    void *data = NULL;
    AT("aoti_torch_get_numel", (tensor, int64_t *), flat, &n);
    AT("aoti_torch_get_data_ptr", (tensor, void **), flat, &data);
    if (!run.failed) kh_put(r, data, (size_t)n * sizes_of[kind]);
    release(flat);
  }
  release(host);
  return kh_done(r);
}
/* 1 for a tensor of a failed run, so shapes still divide. */
int64_t kh_torch_size(int64_t t, int64_t dim) {
  if (run.failed) return 1;
  int64_t rank = 0, *sizes = NULL;
  AT("aoti_torch_get_dim", (tensor, int64_t *), T(t), &rank);
  AT("aoti_torch_get_sizes", (tensor, int64_t **), T(t), &sizes);
  if (dim < 0) dim += rank;
  if (dim < 0 || dim >= rank) { fail("a tensor has no such dimension"); return 1; }
  return sizes[dim];
}
int64_t kh_torch_rank(int64_t t) {
  int64_t rank = 0;
  if (!run.failed) AT("aoti_torch_get_dim", (tensor, int64_t *), T(t), &rank);
  return rank;
}
int32_t kh_torch_kind(int64_t t) {
  int32_t kind = 6;
  if (!run.failed) AT("aoti_torch_get_dtype", (tensor, int32_t *), T(t), &kind);
  return kind;
}
int32_t kh_torch_device(int64_t t) {
  int32_t type = 0;
  if (!run.failed) AT("aoti_torch_get_device_type", (tensor, int32_t *), T(t), &type);
  return type;
}
int32_t kh_torch_device_index(int64_t t) {
  int32_t index = 0;
  if (!run.failed) AT("aoti_torch_get_device_index", (tensor, int32_t *), T(t), &index);
  return index;
}

/* The operators, one function for each shape of arguments. */
int64_t kh_torch_one(name op, int64_t a) { CALL(op, (tensor, tensor *), T(a)); }
int64_t kh_torch_two(name op, int64_t a, int64_t b) { CALL(op, (tensor, tensor, tensor *), T(a), T(b)); }
int64_t kh_torch_three(name op, int64_t a, int64_t b, int64_t c) { CALL(op, (tensor, tensor, tensor, tensor *), T(a), T(b), T(c)); }
int64_t kh_torch_add(name op, int64_t a, int64_t b) { CALL(op, (tensor, tensor, scalar, tensor *), T(a), T(b), number(1, 1)); }
int64_t kh_torch_add_number(name op, int64_t a, double b, uint8_t whole) { CALL(op, (tensor, scalar, scalar, tensor *), T(a), number(b, whole), number(1, 1)); }
int64_t kh_torch_number(name op, int64_t a, double b, uint8_t whole) { CALL(op, (tensor, scalar, tensor *), T(a), number(b, whole)); }
int64_t kh_torch_number_first(name op, double a, uint8_t whole, int64_t b) { CALL(op, (scalar, tensor, tensor *), number(a, whole), T(b)); }
int64_t kh_torch_two_number(name op, int64_t a, int64_t b, double c, uint8_t whole) { CALL(op, (tensor, tensor, scalar, tensor *), T(a), T(b), number(c, whole)); }
int64_t kh_torch_clamp(int64_t a, uint8_t bounded, double low, double high) {
  scalar l = number(low, 0), h = number(high, 0);
  CALL("clamp", (tensor, scalar *, scalar *, tensor *), T(a), bounded & 1 ? &l : NULL, bounded & 2 ? &h : NULL);
}
int64_t kh_torch_dims(name op, int64_t a, const int64_t *dims, size_t n) { CALL(op, (tensor, const int64_t *, int64_t, tensor *), T(a), dims, (int64_t)n); }
int64_t kh_torch_dims_flag(name op, int64_t a, const int64_t *dims, size_t n, int32_t flag) { CALL(op, (tensor, const int64_t *, int64_t, int32_t, tensor *), T(a), dims, (int64_t)n, flag); }
int64_t kh_torch_int(name op, int64_t a, int64_t b) { CALL(op, (tensor, int64_t, tensor *), T(a), b); }
int64_t kh_torch_ints(name op, int64_t a, int64_t b, int64_t c) { CALL(op, (tensor, int64_t, int64_t, tensor *), T(a), b, c); }
int64_t kh_torch_int_flag(name op, int64_t a, int64_t b, int32_t flag) { CALL(op, (tensor, int64_t, int32_t, tensor *), T(a), b, flag); }
int64_t kh_torch_narrow(int64_t a, int64_t dim, int64_t start, int64_t length) { CALL("narrow", (tensor, int64_t, int64_t, int64_t, tensor *), T(a), dim, start, length); }
int64_t kh_torch_slice(int64_t a, int64_t dim, int64_t start, int64_t end, int64_t step) { CALL("slice_Tensor", (tensor, int64_t, int64_t *, int64_t *, int64_t, tensor *), T(a), dim, &start, &end, step); }
int64_t kh_torch_repeat_interleave(int64_t a, int64_t repeats, int64_t dim) { CALL("repeat_interleave_self_int", (tensor, int64_t, int64_t *, int64_t *, tensor *), T(a), repeats, &dim, NULL); }
int64_t kh_torch_index_select(int64_t a, int64_t dim, int64_t at) { CALL("index_select", (tensor, int64_t, tensor, tensor *), T(a), dim, T(at)); }
int64_t kh_torch_gather(int64_t a, int64_t dim, int64_t at) { CALL("gather", (tensor, int64_t, tensor, int32_t, tensor *), T(a), dim, T(at), 0); }
int64_t kh_torch_scatter(int64_t a, int64_t dim, int64_t at, int64_t from) { CALL("scatter_src", (tensor, int64_t, tensor, tensor, tensor *), T(a), dim, T(at), T(from)); }
int64_t kh_torch_scatter_number(int64_t a, int64_t dim, int64_t at, double value) { CALL("scatter_value", (tensor, int64_t, tensor, scalar, tensor *), T(a), dim, T(at), number(value, 0)); }
int64_t kh_torch_softmax(int64_t a, int64_t dim, int32_t kind) { CALL("softmax_int", (tensor, int64_t, int32_t *, tensor *), T(a), dim, kind < 0 ? NULL : &kind); }
int64_t kh_torch_argmax(int64_t a, int64_t dim, uint8_t whole, int32_t keep) { CALL("argmax", (tensor, int64_t *, int32_t, tensor *), T(a), whole ? NULL : &dim, keep); }
int64_t kh_torch_count(int64_t a) { CALL("count_nonzero", (tensor, int64_t *, tensor *), T(a), NULL); }
int64_t kh_torch_sum(int64_t a, int32_t kind) { CALL("sum", (tensor, int32_t *, tensor *), T(a), kind < 0 ? NULL : &kind); }
int64_t kh_torch_over(name op, int64_t a, const int64_t *dims, size_t n, int32_t keep) { CALL(op, (tensor, const int64_t **, int64_t, int32_t, int32_t *, tensor *), T(a), &dims, (int64_t)n, keep, NULL); }
int64_t kh_torch_cat(name op, const int64_t *all, size_t n, int64_t dim) { CALL(op, (const tensor *, int64_t, int64_t, tensor *), (const tensor *)all, (int64_t)n, dim); }
int64_t kh_torch_einsum(const char *equation, const int64_t *all, size_t n) { CALL("einsum", (const char *, const tensor *, int64_t, const int64_t **, int64_t, tensor *), equation, (const tensor *)all, (int64_t)n, NULL, 0); }
int64_t kh_torch_text(name op, int64_t a, const char *mode) { CALL(op, (tensor, const char *, tensor *), T(a), mode); }
int64_t kh_torch_pad(int64_t a, const int64_t *pad, size_t n, const char *mode) { CALL("pad", (tensor, const int64_t *, int64_t, const char *, double *, tensor *), T(a), pad, (int64_t)n, mode, NULL); }
int64_t kh_torch_constant_pad(int64_t a, const int64_t *pad, size_t n, double value) { CALL("constant_pad_nd", (tensor, const int64_t *, int64_t, scalar, tensor *), T(a), pad, (int64_t)n, number(value, 0)); }
int64_t kh_torch_resample(name op, int64_t a, int64_t h, int64_t w, int32_t corners) {
  int64_t size[] = {h, w};
  CALL(op, (tensor, const int64_t *, int64_t, int32_t, double *, double *, tensor *), T(a), size, 2, corners, NULL, NULL);
}
int64_t kh_torch_grid_sample(int64_t a, int64_t grid) { CALL("grid_sampler_2d", (tensor, tensor, int64_t, int64_t, int32_t, tensor *), T(a), T(grid), 0, 0, 0); }
int64_t kh_torch_fft(name op, int64_t a, const int64_t *size, size_t sizes, const int64_t *dims, size_t n, const char *norm) {
  CALL(op, (tensor, const int64_t **, int64_t, const int64_t **, int64_t, const char **, tensor *), T(a), sizes ? &size : NULL, (int64_t)sizes, &dims, (int64_t)n, &norm);
}
int64_t kh_torch_pool(name op, int64_t a, int64_t kernel, int64_t stride, int64_t padding) {
  int64_t k[] = {kernel, kernel}, s[] = {stride, stride}, p[] = {padding, padding}, d[] = {1, 1};
  if (!strcmp(op, "max_pool2d"))
    CALL(op, (tensor, const int64_t *, int64_t, const int64_t *, int64_t, const int64_t *, int64_t, const int64_t *, int64_t, int32_t, tensor *), T(a), k, 2, s, 2, p, 2, d, 2, 0);
  CALL(op, (tensor, const int64_t *, int64_t, const int64_t *, int64_t, const int64_t *, int64_t, int32_t, int32_t, int64_t *, tensor *), T(a), k, 2, s, 2, p, 2, 0, 1, NULL);
}

/* The layers. An absent weight is 0. */
int64_t kh_torch_linear(int64_t x, int64_t w, int64_t b) { tensor bias = T(b); CALL("linear", (tensor, tensor, tensor *, tensor *), T(x), T(w), b ? &bias : NULL); }
int64_t kh_torch_conv(int64_t x, int64_t w, int64_t b, int64_t stride, int64_t padding, int64_t dilation, int64_t groups) {
  tensor bias = T(b);
  int64_t s[] = {stride, stride}, p[] = {padding, padding}, d[] = {dilation, dilation};
  CALL("conv2d", (tensor, tensor, tensor *, const int64_t *, int64_t, const int64_t *, int64_t, const int64_t *, int64_t, int64_t, tensor *), T(x), T(w), b ? &bias : NULL, s, 2, p, 2, d, 2, groups);
}
int64_t kh_torch_conv_transpose(int64_t x, int64_t w, int64_t b, int64_t stride, int64_t padding, int64_t extra) {
  tensor bias = T(b);
  int64_t s[] = {stride, stride}, p[] = {padding, padding}, o[] = {extra, extra}, d[] = {1, 1};
  CALL("conv_transpose2d_input", (tensor, tensor, tensor *, const int64_t *, int64_t, const int64_t *, int64_t, const int64_t *, int64_t, int64_t, const int64_t *, int64_t, tensor *), T(x), T(w), b ? &bias : NULL, s, 2, p, 2, o, 2, 1, d, 2);
}
int64_t kh_torch_layer_norm(int64_t x, const int64_t *shape, size_t n, int64_t w, int64_t b, double eps) {
  tensor weight = T(w), bias = T(b);
  CALL("layer_norm", (tensor, const int64_t *, int64_t, tensor *, tensor *, double, int32_t, tensor *), T(x), shape, (int64_t)n, w ? &weight : NULL, b ? &bias : NULL, eps, 1);
}
int64_t kh_torch_rms_norm(int64_t x, const int64_t *shape, size_t n, int64_t w, double eps) {
  tensor weight = T(w);
  CALL("rms_norm", (tensor, const int64_t *, int64_t, tensor *, double *, tensor *), T(x), shape, (int64_t)n, w ? &weight : NULL, &eps);
}
int64_t kh_torch_batch_norm(int64_t x, int64_t w, int64_t b, int64_t mean, int64_t var, double eps) {
  tensor weight = T(w), bias = T(b), m = T(mean), v = T(var);
  int64_t cudnn = 0;
  int32_t (*setting)(int32_t, int64_t *) = find(aten, "aten_setting");
  if (setting) check(setting(2, &cudnn));
  CALL("batch_norm", (tensor, tensor *, tensor *, tensor *, tensor *, int32_t, double, double, int32_t, tensor *), T(x), w ? &weight : NULL, b ? &bias : NULL, &m, &v, 0, 0.1, eps, cudnn != 0);
}
int64_t kh_torch_embedding(int64_t w, int64_t at) { CALL("embedding", (tensor, tensor, int64_t, int32_t, int32_t, tensor *), T(w), T(at), -1, 0, 0); }
int64_t kh_torch_attention(int64_t q, int64_t k, int64_t v, int64_t mask, int32_t causal) {
  tensor m = T(mask);
  /* Fewer key and value heads than queries make it grouped-query attention. */
  int32_t grouped = kh_torch_size(q, 1) != kh_torch_size(k, 1);
  CALL("scaled_dot_product_attention", (tensor, tensor, tensor, tensor *, double, int32_t, double *, int32_t, tensor *), T(q), T(k), T(v), mask ? &m : NULL, 0.0, causal, NULL, grouped);
}
/* Whether that attention would fall back to the one that holds the whole score matrix. */
uint8_t kh_torch_attention_is_plain(int64_t q, int64_t k, int64_t v) {
  if (run.failed) return 0;
  int32_t (*f)(tensor, tensor, tensor, tensor *, double, int32_t, double *, int32_t, int64_t *) = operator_of("_fused_sdp_choice");
  int64_t choice = 1;
  if (f) check(f(T(q), T(k), T(v), NULL, 0.0, 0, NULL, 0, &choice));
  return choice == 0;
}

/* Whether libtorch convolves this tensor on a GPU by unfolding it whole: its cuDNN switch, which ROCm reads too, is off. */
uint8_t kh_torch_unfolds(int64_t x) {
  int64_t cudnn = 1;
  int32_t (*setting)(int32_t, int64_t *) = find(aten, "aten_setting");
  if (run.failed || !setting) return 0;
  check(setting(2, &cudnn));
  return kh_torch_device(x) == 1 && !cudnn;
}

/* New tensors. */
#define NEW int32_t *, int32_t *, int32_t *, int32_t, int32_t *
int64_t kh_torch_full(const int64_t *size, size_t n, double value, int32_t kind, int32_t device, int32_t index) {
  CALL("full", (const int64_t *, int64_t, scalar, NEW, tensor *), size, (int64_t)n, number(value, 0), &kind, NULL, &device, index, NULL);
}
int64_t kh_torch_zeros(const int64_t *size, size_t n, int32_t kind, int32_t device, int32_t index) {
  CALL("zeros", (const int64_t *, int64_t, NEW, tensor *), size, (int64_t)n, &kind, NULL, &device, index, NULL);
}
int64_t kh_torch_arange(int64_t start, int64_t end, int64_t step, int32_t kind, int32_t device, int32_t index) {
  CALL("arange_start_step", (scalar, scalar, scalar, NEW, tensor *), number(start, 1), number(end, 1), number(step, 1), &kind, NULL, &device, index, NULL);
}
int64_t kh_torch_linspace(double start, double end, int64_t steps, int32_t kind, int32_t device, int32_t index) {
  CALL("linspace", (scalar, scalar, int64_t, NEW, tensor *), number(start, 0), number(end, 0), steps, &kind, NULL, &device, index, NULL);
}
int64_t kh_torch_to(int64_t a, int32_t kind, int32_t device, int32_t index) {
  CALL("to_device", (tensor, int32_t, int32_t, int32_t, int32_t, int32_t, int32_t *, tensor *), T(a), device, index, kind, 0, 0, NULL);
}
int64_t kh_torch_to_kind(int64_t a, int32_t kind) { CALL("to_dtype", (tensor, int32_t, int32_t, int32_t, int32_t *, tensor *), T(a), kind, 0, 0, NULL); }
int64_t kh_torch_clone(int64_t a) { CALL("clone", (tensor, int32_t *, tensor *), T(a), NULL); }
int64_t kh_torch_contiguous(int64_t a) { CALL("contiguous", (tensor, int32_t, tensor *), T(a), 0); }
/* In place, for a tensor the run made. */
void kh_torch_copy(int64_t to, int64_t from) {
  if (run.failed) return;
  int32_t (*f)(tensor, tensor, int32_t) = operator_of("copy_");
  if (f) check(f(T(to), T(from), 0));
}
void kh_torch_index_copy(int64_t to, int64_t dim, int64_t at, int64_t from) {
  if (run.failed) return;
  int32_t (*f)(tensor, int64_t, tensor, tensor) = operator_of("index_copy_");
  if (f) check(f(T(to), dim, T(at), T(from)));
}

/* Operators with several results, given one after another. */
static int64_t several(int32_t code, tensor *all, int64_t n) {
  kh_result *r = kh_result_new();
  check(code);
  void (*done)(void *) = find(aten, "aten_free");
  if (!run.failed) for (int64_t i = 0; i < n; i++) kh_put_i64(r, held(all[i]));
  if (done && all) done(all);
  return kh_done(r);
}
int64_t kh_torch_parts(name op, int64_t a, int64_t n, int64_t dim) {
  int32_t (*f)(tensor, int64_t, int64_t, tensor **, int64_t *) = run.failed ? NULL : operator_of(op);
  tensor *all = NULL;
  int64_t count = 0;
  int32_t code = f ? f(T(a), n, dim, &all, &count) : 0;
  return several(code, all, count);
}
int64_t kh_torch_unbind(int64_t a, int64_t dim) {
  int32_t (*f)(tensor, int64_t, tensor **, int64_t *) = run.failed ? NULL : operator_of("unbind_int");
  tensor *all = NULL;
  int64_t count = 0;
  int32_t code = f ? f(T(a), dim, &all, &count) : 0;
  return several(code, all, count);
}
int64_t kh_torch_split(int64_t a, const int64_t *sizes, size_t n, int64_t dim) {
  int32_t (*f)(tensor, const int64_t *, int64_t, int64_t, tensor **, int64_t *) = run.failed ? NULL : operator_of("split_with_sizes");
  tensor *all = NULL;
  int64_t count = 0;
  int32_t code = f ? f(T(a), sizes, (int64_t)n, dim, &all, &count) : 0;
  return several(code, all, count);
}
int64_t kh_torch_meshgrid(int64_t a, int64_t b) {
  int32_t (*f)(const tensor *, int64_t, const char *, tensor **, int64_t *) = run.failed ? NULL : operator_of("meshgrid_indexing");
  tensor both[] = {T(a), T(b)}, *all = NULL;
  int64_t count = 0;
  int32_t code = f ? f(both, 2, "ij", &all, &count) : 0;
  return several(code, all, count);
}
/* The values, then their indices. */
static int64_t pair(int32_t code, tensor values, tensor indices) {
  kh_result *r = kh_result_new();
  check(code);
  if (!run.failed) { kh_put_i64(r, held(values)); kh_put_i64(r, held(indices)); }
  return kh_done(r);
}
int64_t kh_torch_max_over(int64_t a, int64_t dim, int32_t keep) {
  int32_t (*f)(tensor, int64_t, int32_t, tensor *, tensor *) = run.failed ? NULL : operator_of("max_dim");
  tensor values = NULL, indices = NULL;
  int32_t code = f ? f(T(a), dim, keep, &values, &indices) : 0;
  return pair(code, values, indices);
}
int64_t kh_torch_topk(int64_t a, int64_t k, int64_t dim) {
  int32_t (*f)(tensor, int64_t, int64_t, int32_t, int32_t, tensor *, tensor *) = run.failed ? NULL : operator_of("topk");
  tensor values = NULL, indices = NULL;
  int32_t code = f ? f(T(a), k, dim, 1, 1, &values, &indices) : 0;
  return pair(code, values, indices);
}
