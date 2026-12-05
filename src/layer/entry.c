#include "layer_internal.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "phasmohook/overlay.h"
#include "phasmohook/perf.h"

// --- logging ----------------------------------------------------------------

void log_line(const char *format, ...) {
    FILE *file = fopen("/tmp/PhasmoHook-vk.log", "a");
    if (file == NULL) {
        return;
    }
    va_list args;
    va_start(args, format);
    vfprintf(file, format, args);
    va_end(args);
    fputc('\n', file);
    fclose(file);
}

static PFN_vkGetInstanceProcAddr g_next_instance_proc = NULL;
static PFN_vkQueuePresentKHR g_next_present = NULL;

static double g_last_report = 0.0;
static unsigned long g_presents = 0;
static unsigned g_fps = 0;

// --- layer chaining ---------------------------------------------------------

static VkLayerInstanceCreateInfo *instance_chain_info(const VkInstanceCreateInfo *info) {
    VkLayerInstanceCreateInfo *chain = (VkLayerInstanceCreateInfo *)info->pNext;
    while (chain != NULL &&
           !(chain->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO &&
             chain->function == VK_LAYER_LINK_INFO)) {
        chain = (VkLayerInstanceCreateInfo *)chain->pNext;
    }
    return chain;
}

static VkLayerDeviceCreateInfo *device_chain_info(const VkDeviceCreateInfo *info) {
    VkLayerDeviceCreateInfo *chain = (VkLayerDeviceCreateInfo *)info->pNext;
    while (chain != NULL &&
           !(chain->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO &&
             chain->function == VK_LAYER_LINK_INFO)) {
        chain = (VkLayerDeviceCreateInfo *)chain->pNext;
    }
    return chain;
}

// --- hooks ------------------------------------------------------------------

VKAPI_ATTR void VKAPI_CALL overlay_GetDeviceQueue(VkDevice device, uint32_t family,
                                                  uint32_t index, VkQueue *queue) {
    if (g_device.GetDeviceQueue != NULL) {
        g_device.GetDeviceQueue(device, family, index, queue);
    }
    device_note_queue(queue != NULL ? *queue : VK_NULL_HANDLE, queue != NULL, family);
}

VKAPI_ATTR VkResult VKAPI_CALL overlay_QueuePresentKHR(
    VkQueue queue, const VkPresentInfoKHR *present_info) {
    ++g_presents;
    const double now = now_seconds();
    if (now - g_last_report >= 1.0) {
        g_fps = (unsigned)((double)g_presents / (now - g_last_report));
        log_line("overlay: %u fps", g_fps);
        g_presents = 0;
        g_last_report = now;
    }

    static int draw_enabled = -1;
    static int trace_budget = 4;
    if (draw_enabled < 0) {
        const char *draw = getenv("PHASMO_VK_DRAW");
        draw_enabled = (draw == NULL || draw[0] != '0') ? 1 : 0;
    }
    if (!draw_enabled) {
        return g_next_present != NULL ? g_next_present(queue, present_info) : VK_SUCCESS;
    }
    if (present_info != NULL && present_info->swapchainCount > 0 &&
        present_info->pSwapchains != NULL && present_info->pImageIndices != NULL) {
        Chain *chain = find_chain(present_info->pSwapchains[0]);
        if (trace_budget-- > 0) {
            log_line("present: swapchain=%p found=%p chains=%d", (void *)present_info->pSwapchains[0],
                     (void *)chain, g_chain_count);
        }
        if (chain != NULL && present_info->pImageIndices[0] < chain->image_count) {
            draw_overlay(queue, chain, present_info->pImageIndices[0], (int)g_fps);
        }
    }
    if (g_next_present == NULL) {
        return VK_SUCCESS;
    }
    return g_next_present(queue, present_info);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL overlay_GetDeviceProcAddr(VkDevice device,
                                                                  const char *name) {
    if (strcmp(name, "vkQueuePresentKHR") == 0) {
        return (PFN_vkVoidFunction)overlay_QueuePresentKHR;
    }
    if (strcmp(name, "vkGetDeviceProcAddr") == 0) {
        return (PFN_vkVoidFunction)overlay_GetDeviceProcAddr;
    }
    if (strcmp(name, "vkCreateSwapchainKHR") == 0) {
        return (PFN_vkVoidFunction)overlay_CreateSwapchainKHR;
    }
    if (strcmp(name, "vkGetSwapchainImagesKHR") == 0) {
        return (PFN_vkVoidFunction)overlay_GetSwapchainImagesKHR;
    }
    if (strcmp(name, "vkDestroySwapchainKHR") == 0) {
        return (PFN_vkVoidFunction)overlay_DestroySwapchainKHR;
    }
    if (strcmp(name, "vkGetDeviceQueue") == 0) {
        return (PFN_vkVoidFunction)overlay_GetDeviceQueue;
    }
    if (g_device.gdpa == NULL) {
        return NULL;
    }
    return g_device.gdpa(device, name);
}

// --- instance / device ------------------------------------------------------

static VKAPI_ATTR VkResult VKAPI_CALL overlay_CreateInstance(
    const VkInstanceCreateInfo *create_info, const VkAllocationCallbacks *allocator,
    VkInstance *instance) {
    VkLayerInstanceCreateInfo *chain = instance_chain_info(create_info);
    if (chain == NULL || chain->u.pLayerInfo == NULL) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    PFN_vkGetInstanceProcAddr next_proc = chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;

    PFN_vkCreateInstance create = (PFN_vkCreateInstance)next_proc(NULL, "vkCreateInstance");
    if (create == NULL) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkResult result = create(create_info, allocator, instance);
    if (result != VK_SUCCESS) {
        return result;
    }
    g_next_instance_proc = next_proc;
    perf_apply_process();
    log_line("overlay: instance %p", (void *)*instance);
    return VK_SUCCESS;
}

static VKAPI_ATTR VkResult VKAPI_CALL overlay_CreateDevice(VkPhysicalDevice physical_device,
                                                           const VkDeviceCreateInfo *create_info,
                                                           const VkAllocationCallbacks *allocator,
                                                           VkDevice *device) {
    VkLayerDeviceCreateInfo *chain = device_chain_info(create_info);
    if (chain == NULL || chain->u.pLayerInfo == NULL) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    PFN_vkGetInstanceProcAddr next_instance_proc =
        chain->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr next_device_proc = chain->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    chain->u.pLayerInfo = chain->u.pLayerInfo->pNext;

    PFN_vkCreateDevice create =
        (PFN_vkCreateDevice)next_instance_proc(VK_NULL_HANDLE, "vkCreateDevice");
    if (create == NULL) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    VkResult result = create(physical_device, create_info, allocator, device);
    if (result != VK_SUCCESS) {
        return result;
    }

    device_reset_and_resolve(*device, physical_device, next_device_proc);
    g_next_present = (PFN_vkQueuePresentKHR)next_device_proc(*device, "vkQueuePresentKHR");

    log_line("overlay: device %p present=%p", (void *)*device, (void *)g_next_present);
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL overlay_GetInstanceProcAddr(
    VkInstance instance, const char *name) {
    if (strcmp(name, "vkCreateInstance") == 0) {
        return (PFN_vkVoidFunction)overlay_CreateInstance;
    }
    if (strcmp(name, "vkCreateDevice") == 0) {
        return (PFN_vkVoidFunction)overlay_CreateDevice;
    }
    if (strcmp(name, "vkGetInstanceProcAddr") == 0) {
        return (PFN_vkVoidFunction)overlay_GetInstanceProcAddr;
    }
    if (g_next_instance_proc == NULL) {
        return NULL;
    }
    PFN_vkVoidFunction next = g_next_instance_proc(instance, name);
    if (strcmp(name, "vkQueuePresentKHR") == 0) {
        return (PFN_vkVoidFunction)overlay_QueuePresentKHR;
    }
    return next;
}

// --- loader interface -------------------------------------------------------

VKAPI_ATTR VkResult VKAPI_CALL
vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *version) {
    if (version->sType != LAYER_NEGOTIATE_INTERFACE_STRUCT) {
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    version->loaderLayerInterfaceVersion = 2;
    version->pfnGetInstanceProcAddr = overlay_GetInstanceProcAddr;
    version->pfnGetDeviceProcAddr = overlay_GetDeviceProcAddr;
    version->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL phasmo_GetInstanceProcAddr(VkInstance instance,
                                                                   const char *name) {
    return overlay_GetInstanceProcAddr(instance, name);
}

VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL phasmo_GetDeviceProcAddr(VkDevice device,
                                                                 const char *name) {
    return overlay_GetDeviceProcAddr(device, name);
}
