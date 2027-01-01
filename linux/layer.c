/* Feather in a Vulkan game: a layer that sits between the game and the driver. The game gets pictures of our own in place of the swapchain's; a thread per swapchain shows them,
 * with made ones in between, at the screen's own pace. Nothing of the game waits for that but a free picture. What it cannot handle (HDR, layers, no dynamic rendering) goes
 * through untouched. Copyright (C) 2026 apklayer contributors. SPDX-License-Identifier: MIT */
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <vulkan/vulkan.h>
#include <vulkan/vk_layer.h>
#include "feather_vk.h"
#include "pace.h"

#define LOG(...) do { if (getenv("FEATHER") || getenv("FEATHER_LOG")) { fprintf(stderr, "[feather] " __VA_ARGS__); fputc('\n', stderr); } } while (0)
enum { IMAGES = 16, HELD = 4, AHEAD = 2 };  /* pictures of a swapchain; kept by the thread; frames given to the GPU and not finished */

#define DEVICE_FUNCS(X) X(DestroyDevice) X(GetDeviceQueue) X(DeviceWaitIdle) X(QueueWaitIdle) X(QueueSubmit) X(CreateSwapchainKHR) X(DestroySwapchainKHR) X(GetSwapchainImagesKHR) \
    X(AcquireNextImageKHR) X(QueuePresentKHR) X(CreateImage) X(DestroyImage) X(GetImageMemoryRequirements) X(AllocateMemory) X(FreeMemory) X(BindImageMemory) X(CreateImageView) \
    X(DestroyImageView) X(CreateCommandPool) X(DestroyCommandPool) X(AllocateCommandBuffers) X(BeginCommandBuffer) X(EndCommandBuffer) X(CmdPipelineBarrier) X(CreateSemaphore) \
    X(DestroySemaphore) X(CreateFence) X(DestroyFence) X(WaitForFences) X(ResetFences)
#define OPTIONAL_FUNCS(X) X(QueueSubmit2) X(QueueSubmit2KHR) X(QueueBindSparse) X(AcquireNextImage2KHR) X(ReleaseSwapchainImagesEXT) X(WaitForPresentKHR)

struct inst { VkInstance h; int on;  /* 0: this program goes without Feather */ PFN_vkGetInstanceProcAddr gipa; PFN_vkDestroyInstance destroy; struct inst *next; };
struct dev {
    VkDevice h; VkPhysicalDevice phys; struct inst *in;
    PFN_vkGetDeviceProcAddr gdpa;
    PFN_vkSetDeviceLoaderData loader;
    uint32_t family;
    VkQueue queue;
    int able;               /* dynamic rendering is on, and there is a graphics queue */
    pthread_mutex_t q;      /* all use of queues: ours is one of the game's */
#define X(n) PFN_vk##n n;
    DEVICE_FUNCS(X) OPTIONAL_FUNCS(X)
#undef X
    struct dev *next;
};
enum { FREE, GAME, SHOWN };  /* a picture is nobody's, the game's, or the thread's */
struct pic { VkImage img; VkDeviceMemory mem; VkImageView view; VkCommandBuffer in, out; int state; };
struct frame { int pic; double ts; long long id; };
struct sc {
    struct dev *d;
    VkSwapchainKHR h;       /* the driver's; the game knows ours by the same handle */
    uint32_t w, ht, n, rn;
    VkFormat fmt;
    struct pic p[IMAGES];
    VkImage ri[IMAGES]; VkImageView rv[IMAGES]; VkSemaphore done[IMAGES];
    VkSemaphore got[AHEAD]; VkFence fence[AHEAD]; VkCommandBuffer cmd[AHEAD];
    VkCommandPool pool, tpool;  /* the thread records from the second */
    struct feather_vk *f;
    pthread_t thread;
    pthread_mutex_t m;
    pthread_cond_t c;
    int quit, running;
    VkResult state;         /* what the thread's last present said */
    struct frame q[HELD];
    int qn;
    long long ids;
    struct pace pace;
    double vsync, last;
    int slow, mult, limit, in, out;
    int fifo;               /* the game asked for vsync: it waits for its frames to be shown */
    double since, looked, due;
    struct timespec conf;
    struct sc *next;
};
static struct inst *insts;
static struct dev *devs;
static struct sc *scs;
static pthread_mutex_t lists = PTHREAD_MUTEX_INITIALIZER;

static struct inst *inst_of(VkInstance h) { pthread_mutex_lock(&lists); struct inst *i = insts; while (i && i->h != h) i = i->next; pthread_mutex_unlock(&lists); return i; }
static struct dev *dev_of(VkDevice h) { pthread_mutex_lock(&lists); struct dev *d = devs; while (d && d->h != h) d = d->next; pthread_mutex_unlock(&lists); return d; }
/* a queue has its device's dispatch table at its start, as all the handles a loader gives */
static struct dev *dev_of_queue(VkQueue q) { pthread_mutex_lock(&lists); struct dev *d = devs; while (d && *(void **)d->h != *(void **)q) d = d->next; pthread_mutex_unlock(&lists); return d; }
static struct sc *sc_of(VkSwapchainKHR h) { pthread_mutex_lock(&lists); struct sc *s = scs; while (s && s->h != h) s = s->next; pthread_mutex_unlock(&lists); return s; }

static double now_s(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (double)t.tv_sec + (double)t.tv_nsec * 1e-9; }

/* Whether this program gets Feather, and how. A command line says so itself: FEATHER_MULT (1: off, 2, 3, 4, 0: a picture every refresh) and FEATHER_LIMIT (the game's frames a
 * second, 0: no limit). Otherwise the window's file, ~/.config/feather/layer.conf, that may change while the game runs: lines "ON MULT LIMIT KEY", KEY being exe:NAME, steam:NUMBER,
 * the FEATHER_APP that the window or menu started it with, or * for every program. The first of these that is there counts. */
struct choice { int on, mult, limit; };
static char exe[256], steam[64], label[256], chosen[256];
static int desktop;  /* a part of the desktop, a browser, a video player: "*" is not for it */
static pthread_once_t once = PTHREAD_ONCE_INIT;
static const VkApplicationInfo *who;

static void find_out(void)
{
    static const char *const not_games[] = { "kwin_wayland", "kwin_x11", "plasmashell", "krunner", "gnome-shell", "mutter", "gamescope", "gamescope-wl", "Xwayland", "sway", "Hyprland", "niri", "labwc", "wayfire",
        "river", "weston", "cosmic-comp", "quickshell", "steam", "steamwebhelper", "chrome", "chromium", "chromium-browser", "brave", "msedge", "vivaldi-bin", "opera", "firefox", "firefox-bin", "firefox-esr",
        "librewolf", "thunderbird", "electron", "code", "codium", "slack", "Discord", "spotify", "mpv", "vlc", "haruna", "ffplay", "obs", "gst-launch-1.0", "zed-editor", "wezterm-gui", "rio" };
    static const char *const not_engines[] = { "GTK", "mesa zink", "ANGLE", "Chromium", "Skia", "libplacebo" };
    char path[4096];
    const char *id = getenv("SteamAppId"), *app = who ? who->pApplicationName : NULL, *engine = who ? who->pEngineName : NULL;
    ssize_t n = readlink("/proc/self/exe", path, sizeof path - 1);
    path[n > 0 ? n : 0] = 0;
    const char *base = strrchr(path, '/') ? strrchr(path, '/') + 1 : path;
    if (!strncmp(base, "wine", 4) && app && *app) base = app;  /* DXVK and VKD3D give the Windows program's name */
    snprintf(label, sizeof label, "%.200s", base);
    for (char *c = label; *c; c++) if ((unsigned char)*c < 32) *c = ' ';
    snprintf(exe, sizeof exe, "exe:%.200s", label);
    if (id && *id && strcmp(id, "0")) snprintf(steam, sizeof steam, "steam:%.40s", id);
    for (size_t i = 0; i < sizeof not_games / sizeof *not_games; i++) if (!strcmp(base, not_games[i])) desktop = 1;
    for (size_t i = 0; engine && i < sizeof not_engines / sizeof *not_engines; i++) if (!strncmp(engine, not_engines[i], strlen(not_engines[i]))) desktop = 1;
    if (app && !strncmp(app, "Chromium", 8)) desktop = 1;
}

static int conf_path(char *path, size_t size)
{
    const char *dir = getenv("XDG_CONFIG_HOME"), *home = getenv("HOME");
    if (dir && *dir) return snprintf(path, size, "%s/feather/layer.conf", dir) < (int)size;
    return home && snprintf(path, size, "%s/.config/feather/layer.conf", home) < (int)size;
}

static struct choice choose(void)
{
    const char *app = getenv("FEATHER_APP"), *m = getenv("FEATHER_MULT"), *l = getenv("FEATHER_LIMIT"), *off = getenv("FEATHER_OFF"), *on = getenv("FEATHER");
    struct choice c = { on && *on, 2, 0 }, r;
    char path[1024], line[512];
    int best = 0, at;
    if (off && *off) return (struct choice){ 0, 1, 0 };
    if (m && *m) {
        c.mult = atoi(m); c.limit = l ? atoi(l) : 0;
        if (c.mult < 0 || c.mult > 8) c.mult = 2;
        if (c.limit < 0 || c.limit > 1000) c.limit = 0;
        return c;
    }
    FILE *f = conf_path(path, sizeof path) ? fopen(path, "r") : NULL;
    if (!f) return c;
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\n")] = 0;
        at = 0;
        if (sscanf(line, "%d %d %d %n", &r.on, &r.mult, &r.limit, &at) != 3 || !at || r.mult < 0 || r.mult > 8 || r.limit < 0 || r.limit > 1000) continue;
        const char *key = line + at;
        int rank = !strcmp(key, exe) ? 4 : *steam && !strcmp(key, steam) ? 3 : app && *app && !strcmp(key, app) ? 2 : !strcmp(key, "*") && !desktop && r.on ? 1 : 0;
        if (rank > best) { best = rank; c = r; snprintf(chosen, sizeof chosen, "%.250s", key); }
    }
    fclose(f);
    return c;
}

static void settings(struct sc *s, double t)
{
    char path[1024];
    struct stat st;
    if (s->looked > 0 && t - s->looked < 0.5) return;
    int first = !(s->looked > 0);
    s->looked = t;
    if (!conf_path(path, sizeof path) || stat(path, &st) != 0) memset(&st, 0, sizeof st);
    if (!first && st.st_mtim.tv_sec == s->conf.tv_sec && st.st_mtim.tv_nsec == s->conf.tv_nsec) return;
    s->conf = st.st_mtim;
    struct choice c = choose();
    s->mult = c.on ? c.mult : 1;
    s->limit = c.on ? c.limit : 0;
}

/* frames a second, of the game and shown, for the window: a small file for each program in a folder that is there only while the window is open. In ~/.cache, as Steam's container
 * hides the runtime folder. FEATHER_LOG=1: on stderr too */
static int fps_path(char *path, size_t size)
{
    const char *dir = getenv("XDG_CACHE_HOME"), *home = getenv("HOME");
    if (dir && *dir) return snprintf(path, size, "%s/feather/fps/%d", dir, (int)getpid()) < (int)size;
    return home && snprintf(path, size, "%s/.cache/feather/fps/%d", home, (int)getpid()) < (int)size;
}

static void stats(struct sc *s, double t)
{
    double d = t - s->since;
    char path[1024];
    if (d < 1) return;
    pthread_mutex_lock(&s->m);
    int in = s->in, out = s->out;
    s->in = s->out = 0;
    pthread_mutex_unlock(&s->m);
    s->since = t;
    if (getenv("FEATHER_LOG")) LOG("%.0f -> %.0f fps", in / d, out / d);
    FILE *f = fps_path(path, sizeof path) ? fopen(path, "w") : NULL;
    if (f) { fprintf(f, "%.0f %.0f\n%s\n%s\n", in / d, out / d, chosen, label); fclose(f); }
}

static void barrier(struct dev *d, VkCommandBuffer cmd, VkImage img, VkImageLayout from, VkImageLayout to, VkPipelineStageFlags ss, VkAccessFlags sa, VkPipelineStageFlags ds, VkAccessFlags da)
{
    VkImageMemoryBarrier b = { .sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = sa, .dstAccessMask = da, .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    d->CmdPipelineBarrier(cmd, ss, ds, 0, 0, NULL, 0, NULL, 1, &b);
}

/* the thread */

static void drop(struct sc *s, int count)  /* m is held */
{
    for (int i = 0; i < count; i++) s->p[s->q[i].pic].state = FREE;
    s->qn -= count;
    memmove(s->q, s->q + count, (size_t)s->qn * sizeof *s->q);
    if (count > 0) pthread_cond_broadcast(&s->c);
}

static void nap(struct sc *s, double sec)  /* m is held */
{
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    long long ns = (long long)t.tv_nsec + (long long)(sec * 1e9);
    t.tv_sec += ns / 1000000000; t.tv_nsec = ns % 1000000000;
    pthread_cond_timedwait(&s->c, &s->m, &t);
}

static void *shower(void *arg)
{
    struct sc *s = arg;
    struct dev *d = s->d;
    long long shown_a = -1, shown_b = -1;
    double shown_t = 0;
    int k = 0;
    s->since = now_s();
    while (1) {
        uint32_t ix = 0;
        VkResult r;
        pthread_mutex_lock(&s->m);
        while (!s->quit && !s->qn) pthread_cond_wait(&s->c, &s->m);
        int quit = s->quit;
        pthread_mutex_unlock(&s->m);
        if (quit) break;
        d->WaitForFences(d->h, 1, &s->fence[k], VK_TRUE, UINT64_MAX);
        while ((r = d->AcquireNextImageKHR(d->h, s->h, 100000000, s->got[k], VK_NULL_HANDLE, &ix)) == VK_TIMEOUT || r == VK_NOT_READY) {
            pthread_mutex_lock(&s->m);
            quit = s->quit;
            if (s->qn > 1) drop(s, s->qn - 1);  /* a window that is not shown: the game goes on */
            pthread_mutex_unlock(&s->m);
            if (quit) return NULL;
        }
        if (r != VK_SUCCESS && r != VK_SUBOPTIMAL_KHR) { pthread_mutex_lock(&s->m); s->state = r; pthread_cond_broadcast(&s->c); pthread_mutex_unlock(&s->m); break; }
        /* which picture: as in the Android app's engine */
        struct frame a = { 0 }, b = { 0 };
        double t = 0;
        int first = 1;
        pthread_mutex_lock(&s->m);
        while (!s->quit) {
            double now = now_s(), step = now - s->last, m = 0;
            if (first) {
                if (step > 0.002 && step < 1.5 * s->vsync) { s->vsync += 0.05 * (step - s->vsync); s->slow = 0; }
                else if (step < 0.05 && step > 0.002 && ++s->slow > 8) { s->vsync = step; s->slow = 0; }
                first = 0;
            }
            settings(s, now);
            t = 0;
            if (s->mult == 1) drop(s, s->qn - 1);
            else if (s->qn > 1) {
                int i = 0;
                m = pace_moment(&s->pace, now);
                while (i + 1 < s->qn && (s->q[i + 1].ts <= m || s->q[i + 1].ts - s->q[i].ts > PACE_GAP)) i++;
                drop(s, i);
                if (s->qn > 1) t = pace_t(&s->pace, s->q[0].ts, s->q[1].ts, m, s->vsync, s->mult);
            }
            a = s->q[0]; b = s->qn > 1 ? s->q[1] : a;
            if (t >= 1) a = b;
            if (t <= 0) b = a;
            if (a.id == b.id) t = 0;
            if (a.id != shown_a || b.id != shown_b || t != shown_t) break;
            nap(s, s->qn > 1 ? 0.001 : 0.1);
        }
        quit = s->quit;
        s->last = now_s();
        s->out++;
        pthread_mutex_unlock(&s->m);
        if (quit) break;
        VkCommandBuffer cmd = s->cmd[k];
        VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT };
        d->BeginCommandBuffer(cmd, &bi);
        barrier(d, cmd, s->ri[ix], VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, 0, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT);
        if (a.id == b.id || feather_vk_draw(s->f, cmd, s->p[a.pic].view, s->p[b.pic].view, a.id, b.id, (float)t, s->w, s->ht, s->rv[ix]) != 0)
            feather_vk_upscale(s->f, cmd, s->p[b.pic].view, s->w, s->ht, 0, s->w, s->ht, s->rv[ix]);  /* the same size: a copy */
        barrier(d, cmd, s->ri[ix], VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0);
        d->EndCommandBuffer(cmd);
        VkPipelineStageFlags at = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &s->got[k], .pWaitDstStageMask = &at, .commandBufferCount = 1, .pCommandBuffers = &cmd,
            .signalSemaphoreCount = 1, .pSignalSemaphores = &s->done[ix] };
        VkPresentInfoKHR pi = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = 1, .pWaitSemaphores = &s->done[ix], .swapchainCount = 1, .pSwapchains = &s->h, .pImageIndices = &ix };
        d->ResetFences(d->h, 1, &s->fence[k]);
        pthread_mutex_lock(&d->q);
        r = d->QueueSubmit(d->queue, 1, &si, s->fence[k]);
        if (r == VK_SUCCESS) r = d->QueuePresentKHR(d->queue, &pi);
        pthread_mutex_unlock(&d->q);
        shown_a = a.id; shown_b = b.id; shown_t = t;
        k = (k + 1) % AHEAD;
        stats(s, now_s());
        if (r != VK_SUCCESS) {
            pthread_mutex_lock(&s->m);
            s->state = r;
            pthread_cond_broadcast(&s->c);
            pthread_mutex_unlock(&s->m);
            if (r != VK_SUBOPTIMAL_KHR) break;
        }
    }
    return NULL;
}

static void stop(struct sc *s)
{
    if (!s->running) return;
    pthread_mutex_lock(&s->m);
    s->quit = 1;
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    pthread_join(s->thread, NULL);
    s->running = 0;
}

static void sc_free(struct sc *s)
{
    struct dev *d = s->d;
    char path[1024];
    stop(s);
    pthread_mutex_lock(&d->q);
    d->QueueWaitIdle(d->queue);
    pthread_mutex_unlock(&d->q);
    pthread_mutex_lock(&lists);
    for (struct sc **p = &scs; *p; p = &(*p)->next) if (*p == s) { *p = s->next; break; }
    pthread_mutex_unlock(&lists);
    if (fps_path(path, sizeof path)) unlink(path);
    feather_vk_destroy(s->f);
    for (uint32_t i = 0; i < IMAGES; i++) {
        if (s->p[i].view) d->DestroyImageView(d->h, s->p[i].view, NULL);
        if (s->p[i].img) d->DestroyImage(d->h, s->p[i].img, NULL);
        if (s->p[i].mem) d->FreeMemory(d->h, s->p[i].mem, NULL);
        if (s->rv[i]) d->DestroyImageView(d->h, s->rv[i], NULL);
        if (s->done[i]) d->DestroySemaphore(d->h, s->done[i], NULL);
    }
    for (int i = 0; i < AHEAD; i++) { if (s->got[i]) d->DestroySemaphore(d->h, s->got[i], NULL); if (s->fence[i]) d->DestroyFence(d->h, s->fence[i], NULL); }
    if (s->pool) d->DestroyCommandPool(d->h, s->pool, NULL);
    if (s->tpool) d->DestroyCommandPool(d->h, s->tpool, NULL);
    if (s->h) d->DestroySwapchainKHR(d->h, s->h, NULL);
    pthread_cond_destroy(&s->c);
    pthread_mutex_destroy(&s->m);
    free(s);
}

/* swapchains */

/* the format whose bytes are the same without the sRGB curve, which is what Feather reads and writes; 0: not one of ours */
static VkFormat plain(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_B8G8R8A8_UNORM: case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_R8G8B8A8_UNORM: case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_A2B10G10R10_UNORM_PACK32: case VK_FORMAT_A2R10G10B10_UNORM_PACK32: return f;
    default: return VK_FORMAT_UNDEFINED;
    }
}

static int surface_has(struct dev *d, VkSurfaceKHR s, VkFormat f)
{
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR get = (PFN_vkGetPhysicalDeviceSurfaceFormatsKHR)d->in->gipa(d->in->h, "vkGetPhysicalDeviceSurfaceFormatsKHR");
    VkSurfaceFormatKHR l[128];
    uint32_t n = 128;
    if (!get || get(d->phys, s, &n, l) < 0) return 0;
    for (uint32_t i = 0; i < n; i++) if (l[i].format == f && l[i].colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR) return 1;
    return 0;
}

static VkDeviceMemory memory(struct dev *d, VkImage img)
{
    PFN_vkGetPhysicalDeviceMemoryProperties get = (PFN_vkGetPhysicalDeviceMemoryProperties)d->in->gipa(d->in->h, "vkGetPhysicalDeviceMemoryProperties");
    VkPhysicalDeviceMemoryProperties mp;
    VkMemoryRequirements r;
    VkDeviceMemory m = VK_NULL_HANDLE;
    uint32_t t = 0;
    get(d->phys, &mp);
    d->GetImageMemoryRequirements(d->h, img, &r);
    while (t < mp.memoryTypeCount && !((r.memoryTypeBits >> t & 1u) && (mp.memoryTypes[t].propertyFlags & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))) t++;
    VkMemoryDedicatedAllocateInfo di = { .sType = VK_STRUCTURE_TYPE_MEMORY_DEDICATED_ALLOCATE_INFO, .image = img };
    VkMemoryAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .pNext = &di, .allocationSize = r.size, .memoryTypeIndex = t };
    return t < mp.memoryTypeCount && d->AllocateMemory(d->h, &ai, NULL, &m) == VK_SUCCESS && d->BindImageMemory(d->h, img, m, 0) == VK_SUCCESS ? m : VK_NULL_HANDLE;
}

static int commands(struct dev *d, VkCommandPool pool, uint32_t n, VkCommandBuffer *out)
{
    VkCommandBufferAllocateInfo ai = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = pool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = n };
    if (d->AllocateCommandBuffers(d->h, &ai, out) != VK_SUCCESS) return 0;
    for (uint32_t i = 0; i < n; i++) if (d->loader(d->h, out[i]) != VK_SUCCESS) return 0;
    return 1;
}

/* all of a swapchain but the driver's own: 1, or 0 */
static int fill(struct sc *s, const VkSwapchainCreateInfoKHR *ci)
{
    struct dev *d = s->d;
    VkSemaphoreCreateInfo si = { .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
    VkFenceCreateInfo fi = { .sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT };
    VkCommandPoolCreateInfo pi = { .sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = d->family };
    VkCommandBufferBeginInfo bi = { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_SIMULTANEOUS_USE_BIT };
    VkImageViewCreateInfo vi = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .viewType = VK_IMAGE_VIEW_TYPE_2D, .format = s->fmt, .subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 } };
    VkImageViewUsageCreateInfo vu = { .sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = VK_IMAGE_USAGE_SAMPLED_BIT };
    s->rn = IMAGES;
    if (d->GetSwapchainImagesKHR(d->h, s->h, &s->rn, s->ri) != VK_SUCCESS) return 0;
    for (uint32_t i = 0; i < s->rn; i++) { vi.image = s->ri[i]; if (d->CreateImageView(d->h, &vi, NULL, &s->rv[i]) != VK_SUCCESS || d->CreateSemaphore(d->h, &si, NULL, &s->done[i]) != VK_SUCCESS) return 0; }
    if (d->CreateCommandPool(d->h, &pi, NULL, &s->pool) != VK_SUCCESS || d->CreateCommandPool(d->h, &pi, NULL, &s->tpool) != VK_SUCCESS || !commands(d, s->tpool, AHEAD, s->cmd)) return 0;
    for (int i = 0; i < AHEAD; i++) if (d->CreateSemaphore(d->h, &si, NULL, &s->got[i]) != VK_SUCCESS || d->CreateFence(d->h, &fi, NULL, &s->fence[i]) != VK_SUCCESS) return 0;
    VkImageCreateInfo ii = { .sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .flags = VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT, .imageType = VK_IMAGE_TYPE_2D, .format = ci->imageFormat, .extent = { s->w, s->ht, 1 }, .mipLevels = 1,
        .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT, .usage = ci->imageUsage | VK_IMAGE_USAGE_SAMPLED_BIT, .sharingMode = ci->imageSharingMode, .queueFamilyIndexCount = ci->queueFamilyIndexCount,
        .pQueueFamilyIndices = ci->pQueueFamilyIndices };
    vi.pNext = &vu;
    for (uint32_t i = 0; i < s->n; i++) {
        struct pic *p = &s->p[i];
        VkCommandBuffer c[2];
        if (d->CreateImage(d->h, &ii, NULL, &p->img) != VK_SUCCESS || !(p->mem = memory(d, p->img))) return 0;
        vi.image = p->img;
        if (d->CreateImageView(d->h, &vi, NULL, &p->view) != VK_SUCCESS || !commands(d, s->pool, 2, c)) return 0;
        p->in = c[0]; p->out = c[1];
        d->BeginCommandBuffer(p->in, &bi);   /* from the game to the thread */
        barrier(d, p->in, p->img, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_ACCESS_MEMORY_WRITE_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, VK_ACCESS_SHADER_READ_BIT);
        d->EndCommandBuffer(p->in);
        d->BeginCommandBuffer(p->out, &bi);  /* and back */
        barrier(d, p->out, p->img, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT, 0, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0);
        d->EndCommandBuffer(p->out);
    }
    struct feather_vk_info info = { .physical = d->phys, .device = d->h, .get_proc = d->in->gipa, .instance = d->in->h, .format = s->fmt, .in_flight = AHEAD * 2 + 1 };
    return (s->f = feather_vk_create(&info)) != NULL;
}

static VKAPI_ATTR VkResult VKAPI_CALL l_CreateSwapchainKHR(VkDevice dv, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *al, VkSwapchainKHR *out)
{
    struct dev *d = dev_of(dv);
    struct sc *old = ci->oldSwapchain ? sc_of(ci->oldSwapchain) : NULL;
    VkFormat f = plain(ci->imageFormat);
    if (old) stop(old);
    if (!d->able || !f || ci->imageColorSpace != VK_COLOR_SPACE_SRGB_NONLINEAR_KHR || ci->imageArrayLayers != 1 || !surface_has(d, ci->surface, f)) {
        LOG("this picture format goes through without Feather (format %d, colour space %d)", ci->imageFormat, ci->imageColorSpace);
        return d->CreateSwapchainKHR(dv, ci, al, out);
    }
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR get = (PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR)d->in->gipa(d->in->h, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR");
    VkSurfaceCapabilitiesKHR caps;
    VkResult r = get(d->phys, ci->surface, &caps);
    if (r != VK_SUCCESS) return r;
    struct sc *s = calloc(1, sizeof *s);
    if (!s) return VK_ERROR_OUT_OF_HOST_MEMORY;
    pthread_condattr_t ca;
    pthread_condattr_init(&ca);
    pthread_condattr_setclock(&ca, CLOCK_MONOTONIC);
    pthread_mutex_init(&s->m, NULL);
    pthread_cond_init(&s->c, &ca);
    pthread_condattr_destroy(&ca);
    settings(s, now_s());
    s->fifo = ci->presentMode == VK_PRESENT_MODE_FIFO_KHR || ci->presentMode == VK_PRESENT_MODE_FIFO_RELAXED_KHR;
    s->d = d; s->w = ci->imageExtent.width; s->ht = ci->imageExtent.height; s->fmt = f; s->vsync = 1.0 / 60;
    s->n = ci->minImageCount + HELD - 1;
    if (s->n > IMAGES) s->n = IMAGES;
    VkSwapchainCreateInfoKHR mine = *ci;
    mine.pNext = NULL; mine.flags = 0;
    mine.minImageCount = caps.minImageCount < 3 && (caps.maxImageCount == 0 || caps.maxImageCount >= 3) ? 3 : caps.minImageCount;
    mine.imageFormat = f;
    mine.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    mine.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE; mine.queueFamilyIndexCount = 0;
    mine.presentMode = VK_PRESENT_MODE_FIFO_KHR;  /* the thread's clock is the screen; the game is not held by it */
    r = d->CreateSwapchainKHR(dv, &mine, NULL, &s->h);
    if (r != VK_SUCCESS) { s->h = VK_NULL_HANDLE; pthread_cond_destroy(&s->c); pthread_mutex_destroy(&s->m); free(s); return r; }
    if (!fill(s, ci) || pthread_create(&s->thread, NULL, shower, s) != 0) { LOG("could not set up a swapchain"); sc_free(s); return VK_ERROR_INITIALIZATION_FAILED; }
    s->running = 1;
    pthread_mutex_lock(&lists);
    s->next = scs; scs = s;
    pthread_mutex_unlock(&lists);
    LOG("%ux%u, %u pictures", s->w, s->ht, s->n);
    *out = s->h;
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL l_DestroySwapchainKHR(VkDevice dv, VkSwapchainKHR h, const VkAllocationCallbacks *al)
{
    struct sc *s = h ? sc_of(h) : NULL;
    if (s) sc_free(s); else dev_of(dv)->DestroySwapchainKHR(dv, h, al);
}

static VKAPI_ATTR VkResult VKAPI_CALL l_GetSwapchainImagesKHR(VkDevice dv, VkSwapchainKHR h, uint32_t *n, VkImage *out)
{
    struct sc *s = sc_of(h);
    if (!s) return dev_of(dv)->GetSwapchainImagesKHR(dv, h, n, out);
    if (!out) { *n = s->n; return VK_SUCCESS; }
    uint32_t have = *n < s->n ? *n : s->n;
    for (uint32_t i = 0; i < have; i++) out[i] = s->p[i].img;
    *n = have;
    return have < s->n ? VK_INCOMPLETE : VK_SUCCESS;
}

static VkResult acquire(struct sc *s, uint64_t timeout, VkSemaphore sem, VkFence fence, uint32_t *ix)
{
    struct dev *d = s->d;
    double end = now_s() + (timeout > 1000000000000ull ? 1000 : (double)timeout * 1e-9);
    int i = -1;
    pthread_mutex_lock(&s->m);
    while (1) {
        if (s->state != VK_SUCCESS && s->state != VK_SUBOPTIMAL_KHR) { VkResult r = s->state; pthread_mutex_unlock(&s->m); return r; }
        for (uint32_t j = 0; j < s->n && i < 0; j++) if (s->p[j].state == FREE) i = (int)j;
        if (i >= 0) break;
        double left = end - now_s();
        if (left <= 0 && timeout != UINT64_MAX) { pthread_mutex_unlock(&s->m); return timeout ? VK_TIMEOUT : VK_NOT_READY; }
        nap(s, left > 0 && left < 0.1 ? left : 0.1);
    }
    s->p[i].state = GAME;
    pthread_mutex_unlock(&s->m);
    VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &s->p[i].out, .signalSemaphoreCount = sem != VK_NULL_HANDLE, .pSignalSemaphores = &sem };
    pthread_mutex_lock(&d->q);
    VkResult r = d->QueueSubmit(d->queue, 1, &si, fence);
    pthread_mutex_unlock(&d->q);
    *ix = (uint32_t)i;
    return r;
}
static VKAPI_ATTR VkResult VKAPI_CALL l_AcquireNextImageKHR(VkDevice dv, VkSwapchainKHR h, uint64_t timeout, VkSemaphore sem, VkFence fence, uint32_t *ix)
{
    struct sc *s = sc_of(h);
    return s ? acquire(s, timeout, sem, fence, ix) : dev_of(dv)->AcquireNextImageKHR(dv, h, timeout, sem, fence, ix);
}
static VKAPI_ATTR VkResult VKAPI_CALL l_AcquireNextImage2KHR(VkDevice dv, const VkAcquireNextImageInfoKHR *i, uint32_t *ix)
{
    struct sc *s = sc_of(i->swapchain);
    return s ? acquire(s, i->timeout, i->semaphore, i->fence, ix) : dev_of(dv)->AcquireNextImage2KHR(dv, i, ix);
}
static VKAPI_ATTR VkResult VKAPI_CALL l_ReleaseSwapchainImagesEXT(VkDevice dv, const VkReleaseSwapchainImagesInfoEXT *i)
{
    struct sc *s = sc_of(i->swapchain);
    if (!s) return dev_of(dv)->ReleaseSwapchainImagesEXT(dv, i);
    pthread_mutex_lock(&s->m);
    for (uint32_t j = 0; j < i->imageIndexCount; j++) s->p[i->pImageIndices[j]].state = FREE;
    pthread_cond_broadcast(&s->c);
    pthread_mutex_unlock(&s->m);
    return VK_SUCCESS;
}
/* the numbers a game gives its presents never reach the driver: they count as shown at once */
static VKAPI_ATTR VkResult VKAPI_CALL l_WaitForPresentKHR(VkDevice dv, VkSwapchainKHR h, uint64_t id, uint64_t timeout)
{ return sc_of(h) ? VK_SUCCESS : dev_of(dv)->WaitForPresentKHR(dv, h, id, timeout); }

static VKAPI_ATTR VkResult VKAPI_CALL l_QueuePresentKHR(VkQueue q, const VkPresentInfoKHR *pi)
{
    struct dev *d = dev_of_queue(q);
    const VkSwapchainPresentFenceInfoEXT *pf = pi->pNext;
    VkPipelineStageFlags stage[32];
    VkResult all = VK_SUCCESS;
    int ours = 0;
    while (pf && pf->sType != VK_STRUCTURE_TYPE_SWAPCHAIN_PRESENT_FENCE_INFO_EXT) pf = pf->pNext;
    for (uint32_t i = 0; i < pi->swapchainCount; i++) ours += sc_of(pi->pSwapchains[i]) != NULL;
    if (!ours || pi->waitSemaphoreCount > 32) {
        pthread_mutex_lock(&d->q);
        all = d->QueuePresentKHR(q, pi);
        pthread_mutex_unlock(&d->q);
        return all;
    }
    double t = now_s();
    for (int i = 0; i < 32; i++) stage[i] = VK_PIPELINE_STAGE_ALL_COMMANDS_BIT;
    for (uint32_t i = 0; i < pi->swapchainCount; i++) {
        struct sc *s = sc_of(pi->pSwapchains[i]);
        uint32_t ix = pi->pImageIndices[i], waits = i ? 0 : pi->waitSemaphoreCount;
        VkResult r;
        if (s) {
            VkSubmitInfo si = { .sType = VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = waits, .pWaitSemaphores = pi->pWaitSemaphores, .pWaitDstStageMask = stage, .commandBufferCount = 1, .pCommandBuffers = &s->p[ix].in };
            pthread_mutex_lock(&d->q);
            r = d->QueueSubmit(d->queue, 1, &si, pf ? pf->pFences[i] : VK_NULL_HANDLE);
            pthread_mutex_unlock(&d->q);
            pthread_mutex_lock(&s->m);
            while (s->fifo && s->qn == HELD - 1 && s->state >= 0) nap(s, 0.1);
            if (s->qn == HELD - 1) {  /* faster than the screen: the oldest waiting one is never shown, the one on the screen stays */
                s->p[s->q[1].pic].state = FREE;
                memmove(&s->q[1], &s->q[2], (size_t)(s->qn - 2) * sizeof *s->q);
                s->qn--;
            }
            s->p[ix].state = SHOWN;
            s->q[s->qn++] = (struct frame){ (int)ix, pace_frame(&s->pace, t), s->ids++ };
            s->in++;
            if (r == VK_SUCCESS) r = s->state;
            double hold = 0;
            if (s->limit > 0) {
                double now = now_s();
                s->due += 1.0 / s->limit;
                if (s->due < now - 0.05 || s->due > now + 1.0 / s->limit) s->due = now;
                hold = s->due - now;
            }
            pthread_cond_broadcast(&s->c);
            pthread_mutex_unlock(&s->m);
            if (hold > 0) usleep((useconds_t)(hold * 1e6));
        } else {
            VkPresentInfoKHR one = { .sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .waitSemaphoreCount = waits, .pWaitSemaphores = pi->pWaitSemaphores, .swapchainCount = 1, .pSwapchains = &pi->pSwapchains[i], .pImageIndices = &ix };
            pthread_mutex_lock(&d->q);
            r = d->QueuePresentKHR(q, &one);
            pthread_mutex_unlock(&d->q);
        }
        if (pi->pResults) pi->pResults[i] = r;
        if (r < 0 || (r != VK_SUCCESS && all == VK_SUCCESS)) all = r;
    }
    return all;
}

/* the game's own use of the queues, one at a time with the thread's */
static VKAPI_ATTR VkResult VKAPI_CALL l_QueueSubmit(VkQueue q, uint32_t n, const VkSubmitInfo *i, VkFence f)
{ struct dev *d = dev_of_queue(q); pthread_mutex_lock(&d->q); VkResult r = d->QueueSubmit(q, n, i, f); pthread_mutex_unlock(&d->q); return r; }
static VKAPI_ATTR VkResult VKAPI_CALL l_QueueSubmit2(VkQueue q, uint32_t n, const VkSubmitInfo2 *i, VkFence f)
{ struct dev *d = dev_of_queue(q); pthread_mutex_lock(&d->q); VkResult r = (d->QueueSubmit2 ? d->QueueSubmit2 : d->QueueSubmit2KHR)(q, n, i, f); pthread_mutex_unlock(&d->q); return r; }
static VKAPI_ATTR VkResult VKAPI_CALL l_QueueBindSparse(VkQueue q, uint32_t n, const VkBindSparseInfo *i, VkFence f)
{ struct dev *d = dev_of_queue(q); pthread_mutex_lock(&d->q); VkResult r = d->QueueBindSparse(q, n, i, f); pthread_mutex_unlock(&d->q); return r; }
static VKAPI_ATTR VkResult VKAPI_CALL l_QueueWaitIdle(VkQueue q)
{ struct dev *d = dev_of_queue(q); pthread_mutex_lock(&d->q); VkResult r = d->QueueWaitIdle(q); pthread_mutex_unlock(&d->q); return r; }
static VKAPI_ATTR VkResult VKAPI_CALL l_DeviceWaitIdle(VkDevice dv)
{ struct dev *d = dev_of(dv); pthread_mutex_lock(&d->q); VkResult r = d->DeviceWaitIdle(dv); pthread_mutex_unlock(&d->q); return r; }

/* instance and device */

static VKAPI_ATTR VkResult VKAPI_CALL l_CreateInstance(const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *al, VkInstance *out)
{
    VkLayerInstanceCreateInfo *l = (VkLayerInstanceCreateInfo *)ci->pNext;
    while (l && !(l->sType == VK_STRUCTURE_TYPE_LOADER_INSTANCE_CREATE_INFO && l->function == VK_LAYER_LINK_INFO)) l = (VkLayerInstanceCreateInfo *)l->pNext;
    if (!l) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    VkInstanceCreateInfo mine = *ci;
    VkApplicationInfo ai = { .sType = VK_STRUCTURE_TYPE_APPLICATION_INFO };
    if (ci->pApplicationInfo) ai = *ci->pApplicationInfo;
    pthread_mutex_lock(&lists);
    who = ci->pApplicationInfo;
    pthread_once(&once, find_out);
    who = NULL;
    int on = choose().on;
    pthread_mutex_unlock(&lists);
    if (ai.apiVersion < VK_API_VERSION_1_3) ai.apiVersion = VK_API_VERSION_1_3;  /* Feather's passes need it */
    if (on) mine.pApplicationInfo = &ai;
    VkResult r = ((PFN_vkCreateInstance)gipa(NULL, "vkCreateInstance"))(&mine, al, out);
    if (r != VK_SUCCESS) return r;
    struct inst *i = calloc(1, sizeof *i);
    if (!i) return VK_ERROR_OUT_OF_HOST_MEMORY;
    i->h = *out; i->gipa = gipa; i->on = on;
    i->destroy = (PFN_vkDestroyInstance)gipa(*out, "vkDestroyInstance");
    pthread_mutex_lock(&lists);
    i->next = insts; insts = i;
    pthread_mutex_unlock(&lists);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL l_DestroyInstance(VkInstance h, const VkAllocationCallbacks *al)
{
    struct inst *i = h ? inst_of(h) : NULL;
    if (!i) return;
    i->destroy(h, al);
    pthread_mutex_lock(&lists);
    for (struct inst **p = &insts; *p; p = &(*p)->next) if (*p == i) { *p = i->next; break; }
    pthread_mutex_unlock(&lists);
    free(i);
}

static VKAPI_ATTR VkResult VKAPI_CALL l_CreateDevice(VkPhysicalDevice phys, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *al, VkDevice *out)
{
    VkLayerDeviceCreateInfo *l = NULL, *data = NULL;
    for (VkLayerDeviceCreateInfo *p = (VkLayerDeviceCreateInfo *)ci->pNext; p; p = (VkLayerDeviceCreateInfo *)p->pNext)
        if (p->sType == VK_STRUCTURE_TYPE_LOADER_DEVICE_CREATE_INFO) { if (p->function == VK_LAYER_LINK_INFO) l = p; else if (p->function == VK_LOADER_DATA_CALLBACK) data = p; }
    if (!l) return VK_ERROR_INITIALIZATION_FAILED;
    PFN_vkGetInstanceProcAddr gipa = l->u.pLayerInfo->pfnNextGetInstanceProcAddr;
    PFN_vkGetDeviceProcAddr gdpa = l->u.pLayerInfo->pfnNextGetDeviceProcAddr;
    l->u.pLayerInfo = l->u.pLayerInfo->pNext;
    struct inst *in = NULL;
    pthread_mutex_lock(&lists);
    for (struct inst *i = insts; i; i = i->next) if (*(void **)i->h == *(void **)phys) in = i;  /* a physical device has its instance's dispatch table */
    pthread_mutex_unlock(&lists);
    if (!in) return VK_ERROR_INITIALIZATION_FAILED;
    /* a graphics queue among the game's, and dynamic rendering on */
    PFN_vkGetPhysicalDeviceQueueFamilyProperties families = (PFN_vkGetPhysicalDeviceQueueFamilyProperties)gipa(in->h, "vkGetPhysicalDeviceQueueFamilyProperties");
    PFN_vkGetPhysicalDeviceProperties props = (PFN_vkGetPhysicalDeviceProperties)gipa(in->h, "vkGetPhysicalDeviceProperties");
    PFN_vkGetPhysicalDeviceFeatures2 features = (PFN_vkGetPhysicalDeviceFeatures2)gipa(in->h, "vkGetPhysicalDeviceFeatures2");
    VkQueueFamilyProperties qf[32];
    VkPhysicalDeviceProperties pp;
    uint32_t nq = 32, family = UINT32_MAX;
    families(phys, &nq, qf);
    props(phys, &pp);
    for (uint32_t i = 0; i < ci->queueCreateInfoCount && family == UINT32_MAX; i++)
        if (ci->pQueueCreateInfos[i].queueFamilyIndex < nq && !ci->pQueueCreateInfos[i].flags && (qf[ci->pQueueCreateInfos[i].queueFamilyIndex].queueFlags & VK_QUEUE_GRAPHICS_BIT)) family = ci->pQueueCreateInfos[i].queueFamilyIndex;
    VkPhysicalDeviceDynamicRenderingFeatures has = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES }, add = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES, .dynamicRendering = VK_TRUE };
    VkPhysicalDeviceFeatures2 f2 = { .sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2, .pNext = &has };
    int able = 0;
    if (in->on && family != UINT32_MAX && pp.apiVersion >= VK_API_VERSION_1_3 && features) { features(phys, &f2); able = has.dynamicRendering; }
    VkDeviceCreateInfo mine = *ci;
    VkBool32 *flag = NULL, before = VK_FALSE;
    if (able) {
        for (VkBaseOutStructure *p = (VkBaseOutStructure *)ci->pNext; p; p = p->pNext) {
            if (p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) flag = &((VkPhysicalDeviceVulkan13Features *)p)->dynamicRendering;
            else if (p->sType == VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DYNAMIC_RENDERING_FEATURES) flag = &((VkPhysicalDeviceDynamicRenderingFeatures *)p)->dynamicRendering;
        }
        if (flag) { before = *flag; *flag = VK_TRUE; } else { add.pNext = (void *)ci->pNext; mine.pNext = &add; }
    }
    VkResult r = ((PFN_vkCreateDevice)gipa(in->h, "vkCreateDevice"))(phys, &mine, al, out);
    if (flag) *flag = before;
    if (r != VK_SUCCESS) return r;
    struct dev *d = calloc(1, sizeof *d);
    if (!d) return VK_ERROR_OUT_OF_HOST_MEMORY;
    d->h = *out; d->phys = phys; d->in = in; d->gdpa = gdpa; d->family = family;
#define X(n) d->n = (PFN_vk##n)gdpa(*out, "vk" #n);
    DEVICE_FUNCS(X) OPTIONAL_FUNCS(X)
#undef X
    pthread_mutex_init(&d->q, NULL);
    d->loader = data ? data->u.pfnSetDeviceLoaderData : NULL;
    d->able = able && d->loader && d->CreateSwapchainKHR && d->QueuePresentKHR;
    if (d->able) { d->GetDeviceQueue(d->h, family, 0, &d->queue); d->loader(d->h, d->queue); }
    else if (in->on) LOG("no Feather on %s: it needs Vulkan 1.3 with dynamic rendering", pp.deviceName);
    pthread_mutex_lock(&lists);
    d->next = devs; devs = d;
    pthread_mutex_unlock(&lists);
    return VK_SUCCESS;
}

static VKAPI_ATTR void VKAPI_CALL l_DestroyDevice(VkDevice h, const VkAllocationCallbacks *al)
{
    struct dev *d = h ? dev_of(h) : NULL;
    if (!d) return;
    pthread_mutex_lock(&lists);
    for (struct dev **p = &devs; *p; p = &(*p)->next) if (*p == d) { *p = d->next; break; }
    pthread_mutex_unlock(&lists);
    d->DestroyDevice(h, al);
    pthread_mutex_destroy(&d->q);
    free(d);
}

static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL l_GetDeviceProcAddr(VkDevice dv, const char *name);
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL l_GetInstanceProcAddr(VkInstance in, const char *name);
#define IS(n) if (!strcmp(name, "vk" #n)) return (PFN_vkVoidFunction)l_##n
static PFN_vkVoidFunction device_func(const char *name)
{
    IS(GetDeviceProcAddr); IS(DestroyDevice); IS(CreateSwapchainKHR); IS(DestroySwapchainKHR); IS(GetSwapchainImagesKHR); IS(AcquireNextImageKHR); IS(AcquireNextImage2KHR); IS(QueuePresentKHR);
    IS(ReleaseSwapchainImagesEXT); IS(WaitForPresentKHR); IS(QueueSubmit); IS(QueueSubmit2); IS(QueueBindSparse); IS(QueueWaitIdle); IS(DeviceWaitIdle);
    if (!strcmp(name, "vkQueueSubmit2KHR")) return (PFN_vkVoidFunction)l_QueueSubmit2;
    return NULL;
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL l_GetDeviceProcAddr(VkDevice dv, const char *name)
{
    struct dev *d = dev_of(dv);
    IS(GetDeviceProcAddr); IS(DestroyDevice);
    PFN_vkVoidFunction next = d ? d->gdpa(dv, name) : NULL, mine = d && d->in->on ? device_func(name) : NULL;
    return next && mine ? mine : next;  /* what the driver has not, the game does not see */
}
static VKAPI_ATTR PFN_vkVoidFunction VKAPI_CALL l_GetInstanceProcAddr(VkInstance in, const char *name)
{
    IS(GetInstanceProcAddr); IS(CreateInstance); IS(DestroyInstance); IS(CreateDevice);
    IS(GetDeviceProcAddr); IS(DestroyDevice);
    struct inst *i = in ? inst_of(in) : NULL;
    PFN_vkVoidFunction next = i ? i->gipa(in, name) : NULL, mine = i && i->on ? device_func(name) : NULL;
    return next && mine ? mine : next;
}

__attribute__((visibility("default"))) VKAPI_ATTR VkResult VKAPI_CALL vkNegotiateLoaderLayerInterfaceVersion(VkNegotiateLayerInterface *v)
{
    if (v->loaderLayerInterfaceVersion < 2) return VK_ERROR_INITIALIZATION_FAILED;
    v->loaderLayerInterfaceVersion = 2;
    v->pfnGetInstanceProcAddr = l_GetInstanceProcAddr;
    v->pfnGetDeviceProcAddr = l_GetDeviceProcAddr;
    v->pfnGetPhysicalDeviceProcAddr = NULL;
    return VK_SUCCESS;
}
