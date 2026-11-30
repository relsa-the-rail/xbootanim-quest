/* SPDX-License-Identifier: MIT */
/* shim_main.c - LD_PRELOAD library for vr_bootanimation (HorizonOS / Quest).
 *
 * Hooks eglSwapBuffers.  Right before the real swap it makes its own GLES3
 * context current on the same window surface, advances the Xbox core, renders
 * the intro and draws the 4:3 picture into the left and right eye halves.
 * The original binary keeps the Strata layer, the timing and the exit logic.
 * Any failure => the hook falls through and the stock animation stays.
 *
 * Tuning (setprop, read once at start):
 *   debug.xboot.off     1   do nothing (stock animation)
 *   debug.xboot.depth   13  virtual screen distance in scene units (parallax)
 *   debug.xboot.fill    0.92 picture width as a fraction of one eye's width
 *   debug.xboot.rot     (deg) override of ro.minui.rotation_degrees
 *   debug.xboot.stereo  1.5  strength of the 3D effect (0 = flat, 1 = about natural, 2+ = exaggerated)
 *   debug.xboot.keep    0    1 = let the stock animation draw too (debugging)
 *   debug.xboot.audio   1    0 = no sound
 *   debug.xboot.volume  100  sound level in percent (the recording itself is already moderate)
 *   debug.xboot.audio_sync 1    when the audio service is not up yet (early boot): 1 = wait: the stock animation keeps playing
 *                            until it is, then the intro starts from the beginning with its sound; 2 = restart: the intro
 *                            starts at once and restarts in sync when the sound is ready; 0 = late: the sound joins mid-way
 *   debug.xboot.audio_wait_ms 10000  longest wait in mode 1 before the intro starts without sound
 *   debug.xboot.preview 0       for looking at it on an ordinary screen: 0 = the headset layout (one picture per eye half),
 *                            1 = one centred picture, 2 = red/cyan anaglyph (brightness: shows depth even in this
 *                            nearly green scene), 3 = red/cyan anaglyph in colour
 *   debug.xboot.wait_screen 0   what to show while waiting for the audio: 0 = black, 1 = the stock animation
 *   debug.xboot.finish_ms 9800  keep the stock loop (and so the process) alive until the intro, sound included, has played
 *                            this long, even if the system says the boot is over; 0 = let the stock loop exit when it wants
 *   debug.xboot.audio_offset 0  ms; positive = sound earlier relative to the picture (to trim device latency)
 *   debug.xboot.skip    0    diagnostics: 1 = don't render the Xbox scene (black picture), 2 = also skip our eye drawing;
 *                            the loop then shows what the surface/compositor alone allows
 *   debug.xboot.freeze  0    seconds; > 0 plays up to that time, then shows that one frame forever
 *   debug.xboot.perf    0    1 = log CPU+GPU time per frame
 *   debug.xboot.sync    1    GPU->swap ordering: 1 = glFinish (safe), 2 = EGL fence (no CPU stall, faster), 0 = none (flickers)
 *   debug.xboot.res     1200 internal picture height in pixels (4:3, square pixels); 0 = the console's 1280x480
 *   debug.xboot.fps     0    frame cap; 0 = uncapped (the compositor's swap pacing decides, e.g. the display refresh)
 */
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <dlfcn.h>
#include <unistd.h>
#include <pthread.h>
#include <EGL/eglext.h>
#include "xbr.h"
#include "xaudio.h"

#ifdef __ANDROID__
extern int __android_log_print(int prio, const char *tag, const char *fmt, ...);
extern int __system_property_get(const char *name, char *value);
#define LOGI(...) __android_log_print(4, "xboot", __VA_ARGS__)
#else
/* desktop preview: logs to stderr, "properties" come from the environment:
 * debug.xboot.depth -> XBOOT_DEPTH, .fill -> XBOOT_FILL, .rot -> XBOOT_ROT, .off -> XBOOT_OFF */
#define LOGI(...) do { fprintf(stderr, "[xboot] " __VA_ARGS__); fputc('\n', stderr); } while (0)
static int __system_property_get(const char *name, char *value)
{
    char key[64] = "XBOOT_"; size_t n = 6;
    const char *p = name + (strncmp(name, "debug.xboot.", 12) == 0 ? 12 : strlen(name));
    for (; *p && n < 60; p++) key[n++] = (*p >= 'a' && *p <= 'z') ? (char)(*p - 32) : *p;
    key[n] = 0;
    const char *v = getenv(key);
    if (!v) return 0;
    strncpy(value, v, 90); value[90] = 0;
    return (int)strlen(value);
}
#endif

#define PACK_PATH "/system_ext/etc/bootanim/xboot.pak"

/* On a desktop there is no boot to wait for and the window must stay closable: no waiting, no hold. */
#ifdef __ANDROID__
#define DEF_ASYNC 1.0f
#define DEF_FINISH 9800.0f
#else
#define DEF_ASYNC 0.0f
#define DEF_FINISH 0.0f
#endif

static EGLBoolean (*real_swap)(EGLDisplay, EGLSurface);
static EGLContext our_ctx;
static int mode;                    /* 0 not started, 1 running, 2 disabled */
static uint64_t t_start_ms, frame_no;
static float k_depth = 13.0f, k_fill = 0.92f, k_rot_deg;
static int have_rot_override;
static float k_stereo = 1.5f, k_res = 1200.0f, k_fps = 0.0f;
static pthread_t render_thread; static volatile int have_render_thread;
static PFNEGLCREATESYNCKHRPROC p_create_sync; static PFNEGLWAITSYNCKHRPROC p_wait_sync; static PFNEGLDESTROYSYNCKHRPROC p_destroy_sync;
static uint64_t fps_frames, fps_t0_ms;
static EGLSyncKHR pending_fence = EGL_NO_SYNC_KHR;
static int k_keep, k_perf, k_sync = 1, k_skip, k_audio = 1, k_volume = 100, k_aoffset, k_async = 1, k_await = 10000, k_waitscreen, k_finish = 9800, k_preview;
static int in_hold;
static volatile int g_waiting;                 /* mode 1: waiting for the audio device, the stock animation is shown */
static int audio_up, restart_pending; static uint64_t wait_deadline_ms, wait_since_ms;
static float k_freeze;
static double perf_sum_ms, perf_max_ms; static unsigned perf_n;
static double pf_cpu, pf_gpu, pf_eyes, pf_swap, pf_gap; static uint64_t pf_last_swap_end_us;
static volatile int g_ours, g_suppress;       /* g_ours: our own GL calls; g_suppress: drop the stock draws */
static unsigned long g_suppressed, g_swaps_seen;
static EGLSurface seen_surf[4]; static EGLContext seen_ctx[4]; static int n_seen_surf, n_seen_ctx;
static uint64_t last_log_ms;

static void log_cb(const char *s) { LOGI("%s", s); }
static uint64_t now_ms(void);
static uint64_t video_clock_ms(void) { return now_ms() - t_start_ms; }

static uint64_t now_us(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000u + (uint64_t)ts.tv_nsec / 1000u;
}

static uint64_t now_ms(void)
{
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

static float prop_f(const char *name, float def, int *found)
{
    char v[96] = { 0 };
    if (__system_property_get(name, v) > 0 && v[0]) { if (found) *found = 1; return (float)atof(v); }
    if (found) *found = 0;
    return def;
}

static int read_pack(void **data, size_t *size)
{
    const char *path = getenv("XBOOT_PACK"); if (!path) path = PACK_PATH;
    FILE *f = fopen(path, "rb");
    if (!f) { LOGI("cannot open %s", path); return -1; }
    fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
    if (n <= 0) { fclose(f); return -1; }
    *data = malloc((size_t)n);
    size_t got = fread(*data, 1, (size_t)n, f);
    fclose(f);
    if (got != (size_t)n) return -1;
    *size = (size_t)n;
    return 0;
}

static int start(EGLDisplay d, EGLSurface s)
{
    char v[96] = { 0 };
    if (__system_property_get("debug.xboot.off", v) > 0 && v[0] == '1') { LOGI("disabled by debug.xboot.off"); return -1; }
    k_depth = prop_f("debug.xboot.depth", 13.0f, 0);
    k_fill = prop_f("debug.xboot.fill", 0.92f, 0);
    k_rot_deg = prop_f("debug.xboot.rot", 0.0f, &have_rot_override);
    if (!have_rot_override) k_rot_deg = prop_f("ro.minui.rotation_degrees", 0.0f, 0);
    k_stereo = prop_f("debug.xboot.stereo", 1.5f, 0);
    k_keep = (int)prop_f("debug.xboot.keep", 0.0f, 0);
    k_freeze = prop_f("debug.xboot.freeze", 0.0f, 0);
    k_perf = (int)prop_f("debug.xboot.perf", 0.0f, 0);
    k_skip = (int)prop_f("debug.xboot.skip", 0.0f, 0);
    k_audio = (int)prop_f("debug.xboot.audio", 1.0f, 0);
    k_volume = (int)prop_f("debug.xboot.volume", 100.0f, 0);
    k_aoffset = (int)prop_f("debug.xboot.audio_offset", 0.0f, 0);
    k_async = (int)prop_f("debug.xboot.audio_sync", DEF_ASYNC, 0);
    k_await = (int)prop_f("debug.xboot.audio_wait_ms", 10000.0f, 0);
    k_waitscreen = (int)prop_f("debug.xboot.wait_screen", 0.0f, 0);
    k_finish = (int)prop_f("debug.xboot.finish_ms", DEF_FINISH, 0);
    k_preview = (int)prop_f("debug.xboot.preview", 0.0f, 0);
    k_sync = (int)prop_f("debug.xboot.sync", 1.0f, 0);
    k_res = prop_f("debug.xboot.res", 1200.0f, 0);
    k_fps = prop_f("debug.xboot.fps", 0.0f, 0);
    xbr_set_resolution((int)k_res);
    if (k_sync == 2) {
        p_create_sync = (PFNEGLCREATESYNCKHRPROC)eglGetProcAddress("eglCreateSyncKHR");
        p_wait_sync = (PFNEGLWAITSYNCKHRPROC)eglGetProcAddress("eglWaitSyncKHR");
        p_destroy_sync = (PFNEGLDESTROYSYNCKHRPROC)eglGetProcAddress("eglDestroySyncKHR");
        if (!p_create_sync || !p_wait_sync || !p_destroy_sync) { LOGI("EGL fence sync not available, using glFinish"); k_sync = 1; }
    }
    xbr_set_stereo(0.04f * k_stereo, 1.0f);

    EGLint cid = 0, w = 0, h = 0;
    eglQuerySurface(d, s, EGL_CONFIG_ID, &cid);
    eglQuerySurface(d, s, EGL_WIDTH, &w); eglQuerySurface(d, s, EGL_HEIGHT, &h);
    EGLint want[] = { EGL_CONFIG_ID, cid, EGL_NONE };
    EGLConfig cfg; EGLint n = 0;
    if (!eglChooseConfig(d, want, &cfg, 1, &n) || n < 1) { LOGI("no config for id %d", cid); return -2; }
    EGLint ca[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    our_ctx = eglCreateContext(d, cfg, EGL_NO_CONTEXT, ca);
    if (our_ctx == EGL_NO_CONTEXT) { LOGI("eglCreateContext failed 0x%x", eglGetError()); return -3; }
    if (!eglMakeCurrent(d, s, s, our_ctx)) { LOGI("eglMakeCurrent(our) failed 0x%x", eglGetError()); return -4; }
    LOGI("surface %dx%d config %d rot %.0f depth %.1f fill %.2f stereo %.2f keep %d sync %d res %.0f fps cap %.0f gl=%s", w, h, cid, k_rot_deg, k_depth, k_fill, k_stereo, k_keep, k_sync, k_res, k_fps,
         (const char *)glGetString(GL_RENDERER));

    void *pack = 0; size_t psz = 0;
    if (read_pack(&pack, &psz)) return -5;
    xbr_log_cb = log_cb;
    uint64_t t0 = now_ms();
    int rc = xbr_init(pack, psz, 0);
    if (rc) { free(pack); LOGI("xbr_init failed %d", rc); return -6; }
    { int sw, sh; xbr_screen_size(&sw, &sh); LOGI("renderer ready in %llu ms, picture %dx%d", (unsigned long long)(now_ms() - t0), sw, sh); }
    t_start_ms = now_ms();                         /* zero of the animation clock; the sound follows it */
    if (k_audio) {
        xaudio_log_cb = log_cb;
        /* late: the sound joins wherever the picture is.  wait / restart: the device is opened and held until we say go. */
        audio_up = xaudio_start(pack, psz, k_volume, k_aoffset, video_clock_ms, k_async == 0) == 0;
        if (!audio_up) LOGI("audio disabled (could not start)");
    }
    if (audio_up && k_async == 1) {                 /* the intro waits; the stock animation keeps playing meanwhile */
        g_waiting = 1; wait_since_ms = now_ms(); wait_deadline_ms = wait_since_ms + (uint64_t)(k_await > 0 ? k_await : 0);
        LOGI("waiting for the audio service (up to %d ms); %s meanwhile", k_await, k_waitscreen == 1 ? "the stock animation plays" : "the screen stays black");
    } else if (audio_up && k_async == 2) {
        restart_pending = 1;
    }
    free(pack);
    return 0;
}

/* the moment the picture's clock starts (immediately, or when the audio device is ready) */
static void begin_animation(void)
{
    t_start_ms = now_ms(); g_suppress = !k_keep; g_waiting = 0; fps_t0_ms = now_ms();
    if (audio_up) xaudio_go();
}

static void draw_eyes(int w, int h)
{
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glDisable(GL_SCISSOR_TEST); glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND);
    glColorMask(1, 1, 1, 1); glDepthMask(GL_TRUE);
    glViewport(0, 0, w, h);
    {   /* depth/stencil of the window are never used: don't load them, don't store them */
        static const GLenum ds[2] = { GL_DEPTH, GL_STENCIL };
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, ds);
    }
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);

    if (k_preview) {                                           /* desktop preview: the whole window is one view */
        float wa = (float)w / (float)h, hw, hh;
        if (wa >= 4.0f / 3.0f) { hh = k_fill; hw = k_fill * (4.0f / 3.0f) / wa; } else { hw = k_fill; hh = k_fill * wa * 0.75f; }
        if (k_preview == 1) xbr_present(0, 0.0f, 0.0f, hw, hh, 0.0f, wa, 0.05f);
        else {
            float conv = xbr_eye_shift() * hw;                 /* zero parallax on the blob */
            xbr_present_gray(k_preview == 2);
            xbr_present_mask(1, 0, 0); xbr_present(0, -conv, 0.0f, hw, hh, 0.0f, wa, 0.05f);
            xbr_present_mask(0, 1, 1); xbr_present(1, conv, 0.0f, hw, hh, 0.0f, wa, 0.05f);
            xbr_present_mask(1, 1, 1); xbr_present_gray(0);
        }
        static const GLenum ds0[2] = { GL_DEPTH, GL_STENCIL };
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, ds0);
        return;
    }
    int ew = w / 2;
    float asp = (float)ew / (float)h;
    float shift = 0.25f / (0.414214f * k_depth * asp);       /* eye offset 0.25 at the screen's distance */
    float hw = k_fill, hh = (0.75f * k_fill * (float)ew) / (float)h;
    float conv = xbr_eye_shift() * hw;                         /* the blob converges at the screen's distance */
    for (int eye = 0; eye < 2; eye++) {
        float sgn = eye ? -1.0f : 1.0f;                       /* left eye sees the screen shifted right */
        float ang = (eye ? 1.0f : -1.0f) * k_rot_deg * 0.01745329252f;
        float cx = sgn * (shift - conv);
        /* the projection's rotation about Z turns the whole eye image, its centre offset too */
        float s = __builtin_sinf(ang), c = __builtin_cosf(ang);
        float px = cx * asp, py = 0.0f;
        float rx = (px * c - py * s) / asp, ry = px * s + py * c;
        glViewport(eye ? w - ew : 0, 0, ew, h);
        xbr_present(eye, rx, ry, hw, hh, ang, asp, 0.05f);
    }
    {
        static const GLenum ds[2] = { GL_DEPTH, GL_STENCIL };
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 2, ds);
    }
}

/* Draws our frame on the surface that is about to be swapped. Returns after restoring the app's context. */
static void overlay(EGLDisplay d, EGLSurface s)
{
    EGLContext app_ctx = eglGetCurrentContext();
    EGLSurface app_draw = eglGetCurrentSurface(EGL_DRAW), app_read = eglGetCurrentSurface(EGL_READ);
    EGLDisplay app_dpy = eglGetCurrentDisplay();
    if (app_ctx == EGL_NO_CONTEXT || app_ctx == our_ctx) return;

    /* diagnostics for flicker: how many surfaces/contexts and swaps does the app really use? */
    g_swaps_seen++;
    int known = 0; for (int i = 0; i < n_seen_surf; i++) known |= seen_surf[i] == s;
    if (!known && n_seen_surf < 4) seen_surf[n_seen_surf++] = s;
    known = 0; for (int i = 0; i < n_seen_ctx; i++) known |= seen_ctx[i] == app_ctx;
    if (!known && n_seen_ctx < 4) seen_ctx[n_seen_ctx++] = app_ctx;

    if (mode == 1 && g_waiting) {                    /* waiting for the audio device */
        if (xaudio_opened() || now_ms() >= wait_deadline_ms) {
            if (xaudio_opened()) LOGI("audio ready after %llu ms: starting the intro", (unsigned long long)(now_ms() - wait_since_ms));
            else LOGI("audio not ready after %llu ms: starting the intro without waiting", (unsigned long long)(now_ms() - wait_since_ms));
            begin_animation();
        } else if (k_waitscreen == 1) return;      /* the stock animation stays visible meanwhile */
    }
    if (mode == 1 && restart_pending && xaudio_opened()) {      /* the sound is ready: start the intro over, in sync */
        restart_pending = 0; xbr_restart(); begin_animation();
        LOGI("audio ready at %.2f s: restarting the intro in sync with the sound", xbr_time());
    }
    if (mode == 0) {
        int rc = start(d, s);
        if (rc) { mode = 2; eglMakeCurrent(app_dpy, app_draw, app_read, app_ctx); LOGI("falling back to the stock animation (%d)", rc); return; }
        mode = 1; render_thread = pthread_self(); have_render_thread = 1; fps_t0_ms = now_ms();
        if (g_waiting && k_waitscreen == 1) { eglMakeCurrent(app_dpy, app_draw, app_read, app_ctx); return; }   /* stock stays visible */
        g_suppress = !k_keep;
    } else if (!eglMakeCurrent(d, s, s, our_ctx)) {
        mode = 2; g_suppress = 0; eglMakeCurrent(app_dpy, app_draw, app_read, app_ctx); return;
    }
    EGLint w = 0, h = 0;
    eglQuerySurface(d, s, EGL_WIDTH, &w); eglQuerySurface(d, s, EGL_HEIGHT, &h);
    if (w > 0 && h > 0) {
        g_ours = 1;
        uint64_t el = now_ms() - t_start_ms;
        if (k_freeze > 0.0f && el > (uint64_t)(k_freeze * 1000.0f)) el = (uint64_t)(k_freeze * 1000.0f);
        uint64_t u0 = now_us(), u1 = u0, u2 = u0, u3 = u0;
        if (k_perf && pf_last_swap_end_us) pf_gap += (double)(u0 - pf_last_swap_end_us) / 1000.0;
        if (g_waiting || k_skip >= 2) {                         /* black: waiting for the audio, or the empty-loop diagnostic */
            glBindFramebuffer(GL_FRAMEBUFFER, 0); glViewport(0, 0, w, h); glDisable(GL_SCISSOR_TEST); glColorMask(1, 1, 1, 1);
            glClearColor(0, 0, 0, 1); glClear(GL_COLOR_BUFFER_BIT);
            u1 = u2 = now_us();
        } else {
            if (k_skip == 0) xbr_render((uint32_t)el);
            u1 = now_us();
            if (k_perf) { glFinish(); u2 = now_us(); }          /* GPU time of the passes, separated */
            draw_eyes(w, h);
        }
        /* Our frame is drawn in another context than the one that queues the buffer: without waiting for
         * the GPU here the swap can overtake our work and the compositor shows a half-drawn buffer. */
        EGLSyncKHR fence = EGL_NO_SYNC_KHR;
        if (k_sync == 2) { fence = p_create_sync(d, EGL_SYNC_FENCE_KHR, NULL); glFlush(); }
        else if (k_sync || k_perf) glFinish();
        u3 = now_us();
        if (k_perf) {
            double ms = (double)(u3 - u0) / 1000.0;
            perf_sum_ms += ms; if (ms > perf_max_ms) perf_max_ms = ms; perf_n++;
            pf_cpu += (double)(u1 - u0) / 1000.0; pf_gpu += (double)(u2 - u1) / 1000.0; pf_eyes += (double)(u3 - u2) / 1000.0;
        }
        g_ours = 0;
        pending_fence = fence;
    }
    uint64_t now = now_ms();
    if (!g_waiting && (frame_no++ == 0 || now - last_log_ms >= 2000)) {
        double fps = fps_t0_ms && now > fps_t0_ms ? (double)(frame_no - fps_frames) * 1000.0 / (double)(now - fps_t0_ms) : 0.0;
        fps_frames = frame_no; fps_t0_ms = now;
        LOGI("frame %llu t=%.2f %.1f fps%s%s | swaps seen %lu, surfaces %d, contexts %d, stock draws dropped %lu",
             (unsigned long long)frame_no, xbr_time(), fps, xbr_done() ? " (done, holding)" : "",
             xbr_stereo_active() ? " [stereo]" : " [flat]", g_swaps_seen, n_seen_surf, n_seen_ctx, g_suppressed);
        if (k_perf && perf_n) { LOGI("perf: total avg %.1f ms (max %.1f) = cpu-submit %.1f + gpu-passes %.1f + eyes+wait %.1f | real swap %.1f | outside our code (stock loop+sleep) %.1f | %u frames",
                 perf_sum_ms / perf_n, perf_max_ms, pf_cpu / perf_n, pf_gpu / perf_n, pf_eyes / perf_n, pf_swap / perf_n, pf_gap / perf_n, perf_n);
            perf_sum_ms = perf_max_ms = pf_cpu = pf_gpu = pf_eyes = pf_swap = pf_gap = 0; perf_n = 0; }
        last_log_ms = now;
    }
    eglMakeCurrent(app_dpy, app_draw, app_read, app_ctx);
    if (pending_fence != EGL_NO_SYNC_KHR) {      /* server-side: the swap that follows waits for our GPU work, the CPU does not */
        p_wait_sync(d, pending_fence, 0);
        p_destroy_sync(d, pending_fence);
        pending_fence = EGL_NO_SYNC_KHR;
    }
}

/* The stock render loop only runs while we return control to it, and it leaves as soon as the system says the boot is
 * over. The audio service (and so the sound) usually arrives late in the boot, which would cut the intro short; so
 * once the intro has started, keep the loop's thread here, drawing and swapping ourselves, until it has played. */
static void hold_until_done(EGLDisplay d, EGLSurface s)
{
    if (in_hold || mode != 1 || g_waiting || k_finish <= 0) return;
    if ((int64_t)(now_ms() - t_start_ms) >= k_finish) return;
    if (!real_swap) real_swap = (EGLBoolean (*)(EGLDisplay, EGLSurface))dlsym(RTLD_NEXT, "eglSwapBuffers");
    if (!real_swap) return;
    in_hold = 1;
    LOGI("holding the boot animation until the intro has played (%d ms)", k_finish);
    while (mode == 1 && !g_waiting && (int64_t)(now_ms() - t_start_ms) < k_finish) {
        uint64_t f0 = now_us();
        overlay(d, s);
        if (!real_swap(d, s)) { LOGI("swap failed while holding (surface gone?): letting go"); break; }
        if (k_fps > 0.0f) {                                  /* the cap, as in the stock loop */
            long per = (long)(1000000.0f / k_fps), spent = (long)(now_us() - f0);
            if (spent < per) { struct timespec ts = { 0, (per - spent) * 1000L }; nanosleep(&ts, 0); }
        }
    }
    LOGI("intro has played: handing the loop back");
    in_hold = 0;
}

__attribute__((visibility("default")))
EGLBoolean eglSwapBuffers(EGLDisplay d, EGLSurface s)
{
    if (!real_swap) real_swap = (EGLBoolean (*)(EGLDisplay, EGLSurface))dlsym(RTLD_NEXT, "eglSwapBuffers");
    if (mode != 2) overlay(d, s);
    uint64_t b0 = now_us();
    EGLBoolean r = real_swap(d, s);
    if (k_perf) { uint64_t b1 = now_us(); pf_swap += (double)(b1 - b0) / 1000.0; pf_last_swap_end_us = b1; }
    hold_until_done(d, s);
    return r;
}

/* swap-with-damage variants: the whole window changes, so the damage is dropped */
__attribute__((visibility("default")))
EGLBoolean eglSwapBuffersWithDamageKHR(EGLDisplay d, EGLSurface s, EGLint *rects, EGLint n)
{
    static EGLBoolean (*real)(EGLDisplay, EGLSurface, EGLint *, EGLint);
    if (!real) real = (EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint *, EGLint))dlsym(RTLD_NEXT, "eglSwapBuffersWithDamageKHR");
    if (!real) return real_swap ? real_swap(d, s) : EGL_FALSE;
    if (mode != 2) { overlay(d, s); EGLBoolean r = real(d, s, rects, 0); hold_until_done(d, s); return r; }
    return real(d, s, rects, n);
}
__attribute__((visibility("default")))
EGLBoolean eglSwapBuffersWithDamageEXT(EGLDisplay d, EGLSurface s, EGLint *rects, EGLint n)
{
    static EGLBoolean (*real)(EGLDisplay, EGLSurface, EGLint *, EGLint);
    if (!real) real = (EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint *, EGLint))dlsym(RTLD_NEXT, "eglSwapBuffersWithDamageEXT");
    if (!real) return real_swap ? real_swap(d, s) : EGL_FALSE;
    if (mode != 2) { overlay(d, s); EGLBoolean r = real(d, s, rects, 0); hold_until_done(d, s); return r; }
    return real(d, s, rects, n);
}

/* The stock animation must never reach the surface: once we run, its draw calls are dropped.
 * Our own calls (g_ours) pass through to the real driver. */
#define VIS __attribute__((visibility("default")))
VIS void glDrawElements(GLenum m, GLsizei n, GLenum t, const void *i)
{
    static void (*real)(GLenum, GLsizei, GLenum, const void *);
    if (!real) real = (void (*)(GLenum, GLsizei, GLenum, const void *))dlsym(RTLD_NEXT, "glDrawElements");
    if (g_suppress && !g_ours) { g_suppressed++; return; }
    real(m, n, t, i);
}
/* the stock loop also clears the window every frame: a second full pass over a 3664x1920 multisampled buffer */
VIS void glClear(GLbitfield mask)
{
    static void (*real)(GLbitfield);
    if (!real) real = (void (*)(GLbitfield))dlsym(RTLD_NEXT, "glClear");
    if (g_suppress && !g_ours) { g_suppressed++; return; }
    real(mask);
}
VIS void glDrawArrays(GLenum m, GLint f, GLsizei n)
{
    static void (*real)(GLenum, GLint, GLsizei);
    if (!real) real = (void (*)(GLenum, GLint, GLsizei))dlsym(RTLD_NEXT, "glDrawArrays");
    if (g_suppress && !g_ours) { g_suppressed++; return; }
    real(m, f, n);
}

/* The stock render loop (BootAnimation::loadingAnimationVR) ends every frame with usleep(33333 - frame_time_us),
 * which is what limits it to 30 fps.  Only that thread's short sleeps are re-targeted to the requested cap
 * (0 = no sleep: the swap's own pacing decides).  Everything else passes through. */
VIS int usleep(unsigned int us)
{
    static int (*real)(unsigned int);
    if (!real) real = (int (*)(unsigned int))dlsym(RTLD_NEXT, "usleep");
    if (mode == 1 && !g_waiting && have_render_thread && pthread_equal(pthread_self(), render_thread) && us > 0 && us <= 40000) {
        long frame_us = 33333 - (long)us;                      /* how long the frame took */
        long period_us = k_fps > 0.0f ? (long)(1000000.0f / k_fps) : 0;
        long sl = period_us - (frame_us < 0 ? 0 : frame_us);
        if (sl <= 0) return 0;
        return real((unsigned int)sl);
    }
    return real(us);
}
