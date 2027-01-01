/* Feather: light frame generation and upscaling on OpenGL ES. Copyright (C) 2026 apklayer contributors.
 * SPDX-License-Identifier: MIT */
#ifndef FEATHER_H
#define FEATHER_H
#include <GLES2/gl2.h>
#ifdef __cplusplus
extern "C" {
#endif

struct feather;

/* Everything runs in the caller's current OpenGL ES 3.0+ context, on the thread it is current on. The calls change GL state and do not put it back: the program, the
 * framebuffer, the viewport, texture units 0 to 5, the array buffer, vertex attribute 0 (of the bound vertex array object), and blending, the depth, stencil, scissor
 * and cull tests off. */

/* NULL: no OpenGL ES 3.0, no renderable half floats (GL_EXT_color_buffer_half_float or _float), or a shader does not build */
struct feather *feather_create(void);

/* The picture at t (0..1) between frames a and b, both w x h, drawn into fbo (w x h; 0: the default framebuffer). a, b: 2D textures, or with ext external ones
 * (GL_TEXTURE_EXTERNAL_OES: a dmabuf, a video frame); filtered GL_LINEAR and clamped to the edge. ida, idb: the frames' numbers, 0 or more and new for each frame:
 * the motion is estimated once a pair, and each frame's small copies once, however many pictures are drawn. 0, or -1: nothing drawn */
int feather_draw(struct feather *f, int ext, GLuint a, GLuint b, long long ida, long long idb, float t, int w, int h, GLuint fbo);

/* src (sw x sh, as above) enlarged into fbo (w x h). sharpness: 0 (bilinear) to 1 */
int feather_upscale(struct feather *f, int ext, GLuint src, int sw, int sh, float sharpness, int w, int h, GLuint fbo);

/* on: feather_upscale draws upside down, for pictures whose first row is the top one (Android's hardware buffers) going to a window. Off at first */
void feather_flip(struct feather *f, int on);

void feather_trim(struct feather *f);     /* its textures go back until the next draw; the programs stay */
void feather_destroy(struct feather *f);  /* all of it, the context current */

#ifdef __cplusplus
}
#endif
#endif
