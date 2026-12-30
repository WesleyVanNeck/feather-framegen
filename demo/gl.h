/* A window-less OpenGL ES context and a few texture helpers, for the demo and the test. SPDX-License-Identifier: AGPL-3.0-or-later */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int gl_try(EGLDisplay d)
{
    static const EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, 0, EGL_NONE };
    EGLConfig cfg = NULL;
    EGLint n = 0;
    if (d == EGL_NO_DISPLAY || !eglInitialize(d, NULL, NULL)) return 0;
    eglBindAPI(EGL_OPENGL_ES_API);
    if (!eglChooseConfig(d, ca, &cfg, 1, &n) || n < 1) return 0;
    for (int minor = 2; minor >= 0; minor--) {
        const EGLint at[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, minor, EGL_NONE };
        EGLContext c = eglCreateContext(d, cfg, EGL_NO_CONTEXT, at);
        if (c != EGL_NO_CONTEXT) return eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, c);
    }
    return 0;
}

/* 1 with a context current: the first GPU that gives one, else Mesa's surfaceless platform */
static int gl_open(void)
{
    PFNEGLQUERYDEVICESEXTPROC devices = (PFNEGLQUERYDEVICESEXTPROC)eglGetProcAddress("eglQueryDevicesEXT");
    PFNEGLGETPLATFORMDISPLAYEXTPROC display = (PFNEGLGETPLATFORMDISPLAYEXTPROC)eglGetProcAddress("eglGetPlatformDisplayEXT");
    EGLDeviceEXT dev[8];
    EGLint n = 0;
    if (!display) return 0;
    if (devices && devices(8, dev, &n)) for (int i = 0; i < n; i++) if (gl_try(display(EGL_PLATFORM_DEVICE_EXT, dev[i], NULL))) return 1;
    return gl_try(display(EGL_PLATFORM_SURFACELESS_MESA, EGL_DEFAULT_DISPLAY, NULL));
}

/* an RGBA texture (px NULL: empty) and, with fbo, a framebuffer that draws into it */
static GLuint gl_texture(int w, int h, const unsigned char *px, GLuint *fbo)
{
    GLuint t;
    glGenTextures(1, &t);
    glBindTexture(GL_TEXTURE_2D, t);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, px);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    if (!fbo) return t;
    glGenFramebuffers(1, fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, *fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, t, 0);
    return t;
}
