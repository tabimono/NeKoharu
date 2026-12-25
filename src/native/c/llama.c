/* llama.cpp, looked up by name in the libraries the runtime loads: a model with its context, projector, and drafter, and
 * Jinja, which its chat template is written in. A model decodes one sequence, sequence 0. */
#define _GNU_SOURCE
#include "result.h"
#include <dlfcn.h>
#include <pthread.h>
#include <llama/gguf.h>
#include <llama/llama.h>
#include <llama/mtmd-helper.h>
#include <llama/mtmd.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* The wrapped speculative calls take the batch of the older API. */
#pragma clang diagnostic ignored "-Wdeprecated-declarations"

/* What koharu-rs/llama's wrapper_common.h adds to libllama-common. */
struct llama_rs_mtp_speculative;
int llama_rs_fit_params(const char *, struct llama_model_params *, struct llama_context_params *, float *, struct llama_model_tensor_buft_override *,
                        size_t *, uint32_t, const void *, enum ggml_log_level);
struct llama_rs_mtp_speculative *llama_rs_mtp_speculative_init(struct llama_context *, struct llama_context *, int32_t, int32_t, float);
void llama_rs_mtp_speculative_free(struct llama_rs_mtp_speculative *);
int llama_rs_mtp_speculative_begin(struct llama_rs_mtp_speculative *, const llama_token *, size_t);
int llama_rs_mtp_speculative_process(struct llama_rs_mtp_speculative *, const struct llama_batch *);
int llama_rs_mtp_speculative_draft(struct llama_rs_mtp_speculative *, llama_pos, llama_token, const llama_token *, size_t, llama_token *, size_t, size_t *);
int llama_rs_mtp_speculative_accept(struct llama_rs_mtp_speculative *, uint16_t);
char *kh_jinja_render(const char *source, const char *vars, int *failed);

#define LLAMA(X) \
  X(ggml_backend_dev_count) X(ggml_backend_dev_get) X(ggml_backend_dev_memory) X(ggml_backend_dev_get_props) X(ggml_backend_reg_name) \
  X(gguf_init_from_file) X(gguf_find_tensor) X(gguf_free) \
  X(llama_backend_init) X(llama_log_set) X(llama_max_devices) X(llama_max_tensor_buft_overrides) X(llama_model_default_params) \
  X(llama_context_default_params) X(llama_model_load_from_file) X(llama_model_free) X(llama_init_from_model) X(llama_free) \
  X(llama_model_get_vocab) X(llama_model_chat_template) X(llama_model_is_recurrent) X(llama_model_is_hybrid) X(llama_model_n_swa) \
  X(llama_model_n_layer) X(llama_model_n_layer_nextn) X(llama_vocab_n_tokens) X(llama_vocab_bos) X(llama_vocab_eos) X(llama_vocab_get_add_bos) \
  X(llama_vocab_is_eog) X(llama_token_to_piece) X(llama_tokenize) X(llama_batch_init) X(llama_batch_free) X(llama_decode) X(llama_get_logits_ith) \
  X(llama_n_ubatch) X(llama_get_memory) X(llama_memory_seq_rm) X(llama_memory_seq_pos_min) X(llama_state_seq_get_size_ext) \
  X(llama_state_seq_get_data_ext) X(llama_state_seq_set_data_ext) X(llama_sampler_chain_default_params) X(llama_sampler_chain_init) \
  X(llama_sampler_chain_add) X(llama_sampler_init_penalties) X(llama_sampler_init_greedy) X(llama_sampler_init_top_k) X(llama_sampler_init_top_p) \
  X(llama_sampler_init_min_p) X(llama_sampler_init_temp) X(llama_sampler_init_dist) X(llama_sampler_accept) X(llama_sampler_apply) \
  X(llama_sampler_sample) X(llama_sampler_free)
#define COMMON(X) \
  X(llama_rs_fit_params) X(llama_rs_mtp_speculative_init) X(llama_rs_mtp_speculative_free) X(llama_rs_mtp_speculative_begin) \
  X(llama_rs_mtp_speculative_process) X(llama_rs_mtp_speculative_draft) X(llama_rs_mtp_speculative_accept)
#define MTMD(X) \
  X(mtmd_context_params_default) X(mtmd_init_from_file) X(mtmd_free) X(mtmd_support_vision) X(mtmd_decode_use_non_causal) X(mtmd_tokenize) \
  X(mtmd_bitmap_free) X(mtmd_input_chunks_init) X(mtmd_input_chunks_free) X(mtmd_input_chunks_size) X(mtmd_input_chunks_get) \
  X(mtmd_input_chunk_get_type) X(mtmd_input_chunk_get_tokens_text) X(mtmd_helper_init_opt_default) X(mtmd_helper_bitmap_init_from_buf) \
  X(mtmd_helper_get_n_tokens) X(mtmd_helper_eval_chunks) X(mtmd_helper_log_set)
static struct {
#define FIELD(f) __typeof__(&f) f;
  LLAMA(FIELD) COMMON(FIELD) MTMD(FIELD)
} at;

typedef struct {
  struct llama_model *model;
  const struct llama_vocab *vocab;
  struct llama_context *target, *draft;
  struct llama_rs_mtp_speculative *drafter;
  mtmd_context *eyes;
  mtmd_input_chunks *chunks;
  struct llama_batch batch;
  uint8_t *state;
  size_t state_n;
  int32_t threads;
} llm;
enum { DRAFTS = 3 };

/* The last error llama.cpp logged, which says more than its calls' answers. */
static _Thread_local char said[512];
static void log_line(enum ggml_log_level level, const char *text, void *data) {
  (void)data;
  if (level == GGML_LOG_LEVEL_ERROR) snprintf(said, sizeof said, "%s", text);
}
static int64_t failed(const char *what) {
  char message[1024];
  size_t n = strlen(said);
  while (n && said[n - 1] == '\n') said[--n] = 0;
  snprintf(message, sizeof message, n ? "%s: %s" : "%s", what, said);
  said[0] = 0;
  return kh_fail(kh_result_new(), 1, message);
}

/* The libraries, already found on disk; loaded once for the life of the process. */
static int64_t load_libraries(const char *llama, const char *common, const char *mtmd) {
  void *library;
#define FIND(f) if (!(at.f = (__typeof__(at.f))dlsym(library, #f))) return kh_fail(kh_result_new(), 1, "llama.cpp has no " #f);
  if (!(library = dlopen(llama, RTLD_NOW | RTLD_LOCAL))) return kh_fail(kh_result_new(), 1, dlerror());
  LLAMA(FIND)
  if (!(library = dlopen(common, RTLD_NOW | RTLD_LOCAL))) return kh_fail(kh_result_new(), 1, dlerror());
  COMMON(FIND)
  if (!(library = dlopen(mtmd, RTLD_NOW | RTLD_LOCAL))) return kh_fail(kh_result_new(), 1, dlerror());
  MTMD(FIND)
  at.llama_log_set(log_line, NULL);
  at.mtmd_helper_log_set(log_line, NULL);
  at.llama_backend_init();
  return 0;
}
/* Once for the process, whichever threads ask. */
int64_t kh_llama_open(const char *llama, const char *common, const char *mtmd) {
  static pthread_mutex_t opening = PTHREAD_MUTEX_INITIALIZER;
  static bool opened;
  int64_t failed = 0;
  pthread_mutex_lock(&opening);
  if (!opened) opened = !(failed = load_libraries(llama, common, mtmd));
  pthread_mutex_unlock(&opening);
  return failed;
}
/* Each device ggml has: its backend, name, description, type, and free and total memory. */
int64_t kh_llama_devices(void) {
  kh_result *r = kh_result_new();
  for (size_t i = 0; i < at.ggml_backend_dev_count(); i++) {
    struct ggml_backend_dev_props p;
    ggml_backend_dev_t device = at.ggml_backend_dev_get(i);
    at.ggml_backend_dev_get_props(device, &p);
    kh_put_text(r, p.name, strlen(p.name));
    kh_put_text(r, p.description, strlen(p.description));
    kh_put_u32(r, (uint32_t)p.type);
    kh_put_i64(r, (int64_t)p.memory_free);
    kh_put_i64(r, (int64_t)p.memory_total);
  }
  return kh_done(r);
}
int64_t kh_llama_free_memory(int32_t device) {
  size_t free = 0, total = 0;
  at.ggml_backend_dev_memory(at.ggml_backend_dev_get((size_t)device), &free, &total);
  return (int64_t)free;
}

static struct llama_context_params context_params(int32_t context, int32_t batch, int32_t ubatch, int32_t threads) {
  struct llama_context_params p = at.llama_context_default_params();
  p.n_ctx = (uint32_t)context;
  p.n_seq_max = 1;
  p.kv_unified = false;
  p.swa_full = false;
  p.n_batch = (uint32_t)batch;
  p.n_ubatch = (uint32_t)ubatch;
  p.n_threads = p.n_threads_batch = threads;
  return p;
}
/* Loads a model onto `device`, fitted to leave `margin` bytes free there, and gives it and the context fit found room for,
 * which it measured with a context of `batch` and `ubatch`. */
int64_t kh_llama_load(const char *path, int32_t device, int64_t margin, int32_t least, int32_t batch, int32_t ubatch, int32_t threads) {
  said[0] = 0;
  if (device < 0 || (size_t)device >= at.ggml_backend_dev_count()) return kh_fail(kh_result_new(), 1, "no such device");
  size_t devices = at.llama_max_devices(), overrides = at.llama_max_tensor_buft_overrides() + 1;
  ggml_backend_dev_t on[] = {at.ggml_backend_dev_get((size_t)device), NULL};
  float *split = calloc(devices, sizeof *split);
  struct llama_model_tensor_buft_override *moved = calloc(overrides, sizeof *moved);
  size_t *margins = calloc(devices, sizeof *margins);
  if (!split || !moved || !margins) abort();
  for (size_t i = 0; i < devices; i++) margins[i] = (size_t)margin;
  struct llama_model_params p = at.llama_model_default_params();
  p.devices = on;
  p.load_mtp = true;
  struct llama_context_params c = context_params(0, batch, ubatch, threads);
  int fit = at.llama_rs_fit_params(path, &p, &c, split, moved, margins, (uint32_t)least, NULL, GGML_LOG_LEVEL_WARN);
  struct llama_model *model = NULL;
  int64_t answer;
  if (fit) answer = failed("the model doesn't fit in free memory");
  else if (!(model = at.llama_model_load_from_file(path, p))) answer = failed("couldn't load the model");
  else {
    llm *m = calloc(1, sizeof *m);
    if (!m) abort();
    m->model = model;
    m->vocab = at.llama_model_get_vocab(model);
    m->batch = at.llama_batch_init(batch, 0, 1);
    m->threads = threads;
    kh_result *r = kh_result_new();
    kh_put_i64(r, (int64_t)(intptr_t)m);
    kh_put_i64(r, c.n_ctx);
    answer = kh_done(r);
  }
  free(split);
  free(moved);
  free(margins);
  return answer;
}
static void close_context(llm *m) {
  if (m->drafter) at.llama_rs_mtp_speculative_free(m->drafter);
  if (m->draft) at.llama_free(m->draft);
  if (m->target) at.llama_free(m->target);
  m->drafter = NULL;
  m->draft = m->target = NULL;
}
void kh_llama_close(llm *m) {
  close_context(m);
  if (m->chunks) at.mtmd_input_chunks_free(m->chunks);
  if (m->eyes) at.mtmd_free(m->eyes);
  at.llama_batch_free(m->batch);
  at.llama_model_free(m->model);
  free(m->state);
  free(m);
}

static void put_piece(kh_result *r, llm *m, llama_token token, bool special) {
  char small[256], *text = small;
  int32_t n = token < 0 ? 0 : at.llama_token_to_piece(m->vocab, token, small, sizeof small, 0, special);
  if (n < 0) {
    text = malloc((size_t)-n);
    if (!text) abort();
    n = at.llama_token_to_piece(m->vocab, token, text, -n, 0, special);
  }
  kh_put_text(r, text, n < 0 ? 0 : (size_t)n);
  if (text != small) free(text);
}
/* What the model's file says: whether its state is recurrent, its sliding window, whether tokenizing adds BOS, the texts of BOS
 * and EOS, and its chat template. */
int64_t kh_llama_facts(llm *m) {
  kh_result *r = kh_result_new();
  kh_put_u8(r, at.llama_model_is_recurrent(m->model) || at.llama_model_is_hybrid(m->model));
  kh_put_u32(r, (uint32_t)at.llama_model_n_swa(m->model));
  kh_put_u8(r, at.llama_vocab_get_add_bos(m->vocab));
  put_piece(r, m, at.llama_vocab_bos(m->vocab), true);
  put_piece(r, m, at.llama_vocab_eos(m->vocab), true);
  const char *template = at.llama_model_chat_template(m->model, NULL);
  kh_put_text(r, template ? template : "", template ? strlen(template) : 0);
  return kh_done(r);
}
/* Whether the file holds the multi-token-prediction layers the model declares, for a drafter. */
uint8_t kh_llama_drafts(llm *m, const char *path) {
  if (at.llama_model_n_layer_nextn(m->model) <= 0) return 0;
  struct gguf_context *file = at.gguf_init_from_file(path, (struct gguf_init_params){.no_alloc = true});
  if (!file) return 0;
  char name[64];
  snprintf(name, sizeof name, "blk.%d.nextn.eh_proj.weight", at.llama_model_n_layer(m->model));
  bool found = at.gguf_find_tensor(file, name) >= 0;
  at.gguf_free(file);
  return found;
}
/* Loads the vision projector; the result says whether it decodes an image without a causal mask. */
int64_t kh_llama_projector(llm *m, const char *path) {
  said[0] = 0;
  struct mtmd_context_params p = at.mtmd_context_params_default();
  p.use_gpu = true;
  p.print_timings = false;
  m->eyes = at.mtmd_init_from_file(path, m->model, p);
  if (!m->eyes) return failed("couldn't load the projector");
  if (!at.mtmd_support_vision(m->eyes)) return failed("the projector reads no images");
  kh_result *r = kh_result_new();
  kh_put_u8(r, at.mtmd_decode_use_non_causal(m->eyes, NULL));
  return kh_done(r);
}
/* Makes the context, in place of one made before, and with `drafts` the drafter over it: a context of the MTP type that shares
 * the target's memory and outputs one token a step, while the target keeps a snapshot for each drafted token to roll back.
 * Drafting only saves time, so without a draft context the target decodes a token at a time. */
int64_t kh_llama_context(llm *m, int32_t context, int32_t batch, int32_t ubatch, uint8_t drafts) {
  said[0] = 0;
  close_context(m);
  struct llama_context_params p = context_params(context, batch, ubatch, m->threads), t = p;
  if (drafts) t.n_rs_seq = DRAFTS;
  m->target = at.llama_init_from_model(m->model, t);
  if (!m->target) return failed("couldn't create the llama.cpp context");
  if (!drafts) return 0;
  p.ctx_type = LLAMA_CONTEXT_TYPE_MTP;
  p.n_rs_seq = 0;
  p.n_outputs_max = p.n_outputs_max_per_seq = 1;
  p.ctx_other = m->target;
  m->draft = at.llama_init_from_model(m->model, p);
  if (!m->draft) return 0;
  m->drafter = at.llama_rs_mtp_speculative_init(m->target, m->draft, DRAFTS, 0, 0.0f);
  return m->drafter ? 0 : failed("couldn't start drafting with the MTP layers");
}
uint8_t kh_llama_drafting(llm *m) { return m->drafter != NULL; }
int32_t kh_llama_ubatch(llm *m) { return (int32_t)at.llama_n_ubatch(m->target); }

int64_t kh_llama_tokens(llm *m, const uint8_t *text, size_t n) {
  int32_t cap = (int32_t)n / 2 + 16;
  llama_token *tokens = NULL;
  for (;;) {
    tokens = realloc(tokens, (size_t)cap * sizeof *tokens);
    if (!tokens) abort();
    int32_t count = at.llama_tokenize(m->vocab, (const char *)text, (int32_t)n, tokens, cap, true, true);
    if (count == INT32_MIN) { free(tokens); return kh_fail(kh_result_new(), 1, "the prompt is too long"); }
    if (count < 0) { cap = -count; continue; }
    kh_result *r = kh_result_new();
    kh_put(r, tokens, (size_t)count * sizeof *tokens);
    free(tokens);
    return kh_done(r);
  }
}
int64_t kh_llama_piece(llm *m, int32_t token) {
  kh_result *r = kh_result_new();
  put_piece(r, m, token, true);
  return kh_done(r);
}
uint8_t kh_llama_ends(llm *m, int32_t token) { return at.llama_vocab_is_eog(m->vocab, token); }
/* Every token's text, empty for a special one, and whether it ends a reply. */
int64_t kh_llama_pieces(llm *m) {
  kh_result *r = kh_result_new();
  for (int32_t i = 0, n = at.llama_vocab_n_tokens(m->vocab); i < n; i++) {
    put_piece(r, m, i, false);
    kh_put_u8(r, at.llama_vocab_is_eog(m->vocab, i));
  }
  return kh_done(r);
}

/* Reads a prompt from its first image on, `images` each after its length, for `kh_llama_look` to decode; gives the tokens it
 * takes, then its text's. */
int64_t kh_llama_images(llm *m, const uint8_t *text, size_t n, const uint8_t *images, size_t bytes) {
  said[0] = 0;
  if (!m->eyes) return kh_fail(kh_result_new(), 1, "this model reads no images");
  mtmd_bitmap *seen[64];
  size_t count = 0;
  int32_t code = 0;
  for (size_t i = 0; i + 4 <= bytes && !code;) {
    uint32_t size;
    memcpy(&size, images + i, 4);
    if (count == 64 || size > bytes - i - 4) { code = 3; break; }
    seen[count] = at.mtmd_helper_bitmap_init_from_buf(m->eyes, images + i + 4, size, false, at.mtmd_helper_init_opt_default()).bitmap;
    if (seen[count]) count++; else code = 3;
    i += 4 + (size_t)size;
  }
  if (m->chunks) at.mtmd_input_chunks_free(m->chunks);
  m->chunks = at.mtmd_input_chunks_init();
  if (!code) {
    char *whole = strndup((const char *)text, n);
    mtmd_input_text input = {.text = whole, .text_len = n, .add_special = false, .parse_special = true};
    code = at.mtmd_tokenize(m->eyes, m->chunks, &input, (const mtmd_bitmap *const *)seen, count);
    free(whole);
  }
  while (count) at.mtmd_bitmap_free(seen[--count]);
  if (code) return failed(code == 1 ? "the prompt hasn't a place for each image" : "couldn't read an image");
  kh_result *r = kh_result_new();
  kh_put_i64(r, (int64_t)at.mtmd_helper_get_n_tokens(m->chunks));
  for (size_t i = 0; i < at.mtmd_input_chunks_size(m->chunks); i++) {
    const mtmd_input_chunk *chunk = at.mtmd_input_chunks_get(m->chunks, i);
    size_t tokens = 0;
    if (at.mtmd_input_chunk_get_type(chunk) != MTMD_INPUT_CHUNK_TYPE_TEXT) continue;
    const llama_token *own = at.mtmd_input_chunk_get_tokens_text(chunk, &tokens);
    kh_put(r, own, tokens * sizeof *own);
  }
  return kh_done(r);
}
/* Decodes what `kh_llama_images` read after `position`, with logits for its last token; gives the position after it. */
int64_t kh_llama_look(llm *m, int32_t position, int32_t batch) {
  said[0] = 0;
  llama_pos after = 0;
  int32_t code = at.mtmd_helper_eval_chunks(m->eyes, m->target, m->chunks, position, 0, batch, true, &after);
  at.mtmd_input_chunks_free(m->chunks);
  m->chunks = NULL;
  if (code) return failed("couldn't decode an image");
  kh_result *r = kh_result_new();
  kh_put_i64(r, after);
  return kh_done(r);
}

/* Decodes `tokens` from `position` on, with logits for none of them (0), the last (1), or each (2). The drafter follows with
 * `follow`. */
int64_t kh_llama_decode(llm *m, const int32_t *tokens, size_t n, int32_t position, uint8_t logits, uint8_t follow) {
  said[0] = 0;
  struct llama_batch *b = &m->batch;
  b->n_tokens = (int32_t)n;
  for (size_t i = 0; i < n; i++) {
    b->token[i] = tokens[i];
    b->pos[i] = position + (int32_t)i;
    b->n_seq_id[i] = 1;
    b->seq_id[i][0] = 0;
    b->logits[i] = logits == 2 || (logits == 1 && i + 1 == n);
  }
  int32_t code = at.llama_decode(m->target, *b);
  if (code) return failed(code == 1 ? "the context has no room for the batch" : "llama.cpp couldn't decode");
  if (follow && m->drafter && at.llama_rs_mtp_speculative_process(m->drafter, b)) return failed("the drafter couldn't decode");
  return 0;
}
/* Cuts what's held back to `from` positions in the drafter's cache, and with `both` the target's; 0 when it can't be. */
uint8_t kh_llama_cut(llm *m, int32_t from, uint8_t both) {
  bool target = !both || at.llama_memory_seq_rm(at.llama_get_memory(m->target), 0, from, -1);
  bool draft = !m->drafter || at.llama_memory_seq_rm(at.llama_get_memory(m->draft), 0, from, -1);
  return target && draft;
}
int32_t kh_llama_first_held(llm *m) { return at.llama_memory_seq_pos_min(at.llama_get_memory(m->target), 0); }
/* Keeps the recurrent state and sliding window as they are now, in place of those kept before, or goes back to them. */
uint8_t kh_llama_keep(llm *m) {
  m->state_n = at.llama_state_seq_get_size_ext(m->target, 0, LLAMA_STATE_SEQ_FLAGS_PARTIAL_ONLY);
  m->state = realloc(m->state, m->state_n ? m->state_n : 1);
  if (!m->state) abort();
  return at.llama_state_seq_get_data_ext(m->target, m->state, m->state_n, 0, LLAMA_STATE_SEQ_FLAGS_PARTIAL_ONLY) == m->state_n;
}
uint8_t kh_llama_go_back(llm *m) {
  return m->state && at.llama_state_seq_set_data_ext(m->target, m->state, m->state_n, 0, LLAMA_STATE_SEQ_FLAGS_PARTIAL_ONLY) == m->state_n;
}

int64_t kh_llama_draft_begin(llm *m, const int32_t *tokens, size_t n) {
  return at.llama_rs_mtp_speculative_begin(m->drafter, tokens, n) ? failed("couldn't start drafting") : 0;
}
/* The tokens the drafter guesses follow `last`, which goes at `position` after `held`. */
int64_t kh_llama_draft(llm *m, int32_t position, int32_t last, const int32_t *held, size_t n) {
  llama_token guessed[DRAFTS];
  size_t count = 0;
  if (at.llama_rs_mtp_speculative_draft(m->drafter, position, last, held, n, guessed, DRAFTS, &count)) return failed("couldn't draft");
  kh_result *r = kh_result_new();
  kh_put(r, guessed, count * sizeof *guessed);
  return kh_done(r);
}
int64_t kh_llama_draft_accept(llm *m, int32_t n) { return at.llama_rs_mtp_speculative_accept(m->drafter, (uint16_t)n) ? failed("couldn't draft on") : 0; }

/* The token with the highest logit at the batch's output `index`, the first of equals. */
int32_t kh_llama_best(llm *m, int32_t index) {
  const float *logits = at.llama_get_logits_ith(m->target, index);
  int32_t best = 0, n = at.llama_vocab_n_tokens(m->vocab);
  for (int32_t i = 1; i < n; i++) if (logits[i] > logits[best]) best = i;
  return best;
}
/* The same, of the tokens `mask` has set. */
int32_t kh_llama_best_of(llm *m, int32_t index, const uint8_t *mask, size_t n) {
  const float *logits = at.llama_get_logits_ith(m->target, index);
  int32_t best = -1;
  for (size_t i = 0; i < n; i++) if (mask[i] && (best < 0 || logits[i] > logits[best])) best = (int32_t)i;
  return best;
}
/* llama.cpp's samplers in their order; an unset setting, below 0, leaves its own out. */
int64_t kh_llama_sampler(int32_t last, float repeat, float frequency, float presence, float temperature, int32_t top_k, float top_p, float min_p, int64_t seed, llm *m) {
  struct llama_sampler *s = at.llama_sampler_chain_init(at.llama_sampler_chain_default_params());
  if (repeat != 1 || frequency != 0 || presence != 0)
    at.llama_sampler_chain_add(s, at.llama_sampler_init_penalties(at.llama_vocab_n_tokens(m->vocab), last, repeat, frequency, presence));
  if (temperature == 0) at.llama_sampler_chain_add(s, at.llama_sampler_init_greedy());
  else {
    if (top_k >= 0) at.llama_sampler_chain_add(s, at.llama_sampler_init_top_k(top_k));
    if (top_p >= 0) at.llama_sampler_chain_add(s, at.llama_sampler_init_top_p(top_p, 1));
    if (min_p >= 0) at.llama_sampler_chain_add(s, at.llama_sampler_init_min_p(min_p, 1));
    at.llama_sampler_chain_add(s, at.llama_sampler_init_temp(temperature));
    at.llama_sampler_chain_add(s, at.llama_sampler_init_dist(seed < 0 ? LLAMA_DEFAULT_SEED : (uint32_t)seed));
  }
  return (int64_t)(intptr_t)s;
}
void kh_llama_sampler_free(struct llama_sampler *s) { at.llama_sampler_free(s); }
void kh_llama_sampler_accept(struct llama_sampler *s, const int32_t *tokens, size_t n) {
  for (size_t i = 0; i < n; i++) at.llama_sampler_accept(s, tokens[i]);
}
/* Picks a token by the logits of output `index`, of those `mask` has set when it isn't empty, and accepts it. */
int32_t kh_llama_sample(llm *m, struct llama_sampler *s, int32_t index, const uint8_t *mask, size_t n) {
  if (!n) return at.llama_sampler_sample(s, m->target, index);
  const float *logits = at.llama_get_logits_ith(m->target, index);
  llama_token_data *each = malloc(n * sizeof *each);
  if (!each) abort();
  for (size_t i = 0; i < n; i++) each[i] = (llama_token_data){(llama_token)i, mask[i] ? logits[i] : -INFINITY, 0};
  llama_token_data_array all = {each, n, -1, false};
  at.llama_sampler_apply(s, &all);
  llama_token token = all.selected >= 0 ? each[all.selected].id : -1;
  free(each);
  if (token >= 0) at.llama_sampler_accept(s, token);
  return token;
}

/* `source`, a chat template, rendered with the JSON object `vars`. */
int64_t kh_llama_render(const char *source, const char *vars) {
  int wrong = 0;
  char *text = kh_jinja_render(source, vars, &wrong);
  kh_result *r = kh_result_new();
  int64_t answer;
  if (wrong || !text) answer = kh_fail(r, 1, text ? text : "couldn't render the chat template");
  else {
    kh_put(r, text, strlen(text));
    answer = kh_done(r);
  }
  free(text);
  return answer;
}

#ifndef _WIN32
/* How many cores the CPU has, not counting the threads that share one. */
int32_t kh_cores(void) {
  FILE *f = fopen("/proc/cpuinfo", "r");
  char line[256];
  int32_t seen[4096], n = 0, package = 0, core;
  while (f && fgets(line, sizeof line, f)) {
    sscanf(line, "physical id : %d", &package);
    if (sscanf(line, "core id : %d", &core) != 1) continue;
    int32_t key = package * 65536 + core, i = 0;
    while (i < n && seen[i] != key) i++;
    if (i == n && n < 4096) seen[n++] = key;
  }
  if (f) fclose(f);
  return n ? n : 1;
}
#endif
