#include "layer_internal.h"

#include <string.h>

Chain *find_chain(VkSwapchainKHR handle) {
    for (int i = 0; i < g_chain_count; ++i) {
        if (g_chains[i].handle == handle) {
            return &g_chains[i];
        }
    }
    return NULL;
}

VKAPI_ATTR VkResult VKAPI_CALL overlay_CreateSwapchainKHR(
    VkDevice device, const VkSwapchainCreateInfoKHR *create_info,
    const VkAllocationCallbacks *allocator, VkSwapchainKHR *swapchain) {
    // The overlay copies pixels into the swapchain image, which is only legal
    // when the image was created with TRANSFER_DST usage. DXVK asks for
    // COLOR_ATTACHMENT only, so the flag is added on the way through.
    VkSwapchainCreateInfoKHR patched = *create_info;
    patched.imageUsage |= VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    VkResult result = g_device.CreateSwapchainKHR(device, &patched, allocator, swapchain);
    if (result == VK_SUCCESS) {
        Chain *chain = &g_chains[g_chain_count % MAX_CHAINS];
        ++g_chain_count;
        memset(chain, 0, sizeof(*chain));
        chain->handle = *swapchain;
        chain->format = create_info->imageFormat;
        chain->extent = create_info->imageExtent;
        chain->usage = patched.imageUsage;
        log_line("overlay: swapchain %p %ux%u format %d", (void *)*swapchain,
                 create_info->imageExtent.width, create_info->imageExtent.height,
                 (int)create_info->imageFormat);
    }
    return result;
}

VKAPI_ATTR void VKAPI_CALL overlay_DestroySwapchainKHR(VkDevice device,
                                                      VkSwapchainKHR swapchain,
                                                      const VkAllocationCallbacks *allocator) {
    Chain *chain = find_chain(swapchain);
    if (chain != NULL) {
        memset(chain, 0, sizeof(*chain));
    }
    if (g_device.DestroySwapchainKHR != NULL) {
        for (int i = 0; i < g_chain_count; ++i) {
            if (g_chains[i].handle != swapchain) {
                continue;
            }
            for (uint32_t v = 0; v < g_chains[i].image_count; ++v) {
                if (g_chains[i].views[v] != VK_NULL_HANDLE &&
                    g_device.DestroyImageView != NULL) {
                    g_device.DestroyImageView(device, g_chains[i].views[v], allocator);
                }
                g_chains[i].views[v] = VK_NULL_HANDLE;
            }
            break;
        }
        g_device.DestroySwapchainKHR(device, swapchain, allocator);
    }
}

VKAPI_ATTR VkResult VKAPI_CALL overlay_GetSwapchainImagesKHR(VkDevice device,
                                                             VkSwapchainKHR swapchain,
                                                             uint32_t *count,
                                                             VkImage *images) {
    VkResult result = g_device.GetSwapchainImagesKHR(device, swapchain, count, images);
    if (result == VK_SUCCESS && images != NULL) {
        Chain *chain = find_chain(swapchain);
        if (chain != NULL) {
            chain->image_count = *count < MAX_IMAGES ? *count : MAX_IMAGES;
            for (uint32_t i = 0; i < chain->image_count; ++i) {
                chain->images[i] = images[i];
            }
        }
    }
    return result;
}
