// The PC's Vulkan driver (lavapipe) as a phone's driver without dma-bufs shows itself: the same library behind a driver
// entry point that leaves the dma-buf extensions out of the device's list. Zink then takes the paths it takes there.
#define _GNU_SOURCE
#include <dlfcn.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>

#define EXPORT __attribute__((visibility("default")))

static void* driver(const char* name) {
    static void* lib;
    if (!lib) lib = dlopen(getenv("TEST_REAL_ICD"), RTLD_NOW | RTLD_LOCAL);
    return lib ? dlsym(lib, name) : NULL;
}

static PFN_vkEnumerateDeviceExtensionProperties real_list;

static VKAPI_ATTR VkResult VKAPI_CALL list(VkPhysicalDevice dev, const char* layer, uint32_t* count, VkExtensionProperties* out) {
    VkExtensionProperties all[512];
    uint32_t n = 512, kept = 0;
    const VkResult r = real_list(dev, layer, &n, all);
    if (r < 0) return r;
    for (uint32_t i = 0; i < n; ++i) {
        if (strstr(all[i].extensionName, "dma_buf") || strstr(all[i].extensionName, "drm_format_modifier")) continue;
        if (out && kept < *count) out[kept] = all[i];
        ++kept;
    }
    const VkResult done = out && *count < kept ? VK_INCOMPLETE : VK_SUCCESS;
    if (!out || *count > kept) *count = kept;
    return done;
}

typedef PFN_vkVoidFunction (*Get)(VkInstance, const char*);

EXPORT PFN_vkVoidFunction vk_icdGetInstanceProcAddr(VkInstance inst, const char* name) {
    Get get = (Get)driver("vk_icdGetInstanceProcAddr");
    PFN_vkVoidFunction f = get ? get(inst, name) : NULL;
    if (f && strcmp(name, "vkEnumerateDeviceExtensionProperties") == 0) {
        real_list = (PFN_vkEnumerateDeviceExtensionProperties)f;
        return (PFN_vkVoidFunction)list;
    }
    return f;
}

EXPORT PFN_vkVoidFunction vk_icdGetPhysicalDeviceProcAddr(VkInstance inst, const char* name) {
    if (strcmp(name, "vkEnumerateDeviceExtensionProperties") == 0) return vk_icdGetInstanceProcAddr(inst, name);
    Get get = (Get)driver("vk_icdGetPhysicalDeviceProcAddr");
    return get ? get(inst, name) : NULL;
}

EXPORT VkResult vk_icdNegotiateLoaderICDInterfaceVersion(uint32_t* version) {
    VkResult (*negotiate)(uint32_t*) = (VkResult (*)(uint32_t*))driver("vk_icdNegotiateLoaderICDInterfaceVersion");
    return negotiate ? negotiate(version) : VK_ERROR_INCOMPATIBLE_DRIVER;
}
