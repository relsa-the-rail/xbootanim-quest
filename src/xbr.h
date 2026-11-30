/* SPDX-License-Identifier: MIT */
#ifndef XBR_H
#define XBR_H
#include <stdint.h>
#include <stddef.h>
#ifndef XBR_FRONT_FACE
#define XBR_FRONT_FACE GL_CCW         /* verified against the reference frames */
#endif
extern void (*xbr_log_cb)(const char *);
void  xbr_set_resolution(int h);                 /* before xbr_init: 4:3 square pixels, h rows; 0 = the console's 1280x480 */
void  xbr_screen_size(int *w, int *h);
int   xbr_init(const void *pack, size_t pack_size, uint32_t flags);   /* needs a current GLES3 context */
void  xbr_render(uint32_t tick_ms);
void  xbr_restart(void);                                               /* start the intro over from t=0 */                                    /* advance the core, draw into the 1280x480 surface */
void  xbr_present(int eye, float cx, float cy, float hw, float hh, float rot, float asp, float fade);
void  xbr_present_mask(int r, int g, int b);      /* colour channels xbr_present writes (red/cyan preview); default all */
void  xbr_present_gray(int on);                   /* brightness only (anaglyph that works for a nearly one-colour scene) */
void  xbr_set_stereo(float ratio, float hand);   /* eye baseline / distance to the blob; 0 = mono */
float xbr_eye_shift(void);                       /* picture half-widths each eye image must move outward-in (convergence) */
int   xbr_stereo_active(void);                   /* 1 if this frame was rendered per eye */
void  xbr_read_screen(uint8_t *rgba, int eye);                                  /* w*h*4 (xbr_screen_size), row 0 = top */
int   xbr_done(void);
float xbr_time(void);
#endif
