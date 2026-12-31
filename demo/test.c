/* A textured picture that moves 14, 6 pixels between two frames: the generated middle one against the true one, and against a plain blend. A fast camera turn. A cut: the newer frame. The
 * upscaler: a flat picture stays flat, nothing leaves the source's range. Exit 77 (skipped) without an OpenGL ES 3 context. SPDX-License-Identifier: MIT */
#include "gl.h"
#include "../feather.h"
#include "pictures.h"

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
    picture(B, 200, 0, 1); picture(M, 100, 0, 1);  /* a fast turn of the camera, beyond the block search */
    GLuint d = gl_texture(W, H, B, NULL);
    feather_draw(f, 0, a, d, 0, 3, 0.5f, W, H, fbo);
    glReadPixels(0, 0, W, H, GL_RGBA, GL_UNSIGNED_BYTE, O);
    made = off(O, M);
    bad += check("a fast turn, error (missed: 35 or more)", made < 5.0f, made);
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
