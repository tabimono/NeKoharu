#include "result.h"
#include <webgpu/webgpu.h>
uint64_t blood_linux_device(uint64_t host);
uint64_t blood_linux_bind_external(uint64_t host, uint64_t slot, uint64_t texture);

uint64_t kh_probe(uint64_t host, uint64_t slot, uint32_t w, uint32_t h) {
  WGPUDevice d = (WGPUDevice)(uintptr_t)blood_linux_device(host);
  if (!d) return 0;
  WGPUTextureFormat srgb = WGPUTextureFormat_RGBA8UnormSrgb;
  WGPUTextureDescriptor td = WGPU_TEXTURE_DESCRIPTOR_INIT;
  td.usage = WGPUTextureUsage_RenderAttachment | WGPUTextureUsage_TextureBinding;
  td.size = (WGPUExtent3D){w, h, 1};
  td.format = WGPUTextureFormat_RGBA8Unorm;
  td.viewFormatCount = 1; td.viewFormats = &srgb;
  WGPUTexture t = wgpuDeviceCreateTexture(d, &td);
  WGPUTextureView v = wgpuTextureCreateView(t, NULL);
  WGPURenderPassColorAttachment c = WGPU_RENDER_PASS_COLOR_ATTACHMENT_INIT;
  c.view = v; c.loadOp = WGPULoadOp_Clear; c.storeOp = WGPUStoreOp_Store; c.clearValue = (WGPUColor){0.8, 0.3, 0.1, 1};
  WGPURenderPassDescriptor rp = WGPU_RENDER_PASS_DESCRIPTOR_INIT;
  rp.colorAttachmentCount = 1; rp.colorAttachments = &c;
  WGPUCommandEncoder e = wgpuDeviceCreateCommandEncoder(d, NULL);
  WGPURenderPassEncoder p = wgpuCommandEncoderBeginRenderPass(e, &rp);
  wgpuRenderPassEncoderEnd(p); wgpuRenderPassEncoderRelease(p);
  WGPUCommandBuffer cb = wgpuCommandEncoderFinish(e, NULL);
  WGPUQueue q = wgpuDeviceGetQueue(d);
  wgpuQueueSubmit(q, 1, &cb);
  uint64_t ok = blood_linux_bind_external(host, slot, (uint64_t)(uintptr_t)t);
  wgpuCommandBufferRelease(cb); wgpuCommandEncoderRelease(e); wgpuTextureViewRelease(v); wgpuTextureRelease(t); wgpuQueueRelease(q);
  return ok;
}
