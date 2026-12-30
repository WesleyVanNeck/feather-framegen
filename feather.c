/* Feather: light frame generation and upscaling on OpenGL ES. Copyright (C) 2026 apklayer contributors.
 * SPDX-License-Identifier: AGPL-3.0-or-later */
/* For GPUs that have little to spare. Per frame, once: Y, Cb, Cr at 1/4, 1/8,
 * 1/16 and 1/32 of the size. Per pair (prev a, next b), once:
 *   1. the brightness gain (a flash is no motion);
 *   2. at 1/32 a full search, at 1/16 and 1/8 the vectors round the texel, then single steps;
 *   3. a weighted vector median;
 *   4. two least-squares steps on the 1/4 level (a fraction of a pixel);
 *   5. the cut test, then all the picture needs in one texel: vector, static share (a HUD), gain or cut.
 * Per picture: one pass, three reads for most pixels (FS_LPIC). The fields are half floats: no encoding, and the picture's one read is filtered. */
#include "feather.h"
#include <GLES2/gl2ext.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "feather_fs.h"
#include "feather_up_fs.h"

#ifndef GL_RGBA16F
#define GL_RGBA16F 0x881A
#endif
#ifndef GL_HALF_FLOAT
#define GL_HALF_FLOAT 0x140B
#endif

enum { P_DOWN0, P_DOWN1, P_HALF, P_GAIN, P_TURN, P_TURNMIN, P_SEARCH, P_REF, P_LK, P_SMOOTH, P_CUTN, P_CUT, P_PACK0, P_PACK1, P_PIC0, P_PIC1, P_N };  /* 0: 2D sources, 1: external */
struct rt { GLuint tex, fbo; int w, h; };
struct feather {
    GLuint p[P_N], vbo, up_ext, up_2d;
    int external;  /* the context reads external textures */
    struct { long long id; struct rt l[4]; int used; } py[3];
    int tick, next;
    struct rt gk, tn, tc, gl, mv32, mv16, t0, t1, cn, ct;
    struct { long long a, b; struct rt mf; int ok; } c[2];  /* the last two pairs */
};

static void rt_drop(struct rt *r)
{
    if (r->fbo) glDeleteFramebuffers(1, &r->fbo);
    if (r->tex) glDeleteTextures(1, &r->tex);
    memset(r, 0, sizeof *r);
}

/* a target of w x h, bytes or half floats: 1, or 0 */
static int target(struct rt *r, int w, int h, int half)
{
    if (r->fbo && r->w == w && r->h == h) return 1;
    rt_drop(r);
    glGenTextures(1, &r->tex);
    glBindTexture(GL_TEXTURE_2D, r->tex);
    if (half) glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA16F, w, h, 0, GL_RGBA, GL_HALF_FLOAT, NULL);
    else glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    for (int i = 0; i < 32 && glGetError() != GL_NO_ERROR; i++) {}  /* bounded: a lost context may answer for ever */
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &r->fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, r->fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, r->tex, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) { rt_drop(r); return 0; }
    r->w = w; r->h = h;
    return 1;
}

static const char *VS = "attribute vec2 p; varying vec2 uv; void main() { uv = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }";
static const char *VS31 = "#version 310 es\nin vec2 p; out vec2 uv; void main() { uv = p * 0.5 + 0.5; gl_Position = vec4(p, 0.0, 1.0); }";

/* a program whose build is only started: a driver with compiler threads builds what was started side by side as long as nobody asks for a result */
static GLuint start(const char *vs, const char *fs)
{
    const char *src[2] = { vs, fs };
    GLuint p = glCreateProgram();
    for (int i = 0; i < 2; i++) {
        GLuint o = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
        glShaderSource(o, 1, &src[i], NULL);
        glCompileShader(o);
        glAttachShader(p, o);
        glDeleteShader(o);  /* gone with the program */
    }
    glBindAttribLocation(p, 0, "p");
    glLinkProgram(p);
    return p;
}

static GLuint start_ext(const char *fs) { return start(VS, fs); }

/* the same shader reading a plain 2D texture: without the external-image extension line, the sampler type changed */
static GLuint start_2d(const char *fs)
{
    static const char ext[] = "#extension GL_OES_EGL_image_external : require\n";
    char *t = malloc(strlen(fs) + 1), *q;
    if (!t) return 0;
    strcpy(t, fs);
    if ((q = strstr(t, ext))) memmove(q, q + sizeof ext - 1, strlen(q + sizeof ext - 1) + 1);
    while ((q = strstr(t, "samplerExternalOES"))) { memcpy(q, "sampler2D", 9); memmove(q + 9, q + 18, strlen(q + 18) + 1); }
    GLuint p = start(VS, t);
    free(t);
    return p;
}

/* waits for a started program: p, or 0 when it did not build */
static GLuint built(GLuint p)
{
    GLint ok = 0;
    if (!p) return 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (ok) return p;
    char log[512] = "";
    glGetProgramInfoLog(p, sizeof log, NULL, log);
    fprintf(stderr, "[feather] program: %s\n", log);
    glDeleteProgram(p);
    return 0;
}

struct feather *feather_create(void)
{
    static const GLfloat tri[] = { -1, -1, 3, -1, -1, 3 };
    const char *v = (const char *)glGetString(GL_VERSION), *e = (const char *)glGetString(GL_EXTENSIONS);
    int ma = 0, mi = 0, ext = e && strstr(e, "GL_OES_EGL_image_external") != NULL;
    struct feather *l = v && sscanf(v, "OpenGL ES %d.%d", &ma, &mi) == 2 && ma >= 3 ? calloc(1, sizeof *l) : NULL;
    if (!l) return NULL;
    if (!target(&l->gk, 1, 1, 1)) { free(l); return NULL; }
    l->external = ext;
    static const struct { int p; const char *const *fs; } two[] = { { P_DOWN0, &FS_LDOWN }, { P_PACK0, &FS_LPACK }, { P_PIC0, &FS_LPIC } },
        one[] = { { P_HALF, &FS_LHALF }, { P_GAIN, &FS_LGAIN }, { P_TURN, &FS_LTURN }, { P_TURNMIN, &FS_LTURNMIN }, { P_SEARCH, &FS_LSEARCH }, { P_REF, &FS_LREF }, { P_LK, &FS_LLK }, { P_SMOOTH, &FS_LSMOOTH }, { P_CUTN, &FS_LCUTN }, { P_CUT, &FS_LCUT } };
    for (unsigned i = 0; i < sizeof two / sizeof *two; i++) { l->p[two[i].p] = start_2d(*two[i].fs); if (ext) l->p[two[i].p + 1] = start_ext(*two[i].fs); }
    for (unsigned i = 0; i < sizeof one / sizeof *one; i++) l->p[one[i].p] = start_ext(*one[i].fs);
    l->up_2d = ma * 10 + mi >= 31 ? start(VS31, FS_FEATHER_UP31) : start_2d(FS_FEATHER_UP);
    if (ext) l->up_ext = start_ext(FS_FEATHER_UP);
    int ok = 1;
    for (int i = 0; i < P_N; i++) if (l->p[i] && !(l->p[i] = built(l->p[i]))) ok = 0;  /* after all were started */
    if (!(l->up_2d = built(l->up_2d)) || (ext && !(l->up_ext = built(l->up_ext)))) ok = 0;
    for (int i = 0; i < 3; i++) l->py[i].id = -1;
    glGenBuffers(1, &l->vbo);
    glBindBuffer(GL_ARRAY_BUFFER, l->vbo);
    glBufferData(GL_ARRAY_BUFFER, sizeof tri, tri, GL_STATIC_DRAW);
    if (!ok) { feather_destroy(l); return NULL; }
    return l;
}

/* the state every pass needs; the caller's own is not kept (feather.h) */
static void state(struct feather *l)
{
    glBindBuffer(GL_ARRAY_BUFFER, l->vbo);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, 0);
    glDisable(GL_BLEND); glDisable(GL_DEPTH_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_SCISSOR_TEST); glDisable(GL_CULL_FACE);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
}

static GLuint begin(struct feather *l, int prog, const struct rt *dst)
{
    GLuint p = l->p[prog];
    glBindFramebuffer(GL_FRAMEBUFFER, dst->fbo);
    glViewport(0, 0, dst->w, dst->h);
    glUseProgram(p);
    glUniform2f(glGetUniformLocation(p, "px"), 1.0f / (float)dst->w, 1.0f / (float)dst->h);
    return p;
}

static void tex(GLuint p, const char *name, int unit, GLenum tgt, GLuint t)
{
    glActiveTexture(GL_TEXTURE0 + unit);
    glBindTexture(tgt, t);
    glUniform1i(glGetUniformLocation(p, name), unit);
}
static void tex2(GLuint p, const char *name, int unit, const struct rt *r) { tex(p, name, unit, GL_TEXTURE_2D, r->tex); }
static void size2(GLuint p, const char *name, int w, int h) { glUniform2f(glGetUniformLocation(p, name), 1.0f / (float)w, 1.0f / (float)h); }
static void tri(void) { glDrawArrays(GL_TRIANGLES, 0, 3); }

/* frame id's pyramid, built now unless kept (each frame is b of one pair and a of the next): its index, or -1; `keep` is not evicted */
static int pyramid(struct feather *l, int ext, GLuint src, long long id, const int *w, const int *h, int keep)
{
    int k = -1;
    for (int i = 0; i < 3; i++) if (l->py[i].id == id && l->py[i].l[0].w == w[0] && l->py[i].l[0].h == h[0]) { l->py[i].used = ++l->tick; return i; }
    for (int i = 0; i < 3; i++) if (i != keep && (k < 0 || l->py[i].used < l->py[k].used)) k = i;
    l->py[k].id = -1;
    for (int i = 0; i < 4; i++) if (!target(&l->py[k].l[i], w[i], h[i], 0)) return -1;
    GLuint p = begin(l, ext ? P_DOWN1 : P_DOWN0, &l->py[k].l[0]);
    tex(p, "src", 0, ext ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D, src); tri();
    for (int i = 1; i < 4; i++) { p = begin(l, P_HALF, &l->py[k].l[i]); tex2(p, "src", 0, &l->py[k].l[i - 1]); tri(); }
    l->py[k].id = id; l->py[k].used = ++l->tick;
    return k;
}

/* a search or refinement of la and lb into dst, below the coarser field cmv (NULL: none) */
static void match(struct feather *l, int prog, const struct rt *la, const struct rt *lb, const struct rt *cmv, const struct rt *dst)
{
    GLuint p = begin(l, prog, dst);
    tex2(p, "la", 0, la); tex2(p, "lb", 1, lb); tex2(p, "gk", 2, &l->gk);
    if (prog == P_SEARCH) tex2(p, "gl", 3, &l->gl);
    if (cmv) { tex2(p, "cmv", 3, cmv); size2(p, "cpx", cmv->w, cmv->h); }
    tri();
}

/* the pair's field: its cache entry, or -1 */
static int field(struct feather *l, int ext, GLuint a, GLuint b, long long ida, long long idb, int ow, int oh)
{
    int w[4], h[4];
    w[0] = (ow + 3) / 4; h[0] = (oh + 3) / 4;
    for (int i = 1; i < 4; i++) { w[i] = (w[i - 1] + 1) / 2; h[i] = (h[i - 1] + 1) / 2; }
    for (int i = 0; i < 2; i++) if (l->c[i].ok && l->c[i].a == ida && l->c[i].b == idb && l->c[i].mf.w == w[1] && l->c[i].mf.h == h[1]) return i;
    int k = l->next;
    l->next ^= 1;
    l->c[k].ok = 0;
    if (!target(&l->gk, 1, 1, 1) || !target(&l->tn, 46, 24, 1) || !target(&l->tc, 46, 1, 1) || !target(&l->gl, 1, 1, 1) || !target(&l->mv32, w[3], h[3], 1) || !target(&l->mv16, w[2], h[2], 1) || !target(&l->t0, w[1], h[1], 1) || !target(&l->t1, w[1], h[1], 1)
        || !target(&l->cn, 32, 18, 0) || !target(&l->ct, 1, 1, 1) || !target(&l->c[k].mf, w[1], h[1], 1)) return -1;
    int pa = pyramid(l, ext, a, ida, w, h, -1), pb = pa < 0 ? -1 : pyramid(l, ext, b, idb, w, h, pa);
    if (pb < 0) return -1;
    struct rt *la = l->py[pa].l, *lb = l->py[pb].l;
    GLenum tgt = ext ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D;
    GLuint p = begin(l, P_GAIN, &l->gk); tex2(p, "la", 0, &la[3]); tex2(p, "lb", 1, &lb[3]); tri();
    p = begin(l, P_TURN, &l->tn); tex2(p, "la", 0, &la[3]); tex2(p, "lb", 1, &lb[3]); tex2(p, "gk", 2, &l->gk); size2(p, "lpx", w[3], h[3]); tri();
    p = begin(l, P_TURNMIN, &l->tc); tex2(p, "cn", 0, &l->tn); glUniform2f(glGetUniformLocation(p, "st"), 0.0f, 1.0f / 24.0f); glUniform1f(glGetUniformLocation(p, "n"), 24.0f); tri();
    p = begin(l, P_TURNMIN, &l->gl); tex2(p, "cn", 0, &l->tc); glUniform2f(glGetUniformLocation(p, "st"), 1.0f / 46.0f, 0.0f); glUniform1f(glGetUniformLocation(p, "n"), 46.0f); tri();
    match(l, P_SEARCH, &la[3], &lb[3], NULL, &l->mv32);
    match(l, P_REF, &la[2], &lb[2], &l->mv32, &l->mv16);
    match(l, P_REF, &la[1], &lb[1], &l->mv16, &l->t0);
    p = begin(l, P_SMOOTH, &l->t1); tex2(p, "la", 0, &la[1]); tex2(p, "lb", 1, &lb[1]); tex2(p, "mv", 2, &l->t0); tex2(p, "gk", 3, &l->gk); glUniform1f(glGetUniformLocation(p, "sp"), 3.0f); tri();
    p = begin(l, P_LK, &l->t0); tex2(p, "la", 0, &la[0]); tex2(p, "lb", 1, &lb[0]); tex2(p, "mv", 2, &l->t1); tex2(p, "gk", 3, &l->gk); tri();
    p = begin(l, P_CUTN, &l->cn); tex2(p, "la", 0, &la[0]); tex2(p, "lb", 1, &lb[0]); tex2(p, "mv", 2, &l->t0); tex2(p, "gv", 3, &l->gl); size2(p, "lpx", w[0], h[0]); tri();
    p = begin(l, P_CUT, &l->ct); tex2(p, "cn", 0, &l->cn); tex2(p, "gk", 1, &l->gk); tri();
    p = begin(l, ext ? P_PACK1 : P_PACK0, &l->c[k].mf); tex(p, "texA", 0, tgt, a); tex(p, "texB", 1, tgt, b); tex2(p, "mv", 2, &l->t0); tex2(p, "ct", 3, &l->ct); size2(p, "opx", ow, oh); tri();
    l->c[k].a = ida; l->c[k].b = idb; l->c[k].ok = 1;
    return k;
}

int feather_draw(struct feather *l, int ext, GLuint a, GLuint b, long long ida, long long idb, float t, int ow, int oh, GLuint fbo)
{
    if (!l || ida < 0 || idb < 0 || ida == idb || ow <= 0 || oh <= 0 || (ext && !l->external)) return -1;
    state(l);
    int k = field(l, ext, a, b, ida, idb, ow, oh);
    if (k < 0) return -1;
    GLenum tgt = ext ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D;
    const struct rt out = { .fbo = fbo, .w = ow, .h = oh };
    GLuint p = begin(l, ext ? P_PIC1 : P_PIC0, &out);
    tex(p, "texA", 0, tgt, a); tex(p, "texB", 1, tgt, b); tex2(p, "mf", 2, &l->c[k].mf);
    glUniform2f(glGetUniformLocation(p, "msz"), (float)l->c[k].mf.w, (float)l->c[k].mf.h);
    glUniform1f(glGetUniformLocation(p, "t"), t);
    tri();
    glActiveTexture(GL_TEXTURE0);
    return 0;
}

void feather_trim(struct feather *l)
{
    if (!l) return;
    struct rt *r[] = { &l->tn, &l->tc, &l->gl, &l->mv32, &l->mv16, &l->t0, &l->t1, &l->cn, &l->c[0].mf, &l->c[1].mf };
    for (unsigned i = 0; i < sizeof r / sizeof *r; i++) rt_drop(r[i]);
    for (int i = 0; i < 3; i++) { l->py[i].id = -1; for (int j = 0; j < 4; j++) rt_drop(&l->py[i].l[j]); }
    l->c[0].ok = l->c[1].ok = 0;
}

int feather_upscale(struct feather *l, int ext, GLuint src, int sw, int sh, float sharpness, int ow, int oh, GLuint fbo)
{
    if (!l || sw <= 0 || sh <= 0 || ow <= 0 || oh <= 0 || (ext && !l->external)) return -1;
    GLuint p = ext ? l->up_ext : l->up_2d;
    state(l);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glViewport(0, 0, ow, oh);
    glUseProgram(p);
    tex(p, "tex", 0, ext ? GL_TEXTURE_EXTERNAL_OES : GL_TEXTURE_2D, src);
    glUniform2f(glGetUniformLocation(p, "src"), (float)sw, (float)sh);
    glUniform1f(glGetUniformLocation(p, "sharp"), 1.0f + (sharpness < 0 ? 0 : sharpness > 1 ? 1 : sharpness));
    tri();
    return 0;
}

void feather_destroy(struct feather *l)
{
    if (!l) return;
    feather_trim(l);
    rt_drop(&l->gk); rt_drop(&l->ct);
    for (int i = 0; i < P_N; i++) if (l->p[i]) glDeleteProgram(l->p[i]);
    if (l->up_2d) glDeleteProgram(l->up_2d);
    if (l->up_ext) glDeleteProgram(l->up_ext);
    if (l->vbo) glDeleteBuffers(1, &l->vbo);
    free(l);
}
