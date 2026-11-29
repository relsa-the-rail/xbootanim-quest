/* SPDX-License-Identifier: MIT */
#ifndef XAUDIO_H
#define XAUDIO_H
#include <stdint.h>
#include <stddef.h>

/* Sound of the Xbox intro. The core's sound has a clock of its own (48 stereo frames per ms of animation time) and
 * does not depend on the picture, so it runs in a core instance of its own on its own thread, like the web host's
 * audio worklet. Output: AAudio on Android (loaded at run time, so its absence can never stop the process),
 * a WAV file on desktop (XBOOT_AUDIO_WAV) for tests.
 *
 * video_ms() returns the animation time in ms; the sound follows it, including starting late: a device that opens
 * after the picture has started is fast-forwarded (the synth runs much faster than real time).
 * Opening the device happens on the thread, with retries (the audio service may not be up yet at boot). It then waits
 * at a gate: with auto_go the sound starts at once (fast-forwarded to video_ms()); without it, it starts when
 * xaudio_go() is called, which lets the caller start the picture's clock at the very moment the device is ready.
 * Returns 0 if the thread was started. */
extern void (*xaudio_log_cb)(const char *);
int xaudio_start(const void *pack, size_t pack_size, int volume_pct, int offset_ms, uint64_t (*video_ms)(void), int auto_go);
int xaudio_opened(void);        /* 1 once the output device is open and waiting at the gate (or playing) */
void xaudio_go(void);           /* open the gate: play, aligned to video_ms() */
int xaudio_running(void);       /* 1 once samples are being delivered */
#endif
