/* The tests' pictures: a texture that can be moved, and the error between two. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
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

