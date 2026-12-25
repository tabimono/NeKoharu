/* Draws a pet's triangles and reads her picture back, since a see-through window takes its pixels from memory, and a click hits
   or misses her by them. Nothing waits for the GPU, which a model may keep busy: a picture is taken once it's ready. */
#include "result.h"
#include <stdlib.h>
#include <string.h>
#include <webgpu/webgpu.h>
#include <webgpu/wgpu.h>

/* `gpu.c`'s. */
WGPUDevice kh_gpu_device(int64_t gpu);
WGPUTextureView kh_gpu_view(int64_t texture);

enum { SAMPLES = 4, NUMBERS = 8 };
/* Blue first, as X11 takes a window's pixels. */
static const WGPUTextureFormat FORMAT = WGPUTextureFormat_BGRA8Unorm;
/* What the painter and a picture on its way share: the later of them frees it. */
typedef struct { _Atomic int state, holders; } answer;
typedef struct {
  WGPUDevice device;
  WGPUQueue queue;
  WGPURenderPipeline pipeline;
  WGPUBindGroupLayout layout;
  WGPUSampler sampler;
  WGPUBuffer vertices, indices, back;
  uint64_t vertices_size, indices_size;
  WGPUTexture samples, picture;
  uint32_t w, h;
  uint32_t row, covered_w, covered_h; /* The picture on its way. */
  answer *ready;
} painter;
enum { DRAWING, READY, FAILED };
typedef struct { int64_t texture; uint32_t first, count; } draw;

static const char shader[] = {
#embed "pet.wgsl"
  , 0};
static WGPUStringView view_of(const char *s) { return (WGPUStringView){s, WGPU_STRLEN}; }
static void leave(answer *a) { if (a && --a->holders == 0) free(a); }
static WGPUBuffer buffer(painter *p, uint64_t size, WGPUBufferUsage usage) {
  WGPUBufferDescriptor d = WGPU_BUFFER_DESCRIPTOR_INIT;
  d.size = size, d.usage = usage | WGPUBufferUsage_CopyDst;
  return wgpuDeviceCreateBuffer(p->device, &d);
}
static void put(painter *p, WGPUBuffer *into, uint64_t *size, WGPUBufferUsage usage, const uint8_t *data, size_t n) {
  if (*size < n) {
    if (*into) wgpuBufferRelease(*into);
    *into = buffer(p, n, usage), *size = n;
  }
  wgpuQueueWriteBuffer(p->queue, *into, 0, data, n);
}
static void drop_target(painter *p) {
  if (p->samples) wgpuTextureRelease(p->samples);
  if (p->picture) wgpuTextureRelease(p->picture);
  if (p->back) wgpuBufferRelease(p->back);
  p->samples = p->picture = nullptr, p->back = nullptr;
}

int64_t kh_painter_open(int64_t gpu) {
  painter *p = calloc(1, sizeof *p);
  if (!p) abort();
  p->device = kh_gpu_device(gpu);
  p->queue = wgpuDeviceGetQueue(p->device);
  WGPUShaderSourceWGSL source = WGPU_SHADER_SOURCE_WGSL_INIT;
  source.code = view_of(shader);
  WGPUShaderModuleDescriptor md = WGPU_SHADER_MODULE_DESCRIPTOR_INIT;
  md.nextInChain = &source.chain;
  WGPUShaderModule module = wgpuDeviceCreateShaderModule(p->device, &md);
  WGPUVertexAttribute parts[3];
  static const struct { WGPUVertexFormat format; uint64_t offset; } own[3] = {{WGPUVertexFormat_Float32x2, 0}, {WGPUVertexFormat_Float32x2, 8}, {WGPUVertexFormat_Float32x4, 16}};
  for (uint32_t i = 0; i < 3; i++) {
    parts[i] = (WGPUVertexAttribute)WGPU_VERTEX_ATTRIBUTE_INIT;
    parts[i].format = own[i].format, parts[i].offset = own[i].offset, parts[i].shaderLocation = i;
  }
  WGPUVertexBufferLayout vertices = WGPU_VERTEX_BUFFER_LAYOUT_INIT;
  vertices.arrayStride = NUMBERS * sizeof(float), vertices.stepMode = WGPUVertexStepMode_Vertex, vertices.attributeCount = 3, vertices.attributes = parts;
  WGPUBlendComponent over = {WGPUBlendOperation_Add, WGPUBlendFactor_One, WGPUBlendFactor_OneMinusSrcAlpha};
  WGPUBlendState blend = {over, over};
  WGPUColorTargetState target = WGPU_COLOR_TARGET_STATE_INIT;
  target.format = FORMAT, target.blend = &blend;
  WGPUFragmentState fragment = WGPU_FRAGMENT_STATE_INIT;
  fragment.module = module, fragment.entryPoint = view_of("fragment"), fragment.targetCount = 1, fragment.targets = &target;
  WGPURenderPipelineDescriptor d = WGPU_RENDER_PIPELINE_DESCRIPTOR_INIT;
  d.vertex.module = module, d.vertex.entryPoint = view_of("vertex"), d.vertex.bufferCount = 1, d.vertex.buffers = &vertices;
  d.fragment = &fragment, d.primitive.topology = WGPUPrimitiveTopology_TriangleList, d.multisample.count = SAMPLES;
  p->pipeline = wgpuDeviceCreateRenderPipeline(p->device, &d);
  p->layout = wgpuRenderPipelineGetBindGroupLayout(p->pipeline, 0);
  wgpuShaderModuleRelease(module);
  WGPUSamplerDescriptor sd = WGPU_SAMPLER_DESCRIPTOR_INIT;
  sd.magFilter = WGPUFilterMode_Linear, sd.minFilter = WGPUFilterMode_Linear;
  sd.addressModeU = sd.addressModeV = WGPUAddressMode_ClampToEdge;
  p->sampler = wgpuDeviceCreateSampler(p->device, &sd);
  return (int64_t)(intptr_t)p;
}
void kh_painter_close(int64_t handle) {
  painter *p = (painter *)(intptr_t)handle;
  leave(p->ready);
  drop_target(p);
  if (p->vertices) wgpuBufferRelease(p->vertices);
  if (p->indices) wgpuBufferRelease(p->indices);
  wgpuSamplerRelease(p->sampler);
  wgpuBindGroupLayoutRelease(p->layout);
  wgpuRenderPipelineRelease(p->pipeline);
  wgpuQueueRelease(p->queue);
  free(p);
}

static void on_ready(WGPUMapAsyncStatus status, WGPUStringView message, void *out, void *more) {
  (void)message, (void)more;
  ((answer *)out)->state = status == WGPUMapAsyncStatus_Success ? READY : FAILED;
  leave(out);
}
static WGPUTexture texture(painter *p, uint32_t samples, WGPUTextureUsage usage) {
  WGPUTextureDescriptor d = WGPU_TEXTURE_DESCRIPTOR_INIT;
  d.size = (WGPUExtent3D){p->w, p->h, 1}, d.sampleCount = samples, d.format = FORMAT, d.usage = usage;
  return wgpuDeviceCreateTexture(p->device, &d);
}
/* Starts a picture `w`×`h` pixels large, of whose top left `cw`×`ch` is read back, unless the last is still on its way. A point is
   its place from -1 to 1, its place on the page, and its color, 8 numbers; a draw is its page's texture, first index and count. */
void kh_painter_draw(int64_t handle, uint32_t w, uint32_t h, uint32_t cw, uint32_t ch, const uint8_t *points, size_t points_n, const uint8_t *indices, size_t indices_n, const uint8_t *draws, size_t draws_n) {
  painter *p = (painter *)(intptr_t)handle;
  if (p->ready || !indices_n) return;
  if (!p->picture || p->w != w || p->h != h) {
    drop_target(p);
    p->w = w, p->h = h;
    p->samples = texture(p, SAMPLES, WGPUTextureUsage_RenderAttachment);
    p->picture = texture(p, 1, WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_CopySrc);
    p->back = buffer(p, (uint64_t)((w * 4 + 255) / 256 * 256) * h, WGPUBufferUsage_MapRead);
  }
  put(p, &p->vertices, &p->vertices_size, WGPUBufferUsage_Vertex, points, points_n);
  put(p, &p->indices, &p->indices_size, WGPUBufferUsage_Index, indices, indices_n);
  WGPUTextureView samples = wgpuTextureCreateView(p->samples, nullptr), picture = wgpuTextureCreateView(p->picture, nullptr);
  WGPUCommandEncoder encoder = wgpuDeviceCreateCommandEncoder(p->device, nullptr);
  WGPURenderPassColorAttachment c = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  c.view = samples, c.resolveTarget = picture, c.loadOp = WGPULoadOp_Clear, c.storeOp = WGPUStoreOp_Discard;
  c.clearValue = (WGPUColor){0, 0, 0, 0};
  WGPURenderPassDescriptor pd = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  pd.colorAttachmentCount = 1, pd.colorAttachments = &c;
  WGPURenderPassEncoder pass = wgpuCommandEncoderBeginRenderPass(encoder, &pd);
  wgpuRenderPassEncoderSetPipeline(pass, p->pipeline);
  wgpuRenderPassEncoderSetVertexBuffer(pass, 0, p->vertices, 0, points_n);
  wgpuRenderPassEncoderSetIndexBuffer(pass, p->indices, WGPUIndexFormat_Uint32, 0, indices_n);
  for (size_t i = 0; i < draws_n / sizeof(draw); i++) {
    draw own;
    memcpy(&own, draws + i * sizeof own, sizeof own);
    WGPUBindGroupEntry e[2] = {WGPU_BIND_GROUP_ENTRY_INIT, WGPU_BIND_GROUP_ENTRY_INIT};
    e[0].binding = 0, e[0].textureView = kh_gpu_view(own.texture);
    e[1].binding = 1, e[1].sampler = p->sampler;
    WGPUBindGroupDescriptor gd = WGPU_BIND_GROUP_DESCRIPTOR_INIT;
    gd.layout = p->layout, gd.entryCount = 2, gd.entries = e;
    WGPUBindGroup group = wgpuDeviceCreateBindGroup(p->device, &gd);
    wgpuRenderPassEncoderSetBindGroup(pass, 0, group, 0, nullptr);
    wgpuRenderPassEncoderDrawIndexed(pass, own.count, 1, own.first, 0, 0);
    wgpuBindGroupRelease(group);
  }
  wgpuRenderPassEncoderEnd(pass);
  wgpuRenderPassEncoderRelease(pass);
  p->row = (cw * 4 + 255) / 256 * 256, p->covered_w = cw, p->covered_h = ch;
  WGPUTexelCopyTextureInfo from = WGPU_TEXEL_COPY_TEXTURE_INFO_INIT;
  from.texture = p->picture;
  WGPUTexelCopyBufferInfo to = {.layout = {.bytesPerRow = p->row, .rowsPerImage = ch}, .buffer = p->back};
  wgpuCommandEncoderCopyTextureToBuffer(encoder, &from, &to, &(WGPUExtent3D){cw, ch, 1});
  WGPUCommandBuffer commands = wgpuCommandEncoderFinish(encoder, nullptr);
  wgpuQueueSubmit(p->queue, 1, &commands);
  wgpuCommandBufferRelease(commands);
  wgpuCommandEncoderRelease(encoder);
  wgpuTextureViewRelease(samples);
  wgpuTextureViewRelease(picture);
  p->ready = calloc(1, sizeof *p->ready);
  if (!p->ready) abort();
  p->ready->holders = 2;
  WGPUBufferMapCallbackInfo info = WGPU_BUFFER_MAP_CALLBACK_INFO_INIT;
  info.mode = WGPUCallbackMode_AllowSpontaneous, info.callback = on_ready, info.userdata1 = p->ready;
  wgpuBufferMapAsync(p->back, WGPUMapMode_Read, 0, (uint64_t)p->row * ch, info);
}
/* The part read back of the picture last started, in rows of premultiplied BGRA; nothing while the GPU draws it. */
int64_t kh_painter_take(int64_t handle) {
  painter *p = (painter *)(intptr_t)handle;
  kh_result *r = kh_result_new();
  if (!p->ready) return kh_done(r);
  wgpuDevicePoll(p->device, false, nullptr);
  int state = p->ready->state;
  if (state == DRAWING) return kh_done(r);
  leave(p->ready);
  p->ready = nullptr;
  if (state == FAILED) return kh_fail(r, -1, "the GPU didn't draw the pet");
  const uint8_t *data = wgpuBufferGetConstMappedRange(p->back, 0, (uint64_t)p->row * p->covered_h);
  for (uint32_t y = 0; data && y < p->covered_h; y++) kh_put(r, data + (size_t)y * p->row, (size_t)p->covered_w * 4);
  wgpuBufferUnmap(p->back);
  return data ? kh_done(r) : kh_fail(r, -1, "the pet's picture didn't map");
}
