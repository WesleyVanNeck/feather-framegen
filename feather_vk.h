/* Feather on Vulkan: the same algorithm and shaders as feather.h, recorded into the caller's command buffers. Copyright (C) 2026 apklayer contributors.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
#ifndef FEATHER_VK_H
#define FEATHER_VK_H
#include <vulkan/vulkan_core.h>
#ifdef __cplusplus
extern "C" {
#endif

struct feather_vk;

struct feather_vk_info {
    VkPhysicalDevice physical;
    VkDevice device;                    /* with the dynamicRendering feature on (Vulkan 1.3, or VK_KHR_dynamic_rendering) */
    PFN_vkGetInstanceProcAddr get_proc; /* vkGetInstanceProcAddr; Feather itself links to no Vulkan library */
    VkInstance instance;
    VkFormat format;                    /* of the pictures it draws into: VK_FORMAT_R8G8B8A8_UNORM, _B8G8R8A8_UNORM... Not an _SRGB one: the arithmetic is on the encoded values */
    uint32_t in_flight;                 /* how many feather_vk_draw and feather_vk_upscale calls (together) may be recorded and not finished on the GPU: 1 to 64 */
};

/* NULL: something is missing or failed (a line on stderr) */
struct feather_vk *feather_vk_create(const struct feather_vk_info *info);

/* Both record into cmd, outside of a render pass, on a graphics queue; they return 0, or -1: nothing usable recorded. All command buffers go to one queue, in the order recorded.
 * They change the bound graphics pipeline, descriptor set 0, push constants, viewport and scissor.
 * Pictures read (a, b, src): VK_IMAGE_USAGE_SAMPLED_BIT, UNORM views, in SHADER_READ_ONLY_OPTIMAL, their writes made visible to fragment shader reads by the caller.
 * The picture drawn (out): COLOR_ATTACHMENT usage, in COLOR_ATTACHMENT_OPTIMAL, its old contents lost; it stays in that layout and the caller puts the barrier after it. */

/* The picture at t (0..1) between frames a and b, all w x h. ida, idb: the frames' numbers, as feather_draw's (feather.h): new for each frame, the motion is made once a pair */
int feather_vk_draw(struct feather_vk *f, VkCommandBuffer cmd, VkImageView a, VkImageView b, long long ida, long long idb, float t, uint32_t w, uint32_t h, VkImageView out);

/* src (sw x sh) enlarged into out (w x h). sharpness: 0 (bilinear) to 1 */
int feather_vk_upscale(struct feather_vk *f, VkCommandBuffer cmd, VkImageView src, uint32_t sw, uint32_t sh, float sharpness, uint32_t w, uint32_t h, VkImageView out);

/* forget the frames and pairs it knows: after a recorded command buffer was not submitted */
void feather_vk_reset(struct feather_vk *f);

/* all of it; the GPU has finished every command buffer it recorded into */
void feather_vk_destroy(struct feather_vk *f);

#ifdef __cplusplus
}
#endif
#endif
