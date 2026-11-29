/* SPDX-License-Identifier: MIT */
/* audio_ref: writes the core's own sound (stereo s16le, 48 kHz) to a raw file: the reference that the test suite
 * compares the recorded output of libxboot against, sample for sample.   usage: audio_ref pack.pak out.raw frames */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "xboot.h"
int main(int argc,char**argv){
  FILE*f=fopen(argv[1],"rb"); fseek(f,0,SEEK_END); long n=ftell(f); fseek(f,0,SEEK_SET); void*p=aligned_alloc(16,(n+15)&~15); fread(p,1,n,f);
  xb_state*s=aligned_alloc(16,(xb_state_size()+15)&~15); xb_config c; memset(&c,0,sizeof c); xb_init(s,p,n,&c);
  void*mem=aligned_alloc(16,(xb_audio_size()+15)&~15); xb_audio_init(s,mem,xb_audio_size());
  int16_t*b=malloc(480*4); FILE*o=fopen(argv[2],"wb"); long frames=atol(argv[3]);
  for(long i=0;i<frames;i+=480){ xb_audio(s,b,480); fwrite(b,4,480,o);} fclose(o); }
