/* SPDX-License-Identifier: MIT */
/* A stand-in for libpulse-simple.so.0 used by the tests: records what libxboot plays and behaves like a device
 * (writes block so that no more than the buffer runs ahead of real time).
 *   FAKE_PULSE_OUT=file       raw s16le stereo goes to file, "format rate channels tlength_bytes" to file.spec
 *   FAKE_PULSE_FAIL_FIRST=n   the first n pa_simple_new() calls fail, like a sound server that is not up yet */
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
typedef struct { int format; uint32_t rate; uint8_t channels; } spec_t;
typedef struct { uint32_t maxlength, tlength, prebuf, minreq, fragsize; } attr_t;
typedef struct { FILE *f; uint64_t bytes, t0_ns; uint32_t tlen; } dev_t_;
static uint64_t now_ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

void *pa_simple_new(const char *server, const char *name, int dir, const char *dev, const char *stream,
                    const spec_t *ss, const void *map, const attr_t *attr, int *error)
{
    static int calls;
    const char *fail = getenv("FAKE_PULSE_FAIL_FIRST");
    if (fail && calls++ < atoi(fail)) { if (error) *error = 6; return 0; }
    const char *out = getenv("FAKE_PULSE_OUT");
    if (!out || !ss) { if (error) *error = 1; return 0; }
    dev_t_ *d = calloc(1, sizeof *d);
    d->f = fopen(out, "wb"); d->t0_ns = now_ns(); d->tlen = attr ? attr->tlength : 0;
    char p[512]; snprintf(p, sizeof p, "%s.spec", out); FILE *s = fopen(p, "w");
    if (s) { fprintf(s, "%d %u %u %u\n", ss->format, ss->rate, ss->channels, d->tlen); fclose(s); }
    (void)server; (void)name; (void)dir; (void)dev; (void)stream; (void)map;
    return d;
}
int pa_simple_write(void *h, const void *data, size_t n, int *error)
{
    dev_t_ *d = h; (void)error;
    fwrite(data, 1, n, d->f); fflush(d->f); d->bytes += n;
    uint64_t played = (now_ns() - d->t0_ns) * 192000ull / 1000000000ull;     /* bytes the "device" has consumed */
    if (d->bytes > played + d->tlen) {                                       /* buffer full: block */
        uint64_t ns = (d->bytes - played - d->tlen) * 1000000000ull / 192000ull;
        struct timespec ts = { (time_t)(ns / 1000000000ull), (long)(ns % 1000000000ull) }; nanosleep(&ts, 0);
    }
    return 0;
}
void pa_simple_free(void *h) { dev_t_ *d = h; if (d) { fclose(d->f); free(d); } }
