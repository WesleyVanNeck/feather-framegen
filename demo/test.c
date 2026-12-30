/* A textured picture that moves 14, 6 pixels between two frames: the generated middle one against the true one, and against a plain blend. A cut: the newer frame. The
 * upscaler: a flat picture stays flat, nothing leaves the source's range. Exit 77 (skipped) without an OpenGL ES 3 context. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <math.h>
#include "gl.h"
#include "../feather.h"
enum { W = 640, H = 360 };
static unsigned char A[W * H * 4], B[W * H * 4], M[W * H * 4], O[W * H * 4], U[W * H * 16];

/* smooth noise that never repeats (a repeating pattern fools any motion search), two octaves, moved by dx, dy */
static float lattice(int x, int y, int c, int seed)
{
    unsigned n = (unsigned)x * 374761393u + (unsigned)y * 668265263u + (unsigned)c * 2147483647u + (unsigned)seed * 1274126177u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return (float)((n ^ (n >> 16)) & 1023u) / 1023.0f;
}
static float noise(float x, float y, int c, int seed)
{
    float fx = floorf(x), fy = floorf(y), u = x - fx, v = y - fy;
    int i = (int)fx, j = (int)fy;
    u = u * u * (3.0f - 2.0f * u); v = v * v * (3.0f - 2.0f * v);
    return (lattice(i, j, c, seed) * (1.0f - u) + lattice(i + 1, j, c, seed) * u) * (1.0f - v) + (lattice(i, j + 1, c, seed) * (1.0f - u) + lattice(i + 1, j + 1, c, seed) * u) * v;
}
static void picture(unsigned char *p, float dx, float dy, int seed)
{
    for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) {
        float u = (float)x - dx, v = (float)y - dy;
        for (int c = 0; c < 3; c++) p[(y * W + x) * 4 + c] = (unsigned char)(20.0f + 150.0f * noise(u / 37.0f, v / 37.0f, c, seed) + 60.0f * noise(u / 9.0f, v / 9.0f, 3, seed));
        p[(y * W + x) * 4 + 3] = 255;
    }
}

static float off(const unsigned char *p, const unsigned char *q)
{
    double s = 0;
    for (int y = 24; y < H - 24; y++) for (int x = 24; x < W - 24; x++) for (int c = 0; c < 3; c++) s += abs(p[(y * W + x) * 4 + c] - q[(y * W + x) * 4 + c]);
    return (float)(s / ((W - 48) * (H - 48) * 3));
}

static int check(const char *what, int ok, float v) { printf("%s %s: %.2f\n", ok ? "ok  " : "FAIL", what, v); return !ok; }

int main(void)
{
    int bad = 0;
    if (!gl_open()) { printf("skipped: no OpenGL ES 3 context\n"); return 77; }
    printf("%s, %s\n", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    struct feather *f = feather_create();
    if (!f) { printf("FAIL feather_create\n"); return 1; }
    GLuint fbo, big;
    picture(A, 0, 0, 1); picture(B, 14, 6, 1); picture(M, 7, 3, 1);
    GLuint a = gl_texture(W, H, A, NULL), b = gl_texture(W, H, B, NULL), o = gl_texture(W, H, NULL, &fbo);
    bad += check("drawn", feather_draw(f, 0, a, b, 0, 1, 0.5f, W, H, fbo) == 0, 0);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, O);
    float made = off(O, M);
    for (size_t i = 0; i < sizeof O; i++) O[i] = (unsigned char)((A[i] + B[i]) / 2);
    float blend = off(O, M);
    bad += check("a plain blend's error (levels)", blend > 3.0f, blend);
    bad += check("the generated picture's error", made < 1.5f && made < 0.25f * blend, made);
    picture(B, 0, 0, 2);
    GLuint c = gl_texture(W, H, B, NULL);
    feather_draw(f, 0, b, c, 1, 2, 0.5f, W, H, fbo);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, O);
    bad += check("a cut shows the newer frame, error", off(O, B) < 0.6f, off(O, B));
    gl_texture(W * 2, H * 2, NULL, &big);
    int lo = 255, hi = 0, l2 = 255, h2 = 0;
    bad += check("upscaled", feather_upscale(f, 0, o, W, H, 1.0f, W * 2, H * 2, big) == 0, 0);
    glReadPixels(0, 0, W * 2, H * 2, GL_RGBA, GL_UNSIGNED_BYTE, U);
    for (int i = 0; i < W * H; i++) { int v = O[i * 4 + 1]; lo = v < lo ? v : lo; hi = v > hi ? v : hi; }
    for (int i = 0; i < W * H * 4; i++) { int v = U[i * 4 + 1]; l2 = v < l2 ? v : l2; h2 = v > h2 ? v : h2; }
    bad += check("no ringing: levels outside the source's range", l2 >= lo - 1 && h2 <= hi + 1, (float)((lo - l2 > 0 ? lo - l2 : 0) + (h2 - hi > 0 ? h2 - hi : 0)));
    feather_trim(f);
    bad += check("drawn after a trim", feather_draw(f, 0, a, b, 0, 1, 0.5f, W, H, fbo) == 0, 0);
    feather_destroy(f);
    bad += check("GL errors", glGetError() == GL_NO_ERROR, 0);
    return bad != 0;
}
