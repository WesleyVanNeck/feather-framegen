/* Feather on Vulkan (feather_vk.h). The passes, their order and their inputs are feather.c's, which describes the algorithm; the shaders are the same sources (tools/gen-spv.py).
 * One descriptor layout for all: four sampled pictures; one push constant block. Working pictures rest in SHADER_READ_ONLY_OPTIMAL between passes. What a call replaces (a new size)
 * is destroyed when its slot comes round again, so by then the GPU is done with it. Copyright (C) 2026 apklayer contributors. SPDX-License-Identifier: AGPL-3.0-or-later */
#include "feather_vk.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feather_spv.h"

enum { P_DOWN, P_HALF, P_GAIN, P_TURN, P_TURNMIN, P_SEARCH, P_REF, P_LK, P_SMOOTH, P_CUTN, P_CUT, P_PACK, P_PIC, P_UP, P_N };
enum { PASSES = 24, TRASH = 32, SLOTS = 64 };  /* the most passes in a call: 8 for two frames, 12 for the pair, 1 picture */

#define FUNCS(X) X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory) X(CreateImageView) X(DestroyImageView) \
    X(CreateSampler) X(DestroySampler) X(CreateShaderModule) X(DestroyShaderModule) X(CreateDescriptorSetLayout) X(DestroyDescriptorSetLayout) X(CreatePipelineLayout) \
    X(DestroyPipelineLayout) X(CreateGraphicsPipelines) X(DestroyPipeline) X(CreateDescriptorPool) X(DestroyDescriptorPool) X(ResetDescriptorPool) X(AllocateDescriptorSets) \
    X(UpdateDescriptorSets) X(CmdPipelineBarrier) X(CmdBindPipeline) X(CmdBindDescriptorSets) X(CmdPushConstants) X(CmdSetViewport) X(CmdSetScissor) X(CmdDraw)

struct push { float px[2], lpx[2], cpx[2], opx[2], msz[2], st[2], src[2], t, n, sp, sharp; };  /* the offsets: PUSH in tools/gen-spv.py */
struct rt { VkImage img; VkDeviceMemory mem; VkImageView view; uint32_t w, h; };
struct slot { VkDescriptorPool pool; struct rt trash[TRASH]; int n; };

struct feather_vk {
    VkDevice dev;
    VkPhysicalDeviceMemoryProperties mp;
    VkFormat fmt;
#define X(n) PFN_vk##n n;
    FUNCS(X)
#undef X
    PFN_vkCmdBeginRendering Begin;
    PFN_vkCmdEndRendering End;
    VkSampler smp;
    VkDescriptorSetLayout dsl;
    VkPipelineLayout pl;
    VkPipeline p[P_N];
    struct slot s[SLOTS];
    uint32_t slots, at;
    int bad;  /* a pass of this call failed */
    VkImage drawn;  /* the last pass's picture, not readable yet (between) */
    struct { long long id; struct rt l[4]; int used; } py[3];
    int tick, next;
    struct rt gk, tn, tc, gl, mv32, mv16, t0, t1, cn, ct;
    struct { long long a, b; struct rt mf; int ok; } c[2];  /* the last two pairs */
};

static void rt_free(struct feather_vk *f, struct rt *r)
{
    if (r->view) f->DestroyImageView(f->dev, r->view, NULL);
    if (r->img) f->DestroyImage(f->dev, r->img, NULL);
    if (r->mem) f->FreeMemory(f->dev, r->mem, NULL);
    memset(r, 0, sizeof *r);
}

/* a working picture of w x h, bytes or half floats: 1, or 0 */
static int target(struct feather_vk *f, struct rt *r, uint32_t w, uint32_t h, int half)
{
    if (r->view && r->w == w && r->h == h) return 1;
    struct slot *s = &f->s[f->at];
    if (r->img) { if (s->n == TRASH) return 0; s->trash[s->n++] = *r; memset(r, 0, sizeof *r); }
    VkFormat fmt = half ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM;
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = fmt, .extent = { w, h, 1 }, .mipLevels = 1, .arrayLayers = 1,
        .samples = VK_SAMPLE_COUNT_1_BIT, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT };
    if (f->CreateImage(f->dev, &ii, NULL, &r->img) != VK_SUCCESS) { r->img = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr;
    f->GetImageMemoryRequirements(f->dev, r->img, &mr);
    uint32_t type = UINT32_MAX;
    for (uint32_t i = 0; i < f->mp.memoryTypeCount && type == UINT32_MAX; i++)
        if ((mr.memoryTypeBits >> i & 1u) && (f->mp.memoryTypes[i].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT)) type = i;
    for (uint32_t i = 0; i < f->mp.memoryTypeCount && type == UINT32_MAX; i++) if (mr.memoryTypeBits >> i & 1u) type = i;
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = type };
    VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = r->img, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = fmt,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    if (f->AllocateMemory(f->dev, &ai, NULL, &r->mem) != VK_SUCCESS) { r->mem = VK_NULL_HANDLE; rt_free(f, r); return 0; }
    if (f->BindImageMemory(f->dev, r->img, r->mem, 0) != VK_SUCCESS) { rt_free(f, r); return 0; }
    if (f->CreateImageView(f->dev, &vi, NULL, &r->view) != VK_SUCCESS) { r->view = VK_NULL_HANDLE; rt_free(f, r); return 0; }
    r->w = w; r->h = h;
    return 1;
}

static VkPipeline pipeline(struct feather_vk *f, VkShaderModule vs, const uint32_t *code, size_t size, VkFormat fmt)
{
    VkShaderModule fs;
    VkShaderModuleCreateInfo mi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = size, .pCode = code };
    if (f->CreateShaderModule(f->dev, &mi, NULL, &fs) != VK_SUCCESS) return VK_NULL_HANDLE;
    VkPipelineShaderStageCreateInfo st[2] = {
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_VERTEX_BIT, .module = vs, .pName = "main" },
        { .sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_FRAGMENT_BIT, .module = fs, .pName = "main" } };
    VkPipelineVertexInputStateCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO };
    VkPipelineInputAssemblyStateCreateInfo ia = { .sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST };
    VkPipelineViewportStateCreateInfo vp = { .sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1 };
    VkPipelineRasterizationStateCreateInfo rs = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .cullMode = VK_CULL_MODE_NONE, .lineWidth = 1.0f };
    VkPipelineMultisampleStateCreateInfo ms = { .sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = VK_SAMPLE_COUNT_1_BIT };
    VkPipelineColorBlendAttachmentState at = { .colorWriteMask = 0xf };
    VkPipelineColorBlendStateCreateInfo cb = { .sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .attachmentCount = 1, .pAttachments = &at };
    VkDynamicState dyn[2] = { VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR };
    VkPipelineDynamicStateCreateInfo ds = { .sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = 2, .pDynamicStates = dyn };
    VkPipelineRenderingCreateInfo ri = { .sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = 1, .pColorAttachmentFormats = &fmt };
    VkGraphicsPipelineCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri, .stageCount = 2, .pStages = st, .pVertexInputState = &vi,
        .pInputAssemblyState = &ia, .pViewportState = &vp, .pRasterizationState = &rs, .pMultisampleState = &ms, .pColorBlendState = &cb, .pDynamicState = &ds, .layout = f->pl };
    VkPipeline p = VK_NULL_HANDLE;
    if (f->CreateGraphicsPipelines(f->dev, VK_NULL_HANDLE, 1, &pi, NULL, &p) != VK_SUCCESS) p = VK_NULL_HANDLE;
    f->DestroyShaderModule(f->dev, fs, NULL);
    return p;
}

/* everything that lives as long as f: 0, or what failed */
static const char *setup(struct feather_vk *f)
{
    VkSamplerCreateInfo si = { .sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .magFilter = VK_FILTER_LINEAR, .minFilter = VK_FILTER_LINEAR,
        .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE };
    if (f->CreateSampler(f->dev, &si, NULL, &f->smp) != VK_SUCCESS) return "sampler";
    VkSampler smp[4] = { f->smp, f->smp, f->smp, f->smp };
    VkDescriptorSetLayoutBinding b[4];
    for (uint32_t i = 0; i < 4; i++)
        b[i] = (VkDescriptorSetLayoutBinding){ .binding = i, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .descriptorCount = 1, .stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT, .pImmutableSamplers = &smp[i] };
    VkDescriptorSetLayoutCreateInfo di = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 4, .pBindings = b };
    if (f->CreateDescriptorSetLayout(f->dev, &di, NULL, &f->dsl) != VK_SUCCESS) return "descriptor layout";
    VkPushConstantRange pr = { VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof(struct push) };
    VkPipelineLayoutCreateInfo li = { .sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &f->dsl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr };
    if (f->CreatePipelineLayout(f->dev, &li, NULL, &f->pl) != VK_SUCCESS) return "pipeline layout";
    for (uint32_t i = 0; i < f->slots; i++) {
        VkDescriptorPoolSize ps = { VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, PASSES * 4 };
        VkDescriptorPoolCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = PASSES, .poolSizeCount = 1, .pPoolSizes = &ps };
        if (f->CreateDescriptorPool(f->dev, &pi, NULL, &f->s[i].pool) != VK_SUCCESS) return "descriptor pool";
    }
#define S(n) SPV_##n, sizeof SPV_##n
    static const struct { const uint32_t *code; size_t size; int out; } sh[P_N] = {  /* out: 0 bytes, 1 half floats, 2 the caller's format */
        [P_DOWN] = { S(DOWN), 0 }, [P_HALF] = { S(HALF), 0 }, [P_GAIN] = { S(GAIN), 1 }, [P_TURN] = { S(TURN), 1 }, [P_TURNMIN] = { S(TURNMIN), 1 }, [P_SEARCH] = { S(SEARCH), 1 },
        [P_REF] = { S(REF), 1 }, [P_LK] = { S(LK), 1 }, [P_SMOOTH] = { S(SMOOTH), 1 }, [P_CUTN] = { S(CUTN), 0 }, [P_CUT] = { S(CUT), 1 }, [P_PACK] = { S(PACK), 1 },
        [P_PIC] = { S(PIC), 2 }, [P_UP] = { S(UP31), 2 } };
#undef S
    VkShaderModule vs;
    VkShaderModuleCreateInfo mi = { .sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = sizeof SPV_VS, .pCode = SPV_VS };
    if (f->CreateShaderModule(f->dev, &mi, NULL, &vs) != VK_SUCCESS) return "vertex shader";
    int ok = 1;
    for (int i = 0; i < P_N && ok; i++)
        ok = (f->p[i] = pipeline(f, vs, sh[i].code, sh[i].size, sh[i].out == 2 ? f->fmt : sh[i].out ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R8G8B8A8_UNORM)) != VK_NULL_HANDLE;
    f->DestroyShaderModule(f->dev, vs, NULL);
    return ok ? NULL : "pipeline";
}

struct feather_vk *feather_vk_create(const struct feather_vk_info *i)
{
    if (!i || !i->get_proc || !i->device || i->in_flight < 1 || i->in_flight > SLOTS) { fprintf(stderr, "[feather] Vulkan: bad feather_vk_info\n"); return NULL; }
    struct feather_vk *f = calloc(1, sizeof *f);
    if (!f) return NULL;
    PFN_vkGetDeviceProcAddr dpa = (PFN_vkGetDeviceProcAddr)i->get_proc(i->instance, "vkGetDeviceProcAddr");
    PFN_vkGetPhysicalDeviceMemoryProperties gmp = (PFN_vkGetPhysicalDeviceMemoryProperties)i->get_proc(i->instance, "vkGetPhysicalDeviceMemoryProperties");
    const char *miss = dpa && gmp ? NULL : "vkGetDeviceProcAddr";
    if (!miss) {
#define X(n) if (!(f->n = (PFN_vk##n)dpa(i->device, "vk" #n))) miss = "vk" #n;
        FUNCS(X)
#undef X
        if (!(f->Begin = (PFN_vkCmdBeginRendering)dpa(i->device, "vkCmdBeginRendering"))) f->Begin = (PFN_vkCmdBeginRendering)dpa(i->device, "vkCmdBeginRenderingKHR");
        if (!(f->End = (PFN_vkCmdEndRendering)dpa(i->device, "vkCmdEndRendering"))) f->End = (PFN_vkCmdEndRendering)dpa(i->device, "vkCmdEndRenderingKHR");
        if (!f->Begin || !f->End) miss = "dynamic rendering";
    }
    if (miss) { fprintf(stderr, "[feather] Vulkan: no %s\n", miss); free(f); return NULL; }
    gmp(i->physical, &f->mp);
    f->dev = i->device; f->fmt = i->format; f->slots = i->in_flight;
    feather_vk_reset(f);
    if ((miss = setup(f))) { fprintf(stderr, "[feather] Vulkan: %s failed\n", miss); feather_vk_destroy(f); return NULL; }
    return f;
}

/* the next call's slot: its descriptor sets and what was replaced in it are free again */
static void turn(struct feather_vk *f)
{
    f->at = (f->at + 1) % f->slots;
    struct slot *s = &f->s[f->at];
    for (int i = 0; i < s->n; i++) rt_free(f, &s->trash[i]);
    s->n = 0;
    f->bad = f->ResetDescriptorPool(f->dev, s->pool, 0) != VK_SUCCESS;
}

/* one barrier between two passes: the picture the last one drew becomes readable, dst (NULL: none) drawable; its earlier readers, in an earlier command buffer too, are done */
static void between(struct feather_vk *f, VkCommandBuffer cmd, const struct rt *dst)
{
    const VkImageMemoryBarrier any = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    VkImageMemoryBarrier b[2];
    VkPipelineStageFlags from = 0, to = 0;
    uint32_t n = 0;
    if (f->drawn) {
        b[n] = any; b[n].image = f->drawn;
        b[n].srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT; b[n].dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        b[n].oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL; b[n++].newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        from |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT; to |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT;
    }
    if (dst) {
        b[n] = any; b[n].image = dst->img;
        b[n].dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        b[n].oldLayout = VK_IMAGE_LAYOUT_UNDEFINED; b[n++].newLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        from |= VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT; to |= VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    }
    f->drawn = dst ? dst->img : VK_NULL_HANDLE;
    if (n) f->CmdPipelineBarrier(cmd, from, to, 0, 0, NULL, 0, NULL, n, b);
}

static void draw(struct feather_vk *f, VkCommandBuffer cmd, int prog, VkImageView out, uint32_t w, uint32_t h, struct push k, const VkImageView in[4])
{
    VkDescriptorSet set;
    VkDescriptorSetAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorPool = f->s[f->at].pool, .descriptorSetCount = 1, .pSetLayouts = &f->dsl };
    if (f->bad || f->AllocateDescriptorSets(f->dev, &ai, &set) != VK_SUCCESS) { f->bad = 1; return; }
    VkDescriptorImageInfo ii[4];
    VkWriteDescriptorSet wr[4];
    uint32_t n = 0;
    for (uint32_t i = 0; i < 4; i++) if (in[i]) {
        ii[n] = (VkDescriptorImageInfo){ .imageView = in[i], .imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL };
        wr[n] = (VkWriteDescriptorSet){ .sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = set, .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, .pImageInfo = &ii[n] };
        n++;
    }
    f->UpdateDescriptorSets(f->dev, n, wr, 0, NULL);
    k.px[0] = 1.0f / (float)w; k.px[1] = 1.0f / (float)h;
    VkRenderingAttachmentInfo at = { .sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO, .imageView = out, .imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .loadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE, .storeOp = VK_ATTACHMENT_STORE_OP_STORE };
    VkRenderingInfo ri = { .sType = VK_STRUCTURE_TYPE_RENDERING_INFO, .renderArea = { { 0, 0 }, { w, h } }, .layerCount = 1, .colorAttachmentCount = 1, .pColorAttachments = &at };
    VkViewport vp = { 0, 0, (float)w, (float)h, 0, 1 };
    f->Begin(cmd, &ri);
    f->CmdBindPipeline(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, f->p[prog]);
    f->CmdBindDescriptorSets(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, f->pl, 0, 1, &set, 0, NULL);
    f->CmdPushConstants(cmd, f->pl, VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof k, &k);
    f->CmdSetViewport(cmd, 0, 1, &vp);
    f->CmdSetScissor(cmd, 0, 1, &ri.renderArea);
    f->CmdDraw(cmd, 3, 1, 0, 0);
    f->End(cmd);
}

/* a pass into a working picture. in: bindings 0 to 3 (BIND in tools/gen-spv.py) */
#define IN(...) (const VkImageView[4]){ __VA_ARGS__ }
#define K(...) (struct push){ __VA_ARGS__ }
static void pass(struct feather_vk *f, VkCommandBuffer cmd, int prog, const struct rt *dst, struct push k, const VkImageView in[4])
{
    between(f, cmd, dst);
    draw(f, cmd, prog, dst->view, dst->w, dst->h, k, in);
}

static int pyramid(struct feather_vk *f, VkCommandBuffer cmd, VkImageView src, long long id, const uint32_t *w, const uint32_t *h, int keep)
{
    int k = -1;
    for (int i = 0; i < 3; i++) if (f->py[i].id == id && f->py[i].l[0].w == w[0] && f->py[i].l[0].h == h[0]) { f->py[i].used = ++f->tick; return i; }
    for (int i = 0; i < 3; i++) if (i != keep && (k < 0 || f->py[i].used < f->py[k].used)) k = i;
    f->py[k].id = -1;
    for (int i = 0; i < 4; i++) if (!target(f, &f->py[k].l[i], w[i], h[i], 0)) return -1;
    pass(f, cmd, P_DOWN, &f->py[k].l[0], K(0), IN(src));
    for (int i = 1; i < 4; i++) pass(f, cmd, P_HALF, &f->py[k].l[i], K(0), IN(f->py[k].l[i - 1].view));
    f->py[k].id = id; f->py[k].used = ++f->tick;
    return k;
}

/* the pair's field: its cache entry, or -1 */
static int field(struct feather_vk *f, VkCommandBuffer cmd, VkImageView a, VkImageView b, long long ida, long long idb, uint32_t ow, uint32_t oh)
{
    uint32_t w[4], h[4];
    w[0] = (ow + 3) / 4; h[0] = (oh + 3) / 4;
    for (int i = 1; i < 4; i++) { w[i] = (w[i - 1] + 1) / 2; h[i] = (h[i - 1] + 1) / 2; }
    for (int i = 0; i < 2; i++) if (f->c[i].ok && f->c[i].a == ida && f->c[i].b == idb && f->c[i].mf.w == w[1] && f->c[i].mf.h == h[1]) return i;
    int k = f->next;
    f->next ^= 1;
    f->c[k].ok = 0;
    struct rt *mf = &f->c[k].mf;
    if (!target(f, &f->gk, 1, 1, 1) || !target(f, &f->tn, 46, 24, 1) || !target(f, &f->tc, 46, 1, 1) || !target(f, &f->gl, 1, 1, 1) || !target(f, &f->mv32, w[3], h[3], 1)
        || !target(f, &f->mv16, w[2], h[2], 1) || !target(f, &f->t0, w[1], h[1], 1) || !target(f, &f->t1, w[1], h[1], 1) || !target(f, &f->cn, 32, 18, 0) || !target(f, &f->ct, 1, 1, 1)
        || !target(f, mf, w[1], h[1], 1)) return -1;
    int pa = pyramid(f, cmd, a, ida, w, h, -1), pb = pa < 0 ? -1 : pyramid(f, cmd, b, idb, w, h, pa);
    if (pb < 0) return -1;
    VkImageView la[4], lb[4], gk = f->gk.view;
    for (int i = 0; i < 4; i++) { la[i] = f->py[pa].l[i].view; lb[i] = f->py[pb].l[i].view; }
#define PX(i) { 1.0f / (float)w[i], 1.0f / (float)h[i] }
    pass(f, cmd, P_GAIN, &f->gk, K(0), IN(la[3], lb[3]));
    pass(f, cmd, P_TURN, &f->tn, K(.lpx = PX(3)), IN(la[3], lb[3], VK_NULL_HANDLE, gk));
    pass(f, cmd, P_TURNMIN, &f->tc, K(.st = { 0.0f, 1.0f / 24.0f }, .n = 24.0f), IN(f->tn.view));
    pass(f, cmd, P_TURNMIN, &f->gl, K(.st = { 1.0f / 46.0f, 0.0f }, .n = 46.0f), IN(f->tc.view));
    pass(f, cmd, P_SEARCH, &f->mv32, K(0), IN(la[3], lb[3], f->gl.view, gk));
    pass(f, cmd, P_REF, &f->mv16, K(.cpx = PX(3)), IN(la[2], lb[2], f->mv32.view, gk));
    pass(f, cmd, P_REF, &f->t0, K(.cpx = PX(2)), IN(la[1], lb[1], f->mv16.view, gk));
    pass(f, cmd, P_SMOOTH, &f->t1, K(.sp = 3.0f), IN(la[1], lb[1], f->t0.view, gk));
    pass(f, cmd, P_LK, &f->t0, K(0), IN(la[0], lb[0], f->t1.view, gk));
    pass(f, cmd, P_CUTN, &f->cn, K(.lpx = PX(0)), IN(la[0], lb[0], f->t0.view, f->gl.view));
    pass(f, cmd, P_CUT, &f->ct, K(0), IN(f->cn.view, VK_NULL_HANDLE, VK_NULL_HANDLE, gk));
    pass(f, cmd, P_PACK, mf, K(.opx = { 1.0f / (float)ow, 1.0f / (float)oh }), IN(a, b, f->t0.view, f->ct.view));
#undef PX
    f->c[k].a = ida; f->c[k].b = idb; f->c[k].ok = 1;
    return k;
}

int feather_vk_draw(struct feather_vk *f, VkCommandBuffer cmd, VkImageView a, VkImageView b, long long ida, long long idb, float t, uint32_t w, uint32_t h, VkImageView out)
{
    if (!f || !cmd || !a || !b || !out || ida < 0 || idb < 0 || ida == idb || !w || !h) return -1;
    turn(f);
    int k = f->bad ? -1 : field(f, cmd, a, b, ida, idb, w, h);
    between(f, cmd, NULL);
    if (k >= 0) draw(f, cmd, P_PIC, out, w, h, K(.msz = { (float)f->c[k].mf.w, (float)f->c[k].mf.h }, .t = t), IN(a, b, f->c[k].mf.view));
    if (k < 0 || f->bad) { feather_vk_reset(f); return -1; }
    return 0;
}

int feather_vk_upscale(struct feather_vk *f, VkCommandBuffer cmd, VkImageView src, uint32_t sw, uint32_t sh, float sharpness, uint32_t w, uint32_t h, VkImageView out)
{
    if (!f || !cmd || !src || !out || !sw || !sh || !w || !h) return -1;
    turn(f);
    draw(f, cmd, P_UP, out, w, h, K(.src = { (float)sw, (float)sh }, .sharp = 1.0f + (sharpness < 0 ? 0 : sharpness > 1 ? 1 : sharpness)), IN(src));
    return f->bad ? -1 : 0;
}

void feather_vk_reset(struct feather_vk *f)
{
    if (!f) return;
    for (int i = 0; i < 3; i++) f->py[i].id = -1;
    f->c[0].ok = f->c[1].ok = 0;
}

void feather_vk_destroy(struct feather_vk *f)
{
    if (!f) return;
    struct rt *r[] = { &f->gk, &f->tn, &f->tc, &f->gl, &f->mv32, &f->mv16, &f->t0, &f->t1, &f->cn, &f->ct, &f->c[0].mf, &f->c[1].mf };
    for (unsigned i = 0; i < sizeof r / sizeof *r; i++) rt_free(f, r[i]);
    for (int i = 0; i < 3; i++) for (int j = 0; j < 4; j++) rt_free(f, &f->py[i].l[j]);
    for (uint32_t i = 0; i < f->slots; i++) {
        for (int j = 0; j < f->s[i].n; j++) rt_free(f, &f->s[i].trash[j]);
        if (f->s[i].pool) f->DestroyDescriptorPool(f->dev, f->s[i].pool, NULL);
    }
    for (int i = 0; i < P_N; i++) if (f->p[i]) f->DestroyPipeline(f->dev, f->p[i], NULL);
    if (f->pl) f->DestroyPipelineLayout(f->dev, f->pl, NULL);
    if (f->dsl) f->DestroyDescriptorSetLayout(f->dev, f->dsl, NULL);
    if (f->smp) f->DestroySampler(f->dev, f->smp, NULL);
    free(f);
}
