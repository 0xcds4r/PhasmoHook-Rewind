#include "layer_internal.h"

#include <string.h>

#include "canvas.h"

// --- device state -----------------------------------------------------------

DeviceState g_device;
Chain g_chains[MAX_CHAINS];
QueueFamily g_queues[8];
int g_queue_count = 0;
uint32_t g_pool_family = UINT32_MAX;
int g_chain_count = 0;

void destroy_resources(void) {
    if (g_device.pool != NULL && g_device.DestroyCommandPool != NULL) {
        g_device.DestroyCommandPool(g_device.device, g_device.pool, NULL);
    }
    if (g_device.buffer != NULL && g_device.DestroyBuffer != NULL) {
        g_device.DestroyBuffer(g_device.device, g_device.buffer, NULL);
    }
    if (g_device.memory != NULL && g_device.FreeMemory != NULL) {
        g_device.FreeMemory(g_device.device, g_device.memory, NULL);
    }
    if (g_device.canvas != NULL && g_device.DestroyBuffer != NULL) {
        g_device.DestroyBuffer(g_device.device, g_device.canvas, NULL);
    }
    if (g_device.canvas_memory != NULL && g_device.FreeMemory != NULL) {
        g_device.FreeMemory(g_device.device, g_device.canvas_memory, NULL);
    }
    g_device.buffer = NULL;
    g_device.memory = NULL;
    g_device.pixels = NULL;
    g_device.canvas = NULL;
    g_device.canvas_memory = NULL;
    g_device.canvas_pixels = NULL;
    g_device.pool = NULL;
    memset(g_device.commands, 0, sizeof(g_device.commands));
    memset(g_device.fences, 0, sizeof(g_device.fences));
    g_device.frame_index = 0;
    g_device.resources_complete = 0;
    canvas_bind(NULL, NULL);
}

bool create_resources(void) {
    if (g_device.resources_complete) {
        return true;
    }
    if (g_device.buffer != NULL || g_device.memory != NULL || g_device.pool != NULL ||
        g_device.canvas != NULL) {
        // A previous attempt failed half way; start over instead of reporting
        // success with missing pieces.
        destroy_resources();
    }
    if (g_device.queue_family == UINT32_MAX || g_device.CreateBuffer == NULL) {
        return false;
    }

    VkBufferCreateInfo buffer_info = {
        .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO,
        .size = (VkDeviceSize)PANEL_MAX_WIDTH * PANEL_MAX_HEIGHT * 4,
        .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
        .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
    };
    if (g_device.CreateBuffer(g_device.device, &buffer_info, NULL, &g_device.buffer) != VK_SUCCESS) {
        log_line("overlay: vkCreateBuffer failed");
        return false;
    }

    VkMemoryRequirements requirements = {};
    g_device.GetBufferMemoryRequirements(g_device.device, g_device.buffer, &requirements);

    // Find a memory type the buffer accepts and that we can actually map. The
    // device memory properties are not reachable through the layer chain
    // without the instance, so every acceptable type is tried in turn.
    uint32_t type_index = UINT32_MAX;
    for (uint32_t i = 0; i < 32; ++i) {
        if ((requirements.memoryTypeBits & (1u << i)) == 0) {
            continue;
        }
        VkMemoryAllocateInfo alloc_info = {
            .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
            .allocationSize = requirements.size,
            .memoryTypeIndex = i,
        };
        VkDeviceMemory memory = VK_NULL_HANDLE;
        if (g_device.AllocateMemory(g_device.device, &alloc_info, NULL, &memory) != VK_SUCCESS) {
            continue;
        }
        if (g_device.BindBufferMemory(g_device.device, g_device.buffer, memory, 0) != VK_SUCCESS) {
            if (g_device.FreeMemory != NULL) {
                g_device.FreeMemory(g_device.device, memory, NULL);
            }
            continue;
        }
        void *pixels = NULL;
        if (g_device.MapMemory(g_device.device, memory, 0, VK_WHOLE_SIZE, 0, &pixels) !=
            VK_SUCCESS) {
            if (g_device.FreeMemory != NULL) {
                g_device.FreeMemory(g_device.device, memory, NULL);
            }
            continue;
        }
        g_device.memory = memory;
        g_device.pixels = (uint8_t *)pixels;
        type_index = i;
        break;
    }
    if (type_index == UINT32_MAX) {
        log_line("overlay: no mappable memory type for the overlay buffer");
        return false;
    }

    // Second buffer for the skeleton: lines are drawn anywhere on screen, so
    // the copy region is the bounding box of the projected bones.
    VkBufferCreateInfo canvas_info = buffer_info;
    canvas_info.size = (VkDeviceSize)CANVAS_WIDTH * CANVAS_HEIGHT * 4;
    if (g_device.CreateBuffer(g_device.device, &canvas_info, NULL, &g_device.canvas) != VK_SUCCESS) {
        return false;
    }
    VkMemoryRequirements canvas_requirements = {};
    g_device.GetBufferMemoryRequirements(g_device.device, g_device.canvas, &canvas_requirements);
    VkMemoryAllocateInfo canvas_alloc = {
        .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO,
        .allocationSize = canvas_requirements.size,
        .memoryTypeIndex = type_index,
    };
    if (g_device.AllocateMemory(g_device.device, &canvas_alloc, NULL, &g_device.canvas_memory) !=
        VK_SUCCESS) {
        return false;
    }
    if (g_device.BindBufferMemory(g_device.device, g_device.canvas, g_device.canvas_memory, 0) !=
        VK_SUCCESS) {
        return false;
    }
    if (g_device.MapMemory(g_device.device, g_device.canvas_memory, 0, VK_WHOLE_SIZE, 0,
                           (void **)&g_device.canvas_pixels) != VK_SUCCESS) {
        return false;
    }

    VkCommandPoolCreateInfo pool_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
        .queueFamilyIndex = g_device.queue_family,
    };
    if (g_device.CreateCommandPool(g_device.device, &pool_info, NULL, &g_device.pool) != VK_SUCCESS) {
        return false;
    }
    g_pool_family = g_device.queue_family;
    VkCommandBufferAllocateInfo command_info = {
        .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .commandPool = g_device.pool,
        .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = OVERLAY_FRAMES,
    };
    if (g_device.AllocateCommandBuffers(g_device.device, &command_info, g_device.commands) !=
        VK_SUCCESS) {
        return false;
    }
    // One fence per command buffer, all signalled so the first frames can be
    // recorded without waiting.
    VkFenceCreateInfo fence_info = {
        .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO,
        .flags = VK_FENCE_CREATE_SIGNALED_BIT,
    };
    for (int i = 0; i < OVERLAY_FRAMES; ++i) {
        if (g_device.CreateFence(g_device.device, &fence_info, NULL, &g_device.fences[i]) !=
            VK_SUCCESS) {
            return false;
        }
    }
    g_device.frame_index = 0;
    g_device.resources_complete = 1;
    canvas_bind(g_device.pixels, g_device.canvas_pixels);
    log_line("overlay: resources ready (%dx%d buffer, family %u, mem type %u)",
             PANEL_MAX_WIDTH, PANEL_MAX_HEIGHT, g_device.queue_family, type_index);
    return true;
}

void device_note_queue(VkQueue queue, int present, uint32_t family) {
    if (present) {
        g_device.queue = queue;
        if (g_queue_count < 8) {
            g_queues[g_queue_count].queue = queue;
            g_queues[g_queue_count].family = family;
            ++g_queue_count;
        }
    }
    g_device.queue_family = family;
}

void device_reset_and_resolve(VkDevice device, VkPhysicalDevice physical,
                              PFN_vkGetDeviceProcAddr gdpa) {
    memset(&g_device, 0, sizeof(g_device));
    g_chain_count = 0;
    g_device.device = device;
    g_device.physical = physical;
    g_device.gdpa = gdpa;
    g_device.queue_family = UINT32_MAX;

#define RESOLVE(field, name) \
    g_device.field = (PFN_vk##name)gdpa(device, "vk" #name)
    RESOLVE(CreateSwapchainKHR, CreateSwapchainKHR);
    RESOLVE(GetSwapchainImagesKHR, GetSwapchainImagesKHR);
    RESOLVE(DestroySwapchainKHR, DestroySwapchainKHR);
    RESOLVE(GetDeviceQueue, GetDeviceQueue);
    RESOLVE(CreateBuffer, CreateBuffer);
    RESOLVE(GetBufferMemoryRequirements, GetBufferMemoryRequirements);
    RESOLVE(AllocateMemory, AllocateMemory);
    RESOLVE(BindBufferMemory, BindBufferMemory);
    RESOLVE(MapMemory, MapMemory);
    RESOLVE(UnmapMemory, UnmapMemory);
    RESOLVE(FlushMappedMemoryRanges, FlushMappedMemoryRanges);
    RESOLVE(CreateCommandPool, CreateCommandPool);
    RESOLVE(AllocateCommandBuffers, AllocateCommandBuffers);
    RESOLVE(BeginCommandBuffer, BeginCommandBuffer);
    RESOLVE(EndCommandBuffer, EndCommandBuffer);
    RESOLVE(CmdPipelineBarrier, CmdPipelineBarrier);
    RESOLVE(CmdCopyBufferToImage, CmdCopyBufferToImage);
    RESOLVE(QueueSubmit, QueueSubmit);
    RESOLVE(CreateFence, CreateFence);
    RESOLVE(WaitForFences, WaitForFences);
    RESOLVE(ResetFences, ResetFences);
    RESOLVE(GetFenceStatus, GetFenceStatus);
    RESOLVE(CmdClearColorImage, CmdClearColorImage);
    RESOLVE(CreateImageView, CreateImageView);
    RESOLVE(DestroyImageView, DestroyImageView);
#undef RESOLVE
}

uint32_t family_for_queue(VkQueue queue) {
    for (int i = 0; i < g_queue_count; ++i) {
        if (g_queues[i].queue == queue) {
            return g_queues[i].family;
        }
    }
    return g_device.queue_family;
}
