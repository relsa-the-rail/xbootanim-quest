/* SPDX-License-Identifier: MIT */
/* stand-in for vr_bootanimation: draws magenta, swaps; the preloaded shim must replace it */
#include <EGL/egl.h>
#include <GLES3/gl3.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <unistd.h>
int main(int argc,char**argv){
  double secs = argc>1?atof(argv[1]):3.0; int W=1832,H=960;
  EGLDisplay d=eglGetDisplay(EGL_DEFAULT_DISPLAY); EGLint a,b; if(!eglInitialize(d,&a,&b)) return 2;
  eglBindAPI(EGL_OPENGL_ES_API);
  EGLint ca[]={EGL_SURFACE_TYPE,EGL_PBUFFER_BIT,EGL_RENDERABLE_TYPE,EGL_OPENGL_ES3_BIT,EGL_RED_SIZE,8,EGL_GREEN_SIZE,8,EGL_BLUE_SIZE,8,EGL_ALPHA_SIZE,8,EGL_DEPTH_SIZE,24,EGL_NONE};
  EGLConfig c; EGLint n; eglChooseConfig(d,ca,&c,1,&n);
  EGLint pa[]={EGL_WIDTH,W,EGL_HEIGHT,H,EGL_NONE}; EGLSurface s=eglCreatePbufferSurface(d,c,pa);
  EGLint xa[]={EGL_CONTEXT_CLIENT_VERSION,3,EGL_NONE}; EGLContext x=eglCreateContext(d,c,EGL_NO_CONTEXT,xa);
  eglMakeCurrent(d,s,s,x);
  const char*vs="#version 300 es\nvoid main(){vec2 p=vec2(float((gl_VertexID<<1)&2),float(gl_VertexID&2));gl_Position=vec4(p*2.0-1.0,0.0,1.0);}";
  const char*fs="#version 300 es\nprecision mediump float;out vec4 o;void main(){o=vec4(1.0,0.0,1.0,1.0);}";
  GLuint pv=glCreateShader(GL_VERTEX_SHADER),pf=glCreateShader(GL_FRAGMENT_SHADER),pg=glCreateProgram();
  glShaderSource(pv,1,&vs,0);glCompileShader(pv);glShaderSource(pf,1,&fs,0);glCompileShader(pf);
  glAttachShader(pg,pv);glAttachShader(pg,pf);glLinkProgram(pg);GLuint vao;glGenVertexArrays(1,&vao);glBindVertexArray(vao);
  struct timespec t0,t,tf; clock_gettime(CLOCK_MONOTONIC,&t0); tf=t0; int frames=0;
  for(;;){
    glViewport(0,0,W,H); glClearColor(1,0,1,1); glClear(GL_COLOR_BUFFER_BIT|GL_DEPTH_BUFFER_BIT);
    glUseProgram(pg); glDrawArrays(GL_TRIANGLES,0,3);   /* the stock animation's geometry */
    eglSwapBuffers(d,s); frames++;
    clock_gettime(CLOCK_MONOTONIC,&t); double el=(t.tv_sec-t0.tv_sec)+(t.tv_nsec-t0.tv_nsec)/1e9;
    if(el>=secs) break;
    /* like BootAnimation::loadingAnimationVR: sleep (33333us - time the frame took) */
    { double fe=(t.tv_sec-tf.tv_sec)*1e6+(t.tv_nsec-tf.tv_nsec)/1e3; if(fe<33333) usleep((unsigned)(33333-fe)); clock_gettime(CLOCK_MONOTONIC,&tf); }
  }
  unsigned char*px=malloc((size_t)W*H*4); glReadPixels(0,0,W,H,GL_RGBA,GL_UNSIGNED_BYTE,px);
  FILE*f=fopen("fake_out.ppm","wb"); fprintf(f,"P6\n%d %d\n255\n",W,H);
  for(int y=H-1;y>=0;y--) for(int xx=0;xx<W;xx++) fwrite(px+((size_t)y*W+xx)*4,1,3,f);
  fclose(f);
  fprintf(stderr,"fake_app: %d frames in %.1fs = %.1f fps\n",frames,secs,frames/secs); return 0;
}
