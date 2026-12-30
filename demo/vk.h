/* The least Vulkan the demo and the test need: a device, pictures in host memory's order, one command buffer at a time. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <vulkan/vulkan.h>
static struct { VkInstance inst; VkPhysicalDevice phys; VkDevice dev; VkQueue q; VkCommandPool pool; VkCommandBuffer cmd; VkQueryPool qp; float period; char name[256]; int errors; } vk;
struct vkpic { VkImage img; VkDeviceMemory mem; VkImageView view; VkBuffer buf; VkDeviceMemory bmem; void *map; uint32_t w, h; };

static VKAPI_ATTR VkBool32 VKAPI_CALL vk_said(VkDebugUtilsMessageSeverityFlagBitsEXT s, VkDebugUtilsMessageTypeFlagsEXT t, const VkDebugUtilsMessengerCallbackDataEXT *d, void *u)
{ (void)s; (void)t; (void)u; vk.errors++; fprintf(stderr, "validation: %s\n", d->pMessage); return VK_FALSE; }

/* 1, or 0: no device with Vulkan 1.3 and dynamic rendering. FEATHER_VALIDATE=1: with the Khronos validation layer (its messages count as errors) */
static int vk_open(void)
{
    const char *layer = "VK_LAYER_KHRONOS_validation", *ext = VK_EXT_DEBUG_UTILS_EXTENSION_NAME, *want = getenv("FEATHER_VK_DEVICE");
    uint32_t val = getenv("FEATHER_VALIDATE") != NULL, n = 8, best = 0;
    VkValidationFeatureEnableEXT sync = VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT;
    VkValidationFeaturesEXT vf = { .sType = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT, .enabledValidationFeatureCount = 1, .pEnabledValidationFeatures = &sync };
    VkApplicationInfo ai = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO, .apiVersion = VK_API_VERSION_1_3 };
    VkInstanceCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO, .pNext = val ? &vf : NULL, .pApplicationInfo = &ai, .enabledLayerCount = val, .ppEnabledLayerNames = &layer, .enabledExtensionCount = val, .ppEnabledExtensionNames = &ext };
    if (vkCreateInstance(&ii, NULL, &vk.inst) != VK_SUCCESS) return 0;
    if (val) {
        VkDebugUtilsMessengerCreateInfoEXT mi = { .sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT, .messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT,
            .messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT, .pfnUserCallback = vk_said };
        VkDebugUtilsMessengerEXT m;
        ((PFN_vkCreateDebugUtilsMessengerEXT)vkGetInstanceProcAddr(vk.inst, "vkCreateDebugUtilsMessengerEXT"))(vk.inst, &mi, NULL, &m);
    }
    VkPhysicalDevice pd[8];
    vkEnumeratePhysicalDevices(vk.inst, &n, pd);
    for (uint32_t i = 0; i < n; i++) {
        VkPhysicalDeviceVulkan13Features f13 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES };
        VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &f13 };
        VkPhysicalDeviceProperties p;
        vkGetPhysicalDeviceProperties(pd[i], &p);
        if (p.apiVersion < VK_API_VERSION_1_3 || (want && !strstr(p.deviceName, want))) continue;
        vkGetPhysicalDeviceFeatures2(pd[i], &f2);
        uint32_t rank = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3 : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (f13.dynamicRendering && rank > best) { best = rank; vk.phys = pd[i]; vk.period = p.limits.timestampPeriod; memcpy(vk.name, p.deviceName, sizeof vk.name); }
    }
    if (!best) return 0;
    VkQueueFamilyProperties qf[16];
    uint32_t nq = 16, fam = 0;
    vkGetPhysicalDeviceQueueFamilyProperties(vk.phys, &nq, qf);
    while (fam < nq && !(qf[fam].queueFlags & VK_QUEUE_GRAPHICS_BIT)) fam++;
    if (fam == nq) return 0;
    float pr = 1.0f;
    VkDeviceQueueCreateInfo qi = { .sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO, .queueFamilyIndex = fam, .queueCount = 1, .pQueuePriorities = &pr };
    VkPhysicalDeviceVulkan13Features on = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES, .dynamicRendering = VK_TRUE };
    VkDeviceCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO, .pNext = &on, .queueCreateInfoCount = 1, .pQueueCreateInfos = &qi };
    if (vkCreateDevice(vk.phys, &di, NULL, &vk.dev) != VK_SUCCESS) return 0;
    vkGetDeviceQueue(vk.dev, fam, 0, &vk.q);
    VkCommandPoolCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = fam };
    vkCreateCommandPool(vk.dev, &pi, NULL, &vk.pool);
    VkCommandBufferAllocateInfo ca = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = vk.pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1 };
    vkAllocateCommandBuffers(vk.dev, &ca, &vk.cmd);
    VkQueryPoolCreateInfo qpi = { .sType = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 2 };
    return vkCreateQueryPool(vk.dev, &qpi, NULL, &vk.qp) == VK_SUCCESS;
}

static VkDeviceMemory vk_mem(VkMemoryRequirements r, VkMemoryPropertyFlags want)
{
    VkPhysicalDeviceMemoryProperties mp;
    VkDeviceMemory m = VK_NULL_HANDLE;
    uint32_t t = 0;
    vkGetPhysicalDeviceMemoryProperties(vk.phys, &mp);
    while (t < mp.memoryTypeCount && !((r.memoryTypeBits >> t & 1u) && (mp.memoryTypes[t].propertyFlags & want) == want)) t++;
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = r.size, .memoryTypeIndex = t };
    if (t == mp.memoryTypeCount || vkAllocateMemory(vk.dev, &ai, NULL, &m) != VK_SUCCESS) { fprintf(stderr, "no Vulkan memory\n"); exit(1); }
    return m;
}

static void vk_begin(void)
{
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
    vkBeginCommandBuffer(vk.cmd, &bi);
}
static void vk_run(void)
{
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &vk.cmd };
    vkEndCommandBuffer(vk.cmd);
    if (vkQueueSubmit(vk.q, 1, &si, VK_NULL_HANDLE) != VK_SUCCESS || vkQueueWaitIdle(vk.q) != VK_SUCCESS) { fprintf(stderr, "Vulkan submit failed\n"); exit(1); }
}

static void vk_to(const struct vkpic *p, VkImageLayout from, VkImageLayout to)
{
    VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT, .oldLayout = from, .newLayout = to,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = p->img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    vkCmdPipelineBarrier(vk.cmd, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

/* px: read by shaders from now on; NULL: to be drawn into (COLOR_ATTACHMENT_OPTIMAL) */
static struct vkpic vk_picture(uint32_t w, uint32_t h, const void *px)
{
    struct vkpic p = { .w = w, .h = h };
    VkMemoryRequirements r;
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = VK_FORMAT_R8G8B8A8_UNORM, .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
        .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT };
    vkCreateImage(vk.dev, &ii, NULL, &p.img);
    vkGetImageMemoryRequirements(vk.dev, p.img, &r);
    vkBindImageMemory(vk.dev, p.img, p.mem = vk_mem(r, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT), 0);
    VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = p.img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = ii.format, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    vkCreateImageView(vk.dev, &vi, NULL, &p.view);
    VkBufferCreateInfo bi = { .sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)w * h * 4, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT };
    vkCreateBuffer(vk.dev, &bi, NULL, &p.buf);
    vkGetBufferMemoryRequirements(vk.dev, p.buf, &r);
    vkBindBufferMemory(vk.dev, p.buf, p.bmem = vk_mem(r, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT), 0);
    vkMapMemory(vk.dev, p.bmem, 0, VK_WHOLE_SIZE, 0, &p.map);
    vk_begin();
    if (px) {
        VkBufferImageCopy c = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { w, h, 1 } };
        memcpy(p.map, px, (size_t)w * h * 4);
        vk_to(&p, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        vkCmdCopyBufferToImage(vk.cmd, p.buf, p.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &c);
        vk_to(&p, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    } else vk_to(&p, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk_run();
    return p;
}

/* a picture drawn into (COLOR_ATTACHMENT_OPTIMAL, and so again after): its bytes, valid until the next read of it */
static const unsigned char *vk_read(const struct vkpic *p)
{
    VkBufferImageCopy c = { .imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 }, .imageExtent = { p->w, p->h, 1 } };
    vk_begin();
    vk_to(p, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    vkCmdCopyImageToBuffer(vk.cmd, p->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, p->buf, 1, &c);
    vk_to(p, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    vk_run();
    return p->map;
}

static void vk_free(struct vkpic *p)
{
    vkDestroyImageView(vk.dev, p->view, NULL); vkDestroyImage(vk.dev, p->img, NULL); vkFreeMemory(vk.dev, p->mem, NULL);
    vkDestroyBuffer(vk.dev, p->buf, NULL); vkFreeMemory(vk.dev, p->bmem, NULL);
}
static void vk_close(void)
{
    vkDestroyQueryPool(vk.dev, vk.qp, NULL); vkDestroyCommandPool(vk.dev, vk.pool, NULL); vkDestroyDevice(vk.dev, NULL);  /* the messenger stays: it reports what was leaked */
}
