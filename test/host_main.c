/* SPDX-License-Identifier: MIT */
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xbr.h"
static void log_cb(const char *s){ fprintf(stderr,"[xbr] %s\n",s); }
int main(int argc,char**argv){
  if(argc<3){fprintf(stderr,"usage: %s pack.pak outdir [t_seconds ...]\n",argv[0]);return 1;}
  EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLint a,b; if(!eglInitialize(d,&a,&b)) return 2;
  eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_NONE};
  EGLConfig c; EGLint n; eglChooseConfig(d,ca,&c,1,&n);
  EGLint pa[]={EGL_WIDTH,16,EGL_HEIGHT,16,EGL_NONE}; EGLSurface s=eglCreatePbufferSurface(d,c,pa);
  EGLint xa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE}; EGLContext x=eglCreateContext(d,c,EGL_NO_CONTEXT,xa);
  eglMakeCurrent(d,s,s,x);
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long sz=ftell(f); fseek(f,0,SEEK_SET); void*pk=malloc(sz); fread(pk,1,sz,f); fclose(f);
  xbr_log_cb=log_cb;
  if(getenv("XBR_RATIO")) xbr_set_stereo(atof(getenv("XBR_RATIO")), getenv("XBR_HAND")?atof(getenv("XBR_HAND")):1.0f);
  xbr_set_resolution(getenv("XBR_RES")?atoi(getenv("XBR_RES")):0);
  int rc=xbr_init(pk,sz,0); if(rc){fprintf(stderr,"init failed %d\n",rc);return 3;}
  int sw,sh; xbr_screen_size(&sw,&sh);
  uint8_t *img=malloc((size_t)sw*sh*4);
  int ti=3; uint32_t tick=0;
  for(;ti<argc;ti++){
    if(argv[ti][0]=='r'){ xbr_restart(); tick=0; continue; }   /* test: start the intro over */
    uint32_t target=(uint32_t)(atof(argv[ti])*1000.0);
    while(tick<target){ tick+=33; xbr_render(tick); }     /* 30 fps stepping */
    for(int eye=0;eye<2;eye++){
      if(eye && !xbr_stereo_active()) break;
      xbr_read_screen(img,eye);
      char name[256]; snprintf(name,sizeof name,"%s/t%05.2f%s.ppm",argv[2],atof(argv[ti]),xbr_stereo_active()?(eye?"_R":"_L"):"");
      FILE*o=fopen(name,"wb"); fprintf(o,"P6\n%d %d\n255\n",sw,sh);
      for(int i=0;i<sw*sh;i++) fwrite(img+4*i,1,3,o);
      fclose(o);
    }
    fprintf(stderr,"t=%.2f core_t=%.3f stereo=%d shift=%.4f size=%dx%d\n",atof(argv[ti]),xbr_time(),xbr_stereo_active(),xbr_eye_shift(),sw,sh);
  }
  return 0;
}
