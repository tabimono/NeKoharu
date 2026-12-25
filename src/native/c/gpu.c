/* Draws pages: runs the commands `page` writes on wgpu, on the window's device or one of its own. */
#include "result.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

/* `ui`'s, in a program with a window. */
#ifdef _WIN32
[[gnu::weak]] uint64_t blood_ui_upload_external_pixels(uint64_t host, uint64_t slot, const uint8_t *pixels, uint64_t len, uint64_t w, uint64_t h, uint64_t row, uint64_t order);
#else
[[gnu::weak]] uint64_t blood_linux_device(uint64_t host);
[[gnu::weak]] uint64_t blood_linux_bind_external(uint64_t host, uint64_t slot, uint64_t texture);
#endif

/* A command as `page` writes it, which is also what the shader reads. PUSH starts a layer, clear or, with `mix` 1, over a
   copy of what's under it; POP composites it by `compose`, or by `mix` when that isn't normal. BAR fills `inner`, its edges
   smooth. */
enum { IMAGE, MASK, FILL, PUSH, POP, BAR };
enum { OVER, IN, OUT, REPLACE, WAYS };
typedef struct {
  uint32_t op, mix, compose;
  float opacity;
  float rect[4];   /* What it covers, in whole output pixels. */
  float matrix[8]; /* From output pixels to the texture's. */
  float color[4];  /* With premultiplied alpha. */
  float inner[4];  /* The part of the texture that draws, its edges smooth. */
  uint32_t texture_lo, texture_hi, pad[2];
  float target[4]; /* The output's size; written here. */
} command;
_Static_assert(sizeof(command) == 128, "page writes commands of 128 bytes");

typedef struct { WGPUTexture texture; WGPUTextureView view; uint32_t w, h; } image;
enum { STRIDE = 256, DEPTHS = 16, SLOTS = 3 };
typedef struct {
  WGPUInstance instance; /* Ours, when the device is. */
  WGPUAdapter adapter;
  WGPUDevice device;
  WGPUQueue queue;
  WGPUBindGroupLayout layout;
  WGPURenderPipeline ways[WAYS];
  WGPUSampler sampler;
  WGPUBuffer uniforms;
  uint64_t uniforms_size;
  image slots[SLOTS], layers[DEPTHS], under;
} gpu;

static const char shader[] = {
#embed "page.wgsl"
  , 0};

static WGPUStringView view_of(const char *s) { return (WGPUStringView){s, WGPU_STRLEN}; }
static void drop(image *i) {
  if (i->view) wgpuTextureViewRelease(i->view);
  if (i->texture) wgpuTextureRelease(i->texture);
  *i = (image){0};
}
static image make(gpu *g, uint32_t w, uint32_t h, WGPUTextureFormat format, WGPUTextureUsage usage) {
  WGPUTextureFormat srgb = WGPUTextureFormat_RGBA8UnormSrgb;
  WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
  d.usage = usage | WGPUTextureUsage_TextureBinding | WGPUTextureUsage_CopyDst;
  d.size = (WGPUExtent3D){w, h, 1};
  d.format = format;
  /* The window shows a page through this view. */
  if (usage & WGPUTextureUsage_RenderAttachment) d.viewFormatCount = 1, d.viewFormats = &srgb;
  image i = {.w = w, .h = h};
  i.texture = wgpuDeviceCreateTexture(g->device, &d);
  i.view = i.texture ? wgpuTextureCreateView(i.texture, nullptr) : nullptr;
  return i;
}
static void sized(gpu *g, image *i, uint32_t w, uint32_t h) {
  if (i->texture && i->w == w && i->h == h) return;
  drop(i);
  *i = make(g, w, h, WGPUTextureFormat_RGBA8Unorm, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc);
}

static void on_adapter(WGPURequestAdapterStatus status, WGPUAdapter a, WGPUStringView message, void *out, void *done) {
  (void)message;
  if (status == WGPURequestAdapterStatus_Success) *(WGPUAdapter *)out = a;
  *(bool *)done = true;
}
static void on_device(WGPURequestDeviceStatus status, WGPUDevice d, WGPUStringView message, void *out, void *done) {
  (void)message;
  if (status == WGPURequestDeviceStatus_Success) *(WGPUDevice *)out = d;
  *(bool *)done = true;
}
static void on_error(WGPUDevice const *d, WGPUErrorType type, WGPUStringView message, void *a, void *b) {
  (void)d, (void)type, (void)a, (void)b;
  fprintf(stderr, "gpu: %.*s\n", (int)message.length, message.data);
}
static bool own_device(gpu *g) {
  g->instance = wgpuCreateInstance(nullptr);
  bool done = false;
  WGPURequestAdapterOptions options = WGPU_REQUEST_ADAPTER_OPTIONS_INIT;
  options.powerPreference = WGPUPowerPreference_HighPerformance;
  WGPURequestAdapterCallbackInfo adapter = WGPU_REQUEST_ADAPTER_CALLBACK_INFO_INIT;
  adapter.mode = WGPUCallbackMode_AllowProcessEvents;
  adapter.callback = on_adapter, adapter.userdata1 = &g->adapter, adapter.userdata2 = &done;
  wgpuInstanceRequestAdapter(g->instance, &options, adapter);
  while (!done) wgpuInstanceProcessEvents(g->instance);
  if (!g->adapter) return false;
  WGPULimits limits = WGPU_LIMITS_INIT;
  wgpuAdapterGetLimits(g->adapter, &limits);
  WGPULimits want = WGPU_LIMITS_INIT;
  want.maxTextureDimension2D = limits.maxTextureDimension2D;
  WGPUDeviceDescriptor d = WGPU_DEVICE_DESCRIPTOR_INIT;
  d.requiredLimits = &want;
  d.uncapturedErrorCallbackInfo.callback = on_error;
  WGPURequestDeviceCallbackInfo device = WGPU_REQUEST_DEVICE_CALLBACK_INFO_INIT;
  device.mode = WGPUCallbackMode_AllowProcessEvents;
  device.callback = on_device, device.userdata1 = &g->device, device.userdata2 = &done;
  done = false;
  wgpuAdapterRequestDevice(g->adapter, &d, device);
  while (!done) wgpuInstanceProcessEvents(g->instance);
  return g->device;
}

void kh_gpu_close(int64_t handle) {
  gpu *g = (gpu *)(intptr_t)handle;
  for (int i = 0; i < SLOTS; i++) drop(&g->slots[i]);
  for (int i = 0; i < DEPTHS; i++) drop(&g->layers[i]);
  drop(&g->under);
  if (g->uniforms) wgpuBufferRelease(g->uniforms);
  if (g->sampler) wgpuSamplerRelease(g->sampler);
  for (int i = 0; i < WAYS; i++) if (g->ways[i]) wgpuRenderPipelineRelease(g->ways[i]);
  if (g->layout) wgpuBindGroupLayoutRelease(g->layout);
  if (g->queue) wgpuQueueRelease(g->queue);
  if (g->instance) {
    if (g->device) wgpuDeviceRelease(g->device);
    if (g->adapter) wgpuAdapterRelease(g->adapter);
    wgpuInstanceRelease(g->instance);
  }
  free(g);
}

/* A GPU to draw on: the device of the window `host` where it can be shared, or one of its own; 0 when there's none. */
int64_t kh_gpu_open(uint64_t host) {
  gpu *g = calloc(1, sizeof *g);
  if (!g) abort();
#ifdef _WIN32
  /* The window draws with Direct3D itself, which wgpu can't join. */
  own_device(g);
#else
  if (host) g->device = (WGPUDevice)(uintptr_t)blood_linux_device(host);
  else own_device(g);
#endif
  if (!g->device) return kh_gpu_close((int64_t)(intptr_t)g), 0;
  g->queue = wgpuDeviceGetQueue(g->device);
  WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
  source.code = view_of(shader);
  WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  md.nextInChain = &source.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(g->device, &md);
  WGPUBindGroupLayoutEntry entries[4];
  for (uint32_t i = 0; i < 4; i++) {
    entries[i] = (WGPUBindGroupLayoutEntry)WGPU_BIND_GROUP_LAYOUT_ENTRY_INIT;
    entries[i].binding = i;
    entries[i].visibility = WGPUShaderStage_Fragment;
  }
  entries[0].visibility |= WGPUShaderStage_Vertex;
  entries[0].buffer.type = WGPUBufferBindingType_Uniform;
  entries[0].buffer.hasDynamicOffset = true;
  entries[0].buffer.minBindingSize = sizeof(command);
  entries[1].sampler.type = WGPUSamplerBindingType_Filtering;
  for (int i = 2; i < 4; i++) entries[i].texture.sampleType = WGPUTextureSampleType_Float, entries[i].texture.viewDimension = WGPUTextureViewDimension_2D;
  WGPUBindGroupLayoutDescriptor ld = WGPU_BIND_GROUP_LAYOUT_DESCRIPTOR_INIT;
  ld.entryCount = 4, ld.entries = entries;
  g->layout = wgpuDeviceCreateBindGroupLayout(g->device, &ld);
  WGPUPipelineLayoutDescriptor pd = WGPU_PIPELINE_LAYOUT_DESCRIPTOR_INIT;
  pd.bindGroupLayoutCount = 1, pd.bindGroupLayouts = &g->layout;
  WGPUPipelineLayout layout = wgpuDeviceCreatePipelineLayout(g->device, &pd);
  static const struct { WGPUBlendFactor source, under; } factors[] = {
    [OVER] = {WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha},
    [IN] = {WGPUBlendFactor_Zero, WGPUBlendFactor_SrcAlpha},
    [OUT] = {WGPUBlendFactor_Zero, WGPUBlendFactor_OneMinusSrcAlpha},
    [REPLACE] = {WGPUBlendFactor_One, WGPUBlendFactor_Zero},
  };
  for (int i = 0; i < WAYS; i++) {
    WGPUBlendComponent part = {WGPUBlendOperation_Add, factors[i].source, factors[i].under};
    WGPUBlendState blend = {part, part};
    WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
    target.format = WGPUTextureFormat_RGBA8Unorm, target.blend = &blend;
    WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
    fragment.module = module, fragment.entryPoint = view_of("fragment"), fragment.targetCount = 1, fragment.targets = &target;
    WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
    d.layout = layout, d.vertex.module = module, d.vertex.entryPoint = view_of("vertex"), d.fragment = &fragment;
    d.primitive.topology = WGPUPrimitiveTopology_TriangleStrip;
    g->ways[i] = wgpuDeviceCreateRenderPipeline(g->device, &d);
  }
  wgpuPipelineLayoutRelease(layout);
  wgpuShaderModuleRelease(module);
  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.magFilter = WGPUFilterMode_Linear, sd.minFilter = WGPUFilterMode_Linear;
  sd.addressModeU = sd.addressModeV = WGPUAddressMode_ClampToEdge;
  g->sampler = wgpuDeviceCreateSampler(g->device, &sd);
  return (int64_t)(intptr_t)g;
}
/* For `pet.c`, which draws on the same device. */
WGPUDevice kh_gpu_device(int64_t handle) { return ((gpu *)(intptr_t)handle)->device; }
WGPUTextureView kh_gpu_view(int64_t texture) { return ((image *)(intptr_t)texture)->view; }
/* The longest side a texture may have. */
uint32_t kh_gpu_largest(int64_t handle) {
  WGPULimits limits = WGPU_LIMITS_INIT;
  wgpuDeviceGetLimits(((gpu *)(intptr_t)handle)->device, &limits);
  return limits.maxTextureDimension2D;
}

/* A texture of `w`×`h` pixels, of four bytes with premultiplied alpha, or of one byte of coverage. */
int64_t kh_gpu_upload(int64_t handle, uint32_t w, uint32_t h, const uint8_t *pixels, size_t n) {
  gpu *g = (gpu *)(intptr_t)handle;
  uint32_t bytes = (uint32_t)(n / ((size_t)w * h));
  image *i = calloc(1, sizeof *i);
  if (!i) abort();
  *i = make(g, w, h, bytes == 4 ? WGPUTextureFormat_RGBA8Unorm : WGPUTextureFormat_R8Unorm, 0);
  WGPUTexelCopyTextureInfo to = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  to.texture = i->texture;
  WGPUTexelCopyBufferLayout from = {.bytesPerRow = w * bytes, .rowsPerImage = h};
  wgpuQueueWriteTexture(g->queue, &to, pixels, n, &from, &(WGPUExtent3D){w, h, 1});
  return (int64_t)(intptr_t)i;
}
void kh_gpu_drop(int64_t texture) {
  drop((image *)(intptr_t)texture);
  free((image *)(intptr_t)texture);
}

typedef struct { gpu *g; WGPUCommandEncoder encoder; WGPURenderPassEncoder pass; image *target; } run;
static void end(run *r) {
  if (!r->pass) return;
  wgpuRenderPassEncoderEnd(r->pass);
  wgpuRenderPassEncoderRelease(r->pass);
  r->pass = nullptr;
}
static void begin(run *r, image *target, bool clear) {
  end(r);
  WGPURenderPassColorAttachment c = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  c.view = target->view, c.loadOp = clear ? WGPULoadOp_Clear : WGPULoadOp_Load, c.storeOp = WGPUStoreOp_Store;
  c.clearValue = (WGPUColor){0, 0, 0, 0};
  WGPURenderPassDescriptor d = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  d.colorAttachmentCount = 1, d.colorAttachments = &c;
  r->pass = wgpuCommandEncoderBeginRenderPass(r->encoder, &d);
  r->target = target;
}
static void copy(run *r, image *from, image *to, const float rect[4]) {
  end(r);
  WGPUTexelCopyTextureInfo a = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT, b = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  a.texture = from->texture, b.texture = to->texture;
  a.origin = b.origin = (WGPUOrigin3D){(uint32_t)rect[0], (uint32_t)rect[1], 0};
  WGPUExtent3D size = {(uint32_t)(rect[2] - rect[0]), (uint32_t)(rect[3] - rect[1]), 1};
  wgpuCommandEncoderCopyTextureToTexture(r->encoder, &a, &b, &size);
}
static void draw(run *r, int way, size_t index, image *source, image *under) {
  gpu *g = r->g;
  WGPUBindGroupEntry e[4];
  for (uint32_t i = 0; i < 4; i++) e[i] = (WGPUBindGroupEntry)WGPU_BIND_GROUP_ENTRY_INIT, e[i].binding = i;
  e[0].buffer = g->uniforms, e[0].size = sizeof(command);
  e[1].sampler = g->sampler;
  e[2].textureView = source->view;
  e[3].textureView = under->view;
  WGPUBindGroupDescriptor d = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
  d.layout = g->layout, d.entryCount = 4, d.entries = e;
  WGPUBindGroup group = wgpuDeviceCreateBindGroup(g->device, &d);
  uint32_t offset = (uint32_t)(index * STRIDE);
  wgpuRenderPassEncoderSetPipeline(r->pass, g->ways[way]);
  wgpuRenderPassEncoderSetBindGroup(r->pass, 0, group, 1, &offset);
  wgpuRenderPassEncoderDraw(r->pass, 4, 1, 0, 0);
  wgpuBindGroupRelease(group);
}

/* Draws `commands` onto the output `slot`, of `w`×`h` pixels; 0 when they don't add up. */
uint32_t kh_gpu_draw(int64_t handle, uint32_t slot, uint32_t w, uint32_t h, const uint8_t *bytes, size_t n) {
  gpu *g = (gpu *)(intptr_t)handle;
  size_t count = n / sizeof(command);
  if (slot >= SLOTS || !w || !h) return 0;
  uint64_t size = (count ? count : 1) * STRIDE;
  if (size > g->uniforms_size) {
    if (g->uniforms) wgpuBufferRelease(g->uniforms);
    WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
    d.usage = WGPUBufferUsage_Uniform | WGPUBufferUsage_CopyDst, d.size = size * 2;
    g->uniforms = wgpuDeviceCreateBuffer(g->device, &d);
    g->uniforms_size = d.size;
  }
  uint8_t *spread = calloc(1, size);
  if (!spread) abort();
  for (size_t i = 0; i < count; i++) {
    memcpy(spread + i * STRIDE, bytes + i * sizeof(command), sizeof(command));
    float *target = ((command *)(spread + i * STRIDE))->target;
    target[0] = (float)w, target[1] = (float)h;
  }
  wgpuQueueWriteBuffer(g->queue, g->uniforms, 0, spread, size);
  sized(g, &g->slots[slot], w, h);
  sized(g, &g->under, w, h);
  run r = {.g = g, .encoder = wgpuDeviceCreateCommandEncoder(g->device, nullptr)};
  image *stack[DEPTHS + 1] = {&g->slots[slot]};
  int depth = 0;
  bool sound = true;
  begin(&r, stack[0], true);
  for (size_t i = 0; i < count && sound; i++) {
    command *c = (command *)(spread + i * STRIDE);
    image *texture = (image *)(uintptr_t)(c->texture_lo | (uint64_t)c->texture_hi << 32);
    switch (c->op) {
    case IMAGE: case MASK: draw(&r, OVER, i, texture, &g->under); break;
    case FILL: case BAR: draw(&r, OVER, i, &g->under, &g->under); break;
    case PUSH:
      if ((sound = depth < DEPTHS)) {
        image *next = &g->layers[depth];
        sized(g, next, w, h);
        begin(&r, next, true);
        if (c->mix) copy(&r, stack[depth], next, c->rect), begin(&r, next, false);
        stack[++depth] = next;
      }
      break;
    case POP:
      if ((sound = depth > 0)) {
        image *top = stack[depth--];
        if (c->mix) copy(&r, stack[depth], &g->under, c->rect);
        begin(&r, stack[depth], false);
        /* A mix writes the whole result, from what's under it. */
        draw(&r, c->mix ? REPLACE : (int)c->compose, i, top, &g->under);
      }
      break;
    default: sound = false;
    }
  }
  end(&r);
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(r.encoder, nullptr);
  wgpuQueueSubmit(g->queue, 1, &commands);
  wgpuCommandBufferRelease(commands);
  wgpuCommandEncoderRelease(r.encoder);
  free(spread);
  return sound && !depth;
}
static void on_mapped(WGPUMapAsyncStatus status, WGPUStringView message, void *out, void *done) {
  (void)message;
  *(bool *)out = status == WGPUMapAsyncStatus_Success;
  *(bool *)done = true;
}
/* A mapped buffer of the image's pixels, in rows of `row` bytes; null when the GPU gives none. */
static WGPUBuffer pixels_of(gpu *g, const image *i, uint32_t row) {
  WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
  d.usage = WGPUBufferUsage_MapRead | WGPUBufferUsage_CopyDst, d.size = (uint64_t)row * i->h;
  WGPUBuffer buffer = wgpuDeviceCreateBuffer(g->device, &d);
  WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(g->device, nullptr);
  WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  from.texture = i->texture;
  WGPUTexelCopyBufferInfo to = {.layout = {.bytesPerRow = row, .rowsPerImage = i->h}, .buffer = buffer};
  wgpuCommandEncoderCopyTextureToBuffer(encoder, &from, &to, &(WGPUExtent3D){i->w, i->h, 1});
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
  wgpuQueueSubmit(g->queue, 1, &commands);
  wgpuCommandBufferRelease(commands);
  wgpuCommandEncoderRelease(encoder);
  bool mapped = false, done = false;
  WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  info.mode = WGPUCallbackMode_AllowSpontaneous;
  info.callback = on_mapped, info.userdata1 = &mapped, info.userdata2 = &done;
  wgpuBufferMapAsync(buffer, WGPUMapMode_Read, 0, d.size, info);
  while (!done) wgpuDevicePoll(g->device, true, nullptr);
  if (mapped) return buffer;
  wgpuBufferRelease(buffer);
  return nullptr;
}
static uint32_t row_of(const image *i) { return (i->w * 4 + 255) / 256 * 256; }

/* The output `slot`'s pixels, in rows. */
int64_t kh_gpu_read(int64_t handle, uint32_t slot) {
  gpu *g = (gpu *)(intptr_t)handle;
  image *i = &g->slots[slot];
  uint32_t row = row_of(i);
  WGPUBuffer buffer = pixels_of(g, i, row);
  kh_result *r = kh_result_new();
  if (!buffer) return kh_fail(r, -1, "the GPU gave no pixels back");
  const uint8_t *data = wgpuBufferGetConstMappedRange(buffer, 0, (size_t)row * i->h);
  for (uint32_t y = 0; y < i->h; y++) kh_put(r, data + (size_t)y * row, (size_t)i->w * 4);
  wgpuBufferRelease(buffer);
  return kh_done(r);
}

/* Shows the output `slot` as the window's external image `external`. */
uint64_t kh_gpu_show(int64_t handle, uint32_t slot, uint64_t host, uint64_t external) {
  gpu *g = (gpu *)(intptr_t)handle;
  image *i = &g->slots[slot];
#ifdef _WIN32
  uint32_t row = row_of(i);
  WGPUBuffer buffer = pixels_of(g, i, row);
  if (!buffer) return 0;
  uint64_t len = (uint64_t)row * i->h;
  uint64_t shown = blood_ui_upload_external_pixels(host, external, wgpuBufferGetConstMappedRange(buffer, 0, len), len, i->w, i->h, row, 0);
  wgpuBufferRelease(buffer);
  return shown;
#else
  return blood_linux_bind_external(host, external, (uint64_t)(uintptr_t)i->texture);
#endif
}
