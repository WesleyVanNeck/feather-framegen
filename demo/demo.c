/* feather-demo a.ppm b.ppm out.ppm [t] [WxH]: the picture at t (default 0.5) between two frames, enlarged to WxH when given. SPDX-License-Identifier: AGPL-3.0-or-later */
#include "gl.h"
#include "../feather.h"

static unsigned char *load(const char *path, int *w, int *h)
{
    FILE *f = fopen(path, "rb");
    unsigned char *p = NULL;
    int max = 0;
    if (f && fscanf(f, "P6 %d %d %d", w, h, &max) == 3 && max == 255 && *w > 0 && *h > 0 && *w <= 16384 && *h <= 16384 && fgetc(f) != EOF) {
        size_t n = (size_t)*w * (size_t)*h;
        p = malloc(n * 4);
        for (size_t i = 0; p && i < n; i++) { if (fread(p + i * 4, 1, 3, f) != 3) { free(p); p = NULL; break; } p[i * 4 + 3] = 255; }
    }
    if (f) fclose(f);
    if (!p) fprintf(stderr, "%s: not a binary PPM (P6, 8 bit, no comments)\n", path);
    return p;
}

int main(int argc, char **argv)
{
    int w, h, w2, h2, ow = 0, oh = 0;
    if (argc < 4 || (argc > 5 && sscanf(argv[5], "%dx%d", &ow, &oh) != 2)) { fprintf(stderr, "usage: feather-demo a.ppm b.ppm out.ppm [t] [WxH]\n"); return 2; }
    float t = argc > 4 ? (float)atof(argv[4]) : 0.5f;
    unsigned char *a = load(argv[1], &w, &h), *b = a ? load(argv[2], &w2, &h2) : NULL;
    if (!b) return 1;
    if (w != w2 || h != h2) { fprintf(stderr, "the frames differ in size\n"); return 1; }
    if (!gl_open()) { fprintf(stderr, "no OpenGL ES 3 context\n"); return 1; }
    struct feather *f = feather_create();
    if (!f) { fprintf(stderr, "Feather cannot run on %s\n", glGetString(GL_RENDERER)); return 1; }
    GLuint fbo, big, ta = gl_texture(w, h, a, NULL), tb = gl_texture(w, h, b, NULL), mid = gl_texture(w, h, NULL, &fbo);
    if (feather_draw(f, 0, ta, tb, 0, 1, t, w, h, fbo) != 0) { fprintf(stderr, "nothing drawn\n"); return 1; }
    if (ow > 0 && oh > 0) { gl_texture(ow, oh, NULL, &big); if (feather_upscale(f, 0, mid, w, h, 1.0f, ow, oh, big) != 0) return 1; w = ow; h = oh; }
    unsigned char *o = malloc((size_t)w * (size_t)h * 4);
    FILE *out = fopen(argv[3], "wb");
    if (!o || !out) { fprintf(stderr, "cannot write %s\n", argv[3]); return 1; }
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, o);
    fprintf(out, "P6\n%d %d\n255\n", w, h);
    for (size_t i = 0; i < (size_t)w * (size_t)h; i++) fwrite(o + i * 4, 1, 3, out);
    if (fclose(out) != 0) return 1;
    feather_destroy(f);
    return 0;
}
