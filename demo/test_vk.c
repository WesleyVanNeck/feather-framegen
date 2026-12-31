/* test.c's checks on Vulkan, and more pictures of a pair, a new size with work still queued, the time. Exit 77 (skipped) without a Vulkan 1.3 device. FEATHER_VALIDATE=1: with the
 * validation layer. feather-test-vk a.raw b.raw out.raw W H [t] [W2 H2]: that pair (RGBA bytes) instead, enlarged when W2 H2 are given. SPDX-License-Identifier: MIT */
#include "vk.h"
#include "../feather_vk.h"
#include "pictures.h"

static void layout_read(const struct vkpic *p, int read) { VkImageLayout c = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, s = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; vk_to(p, read ? c : s, read ? s : c); }

static int one(struct feather_vk *f, const struct vkpic *a, const struct vkpic *b, long long ia, long long ib, float t, const struct vkpic *o)
{
    vk_begin();
    int r = feather_vk_draw(f, vk.cmd, a->view, b->view, ia, ib, t, o->w, o->h, o->view);
    vk_run();
    return r;
}

/* GPU ms of one picture of a new pair: four a submission, the least of 100. How much moves in the pictures changes it: compare on the same ones */
static double timed(struct feather_vk *f, const struct vkpic *a, const struct vkpic *b, const struct vkpic *o)
{
    double best = 1e9;
    for (int i = 0; i < 400; i += 4) {
        uint64_t q[2];
        vk_begin();
        vkCmdResetQueryPool(vk.cmd, vk.qp, 0, 2);
        vkCmdWriteTimestamp(vk.cmd, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, vk.qp, 0);
        for (int j = i; j < i + 4; j++) {
            feather_vk_draw(f, vk.cmd, j & 1 ? b->view : a->view, j & 1 ? a->view : b->view, 1000 + j, 1001 + j, 0.5f, o->w, o->h, o->view);
            vk_to(o, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
        }
        vkCmdWriteTimestamp(vk.cmd, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, vk.qp, 1);
        vk_run();
        vkGetQueryPoolResults(vk.dev, vk.qp, 0, 2, sizeof q, q, 8, VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WAIT_BIT);
        double ms = (double)(q[1] - q[0]) * vk.period * 1e-6 / 4;
        best = ms < best ? ms : best;
    }
    return best;
}

static int files(struct feather_vk *f, int argc, char **argv)
{
    uint32_t w = (uint32_t)atoi(argv[4]), h = (uint32_t)atoi(argv[5]), w2 = argc > 8 ? (uint32_t)atoi(argv[7]) : 0, h2 = argc > 8 ? (uint32_t)atoi(argv[8]) : 0;
    unsigned char *p[2];
    for (int i = 0; i < 2; i++) {
        FILE *in = fopen(argv[1 + i], "rb");
        p[i] = malloc((size_t)w * h * 4);
        if (!in || !p[i] || fread(p[i], 4, (size_t)w * h, in) != (size_t)w * h) { fprintf(stderr, "cannot read %s\n", argv[1 + i]); return 1; }
        fclose(in);
    }
    struct vkpic a = vk_picture(w, h, p[0]), b = vk_picture(w, h, p[1]), o = vk_picture(w, h, NULL), u = { 0 }, *r = &o;
    if (one(f, &a, &b, 0, 1, argc > 6 ? (float)atof(argv[6]) : 0.5f, &o)) return 1;
    if (w2 && h2) {
        u = vk_picture(w2, h2, NULL); r = &u;
        vk_begin(); layout_read(&o, 1);
        if (feather_vk_upscale(f, vk.cmd, o.view, w, h, 1.0f, w2, h2, u.view)) return 1;
        vk_run();
    }
    FILE *out = fopen(argv[3], "wb");
    if (!out || fwrite(vk_read(r), 4, (size_t)r->w * r->h, out) != (size_t)r->w * r->h || fclose(out)) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
    if (r == &o) printf("%.3f ms a picture of a new pair\n", timed(f, &a, &b, &o));
    return 0;
}

int main(int argc, char **argv)
{
    int bad = 0;
    if (!vk_open()) { printf("skipped: no Vulkan 1.3 device with dynamic rendering\n"); return 77; }
    printf("%s\n", vk.name);
    struct feather_vk *f = feather_vk_create(&(struct feather_vk_info){ .physical = vk.phys, .device = vk.dev, .get_proc = vkGetInstanceProcAddr, .instance = vk.inst, .format = VK_FORMAT_R8G8B8A8_UNORM, .in_flight = 4 });
    if (!f) { printf("FAIL feather_vk_create\n"); return 1; }
    if (argc > 5) return files(f, argc, argv);
    picture(A, 0, 0, 1); picture(B, 14, 6, 1); picture(M, 7, 3, 1);
    struct vkpic a = vk_picture(W, H, A), b = vk_picture(W, H, B), o = vk_picture(W, H, NULL), big = vk_picture(W * 2, H * 2, NULL);
    bad += check("drawn", one(f, &a, &b, 0, 1, 0.5f, &o) == 0, 0);
    float made = off(vk_read(&o), M);
    for (size_t i = 0; i < sizeof O; i++) O[i] = (unsigned char)((A[i] + B[i]) / 2);
    float blend = off(O, M);
    bad += check("a plain blend's error (levels)", blend > 3.0f, blend);
    bad += check("the generated picture's error", made < 1.5f && made < 0.25f * blend, made);
    picture(M, 3.5f, 1.5f, 1);
    one(f, &a, &b, 0, 1, 0.25f, &o);
    made = off(vk_read(&o), M);
    bad += check("a second picture of the pair, at a quarter, error", made < 2.0f, made);
    picture(B, 200, 0, 1); picture(M, 100, 0, 1);  /* a fast turn of the camera, beyond the block search */
    struct vkpic d = vk_picture(W, H, B);
    one(f, &a, &d, 0, 3, 0.5f, &o);
    made = off(vk_read(&o), M);
    bad += check("a fast turn, error (missed: 35 or more)", made < 5.0f, made);
    picture(B, 0, 0, 2);
    struct vkpic c = vk_picture(W, H, B);
    one(f, &b, &c, 1, 2, 0.5f, &o);
    made = off(vk_read(&o), B);
    bad += check("a cut shows the newer frame, error", made < 0.6f, made);
    memcpy(O, vk_read(&o), sizeof O);
    int lo = 255, hi = 0, l2 = 255, h2 = 0;
    vk_begin();
    layout_read(&o, 1);
    bad += check("upscaled", feather_vk_upscale(f, vk.cmd, o.view, W, H, 1.0f, W * 2, H * 2, big.view) == 0, 0);
    layout_read(&o, 0);
    vk_run();
    memcpy(U, vk_read(&big), sizeof U);
    for (int i = 0; i < W * H; i++) { int v = O[i * 4 + 1]; lo = v < lo ? v : lo; hi = v > hi ? v : hi; }
    for (int i = 0; i < W * H * 4; i++) { int v = U[i * 4 + 1]; l2 = v < l2 ? v : l2; h2 = v > h2 ? v : h2; }
    bad += check("no ringing: levels outside the source's range", l2 >= lo - 1 && h2 <= hi + 1, (float)((lo - l2 > 0 ? lo - l2 : 0) + (h2 - hi > 0 ? h2 - hi : 0)));
    int r = 0;
    vk_begin();  /* sizes change inside one command buffer: what the first draw uses must outlive it */
    r |= feather_vk_draw(f, vk.cmd, a.view, b.view, 5, 6, 0.5f, W, H, o.view);
    r |= feather_vk_draw(f, vk.cmd, a.view, b.view, 5, 6, 0.5f, W * 2, H * 2, big.view);
    vk_to(&o, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    r |= feather_vk_draw(f, vk.cmd, a.view, b.view, 5, 6, 0.5f, W, H, o.view);
    vk_run();
    picture(M, 7, 3, 1);
    made = off(vk_read(&o), M);
    bad += check("sizes changed with work queued, error", r == 0 && made < 1.5f, made);
    printf("     %.3f ms a picture of a new pair, %d x %d\n", timed(f, &a, &b, &o), W, H);
    feather_vk_destroy(f);
    struct vkpic *all[] = { &a, &b, &c, &d, &o, &big };
    for (int i = 0; i < 6; i++) vk_free(all[i]);
    vk_close();
    bad += check("validation messages", vk.errors == 0, (float)vk.errors);
    return bad != 0;
}
