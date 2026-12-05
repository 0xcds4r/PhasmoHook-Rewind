// Internal interface shared by the Vulkan layer translation units.
//
// The layer owns the device function table, the swapchain registry and the
// persistent command-buffer ring; nothing here is visible outside src/layer.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include <vulkan/vk_layer.h>
#include <vulkan/vulkan.h>

#define LAYER_NAME "VK_LAYER_PHASMO_overlay"
// The game creates a new swapchain on every scene change; the old ones stay in
// the list until their handle is reused, so the ring must be large.
#define MAX_CHAINS 64
#define MAX_IMAGES 8
#define OVERLAY_FRAMES 3

typedef struct Chain {
    VkSwapchainKHR handle;
    VkFormat format;
    VkExtent2D extent;
    uint32_t image_count;
    VkImageUsageFlags usage;
    VkImage images[MAX_IMAGES];
    VkImageView views[MAX_IMAGES];
} Chain;

typedef struct {
    VkDevice device;
    PFN_vkGetDeviceProcAddr gdpa;
    VkQueue queue;
    uint32_t queue_family;

    VkPhysicalDevice physical;
    PFN_vkGetPhysicalDeviceMemoryProperties GetPhysicalDeviceMemoryProperties;
    PFN_vkDestroyBuffer DestroyBuffer;
    PFN_vkFreeMemory FreeMemory;
    PFN_vkDestroyCommandPool DestroyCommandPool;
    PFN_vkCreateSwapchainKHR CreateSwapchainKHR;
    PFN_vkGetSwapchainImagesKHR GetSwapchainImagesKHR;
    PFN_vkDestroySwapchainKHR DestroySwapchainKHR;
    PFN_vkGetDeviceQueue GetDeviceQueue;
    PFN_vkCreateBuffer CreateBuffer;
    PFN_vkGetBufferMemoryRequirements GetBufferMemoryRequirements;
    PFN_vkAllocateMemory AllocateMemory;
    PFN_vkBindBufferMemory BindBufferMemory;
    PFN_vkMapMemory MapMemory;
    PFN_vkUnmapMemory UnmapMemory;
    PFN_vkFlushMappedMemoryRanges FlushMappedMemoryRanges;
    PFN_vkCreateCommandPool CreateCommandPool;
    PFN_vkAllocateCommandBuffers AllocateCommandBuffers;
    PFN_vkBeginCommandBuffer BeginCommandBuffer;
    PFN_vkEndCommandBuffer EndCommandBuffer;
    PFN_vkCmdPipelineBarrier CmdPipelineBarrier;
    PFN_vkCmdCopyBufferToImage CmdCopyBufferToImage;
    PFN_vkQueueSubmit QueueSubmit;
    PFN_vkCreateFence CreateFence;
    PFN_vkWaitForFences WaitForFences;
    PFN_vkResetFences ResetFences;
    PFN_vkGetFenceStatus GetFenceStatus;
    PFN_vkCmdClearColorImage CmdClearColorImage;
    PFN_vkCreateImageView CreateImageView;
    PFN_vkDestroyImageView DestroyImageView;

    VkBuffer buffer;
    VkDeviceMemory memory;
    uint8_t *pixels;
    VkBuffer canvas;
    VkDeviceMemory canvas_memory;
    uint8_t *canvas_pixels;
    VkCommandPool pool;
    int resources_complete;
    VkCommandBuffer commands[OVERLAY_FRAMES];
    VkFence fences[OVERLAY_FRAMES];
    uint32_t frame_index;
} DeviceState;

// Queue -> family, so the overlay's command pool is created for the family of
// the queue it actually submits to. Getting this wrong is undefined behaviour
// and takes the driver down.
typedef struct {
    VkQueue queue;
    uint32_t family;
} QueueFamily;

extern DeviceState g_device;
extern Chain g_chains[MAX_CHAINS];
extern QueueFamily g_queues[8];
extern int g_queue_count;
extern uint32_t g_pool_family;
extern int g_chain_count;

// --- shared helpers ---------------------------------------------------------

void log_line(const char *format, ...) __attribute__((format(printf, 1, 2)));
double now_seconds(void);

// --- device.c ---------------------------------------------------------------

bool create_resources(void);
void destroy_resources(void);
uint32_t family_for_queue(VkQueue queue);
void device_note_queue(VkQueue queue, int present, uint32_t family);
void device_reset_and_resolve(VkDevice device, VkPhysicalDevice physical,
                              PFN_vkGetDeviceProcAddr gdpa);

// --- swapchain.c ------------------------------------------------------------

Chain *find_chain(VkSwapchainKHR handle);

VKAPI_ATTR VkResult VKAPI_CALL overlay_CreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR *create_info,
    const VkAllocationCallbacks *allocator, VkSwapchainKHR *swapchain);
VKAPI_ATTR VkResult VKAPI_CALL overlay_GetSwapchainImagesKHR(VkDevice device,
                                                             VkSwapchainKHR swapchain,
                                                             uint32_t *count, VkImage *images);
VKAPI_ATTR void VKAPI_CALL overlay_DestroySwapchainKHR(VkDevice device,
                                                       VkSwapchainKHR swapchain,
                                                       const VkAllocationCallbacks *allocator);

// --- entry.c ----------------------------------------------------------------

VKAPI_ATTR void VKAPI_CALL overlay_GetDeviceQueue(VkDevice device, uint32_t family,
                                                  uint32_t index, VkQueue *queue);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL overlay_GetDeviceProcAddr(VkDevice device,
                                                                  const char *name);
VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL overlay_GetInstanceProcAddr(VkInstance instance,
                                                                    const char *name);
