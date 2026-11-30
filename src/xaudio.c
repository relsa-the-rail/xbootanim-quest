/* SPDX-License-Identifier: MIT */
/* xaudio.c - the Xbox intro's sound on its own thread. See xaudio.h. */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <stdarg.h>
#include <time.h>
#include <dlfcn.h>
#include <pthread.h>
#include "xboot.h"
#include "xaudio.h"

void (*xaudio_log_cb)(const char *) = 0;
static void LOG(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void LOG(const char *fmt, ...)
{
    char b[256]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (xaudio_log_cb) xaudio_log_cb(b);
}

static struct {
    xb_state *S; void *mem, *pack;
    volatile int vol;                          /* 0..256 */
    int offset_ms;
    uint64_t (*clock)(void);
    volatile int running, opened, go;
    uint64_t frames_done;
} A;

static void sleep_ms(int ms)
{
    struct timespec ts = { ms / 1000, (long)(ms % 1000) * 1000000L };
    nanosleep(&ts, 0);
}

/* Renders `frames` stereo frames into buf (volume applied). Silence if the core refuses. */
static void render(int16_t *buf, uint32_t frames)
{
    if (xb_audio(A.S, buf, frames) != XB_OK) { memset(buf, 0, (size_t)frames * 4); return; }
    int v = A.vol;
    if (v != 256) for (uint32_t i = 0; i < frames * 2; i++) buf[i] = (int16_t)(((int)buf[i] * v) >> 8);
}

/* plays the core up to the animation time without output: for a device that opens late */
static void catch_up(void)
{
    static int16_t scratch[4800 * 2];
    for (;;) {
        int64_t t = (int64_t)A.clock() + A.offset_ms; if (t < 0) t = 0;
        int64_t target = t * (XB_AUDIO_RATE / 1000u), left = target - (int64_t)A.frames_done;
        if (left < 480) break;                              /* within 10 ms */
        uint32_t n = left > 4800 ? 4800 : (uint32_t)left;
        if (xb_audio(A.S, scratch, n) != XB_OK) break;
        A.frames_done += n;
    }
}

static int core_init(const void *pack, size_t n)
{
    A.pack = aligned_alloc(XB_ALIGN, (n + 15) & ~(size_t)15);
    A.S = aligned_alloc(XB_ALIGN, (xb_state_size() + 15) & ~(size_t)15);
    A.mem = aligned_alloc(XB_ALIGN, (xb_audio_size() + 15) & ~(size_t)15);
    if (!A.pack || !A.S || !A.mem) return -1;
    memcpy(A.pack, pack, n);
    xb_config cfg; memset(&cfg, 0, sizeof cfg);            /* the full version: the short one has no sound */
    if (xb_init(A.S, A.pack, n, &cfg) != XB_OK) return -2;
    if (xb_audio_init(A.S, A.mem, xb_audio_size()) != XB_OK) return -3;
    return 0;
}

#ifdef __ANDROID__
/* ---- AAudio, resolved with dlopen so nothing breaks if it is missing --------------------------------------- */
typedef struct AAudioStreamStruct AAudioStream;
typedef struct AAudioStreamBuilderStruct AAudioStreamBuilder;
typedef int32_t (*DataCb)(AAudioStream *, void *, void *, int32_t);
static int32_t (*p_create)(AAudioStreamBuilder **);
static void (*p_dir)(AAudioStreamBuilder *, int32_t), (*p_share)(AAudioStreamBuilder *, int32_t), (*p_rate)(AAudioStreamBuilder *, int32_t),
            (*p_chan)(AAudioStreamBuilder *, int32_t), (*p_fmt)(AAudioStreamBuilder *, int32_t), (*p_perf)(AAudioStreamBuilder *, int32_t),
            (*p_usage)(AAudioStreamBuilder *, int32_t), (*p_content)(AAudioStreamBuilder *, int32_t), (*p_cb)(AAudioStreamBuilder *, DataCb, void *);
static int32_t (*p_open)(AAudioStreamBuilder *, AAudioStream **), (*p_delete)(AAudioStreamBuilder *), (*p_start)(AAudioStream *);
static int32_t (*p_burst)(AAudioStream *), (*p_setbuf)(AAudioStream *, int32_t);
static const char *(*p_text)(int32_t);
static AAudioStream *g_stream;

static int32_t data_cb(AAudioStream *s, void *user, void *audio, int32_t frames)
{
    (void)s; (void)user;
    render((int16_t *)audio, (uint32_t)frames);
    A.frames_done += (uint64_t)frames;
    A.running = 1;
    return 0;   /* AAUDIO_CALLBACK_RESULT_CONTINUE */
}

static int load_aaudio(void)
{
    void *h = dlopen("libaaudio.so", 2 /* RTLD_NOW */);
    if (!h) return -1;
    #define SYM(v, n) do { *(void **)&(v) = dlsym(h, n); } while (0)
    SYM(p_create, "AAudio_createStreamBuilder"); SYM(p_dir, "AAudioStreamBuilder_setDirection");
    SYM(p_share, "AAudioStreamBuilder_setSharingMode"); SYM(p_rate, "AAudioStreamBuilder_setSampleRate");
    SYM(p_chan, "AAudioStreamBuilder_setChannelCount"); SYM(p_fmt, "AAudioStreamBuilder_setFormat");
    SYM(p_perf, "AAudioStreamBuilder_setPerformanceMode"); SYM(p_usage, "AAudioStreamBuilder_setUsage");
    SYM(p_content, "AAudioStreamBuilder_setContentType"); SYM(p_cb, "AAudioStreamBuilder_setDataCallback");
    SYM(p_open, "AAudioStreamBuilder_openStream"); SYM(p_delete, "AAudioStreamBuilder_delete");
    SYM(p_start, "AAudioStream_requestStart"); SYM(p_burst, "AAudioStream_getFramesPerBurst");
    SYM(p_setbuf, "AAudioStream_setBufferSizeInFrames"); SYM(p_text, "AAudio_convertResultToText");
    return (p_create && p_dir && p_share && p_rate && p_chan && p_fmt && p_cb && p_open && p_delete && p_start) ? 0 : -2;
}

static int open_stream(int32_t *err)
{
    AAudioStreamBuilder *b = 0;
    int32_t r = p_create(&b);
    if (r < 0) { *err = r; return -1; }
    p_dir(b, 0);                      /* OUTPUT */
    p_share(b, 1);                    /* SHARED */
    p_rate(b, (int32_t)XB_AUDIO_RATE);
    p_chan(b, 2);
    p_fmt(b, 1);                      /* PCM_I16 */
    if (p_perf) p_perf(b, 12);        /* LOW_LATENCY */
    if (p_usage) p_usage(b, 14);      /* GAME */
    if (p_content) p_content(b, 2);   /* MUSIC */
    p_cb(b, data_cb, 0);
    r = p_open(b, &g_stream);
    p_delete(b);
    if (r < 0) { *err = r; return -2; }
    if (p_burst && p_setbuf) p_setbuf(g_stream, 2 * p_burst(g_stream));
    return 0;
}

static void *thread_main(void *unused)
{
    (void)unused;
    if (load_aaudio()) { LOG("audio: libaaudio.so not usable"); return 0; }
    int32_t err = 0, last = 1; int tries = 0;
    /* audio service may not be up yet this early in the boot: retry for a while */
    while (open_stream(&err)) {
        if (err != last) { LOG("audio: open failed: %s (%d), retrying", p_text ? p_text(err) : "?", (int)err); last = err; }
        if (++tries > 100) { LOG("audio: giving up (check SELinux: logcat -b all | grep avc)"); return 0; }
        sleep_ms(100);
    }
    A.opened = 1;
    for (int i = 0; !A.go && i < 24000; i++) sleep_ms(5);   /* the gate (at most 2 minutes) */
    catch_up();
    int32_t r = p_start(g_stream);
    if (r < 0) { LOG("audio: requestStart failed: %s (%d)", p_text ? p_text(r) : "?", (int)r); return 0; }
    LOG("audio: playing (opened after %d tries, caught up to %.2f s)", tries, (double)A.frames_done / XB_AUDIO_RATE);
    return 0;
}

#else
/* ---- desktop --------------------------------------------------------------------------------------------------
 * XBOOT_AUDIO_WAV=file.wav records the sound (tests); otherwise PulseAudio's simple API is used (loaded at run time;
 * PipeWire serves it through its pulse server, so this plays on a stock Linux desktop). */
static void wav_header(FILE *f, uint32_t data_bytes)
{
    uint32_t v; uint16_t w;
    fseek(f, 0, SEEK_SET); fwrite("RIFF", 1, 4, f); v = 36 + data_bytes; fwrite(&v, 4, 1, f); fwrite("WAVEfmt ", 1, 8, f);
    v = 16; fwrite(&v, 4, 1, f); w = 1; fwrite(&w, 2, 1, f); w = 2; fwrite(&w, 2, 1, f);
    v = XB_AUDIO_RATE; fwrite(&v, 4, 1, f); v = XB_AUDIO_RATE * 4; fwrite(&v, 4, 1, f); w = 4; fwrite(&w, 2, 1, f); w = 16; fwrite(&w, 2, 1, f);
    fwrite("data", 1, 4, f); fwrite(&data_bytes, 4, 1, f);
}

typedef struct pa_simple pa_simple;
typedef struct { int format; uint32_t rate; uint8_t channels; } pa_sample_spec;
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } pa_buffer_attr;
static pa_simple *(*pa_new)(const char *, const char *, int, const char *, const char *, const pa_sample_spec *, const void *, const pa_buffer_attr *, int *);
static int (*pa_write)(pa_simple *, const void *, size_t, int *);
static void (*pa_close)(pa_simple *);
#define PULSE_BUFFER_MS 50          /* the device buffer: the sound is started this much early to hit the picture */

static void *thread_main(void *unused)
{
    (void)unused;
    const char *path = getenv("XBOOT_AUDIO_WAV");
    const char *late = getenv("XBOOT_AUDIO_DELAY_MS");     /* test: the audio service comes up late, like at boot */
    FILE *f = 0; pa_simple *pa = 0;
    if (path) {
        f = fopen(path, "wb");
        if (!f) { LOG("audio: cannot write %s", path); return 0; }
        wav_header(f, 0);
    } else {
        void *h = dlopen("libpulse-simple.so.0", 2 /* RTLD_NOW */);
        if (h) { *(void **)&pa_new = dlsym(h, "pa_simple_new"); *(void **)&pa_write = dlsym(h, "pa_simple_write"); *(void **)&pa_close = dlsym(h, "pa_simple_free"); }
        if (!h || !pa_new || !pa_write) { LOG("audio: no sound output (install libpulse / pipewire-pulse), or set XBOOT_AUDIO_WAV=file.wav"); return 0; }
        pa_sample_spec ss = { 3 /* S16LE */, XB_AUDIO_RATE, 2 };
        pa_buffer_attr ba = { (uint32_t)-1, XB_AUDIO_RATE * 4 / 1000 * PULSE_BUFFER_MS, (uint32_t)-1, (uint32_t)-1, (uint32_t)-1 };
        for (int tries = 0; !pa; tries++) {                 /* the sound server may not be up yet */
            if (late && tries == 0) sleep_ms(atoi(late));
            int err = 0; pa = pa_new(0, "xbox-boot-quest", 1 /* PLAYBACK */, 0, "intro", &ss, 0, &ba, &err);
            if (pa) break;
            if (tries == 0) LOG("audio: cannot open the sound server (error %d), retrying", err);
            if (tries > 100) { LOG("audio: giving up"); return 0; }
            sleep_ms(100);
        }
        A.offset_ms += PULSE_BUFFER_MS;
    }
    if (f && late) sleep_ms(atoi(late));
    A.opened = 1;
    for (int i = 0; !A.go && i < 24000; i++) sleep_ms(5);   /* the gate */
    catch_up();
    if (late) LOG("audio: opened late, caught up to %.3f s", (double)A.frames_done / XB_AUDIO_RATE);
    static int16_t buf[480 * 2];
    uint64_t bytes = 0, last_hdr = 0;
    for (;;) {
        if (f) {                                            /* file: paced by the clock */
            int64_t t = (int64_t)A.clock() + A.offset_ms; if (t < 0) t = 0;
            if (t * (XB_AUDIO_RATE / 1000u) - (int64_t)A.frames_done < 480) { sleep_ms(2); continue; }
        }
        render(buf, 480);
        A.frames_done += 480; A.running = 1;
        if (f) {
            fwrite(buf, 4, 480, f); bytes += 480 * 4;
            if (bytes - last_hdr >= XB_AUDIO_RATE * 4) { long p = ftell(f); wav_header(f, (uint32_t)bytes); fseek(f, p, SEEK_SET); fflush(f); last_hdr = bytes; }
        } else {                                            /* sound server: the blocking write paces the loop */
            int err = 0;
            if (pa_write(pa, buf, sizeof buf, &err) < 0) { LOG("audio: write failed (%d)", err); if (pa_close) pa_close(pa); return 0; }
        }
    }
}
#endif

int xaudio_start(const void *pack, size_t pack_size, int volume_pct, int offset_ms, uint64_t (*video_ms)(void), int auto_go)
{
    if (!pack || !video_ms) return -1;
    memset(&A, 0, sizeof A);
    if (volume_pct < 0) volume_pct = 0;
    if (volume_pct > 100) volume_pct = 100;
    A.vol = volume_pct * 256 / 100; A.offset_ms = offset_ms; A.clock = video_ms; A.go = auto_go ? 1 : 0;
    int rc = core_init(pack, pack_size);
    if (rc) { LOG("audio: core init failed (%d)", rc); return rc; }
    pthread_t th;
    if (pthread_create(&th, 0, thread_main, 0)) { LOG("audio: cannot start the thread"); return -4; }
    pthread_detach(th);
    return 0;
}

int xaudio_running(void) { return A.running; }
int xaudio_opened(void) { return A.opened; }
void xaudio_go(void) { A.go = 1; }
