/* The app's engine: takes the pictures of a virtual display, and draws them on a surface, enlarged and with made pictures in between. One thread per engine, with the GL
 * context, the vsync callbacks and the queue of frames. Pictures go from the display to Feather as hardware buffers: no copies. SPDX-License-Identifier: MIT */
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>
#include <GLES2/gl2ext.h>
#include <android/choreographer.h>
#include <android/hardware_buffer.h>
#include <android/log.h>
#include <android/looper.h>
#include <android/native_window_jni.h>
#include <jni.h>
#include <media/NdkImageReader.h>
#include <pthread.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
#include "feather.h"
#include "pace.h"

#define LOG(...) __android_log_print(ANDROID_LOG_INFO, "feather", __VA_ARGS__)
#define HELD 4    /* frames kept at most */
#define IMAGES 7  /* of the reader: the display goes on drawing while HELD are kept */

struct frame { AImage *img; GLuint tex; double ts; long long id; };
struct buffer { AHardwareBuffer *hb; EGLImageKHR img; GLuint tex; int used; };
struct engine {
    pthread_t thread;
    pthread_mutex_t m;
    pthread_cond_t done;
    /* wishes of other threads, under m */
    int quit, dirty, ready, ok, want_window, want_reader, reader_w, reader_h, probe;
    unsigned asked, answered;
    ANativeWindow *new_window;
    int mult;       /* 1: no made pictures, 0: one every vsync, N: at most N a frame */
    float sharp;
    double vsync;   /* s */
    int pixel;      /* the newest frame's middle, 0xRRGGBB, or -1 */
    float fps_in, fps_out;
    /* the engine thread's own */
    ALooper *looper;
    AChoreographer *cho;
    AImageReader *reader;
    int w, h, posted, slow;
    double prev_vsync;
    EGLDisplay dpy; EGLContext ctx; EGLConfig cfg; EGLSurface win, pb;
    ANativeWindow *window;
    struct feather *f;
    struct buffer buf[IMAGES + 2];
    int tick;
    struct frame q[HELD];
    int n;
    long long ids;
    struct pace pace;
    GLuint mid, mid_fbo;
    int mid_w, mid_h;
    long long shown_a, shown_b;
    float shown_t;
    int in, out;
    double since;
};

static PFNEGLCREATEIMAGEKHRPROC create_image;
static PFNEGLDESTROYIMAGEKHRPROC destroy_image;
static PFNEGLCREATESYNCKHRPROC create_sync;
static PFNEGLDESTROYSYNCKHRPROC destroy_sync;
static PFNEGLWAITSYNCKHRPROC wait_sync;
static PFNEGLDUPNATIVEFENCEFDANDROIDPROC dup_fence;
static PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC client_buffer;
static PFNGLEGLIMAGETARGETTEXTURE2DOESPROC image_texture;

static double now_s(void)
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    return (double)t.tv_sec + (double)t.tv_nsec * 1e-9;
}

/* EGL and GL */

static int gl_open(struct engine *e)
{
    static const EGLint ca[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE, EGL_WINDOW_BIT | EGL_PBUFFER_BIT, EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8, EGL_NONE };
    static const EGLint pa[] = { EGL_WIDTH, 1, EGL_HEIGHT, 1, EGL_NONE };
    EGLint n = 0;
    e->dpy = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (!eglInitialize(e->dpy, NULL, NULL) || !eglChooseConfig(e->dpy, ca, &e->cfg, 1, &n) || n < 1) return 0;
    const char *x = eglQueryString(e->dpy, EGL_EXTENSIONS);
    int prio = x && strstr(x, "EGL_IMG_context_priority");
    const EGLint high[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_CONTEXT_PRIORITY_LEVEL_IMG, EGL_CONTEXT_PRIORITY_HIGH_IMG, EGL_NONE };  /* before the game, that keeps the GPU full */
    const EGLint plain[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    e->ctx = prio ? eglCreateContext(e->dpy, e->cfg, EGL_NO_CONTEXT, high) : EGL_NO_CONTEXT;
    if (e->ctx == EGL_NO_CONTEXT) e->ctx = eglCreateContext(e->dpy, e->cfg, EGL_NO_CONTEXT, plain);
    e->pb = eglCreatePbufferSurface(e->dpy, e->cfg, pa);
    if (e->ctx == EGL_NO_CONTEXT || !eglMakeCurrent(e->dpy, e->pb, e->pb, e->ctx)) return 0;
    create_image = (PFNEGLCREATEIMAGEKHRPROC)eglGetProcAddress("eglCreateImageKHR");
    destroy_image = (PFNEGLDESTROYIMAGEKHRPROC)eglGetProcAddress("eglDestroyImageKHR");
    client_buffer = (PFNEGLGETNATIVECLIENTBUFFERANDROIDPROC)eglGetProcAddress("eglGetNativeClientBufferANDROID");
    image_texture = (PFNGLEGLIMAGETARGETTEXTURE2DOESPROC)eglGetProcAddress("glEGLImageTargetTexture2DOES");
    if (x && strstr(x, "EGL_ANDROID_native_fence_sync")) {
        create_sync = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
        destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
        wait_sync = (PFNEGLWAITSYNCKHRPROC)eglGetProcAddress("eglWaitSyncKHR");
        dup_fence = (PFNEGLDUPNATIVEFENCEFDANDROIDPROC)eglGetProcAddress("eglDupNativeFenceFDANDROID");
    }
    LOG("%s, %s", glGetString(GL_RENDERER), glGetString(GL_VERSION));
    return create_image && destroy_image && client_buffer && image_texture;
}

/* the GPU waits for the display's drawing (fd: ours to close, -1: nothing to wait for) */
static void wait_fence(struct engine *e, int fd)
{
    if (fd < 0) return;
    if (create_sync && wait_sync) {
        const EGLint at[] = { EGL_SYNC_NATIVE_FENCE_FD_ANDROID, fd, EGL_NONE };
        EGLSyncKHR s = create_sync(e->dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, at);
        if (s != EGL_NO_SYNC_KHR) { wait_sync(e->dpy, s, 0); destroy_sync(e->dpy, s); return; }  /* the fd is the sync's */
    }
    fd_set r;
    FD_ZERO(&r);
    if (fd < FD_SETSIZE) { struct timeval tv = { 0, 100000 }; FD_SET(fd, &r); select(fd + 1, &r, NULL, NULL, &tv); }
    close(fd);
}

/* a fence after all that was drawn so far, or -1 when that is finished */
static int make_fence(struct engine *e)
{
    int fd = -1;
    if (create_sync && dup_fence) {
        EGLSyncKHR s = create_sync(e->dpy, EGL_SYNC_NATIVE_FENCE_ANDROID, NULL);
        if (s != EGL_NO_SYNC_KHR) { glFlush(); fd = dup_fence(e->dpy, s); destroy_sync(e->dpy, s); }
    }
    if (fd < 0) glFinish();
    return fd;
}

static void buffer_drop(struct engine *e, struct buffer *b)
{
    if (b->tex) glDeleteTextures(1, &b->tex);
    if (b->img) destroy_image(e->dpy, b->img);
    if (b->hb) AHardwareBuffer_release(b->hb);
    memset(b, 0, sizeof *b);
}

/* a texture of the buffer; the display uses a few of them in turn, so they are kept */
static GLuint buffer_texture(struct engine *e, AHardwareBuffer *hb)
{
    struct buffer *b = NULL;
    for (unsigned i = 0; i < sizeof e->buf / sizeof *e->buf; i++) if (e->buf[i].hb == hb) b = &e->buf[i];
    if (!b) {
        static const EGLint at[] = { EGL_IMAGE_PRESERVED_KHR, EGL_TRUE, EGL_NONE };
        b = &e->buf[0];
        for (unsigned i = 1; i < sizeof e->buf / sizeof *e->buf; i++) if (e->buf[i].used < b->used) b = &e->buf[i];
        buffer_drop(e, b);
        AHardwareBuffer_acquire(hb);
        b->hb = hb;
        b->img = create_image(e->dpy, EGL_NO_CONTEXT, EGL_NATIVE_BUFFER_ANDROID, client_buffer(hb), at);
        if (!b->img) { LOG("no image of a hardware buffer: 0x%x", eglGetError()); buffer_drop(e, b); return 0; }
        glGenTextures(1, &b->tex);
        glBindTexture(GL_TEXTURE_2D, b->tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    b->used = ++e->tick;
    glBindTexture(GL_TEXTURE_2D, b->tex);
    image_texture(GL_TEXTURE_2D, b->img);  /* again for each frame: the driver's caches */
    return b->tex;
}

/* the frames */

static void drop(struct engine *e, int count)
{
    if (count <= 0) return;
    for (int i = 0; i < count; i++) AImage_deleteAsync(e->q[i].img, make_fence(e));
    e->n -= count;
    memmove(e->q, e->q + count, (size_t)e->n * sizeof *e->q);
}

static void take(struct engine *e)
{
    AImage *img;
    int fence;
    while (e->reader) {
        if (e->n == HELD || (!e->window && e->n)) drop(e, 1);
        fence = -1;
        if (AImageReader_acquireNextImageAsync(e->reader, &img, &fence) != AMEDIA_OK) return;
        AHardwareBuffer *hb = NULL;
        int64_t ns = 0;
        double t = now_s(), ts;
        AImage_getHardwareBuffer(img, &hb);
        AImage_getTimestamp(img, &ns);
        ts = (double)ns * 1e-9;
        if (ts > t || ts < t - 0.05) ts = t;  /* not this clock, or late */
        wait_fence(e, fence);
        GLuint tex = hb ? buffer_texture(e, hb) : 0;
        if (!tex) { AImage_delete(img); continue; }
        e->q[e->n++] = (struct frame){ img, tex, pace_frame(&e->pace, ts), e->ids++ };
        e->in++;
    }
}

static void on_image(void *c, AImageReader *r) { (void)r; struct engine *e = c; ALooper_wake(e->looper); }

static void reader_close(struct engine *e)
{
    drop(e, e->n);
    glFinish();
    for (unsigned i = 0; i < sizeof e->buf / sizeof *e->buf; i++) buffer_drop(e, &e->buf[i]);
    if (e->reader) AImageReader_delete(e->reader);
    e->reader = NULL;
    memset(&e->pace, 0, sizeof e->pace);
}

static int reader_open(struct engine *e, int w, int h)
{
    AImageReader_ImageListener l = { e, on_image };
    reader_close(e);
    if (AImageReader_newWithUsage(w, h, AIMAGE_FORMAT_RGBA_8888, AHARDWAREBUFFER_USAGE_GPU_SAMPLED_IMAGE, IMAGES, &e->reader) != AMEDIA_OK) { e->reader = NULL; return 0; }
    AImageReader_setImageListener(e->reader, &l);
    e->w = w; e->h = h;
    return 1;
}

static int mid_target(struct engine *e)
{
    if (e->mid && e->mid_w == e->w && e->mid_h == e->h) return 1;
    if (e->mid) { glDeleteFramebuffers(1, &e->mid_fbo); glDeleteTextures(1, &e->mid); }
    glGenTextures(1, &e->mid);
    glBindTexture(GL_TEXTURE_2D, e->mid);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, e->w, e->h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &e->mid_fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, e->mid_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e->mid, 0);
    e->mid_w = e->w; e->mid_h = e->h;
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}

/* what belongs on the screen at vsync time now; 0 when nothing more is to come */
static int show(struct engine *e, double now, int mult, float sharp, double vsync)
{
    static const GLenum color = GL_COLOR_ATTACHMENT0;
    EGLint ow = 0, oh = 0;
    double t = 0, m = 0;
    if (!e->window || !e->n) return 0;
    if (mult == 1) drop(e, e->n - 1);
    else if (e->n > 1) {
        int i = 0;
        m = pace_moment(&e->pace, now);
        while (i + 1 < e->n && (e->q[i + 1].ts <= m || e->q[i + 1].ts - e->q[i].ts > PACE_GAP)) i++;
        drop(e, i);
        if (e->n > 1) t = pace_t(&e->pace, e->q[0].ts, e->q[1].ts, m, vsync, mult);
    }
    struct frame *a = &e->q[0], *b = e->n > 1 ? &e->q[1] : a;
    if (t >= 1) a = b;
    if (t <= 0) b = a;
    if (a == b) t = 0;
    int more = e->n > 1;
    if (a->id == e->shown_a && b->id == e->shown_b && (float)t == e->shown_t) return more;
    GLuint src = a->tex;
    if (a != b) {
        if (mid_target(e) && feather_draw(e->f, 0, a->tex, b->tex, a->id, b->id, (float)t, e->w, e->h, e->mid_fbo) == 0) src = e->mid;
        else src = b->tex;
    }
    eglQuerySurface(e->dpy, e->win, EGL_WIDTH, &ow);
    eglQuerySurface(e->dpy, e->win, EGL_HEIGHT, &oh);
    feather_upscale(e->f, 0, src, e->w, e->h, sharp, ow, oh, 0);
    if (src == e->mid) { glBindFramebuffer(GL_FRAMEBUFFER, e->mid_fbo); glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &color); glBindFramebuffer(GL_FRAMEBUFFER, 0); }
    if (!eglSwapBuffers(e->dpy, e->win)) LOG("swap: 0x%x", eglGetError());
    e->out++;
    e->shown_a = a->id; e->shown_b = b->id; e->shown_t = (float)t;
    return more;
}

static void on_vsync(int64_t ns, void *c);
static void post(struct engine *e) { if (!e->posted && e->window) { e->posted = 1; AChoreographer_postFrameCallback64(e->cho, on_vsync, e); } }

static void on_vsync(int64_t ns, void *c)
{
    struct engine *e = c;
    double now = (double)ns * 1e-9, d = now - e->prev_vsync;
    e->posted = 0;
    e->prev_vsync = now;
    pthread_mutex_lock(&e->m);
    if (d > 0.002 && d < 1.5 * e->vsync) { e->vsync += 0.1 * (d - e->vsync); e->slow = 0; }
    else if (d < 0.05 && ++e->slow > 8) { e->vsync = d; e->slow = 0; }  /* the screen went to a lower rate */
    double vs = e->vsync;
    int mult = e->mult;
    float sharp = e->sharp;
    pthread_mutex_unlock(&e->m);
    take(e);
    if (show(e, now, mult, sharp, vs)) post(e);
}

static void stats(struct engine *e)
{
    double t = now_s(), d = t - e->since;
    if (d < 1) return;
    pthread_mutex_lock(&e->m);
    e->fps_in = (float)(e->in / d); e->fps_out = (float)(e->out / d);
    pthread_mutex_unlock(&e->m);
    e->in = e->out = 0;
    e->since = t;
}

static void window_set(struct engine *e, ANativeWindow *w)
{
    eglMakeCurrent(e->dpy, e->pb, e->pb, e->ctx);
    if (e->win != EGL_NO_SURFACE) eglDestroySurface(e->dpy, e->win);
    if (e->window) ANativeWindow_release(e->window);
    e->win = EGL_NO_SURFACE;
    e->window = w;
    e->shown_a = e->shown_b = -1;
    if (!w) { feather_trim(e->f); return; }
    e->win = eglCreateWindowSurface(e->dpy, e->cfg, w, NULL);
    if (e->win == EGL_NO_SURFACE || !eglMakeCurrent(e->dpy, e->win, e->win, e->ctx)) {
        LOG("no window surface: 0x%x", eglGetError());
        if (e->win != EGL_NO_SURFACE) eglDestroySurface(e->dpy, e->win);
        e->win = EGL_NO_SURFACE;
        ANativeWindow_release(w);
        e->window = NULL;
        eglMakeCurrent(e->dpy, e->pb, e->pb, e->ctx);
    }
}

static int middle_pixel(struct engine *e)
{
    unsigned char p[4] = { 0 };
    GLuint fbo;
    if (!e->n) return -1;
    glGenFramebuffers(1, &fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, e->q[e->n - 1].tex, 0);
    int ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    if (ok) glReadPixels(e->w / 2, e->h / 2, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, p);
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDeleteFramebuffers(1, &fbo);
    return ok ? p[0] << 16 | p[1] << 8 | p[2] : -1;
}

static void *engine_main(void *c)
{
    struct engine *e = c;
    pthread_setname_np(pthread_self(), "feather");
    e->looper = ALooper_prepare(0);
    e->cho = AChoreographer_getInstance();
    e->shown_a = e->shown_b = -1;
    e->since = now_s();
    int ok = gl_open(e) && (e->f = feather_create()) != NULL && reader_open(e, e->reader_w, e->reader_h);
    if (ok) feather_flip(e->f, 1);
    pthread_mutex_lock(&e->m);
    e->ok = ok; e->ready = 1;
    pthread_cond_broadcast(&e->done);
    while (ok && !e->quit) {
        if (e->asked != e->answered) {
            unsigned asked = e->asked;
            int win = e->want_window, rd = e->want_reader, probe = e->probe, w = e->reader_w, h = e->reader_h, pixel = -1, good = 1;
            ANativeWindow *nw = e->new_window;
            e->want_window = e->want_reader = e->probe = 0;
            e->new_window = NULL;
            pthread_mutex_unlock(&e->m);
            if (win) window_set(e, nw);
            if (rd) good = reader_open(e, w, h);
            if (probe) { take(e); pixel = middle_pixel(e); }
            pthread_mutex_lock(&e->m);
            if (rd) e->ok = good;
            if (probe) e->pixel = pixel;
            e->answered = asked;
            pthread_cond_broadcast(&e->done);
        }
        if (e->dirty) { e->dirty = 0; e->shown_a = -1; }
        pthread_mutex_unlock(&e->m);
        take(e);
        stats(e);
        if (e->n > 1 || (e->n && e->q[0].id != e->shown_b) || (e->n && e->shown_a < 0)) post(e);
        ALooper_pollOnce(e->window ? 1000 : -1, NULL, NULL, NULL);
        pthread_mutex_lock(&e->m);
    }
    pthread_mutex_unlock(&e->m);
    if (e->ctx) {
        if (e->f) window_set(e, NULL);
        reader_close(e);
        feather_destroy(e->f);
        eglMakeCurrent(e->dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        eglDestroySurface(e->dpy, e->pb);
        eglDestroyContext(e->dpy, e->ctx);
    }
    /* a posted callback of this thread's choreographer never runs again: its looper is not polled any more */
    return NULL;
}

/* waits until the thread did what was just asked; m is held */
static void ask(struct engine *e)
{
    unsigned n = ++e->asked;
    ALooper_wake(e->looper);
    while (e->ok && (int)(e->answered - n) < 0) pthread_cond_wait(&e->done, &e->m);
}

#define E(p) ((struct engine *)(intptr_t)(p))

JNIEXPORT void JNICALL Java_org_feather_framegen_Engine_destroy(JNIEnv *env, jclass c, jlong p)
{
    (void)env; (void)c;
    struct engine *e = E(p);
    pthread_mutex_lock(&e->m);
    e->quit = 1;
    ALooper_wake(e->looper);
    pthread_mutex_unlock(&e->m);
    pthread_join(e->thread, NULL);
    if (e->new_window) ANativeWindow_release(e->new_window);
    pthread_cond_destroy(&e->done);
    pthread_mutex_destroy(&e->m);
    free(e);
}

JNIEXPORT jlong JNICALL Java_org_feather_framegen_Engine_create(JNIEnv *env, jclass c, jint w, jint h, jfloat hz)
{
    struct engine *e = calloc(1, sizeof *e);
    if (!e) return 0;
    pthread_mutex_init(&e->m, NULL);
    pthread_cond_init(&e->done, NULL);
    e->reader_w = w; e->reader_h = h;
    e->vsync = 1.0 / (hz > 10 ? hz : 60);
    e->sharp = 1; e->pixel = -1;
    if (pthread_create(&e->thread, NULL, engine_main, e) != 0) { free(e); return 0; }
    pthread_mutex_lock(&e->m);
    while (!e->ready) pthread_cond_wait(&e->done, &e->m);
    int ok = e->ok;
    pthread_mutex_unlock(&e->m);
    if (ok) return (jlong)(intptr_t)e;
    Java_org_feather_framegen_Engine_destroy(env, c, (jlong)(intptr_t)e);
    return 0;
}

/* the surface a virtual display draws on */
JNIEXPORT jobject JNICALL Java_org_feather_framegen_Engine_input(JNIEnv *env, jclass c, jlong p)
{
    (void)c;
    ANativeWindow *w = NULL;
    if (!E(p)->reader || AImageReader_getWindow(E(p)->reader, &w) != AMEDIA_OK) return NULL;
    return ANativeWindow_toSurface(env, w);
}

/* another picture size: input() gives a new surface after it */
JNIEXPORT jboolean JNICALL Java_org_feather_framegen_Engine_resize(JNIEnv *env, jclass c, jlong p, jint w, jint h)
{
    (void)env; (void)c;
    struct engine *e = E(p);
    pthread_mutex_lock(&e->m);
    e->reader_w = w; e->reader_h = h; e->want_reader = 1;
    ask(e);
    int ok = e->ok;
    pthread_mutex_unlock(&e->m);
    return ok ? JNI_TRUE : JNI_FALSE;
}

/* where the pictures go, or null; the old surface is not used any more when this returns */
JNIEXPORT void JNICALL Java_org_feather_framegen_Engine_output(JNIEnv *env, jclass c, jlong p, jobject surface)
{
    (void)c;
    struct engine *e = E(p);
    ANativeWindow *w = surface ? ANativeWindow_fromSurface(env, surface) : NULL;
    pthread_mutex_lock(&e->m);
    if (e->new_window) ANativeWindow_release(e->new_window);
    e->new_window = w; e->want_window = 1;
    ask(e);
    pthread_mutex_unlock(&e->m);
}

JNIEXPORT void JNICALL Java_org_feather_framegen_Engine_config(JNIEnv *env, jclass c, jlong p, jint mult, jfloat sharp)
{
    (void)env; (void)c;
    struct engine *e = E(p);
    pthread_mutex_lock(&e->m);
    e->mult = mult; e->sharp = sharp; e->dirty = 1;
    ALooper_wake(e->looper);
    pthread_mutex_unlock(&e->m);
}

/* frames a second: of the game, and shown */
JNIEXPORT jfloatArray JNICALL Java_org_feather_framegen_Engine_stats(JNIEnv *env, jclass c, jlong p)
{
    (void)c;
    struct engine *e = E(p);
    jfloatArray a = (*env)->NewFloatArray(env, 2);
    pthread_mutex_lock(&e->m);
    const jfloat v[2] = { e->fps_in, e->fps_out };
    pthread_mutex_unlock(&e->m);
    if (a) (*env)->SetFloatArrayRegion(env, a, 0, 2, v);
    return a;
}

/* the colour in the middle of the newest picture, 0xRRGGBB, or -1 */
JNIEXPORT jint JNICALL Java_org_feather_framegen_Engine_middle(JNIEnv *env, jclass c, jlong p)
{
    (void)env; (void)c;
    struct engine *e = E(p);
    pthread_mutex_lock(&e->m);
    e->probe = 1;
    ask(e);
    int v = e->pixel;
    pthread_mutex_unlock(&e->m);
    return v;
}
