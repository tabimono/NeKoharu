// Vulkan 1.3 compute bridge implementing the `bc_*` ABI on Linux (AMD RADV / any Vulkan 1.3 GPU).
#define _GNU_SOURCE
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "metal_bridge.h"
#include "vk_minimal.h"

#define VK_DECL(ret, name, args) static ret (*name) args;
VK_FUNCS(VK_DECL)
#undef VK_DECL

static void *vk_lib_handle = NULL;
static int32_t bc_fail(const char *fmt, ...);

static int32_t vk_load_loader(void) {
    if (vk_lib_handle) return 0;
    vk_lib_handle = dlopen("libvulkan.so.1", RTLD_NOW | RTLD_LOCAL);
    if (!vk_lib_handle) vk_lib_handle = dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
    if (!vk_lib_handle) return bc_fail("dlopen(libvulkan.so.1) failed: %s", dlerror());
#define VK_LOAD(ret, name, args) \
    *(void **)(&name) = dlsym(vk_lib_handle, #name); \
    if (!name) return bc_fail("dlsym(%s) failed", #name);
    VK_FUNCS(VK_LOAD)
#undef VK_LOAD
    return 0;
}

#include "kernels_vk/spv/shader_table.inc"

#define BC_MAX_BINDINGS 10
#define BC_PUSH_CONST_BYTES 128
#define BC_STAGING_BYTES (64ULL * 1024ULL * 1024ULL)

static _Thread_local char bc_err[2048];

static int32_t bc_fail(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(bc_err, sizeof(bc_err), fmt ? fmt : "unknown error", ap);
    va_end(ap);
    return -1;
}

typedef enum {
    BC_KIND_DEV = 1,
    BC_KIND_QUEUE = 2,
    BC_KIND_BUF = 3,
    BC_KIND_LIB = 4,
    BC_KIND_PIPE = 5,
    BC_KIND_CB = 6,
    BC_KIND_RESIDENCY = 7,
} BcKind;

typedef struct {
    BcKind kind;
} BcHeader;

typedef struct {
    BcHeader hdr;
    VkInstance instance;
    VkPhysicalDevice phys;
    VkDevice dev;
    uint32_t queue_family;
    VkQueue queue;
    VkPhysicalDeviceProperties props;
    VkPhysicalDeviceMemoryProperties mem_props;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pipe_layout;
    PFN_vkCmdPushDescriptorSetKHR pfn_push_desc;

    // Staging buffer + transfer command buffer for host <-> VRAM transfers
    VkBuffer staging_buf;
    VkDeviceMemory staging_mem;
    void *staging_ptr;
    VkCommandPool xfer_pool;
    VkCommandBuffer xfer_cb;
    VkFence xfer_fence;

    // Reusable compute command buffer + fence + timestamp query pool (avoids per-step create/destroy)
    VkCommandPool comp_pool;
    VkCommandBuffer comp_cb;
    VkFence comp_fence;
    VkQueryPool comp_qpool;

    uint64_t allocated_bytes;
} BcDevice;

typedef struct {
    BcHeader hdr;
    BcDevice *dev;
} BcQueue;

typedef struct {
    BcHeader hdr;
    BcDevice *dev;
    VkBuffer buf;
    VkDeviceMemory mem;
    void *mapped; // non-NULL for small HOST_VISIBLE|HOST_COHERENT buffers (zero-sync read/write)
    uint64_t size;
} BcBuffer;

typedef struct {
    BcHeader hdr;
    BcDevice *dev;
} BcLibrary;

typedef struct {
    BcHeader hdr;
    BcDevice *dev;
    VkPipeline pipe;
    uint32_t subgroup_size;
} BcPipeline;

typedef struct {
    BcHeader hdr;
    BcDevice *dev;
    VkCommandPool pool;
    VkCommandBuffer cb;
    VkFence fence;
    VkQueryPool qpool;
    VkDescriptorBufferInfo bound[BC_MAX_BINDINGS];
    uint32_t bound_mask;
    bool committed;
} BcCmdBuf;

typedef struct {
    BcHeader hdr;
} BcResidency;

static uint32_t find_mem_type(const VkPhysicalDeviceMemoryProperties *mp, uint32_t type_bits, VkFlags req) {
    for (uint32_t i = 0; i < mp->memoryTypeCount; i++) {
        if ((type_bits & (1u << i)) && ((mp->memoryTypes[i].propertyFlags & req) == req)) {
            return i;
        }
    }
    return UINT32_MAX;
}

static int32_t create_vk_buffer(BcDevice *d, uint64_t size, VkFlags usage, VkFlags mem_flags,
                                VkBuffer *out_buf, VkDeviceMemory *out_mem) {
    if (size == 0) size = 4;
    VkBufferCreateInfo bci = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = size,
        .usage = usage,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    VkResult r = vkCreateBuffer(d->dev, &bci, NULL, out_buf);
    if (r != VK_SUCCESS) return bc_fail("vkCreateBuffer(%llu) failed: %d", (unsigned long long)size, r);

    VkMemoryRequirements req;
    vkGetBufferMemoryRequirements(d->dev, *out_buf, &req);
    uint32_t mt = find_mem_type(&d->mem_props, req.memoryTypeBits, mem_flags);
    if (mt == UINT32_MAX) {
        vkDestroyBuffer(d->dev, *out_buf, NULL);
        *out_buf = 0;
        return bc_fail("no Vulkan memory type for flags 0x%x", mem_flags);
    }
    VkMemoryAllocateInfo mai = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = req.size,
        .memoryTypeIndex = mt,
    };
    r = vkAllocateMemory(d->dev, &mai, NULL, out_mem);
    if (r != VK_SUCCESS) {
        vkDestroyBuffer(d->dev, *out_buf, NULL);
        *out_buf = 0;
        return bc_fail("vkAllocateMemory(%llu) failed: %d", (unsigned long long)req.size, r);
    }
    r = vkBindBufferMemory(d->dev, *out_buf, *out_mem, 0);
    if (r != VK_SUCCESS) {
        vkFreeMemory(d->dev, *out_mem, NULL);
        vkDestroyBuffer(d->dev, *out_buf, NULL);
        *out_buf = 0;
        *out_mem = 0;
        return bc_fail("vkBindBufferMemory failed: %d", r);
    }
    return 0;
}

static int32_t submit_copy(BcDevice *d, VkBuffer src, uint64_t src_off, VkBuffer dst, uint64_t dst_off, uint64_t len) {
    VkResult r = vkResetFences(d->dev, 1, &d->xfer_fence);
    if (r != VK_SUCCESS) return bc_fail("vkResetFences(xfer) failed: %d", r);
    r = vkResetCommandBuffer(d->xfer_cb, 0);
    if (r != VK_SUCCESS) return bc_fail("vkResetCommandBuffer(xfer) failed: %d", r);
    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    r = vkBeginCommandBuffer(d->xfer_cb, &bi);
    if (r != VK_SUCCESS) return bc_fail("vkBeginCommandBuffer(xfer) failed: %d", r);
    VkBufferCopy region = { .srcOffset = src_off, .dstOffset = dst_off, .size = len };
    vkCmdCopyBuffer(d->xfer_cb, src, dst, 1, &region);
    r = vkEndCommandBuffer(d->xfer_cb);
    if (r != VK_SUCCESS) return bc_fail("vkEndCommandBuffer(xfer) failed: %d", r);
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &d->xfer_cb,
    };
    r = vkQueueSubmit(d->queue, 1, &si, d->xfer_fence);
    if (r != VK_SUCCESS) return bc_fail("vkQueueSubmit(xfer) failed: %d", r);
    r = vkWaitForFences(d->dev, 1, &d->xfer_fence, VK_TRUE, UINT64_MAX);
    if (r != VK_SUCCESS) return bc_fail("vkWaitForFences(xfer) failed: %d", r);
    return 0;
}

uint64_t bc_last_error(uint8_t *buf, size_t len) {
    size_t n = strlen(bc_err);
    size_t k = n < len ? n : len;
    if (k > 0) memcpy(buf, bc_err, k);
    return (uint64_t)k;
}

int32_t bc_device_open(uint64_t *out_dev, uint64_t *out_queue) {
    if (vk_load_loader() != 0) return -1;
    BcDevice *d = calloc(1, sizeof(*d));
    if (!d) return bc_fail("out of memory");
    d->hdr.kind = BC_KIND_DEV;

    VkApplicationInfo app = {
        .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pApplicationName = "llama.blood",
        .applicationVersion = 1,
        .pEngineName = "llama.blood-vk",
        .engineVersion = 1,
        .apiVersion = VK_API_VERSION_1_3,
    };
    VkInstanceCreateInfo ici = {
        .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pApplicationInfo = &app,
    };
    VkResult r = vkCreateInstance(&ici, NULL, &d->instance);
    if (r != VK_SUCCESS) { free(d); return bc_fail("vkCreateInstance failed: %d", r); }

    uint32_t ndev = 0;
    vkEnumeratePhysicalDevices(d->instance, &ndev, NULL);
    if (ndev == 0) { vkDestroyInstance(d->instance, NULL); free(d); return bc_fail("no Vulkan GPUs found"); }
    if (ndev > 16) ndev = 16;
    VkPhysicalDevice devs[16];
    vkEnumeratePhysicalDevices(d->instance, &ndev, devs);

    // Prefer discrete GPU
    d->phys = devs[0];
    vkGetPhysicalDeviceProperties(devs[0], &d->props);
    for (uint32_t i = 0; i < ndev; i++) {
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(devs[i], &p);
        if (p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU) {
            d->phys = devs[i];
            d->props = p;
            break;
        }
    }
    vkGetPhysicalDeviceMemoryProperties(d->phys, &d->mem_props);

    // Pick compute queue family (prefer dedicated compute queue without graphics, with timestamps)
    uint32_t nq = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(d->phys, &nq, NULL);
    if (nq > 16) nq = 16;
    VkQueueFamilyProperties qprops[16];
    vkGetPhysicalDeviceQueueFamilyProperties(d->phys, &nq, qprops);
    d->queue_family = UINT32_MAX;
    for (uint32_t i = 0; i < nq; i++) {
        if ((qprops[i].queueFlags & VK_QUEUE_COMPUTE_BIT) &&
            !(qprops[i].queueFlags & VK_QUEUE_GRAPHICS_BIT) &&
            qprops[i].timestampValidBits > 0) {
            d->queue_family = i;
            break;
        }
    }
    if (d->queue_family == UINT32_MAX) {
        for (uint32_t i = 0; i < nq; i++) {
            if (qprops[i].queueFlags & VK_QUEUE_COMPUTE_BIT) {
                d->queue_family = i;
                break;
            }
        }
    }
    if (d->queue_family == UINT32_MAX) {
        vkDestroyInstance(d->instance, NULL); free(d);
        return bc_fail("no Vulkan compute queue family");
    }

    float prio = 1.0f;
    VkDeviceQueueCreateInfo qci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .queueFamilyIndex = d->queue_family,
        .queueCount = 1,
        .pQueuePriorities = &prio,
    };

    VkPhysicalDeviceSubgroupSizeControlFeatures sg_feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES,
        .subgroupSizeControl = VK_TRUE,
        .computeFullSubgroups = VK_TRUE,
    };
    VkPhysicalDevice8BitStorageFeatures s8_feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_8BIT_STORAGE_FEATURES,
        .pNext = &sg_feat,
        .storageBuffer8BitAccess = VK_TRUE,
    };
    VkPhysicalDevice16BitStorageFeatures s16_feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES,
        .pNext = &s8_feat,
        .storageBuffer16BitAccess = VK_TRUE,
    };
    VkPhysicalDeviceShaderFloat16Int8Features f16_feat = {
        .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,
        .pNext = &s16_feat,
        .shaderFloat16 = VK_TRUE,
        .shaderInt8 = VK_TRUE,
    };

    const char *exts[] = { "VK_KHR_push_descriptor" };
    VkDeviceCreateInfo dci = {
        .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext = &f16_feat,
        .queueCreateInfoCount = 1,
        .pQueueCreateInfos = &qci,
        .enabledExtensionCount = 1,
        .ppEnabledExtensionNames = exts,
    };
    r = vkCreateDevice(d->phys, &dci, NULL, &d->dev);
    if (r != VK_SUCCESS) {
        vkDestroyInstance(d->instance, NULL); free(d);
        return bc_fail("vkCreateDevice failed: %d", r);
    }
    vkGetDeviceQueue(d->dev, d->queue_family, 0, &d->queue);
    d->pfn_push_desc = (PFN_vkCmdPushDescriptorSetKHR)vkGetDeviceProcAddr(d->dev, "vkCmdPushDescriptorSetKHR");
    if (!d->pfn_push_desc) {
        vkDestroyDevice(d->dev, NULL); vkDestroyInstance(d->instance, NULL); free(d);
        return bc_fail("vkCmdPushDescriptorSetKHR not found");
    }

    // Universal descriptor set layout: bindings 0..BC_MAX_BINDINGS-1 as STORAGE_BUFFER
    VkDescriptorSetLayoutBinding bindings[BC_MAX_BINDINGS];
    for (uint32_t i = 0; i < BC_MAX_BINDINGS; i++) {
        bindings[i] = (VkDescriptorSetLayoutBinding){
            .binding = i,
            .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
            .descriptorCount = 1,
            .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        };
    }
    VkDescriptorSetLayoutCreateInfo dslci = {
        .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
        .bindingCount = BC_MAX_BINDINGS,
        .pBindings = bindings,
    };
    r = vkCreateDescriptorSetLayout(d->dev, &dslci, NULL, &d->dsl);
    if (r != VK_SUCCESS) return bc_fail("vkCreateDescriptorSetLayout failed: %d", r);

    VkPushConstantRange pcr = {
        .stageFlags = VK_SHADER_STAGE_COMPUTE_BIT,
        .offset = 0,
        .size = BC_PUSH_CONST_BYTES,
    };
    VkPipelineLayoutCreateInfo plci = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1,
        .pSetLayouts = &d->dsl,
        .pushConstantRangeCount = 1,
        .pPushConstantRanges = &pcr,
    };
    r = vkCreatePipelineLayout(d->dev, &plci, NULL, &d->pipe_layout);
    if (r != VK_SUCCESS) return bc_fail("vkCreatePipelineLayout failed: %d", r);

    // Staging buffer + transfer command pool
    if (create_vk_buffer(d, BC_STAGING_BYTES,
                         VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                         &d->staging_buf, &d->staging_mem) != 0) {
        return -1;
    }
    r = vkMapMemory(d->dev, d->staging_mem, 0, BC_STAGING_BYTES, 0, &d->staging_ptr);
    if (r != VK_SUCCESS) return bc_fail("vkMapMemory(staging) failed: %d", r);

    VkCommandPoolCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = d->queue_family,
    };
    r = vkCreateCommandPool(d->dev, &cpci, NULL, &d->xfer_pool);
    if (r != VK_SUCCESS) return bc_fail("vkCreateCommandPool(xfer) failed: %d", r);
    VkCommandBufferAllocateInfo cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = d->xfer_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    r = vkAllocateCommandBuffers(d->dev, &cbai, &d->xfer_cb);
    if (r != VK_SUCCESS) return bc_fail("vkAllocateCommandBuffers(xfer) failed: %d", r);
    VkFenceCreateInfo fci = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
    r = vkCreateFence(d->dev, &fci, NULL, &d->xfer_fence);
    if (r != VK_SUCCESS) return bc_fail("vkCreateFence(xfer) failed: %d", r);

    // Reusable compute command pool, buffer, fence, and timestamp query pool
    r = vkCreateCommandPool(d->dev, &cpci, NULL, &d->comp_pool);
    if (r != VK_SUCCESS) return bc_fail("vkCreateCommandPool(comp) failed: %d", r);
    VkCommandBufferAllocateInfo comp_cbai = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = d->comp_pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1,
    };
    r = vkAllocateCommandBuffers(d->dev, &comp_cbai, &d->comp_cb);
    if (r != VK_SUCCESS) return bc_fail("vkAllocateCommandBuffers(comp) failed: %d", r);
    r = vkCreateFence(d->dev, &fci, NULL, &d->comp_fence);
    if (r != VK_SUCCESS) return bc_fail("vkCreateFence(comp) failed: %d", r);
    VkQueryPoolCreateInfo qpci = {
        .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
        .queryType = VK_QUERY_TYPE_TIMESTAMP,
        .queryCount = 2,
    };
    r = vkCreateQueryPool(d->dev, &qpci, NULL, &d->comp_qpool);
    if (r != VK_SUCCESS) return bc_fail("vkCreateQueryPool(comp) failed: %d", r);

    BcQueue *q = calloc(1, sizeof(*q));
    if (!q) return bc_fail("out of memory");
    q->hdr.kind = BC_KIND_QUEUE;
    q->dev = d;

    *out_dev = (uint64_t)(uintptr_t)d;
    *out_queue = (uint64_t)(uintptr_t)q;
    return 0;
}

uint64_t bc_device_info(uint64_t dev, uint32_t what) {
    BcDevice *d = (BcDevice *)(uintptr_t)dev;
    switch (what) {
        case 0: return d->props.limits.maxStorageBufferRange;
        case 1: {
            uint64_t vram = 0;
            for (uint32_t i = 0; i < d->mem_props.memoryHeapCount; i++) {
                if ((d->mem_props.memoryHeaps[i].flags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) &&
                    d->mem_props.memoryHeaps[i].size > vram) {
                    vram = d->mem_props.memoryHeaps[i].size;
                }
            }
            return vram;
        }
        case 2: return d->allocated_bytes;
        case 3: return 0; // not Apple9
        case 4: return d->props.vendorID; // 0x1002 for AMD
        case 5: return (uint64_t)getpagesize();
        default: return 0;
    }
}

int32_t bc_buffer_new(uint64_t dev, uint64_t len, uint64_t *out_buf) {
    BcDevice *d = (BcDevice *)(uintptr_t)dev;
    BcBuffer *b = calloc(1, sizeof(*b));
    if (!b) return bc_fail("out of memory");
    b->hdr.kind = BC_KIND_BUF;
    b->dev = d;
    b->size = len;

    // Small buffers (<= 256 KiB: tokens, pos, row_base, tail_len, argmax, inv_freq) go in
    // persistently mapped HOST_VISIBLE | HOST_COHERENT memory to avoid staging queue submits.
    if (len <= 262144ULL) {
        VkFlags flags = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
        if (create_vk_buffer(d, len,
                             VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                             flags, &b->buf, &b->mem) == 0) {
            if (vkMapMemory(d->dev, b->mem, 0, len ? len : 4, 0, &b->mapped) == VK_SUCCESS) {
                d->allocated_bytes += len;
                *out_buf = (uint64_t)(uintptr_t)b;
                return 0;
            }
            vkDestroyBuffer(d->dev, b->buf, NULL);
            vkFreeMemory(d->dev, b->mem, NULL);
        }
    }

    if (create_vk_buffer(d, len,
                         VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                         VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                         &b->buf, &b->mem) != 0) {
        free(b);
        return -1;
    }
    d->allocated_bytes += len;
    *out_buf = (uint64_t)(uintptr_t)b;
    return 0;
}

int32_t bc_map_file(uint64_t dev, const uint8_t *path, size_t path_len, uint64_t *out_buf, uint64_t *out_file_len) {
    BcDevice *d = (BcDevice *)(uintptr_t)dev;
    char p[4096];
    if (path_len >= sizeof(p)) return bc_fail("path too long");
    memcpy(p, path, path_len);
    p[path_len] = '\0';

    int fd = open(p, O_RDONLY | O_CLOEXEC);
    if (fd < 0) return bc_fail("open(%s): %s", p, strerror(errno));
    struct stat st;
    if (fstat(fd, &st) != 0 || st.st_size <= 0) {
        close(fd);
        return bc_fail("cannot stat %s", p);
    }
    uint64_t file_len = (uint64_t)st.st_size;
    uint64_t buf_h = 0;
    if (bc_buffer_new(dev, file_len, &buf_h) != 0) {
        close(fd);
        return -1;
    }
    BcBuffer *b = (BcBuffer *)(uintptr_t)buf_h;

    uint64_t off = 0;
    while (off < file_len) {
        uint64_t want = file_len - off;
        if (want > BC_STAGING_BYTES) want = BC_STAGING_BYTES;
        uint64_t got = 0;
        while (got < want) {
            ssize_t n = read(fd, (uint8_t *)d->staging_ptr + got, (size_t)(want - got));
            if (n <= 0) {
                if (n < 0 && errno == EINTR) continue;
                close(fd);
                bc_release(buf_h);
                return bc_fail("read(%s) failed at %llu: %s", p, (unsigned long long)(off + got), strerror(errno));
            }
            got += (uint64_t)n;
        }
        if (submit_copy(d, d->staging_buf, 0, b->buf, off, want) != 0) {
            close(fd);
            bc_release(buf_h);
            return -1;
        }
        off += want;
    }
    close(fd);
    *out_buf = buf_h;
    *out_file_len = file_len;
    return 0;
}

int32_t bc_buffer_write(uint64_t buf, uint64_t off, const uint8_t *src, size_t len) {
    BcBuffer *b = (BcBuffer *)(uintptr_t)buf;
    if (off > b->size || len > b->size - off) return bc_fail("buffer write out of range");
    if (b->mapped) {
        if (len > 0) memcpy((uint8_t *)b->mapped + off, src, len);
        return 0;
    }
    BcDevice *d = b->dev;
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done;
        if (chunk > BC_STAGING_BYTES) chunk = BC_STAGING_BYTES;
        memcpy(d->staging_ptr, src + done, chunk);
        if (submit_copy(d, d->staging_buf, 0, b->buf, off + done, chunk) != 0) return -1;
        done += chunk;
    }
    return 0;
}

int32_t bc_buffer_read(uint64_t buf, uint64_t off, uint8_t *dst, size_t len) {
    BcBuffer *b = (BcBuffer *)(uintptr_t)buf;
    if (off > b->size || len > b->size - off) return bc_fail("buffer read out of range");
    if (b->mapped) {
        if (len > 0) memcpy(dst, (const uint8_t *)b->mapped + off, len);
        return 0;
    }
    BcDevice *d = b->dev;
    size_t done = 0;
    while (done < len) {
        size_t chunk = len - done;
        if (chunk > BC_STAGING_BYTES) chunk = BC_STAGING_BYTES;
        if (submit_copy(d, b->buf, off + done, d->staging_buf, 0, chunk) != 0) return -1;
        memcpy(dst + done, d->staging_ptr, chunk);
        done += chunk;
    }
    return 0;
}

int32_t bc_library_new(uint64_t dev, uint64_t *out_lib) {
    BcDevice *d = (BcDevice *)(uintptr_t)dev;
    BcLibrary *l = calloc(1, sizeof(*l));
    if (!l) return bc_fail("out of memory");
    l->hdr.kind = BC_KIND_LIB;
    l->dev = d;
    *out_lib = (uint64_t)(uintptr_t)l;
    return 0;
}

int32_t bc_pipeline_new(uint64_t dev, uint64_t lib, const uint8_t *name, size_t name_len,
                        const uint32_t *consts, size_t n_consts, uint64_t *out_pipe) {
    (void)lib;
    BcDevice *d = (BcDevice *)(uintptr_t)dev;
    const BcShaderEntry *entry = NULL;
    for (size_t i = 0; bc_shaders[i].name != NULL; i++) {
        if (strlen(bc_shaders[i].name) == name_len && memcmp(bc_shaders[i].name, name, name_len) == 0) {
            entry = &bc_shaders[i];
            break;
        }
    }
    if (!entry) return bc_fail("Vulkan shader not found: %.*s", (int)name_len, (const char *)name);

    // Ensure 4-byte aligned copy of SPIR-V code
    uint32_t *code = malloc(entry->size);
    if (!code) return bc_fail("out of memory");
    memcpy(code, entry->code, entry->size);

    VkShaderModuleCreateInfo smci = {
        .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = entry->size,
        .pCode = code,
    };
    VkShaderModule mod = 0;
    VkResult r = vkCreateShaderModule(d->dev, &smci, NULL, &mod);
    free(code);
    if (r != VK_SUCCESS) return bc_fail("vkCreateShaderModule(%s) failed: %d", entry->name, r);

    VkSpecializationMapEntry map[16];
    if (n_consts > 16) {
        vkDestroyShaderModule(d->dev, mod, NULL);
        return bc_fail("too many specialization constants: %zu", n_consts);
    }
    for (size_t i = 0; i < n_consts; i++) {
        map[i] = (VkSpecializationMapEntry){
            .constantID = (uint32_t)i,
            .offset = (uint32_t)(i * sizeof(uint32_t)),
            .size = sizeof(uint32_t),
        };
    }
    VkSpecializationInfo spec = {
        .mapEntryCount = (uint32_t)n_consts,
        .pMapEntries = map,
        .dataSize = n_consts * sizeof(uint32_t),
        .pData = consts,
    };

    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo sg_info = {
        .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO,
        .requiredSubgroupSize = entry->subgroup_size ? entry->subgroup_size : 32u,
    };
    VkComputePipelineCreateInfo cpci = {
        .sType = VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {
            .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
            .pNext = &sg_info,
            .flags = VK_PIPELINE_SHADER_STAGE_CREATE_REQUIRE_FULL_SUBGROUPS_BIT,
            .stage = VK_SHADER_STAGE_COMPUTE_BIT,
            .module = mod,
            .pName = "main",
            .pSpecializationInfo = n_consts > 0 ? &spec : NULL,
        },
        .layout = d->pipe_layout,
    };

    VkPipeline pipe = 0;
    r = vkCreateComputePipelines(d->dev, 0, 1, &cpci, NULL, &pipe);
    vkDestroyShaderModule(d->dev, mod, NULL);
    if (r != VK_SUCCESS) return bc_fail("vkCreateComputePipelines(%s) failed: %d", entry->name, r);

    BcPipeline *p = calloc(1, sizeof(*p));
    if (!p) { vkDestroyPipeline(d->dev, pipe, NULL); return bc_fail("out of memory"); }
    p->hdr.kind = BC_KIND_PIPE;
    p->dev = d;
    p->pipe = pipe;
    p->subgroup_size = sg_info.requiredSubgroupSize;
    *out_pipe = (uint64_t)(uintptr_t)p;
    return 0;
}

uint64_t bc_pipeline_info(uint64_t pipe, uint32_t what) {
    BcPipeline *p = (BcPipeline *)(uintptr_t)pipe;
    if (what == 0) return p->dev->props.limits.maxComputeWorkGroupInvocations;
    if (what == 1) return p->subgroup_size;
    return 0;
}

int32_t bc_residency_new(uint64_t dev, uint64_t queue, const uint64_t *bufs, size_t n, uint64_t *out_set) {
    (void)dev; (void)queue; (void)bufs; (void)n;
    // Buffers are already allocated in DEVICE_LOCAL VRAM.
    BcResidency *res = calloc(1, sizeof(*res));
    if (!res) return bc_fail("out of memory");
    res->hdr.kind = BC_KIND_RESIDENCY;
    *out_set = (uint64_t)(uintptr_t)res;
    return 0;
}

int32_t bc_cb_begin(uint64_t queue, uint64_t *out_cb, uint64_t *out_enc) {
    BcQueue *q = (BcQueue *)(uintptr_t)queue;
    BcDevice *d = q->dev;
    BcCmdBuf *c = calloc(1, sizeof(*c));
    if (!c) return bc_fail("out of memory");
    c->hdr.kind = BC_KIND_CB;
    c->dev = d;
    c->pool = d->comp_pool;
    c->cb = d->comp_cb;
    c->fence = d->comp_fence;
    c->qpool = d->comp_qpool;

    VkResult r = vkResetFences(d->dev, 1, &c->fence);
    if (r != VK_SUCCESS) { free(c); return bc_fail("vkResetFences failed: %d", r); }
    r = vkResetCommandBuffer(c->cb, 0);
    if (r != VK_SUCCESS) { free(c); return bc_fail("vkResetCommandBuffer failed: %d", r); }

    VkCommandBufferBeginInfo bi = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
    };
    r = vkBeginCommandBuffer(c->cb, &bi);
    if (r != VK_SUCCESS) { free(c); return bc_fail("vkBeginCommandBuffer failed: %d", r); }

    vkCmdResetQueryPool(c->cb, c->qpool, 0, 2);
    vkCmdWriteTimestamp(c->cb, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, c->qpool, 0);

    *out_cb = (uint64_t)(uintptr_t)c;
    *out_enc = (uint64_t)(uintptr_t)c;
    return 0;
}

int32_t bc_enc_pipeline(uint64_t enc, uint64_t pipe) {
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)enc;
    BcPipeline *p = (BcPipeline *)(uintptr_t)pipe;
    vkCmdBindPipeline(c->cb, VK_PIPELINE_BIND_POINT_COMPUTE, p->pipe);
    c->bound_mask = 0;
    return 0;
}

int32_t bc_enc_buffer(uint64_t enc, uint32_t index, uint64_t buf, uint64_t off) {
    if (index >= BC_MAX_BINDINGS) return bc_fail("buffer binding %u >= %u", index, BC_MAX_BINDINGS);
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)enc;
    BcBuffer *b = (BcBuffer *)(uintptr_t)buf;
    if (off > b->size) return bc_fail("buffer offset %llu > size %llu", (unsigned long long)off, (unsigned long long)b->size);
    c->bound[index] = (VkDescriptorBufferInfo){
        .buffer = b->buf,
        .offset = off,
        .range = b->size - off,
    };
    c->bound_mask |= (1u << index);
    return 0;
}

int32_t bc_enc_u32s(uint64_t enc, uint32_t index, const uint32_t *src, size_t n) {
    (void)index;
    size_t bytes = n * sizeof(uint32_t);
    if (bytes > BC_PUSH_CONST_BYTES) return bc_fail("push constants %zu > %u", bytes, BC_PUSH_CONST_BYTES);
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)enc;
    vkCmdPushConstants(c->cb, c->dev->pipe_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, (uint32_t)bytes, src);
    return 0;
}

int32_t bc_enc_threadgroup_mem(uint64_t enc, uint32_t index, uint64_t bytes) {
    (void)enc; (void)index; (void)bytes;
    return 0; // GLSL shared memory is statically declared in shaders.
}

int32_t bc_enc_dispatch(uint64_t enc, uint32_t gx, uint32_t gy, uint32_t gz,
                        uint32_t tx, uint32_t ty, uint32_t tz) {
    (void)tx; (void)ty; (void)tz;
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)enc;
    if (c->bound_mask != 0) {
        VkWriteDescriptorSet writes[BC_MAX_BINDINGS];
        uint32_t nw = 0;
        for (uint32_t i = 0; i < BC_MAX_BINDINGS; i++) {
            if (c->bound_mask & (1u << i)) {
                writes[nw++] = (VkWriteDescriptorSet){
                    .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
                    .dstBinding = i,
                    .descriptorCount = 1,
                    .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                    .pBufferInfo = &c->bound[i],
                };
            }
        }
        c->dev->pfn_push_desc(c->cb, VK_PIPELINE_BIND_POINT_COMPUTE, c->dev->pipe_layout, 0, nw, writes);
    }
    vkCmdDispatch(c->cb, gx, gy, gz);
    return 0;
}

int32_t bc_enc_barrier(uint64_t enc) {
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)enc;
    VkMemoryBarrier mb = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT,
        .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
    };
    vkCmdPipelineBarrier(c->cb,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                         0, 1, &mb, 0, NULL, 0, NULL);
    return 0;
}

int32_t bc_cb_commit(uint64_t cb, uint64_t enc) {
    (void)enc;
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)cb;
    vkCmdWriteTimestamp(c->cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, c->qpool, 1);
    VkResult r = vkEndCommandBuffer(c->cb);
    if (r != VK_SUCCESS) return bc_fail("vkEndCommandBuffer failed: %d", r);
    VkSubmitInfo si = {
        .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .commandBufferCount = 1,
        .pCommandBuffers = &c->cb,
    };
    r = vkQueueSubmit(c->dev->queue, 1, &si, c->fence);
    if (r != VK_SUCCESS) return bc_fail("vkQueueSubmit failed: %d", r);
    c->committed = true;
    return 0;
}

int32_t bc_cb_wait(uint64_t cb, uint64_t *out_gpu_start_ns, uint64_t *out_gpu_end_ns) {
    BcCmdBuf *c = (BcCmdBuf *)(uintptr_t)cb;
    VkResult r = vkWaitForFences(c->dev->dev, 1, &c->fence, VK_TRUE, UINT64_MAX);
    if (r != VK_SUCCESS) return bc_fail("vkWaitForFences failed: %d", r);

    uint64_t ts[2] = { 0, 0 };
    r = vkGetQueryPoolResults(c->dev->dev, c->qpool, 0, 2, sizeof(ts), ts, sizeof(uint64_t),
                              VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
    if (r == VK_SUCCESS) {
        double period = (double)c->dev->props.limits.timestampPeriod;
        *out_gpu_start_ns = (uint64_t)((double)ts[0] * period);
        *out_gpu_end_ns = (uint64_t)((double)ts[1] * period);
    } else {
        *out_gpu_start_ns = 0;
        *out_gpu_end_ns = 0;
    }

    free(c);
    return 0;
}

void bc_release(uint64_t handle) {
    if (!handle) return;
    BcHeader *h = (BcHeader *)(uintptr_t)handle;
    switch (h->kind) {
        case BC_KIND_BUF: {
            BcBuffer *b = (BcBuffer *)h;
            if (b->dev->allocated_bytes >= b->size) b->dev->allocated_bytes -= b->size;
            if (b->mapped) vkUnmapMemory(b->dev->dev, b->mem);
            vkDestroyBuffer(b->dev->dev, b->buf, NULL);
            vkFreeMemory(b->dev->dev, b->mem, NULL);
            free(b);
            break;
        }
        case BC_KIND_PIPE: {
            BcPipeline *p = (BcPipeline *)h;
            vkDestroyPipeline(p->dev->dev, p->pipe, NULL);
            free(p);
            break;
        }
        case BC_KIND_LIB:
        case BC_KIND_QUEUE:
        case BC_KIND_RESIDENCY:
        case BC_KIND_CB:
            free(h);
            break;
        case BC_KIND_DEV: {
            BcDevice *d = (BcDevice *)h;
            vkQueueWaitIdle(d->queue);
            vkDestroyQueryPool(d->dev, d->comp_qpool, NULL);
            vkDestroyFence(d->dev, d->comp_fence, NULL);
            vkDestroyCommandPool(d->dev, d->comp_pool, NULL);
            vkDestroyFence(d->dev, d->xfer_fence, NULL);
            vkDestroyCommandPool(d->dev, d->xfer_pool, NULL);
            vkUnmapMemory(d->dev, d->staging_mem);
            vkDestroyBuffer(d->dev, d->staging_buf, NULL);
            vkFreeMemory(d->dev, d->staging_mem, NULL);
            vkDestroyPipelineLayout(d->dev, d->pipe_layout, NULL);
            vkDestroyDescriptorSetLayout(d->dev, d->dsl, NULL);
            vkDestroyDevice(d->dev, NULL);
            vkDestroyInstance(d->instance, NULL);
            free(d);
            break;
        }
    }
}
