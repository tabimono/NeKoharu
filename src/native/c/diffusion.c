/* stable-diffusion.cpp, looked up by name in the library the runtime loads: one edit model at a time redraws a picture. Its
 * header is copied verbatim from the release the runtime downloads. */
#define _GNU_SOURCE
#include "result.h"
#include "stable-diffusion.h"
#include <dlfcn.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define SD(X) \
  X(sd_get_last_error) X(sd_tensor_create) X(sd_tensor_free) X(sd_tensor_type) X(sd_tensor_rank) X(sd_tensor_dim) X(sd_tensor_byte_size) \
  X(sd_tensor_data) X(sd_ctx_opt_create) X(sd_img_gen_opt_create) X(sd_opt_free) X(sd_opt_set_bool) X(sd_opt_set_int) X(sd_opt_set_float) \
  X(sd_opt_set_string) X(sd_opt_set_tensors) X(sd_opt_set_floats) X(sd_opt_set_loras) X(sd_ctx_create) X(sd_ctx_free) X(sd_generate_image) \
  X(sd_ctx_supports_image_generation) X(sd_cancel_generation) X(sd_ctx_set_progress_callback) X(sd_result_get_image_count) \
  X(sd_result_get_image) X(sd_result_free) X(sd_set_log_callback) X(sd_list_devices)
static struct {
#define FIELD(f) __typeof__(&f) f;
  SD(FIELD)
} at;

/* What it warned of or failed on during this thread's generation: its own reason for one that failed partway names only the
 * step, such as encoding the prompt, and the log says why, such as the memory the step needed. */
static _Thread_local struct { bool on; char *text; } logged;
static void log_line(enum sd_log_level_t level, const char *text, void *data) {
  (void)data;
  if (!logged.on || !text || (level != SD_LOG_WARN && level != SD_LOG_ERROR)) return;
  int n = (int)strlen(text);
  while (n && strchr(" \r\n\t", text[n - 1])) n--;
  char *all;
  if (asprintf(&all, "%s%s%.*s", logged.text ? logged.text : "", logged.text ? "; " : "", n, text) < 0) abort();
  free(logged.text);
  logged.text = all;
}
static int64_t failed(const char *what, const char *why) {
  char message[2048];
  snprintf(message, sizeof message, why && *why ? "%s: %s" : "%s", what, why);
  return kh_fail(kh_result_new(), 1, message);
}

/* The library, already found on disk, loaded once for the life of the process, and whether it lists `device`. */
int64_t kh_sd_open(const char *path, const char *device) {
  static bool opened;
  if (!opened) {
    void *library = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!library) return failed(dlerror(), NULL);
#define FIND(f) if (!(at.f = (__typeof__(at.f))dlsym(library, #f))) return failed("stable-diffusion.cpp has no " #f, NULL);
    SD(FIND)
    at.sd_set_log_callback(log_line, NULL, false);
    opened = true;
  }
  size_t n = at.sd_list_devices(NULL, 0) + 1;
  char *all = calloc(n, 1);
  if (!all) abort();
  at.sd_list_devices(all, n);
  bool found = false;
  /* A line each: its name, a tab, and what it is. */
  for (char *line = strtok(all, "\n"); line; line = strtok(nullptr, "\n")) line[strcspn(line, "\t")] = 0, found |= !strcmp(line, device);
  free(all);
  return found ? 0 : failed("GPU is not available", NULL);
}

/* The model that's generating, and whether it was told to stop since `kh_sd_begin`. A model forgets a stop as it starts, so its
 * progress gives it again. */
static pthread_mutex_t running_lock = PTHREAD_MUTEX_INITIALIZER;
static sd_ctx_t *running;
static atomic_bool stopped;
void kh_sd_begin(void) { atomic_store(&stopped, false); }
void kh_sd_stop(void) {
  atomic_store(&stopped, true);
  pthread_mutex_lock(&running_lock);
  if (running) at.sd_cancel_generation(running, SD_CANCEL_ALL);
  pthread_mutex_unlock(&running_lock);
}
static void run(sd_ctx_t *model) {
  pthread_mutex_lock(&running_lock);
  running = model;
  pthread_mutex_unlock(&running_lock);
}
static void progress(const sd_generation_progress_t *p, void *model) {
  (void)p;
  if (atomic_load(&stopped)) at.sd_cancel_generation(model, SD_CANCEL_ALL);
}

/* An option left out where it's empty keeps the library's default. */
static sd_status_t set_text(sd_opt_t *o, const char *key, const char *value) { return *value ? at.sd_opt_set_string(o, key, value) : SD_STATUS_OK; }

/* The model whose files these are: it reads their metadata now and their weights, mapped, when a generation first needs them,
 * as far as free memory holds. Its denoiser's linear layers run in INT8 where the device can. */
int64_t kh_sd_load(const char *denoiser, const char *llm, const char *vision, const char *vae, const char *format, const char *device) {
  sd_opt_t *o = at.sd_ctx_opt_create();
  if (!o) return failed("null result from stable-diffusion.cpp", NULL);
  sd_status_t s;
  if ((s = at.sd_opt_set_string(o, "diffusion_model_path", denoiser)) || (s = set_text(o, "vae_path", vae)) || (s = set_text(o, "llm_path", llm)) ||
      (s = set_text(o, "llm_vision_path", vision)) || (s = set_text(o, "vae_format", format)) || (s = at.sd_opt_set_string(o, "backend", device)) ||
      (s = at.sd_opt_set_bool(o, "enable_mmap", true)) || (s = at.sd_opt_set_string(o, "linear_type", "diffusion=i8")) ||
      (s = at.sd_opt_set_bool(o, "eager_load", true))) {
    int64_t r = failed("stable-diffusion.cpp refused an option", at.sd_get_last_error());
    at.sd_opt_free(o);
    return r;
  }
  sd_ctx_t *model = NULL;
  s = at.sd_ctx_create(o, &model);
  int64_t r = s ? failed("stable-diffusion.cpp couldn't load the model", at.sd_get_last_error()) : !model ? failed("null result from stable-diffusion.cpp", NULL) : 0;
  at.sd_opt_free(o);
  if (r) return r;
  if (!at.sd_ctx_supports_image_generation(model)) r = failed("stable-diffusion.cpp can't generate images with this model", NULL);
  else if (at.sd_ctx_set_progress_callback(model, progress, model, NULL)) r = failed("stable-diffusion.cpp refused an option", at.sd_get_last_error());
  if (r) {
    at.sd_ctx_free(model);
    return r;
  }
  kh_result *out = kh_result_new();
  kh_put_i64(out, (int64_t)(intptr_t)model);
  return kh_done(out);
}
void kh_sd_close(int64_t model) { at.sd_ctx_free((sd_ctx_t *)(intptr_t)model); }

/* An edit of the RGB `picture`, `w` by `h`, after `prompt`, drawn as large in Euler steps without guidance: its size and RGB
 * pixels, or nothing when it was stopped. `shift` below 0, no `sigmas`, and no `lora` keep the model's own. */
int64_t kh_sd_edit(int64_t handle, const char *prompt, const uint8_t *picture, size_t picture_n, uint32_t w, uint32_t h, int32_t steps, float shift,
                   const float *sigmas, size_t sigmas_n, const char *lora, int32_t tile, int64_t seed) {
  sd_ctx_t *model = (sd_ctx_t *)(intptr_t)handle;
  sd_opt_t *o = at.sd_img_gen_opt_create();
  int64_t shape[] = {3, w, h};
  sd_tensor_t *image = picture_n == (size_t)3 * w * h ? at.sd_tensor_create(SD_TENSOR_U8, 3, shape, picture, picture_n) : NULL;
  const sd_tensor_t *images[] = {image};
  sd_lora_t added = {.multiplier = 1, .path = lora};
  sd_result_t *made = NULL;
  int64_t out;
  if (!o || !image) out = failed("stable-diffusion.cpp couldn't copy an image in", NULL);
  else if (at.sd_opt_set_string(o, "prompt", prompt) || at.sd_opt_set_string(o, "negative_prompt", "") || at.sd_opt_set_int(o, "width", w) ||
           at.sd_opt_set_int(o, "height", h) || at.sd_opt_set_tensors(o, "ref_images", images, 1) || at.sd_opt_set_float(o, "sample.guidance.txt_cfg", 1) ||
           (shift >= 0 && at.sd_opt_set_float(o, "sample.flow_shift", shift)) || at.sd_opt_set_string(o, "sample.method", "euler") ||
           at.sd_opt_set_int(o, "sample.steps", steps) || (sigmas_n && at.sd_opt_set_floats(o, "sample.sigmas", sigmas, sigmas_n)) ||
           (*lora && at.sd_opt_set_loras(o, "loras", &added, 1)) || at.sd_opt_set_int(o, "seed", seed) || at.sd_opt_set_int(o, "batch_count", 1) ||
           at.sd_opt_set_bool(o, "vae_tiling.enabled", true) || at.sd_opt_set_int(o, "vae_tiling.tile_size_w", tile) ||
           at.sd_opt_set_int(o, "vae_tiling.tile_size_h", tile))
    out = failed("stable-diffusion.cpp refused an option", at.sd_get_last_error());
  else {
    logged.on = true;
    run(model);
    sd_status_t s = atomic_load(&stopped) ? SD_STATUS_CANCELLED : at.sd_generate_image(model, o, &made);
    run(NULL);
    logged.on = false;
    const sd_tensor_t *t = !s && made && at.sd_result_get_image_count(made) ? at.sd_result_get_image(made, 0) : NULL;
    if (s == SD_STATUS_CANCELLED || (s && atomic_load(&stopped))) out = kh_done(kh_result_new());
    else if (s) out = failed("stable-diffusion.cpp couldn't generate the images", s == SD_STATUS_GENERATION_FAILED && logged.text ? logged.text : at.sd_get_last_error());
    else if (!t || at.sd_tensor_type(t) != SD_TENSOR_U8 || at.sd_tensor_rank(t) != 3 || at.sd_tensor_dim(t, 0) < 3 || at.sd_tensor_dim(t, 0) > 4 ||
             !at.sd_tensor_data(t) || at.sd_tensor_byte_size(t) != (size_t)(at.sd_tensor_dim(t, 0) * at.sd_tensor_dim(t, 1) * at.sd_tensor_dim(t, 2)))
      out = failed("stable-diffusion.cpp returned an image it can't have made", NULL);
    else {
      size_t channels = (size_t)at.sd_tensor_dim(t, 0), n = (size_t)(at.sd_tensor_dim(t, 1) * at.sd_tensor_dim(t, 2));
      const uint8_t *pixels = at.sd_tensor_data(t);
      kh_result *r = kh_result_new();
      kh_put_u32(r, (uint32_t)at.sd_tensor_dim(t, 1));
      kh_put_u32(r, (uint32_t)at.sd_tensor_dim(t, 2));
      if (channels == 3) kh_put(r, pixels, 3 * n);
      else for (size_t i = 0; i < n; i++) kh_put(r, pixels + 4 * i, 3);
      out = kh_done(r);
    }
    free(logged.text);
    logged.text = NULL;
  }
  if (made) at.sd_result_free(made);
  if (image) at.sd_tensor_free(image);
  if (o) at.sd_opt_free(o);
  return out;
}
