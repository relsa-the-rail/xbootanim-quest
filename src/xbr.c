/* SPDX-License-Identifier: MIT */
/* xbr.c - GLES 3.0 renderer for the draw list of the xbox-boot-re core.
 *
 * A port of hosts/web/src/renderer.js + shaders.js (WebGPU) to GLES3.  The core
 * says what to draw (xb_frame); this file replays it with the same passes:
 *   U1 light views (depth 512x512) -> U2/U3 veil target -> U4 logo texture
 *   -> D1..D4 screen surface 1280x480.
 *
 * Conventions kept from the WebGPU host so every number of the core stays
 * valid: render targets are drawn with y negated (row 0 = top, like WebGPU)
 * and z remapped from [0,w] to [-w,w] (depth = z/w, like WebGPU).
 */
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <GLES3/gl3.h>
#include "xboot.h"
#include "xbr.h"

void (*xbr_log_cb)(const char *) = 0;
static void LOG(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
#include <stdarg.h>
static void LOG(const char *fmt, ...)
{
    char b[512]; va_list ap; va_start(ap, fmt); vsnprintf(b, sizeof b, fmt, ap); va_end(ap);
    if (xbr_log_cb) xbr_log_cb(b);
}

/* ---------------------------------------------------------------- shaders */
#define CONSTANTS 20
#define SH_VER "#version 300 es\nprecision highp float;\nprecision highp int;\nprecision highp sampler2D;\nprecision highp samplerCube;\n"

static const char *COMMON =
"uniform vec4 c[20];\nuniform vec4 k[4];\nuniform vec4 bias;\nuniform vec4 misc;\nuniform vec4 wide;\n"
"vec3 sat3(vec3 x){return clamp(x,vec3(0.0),vec3(1.0));}\n"
"vec3 st3(vec3 x){return clamp(x,vec3(-1.0),vec3(1.0));}\n"
"vec3 ex3(vec3 x){return 2.0*max(x,vec3(0.0))-1.0;}\n"
"float rsq(float x){return inversesqrt(abs(x));}\n";

static const char *VS_COMMON =
"vec4 place(vec4 q){\n"
"  vec4 p=vec4(q.xy*wide.xy,q.zw);\n"
"  if(abs(p.w)<1e-12) return p;\n"
"  vec2 hf=bias.zw;\n"
"  vec2 scr=p.xy/p.w*vec2(hf.x,-hf.y)+hf+bias.x;\n"
"  vec2 cut=(bias.y!=0.0)?scr:trunc(scr*16.0)/16.0;\n"
"  return vec4((cut-hf)/vec2(hf.x,-hf.y)*p.w,p.zw);\n"
"}\n"
"vec4 mulc(vec4 v,int i){return vec4(dot(v,c[i]),dot(v,c[i+1]),dot(v,c[i+2]),dot(v,c[i+3]));}\n"
"out vec4 d0;out vec4 t0;out vec4 t1;out vec4 t2;out vec4 t3;\n"
"void initv(){d0=vec4(0,0,0,1);t0=vec4(0,0,0,1);t1=vec4(0,0,0,1);t2=vec4(0,0,0,1);t3=vec4(0,0,0,1);}\n"
"void emit(vec4 o){gl_Position=vec4(o.x,-o.y,2.0*o.z-o.w,o.w);}\n";

static const char *FS_COMMON =
"in vec4 d0;in vec4 t0;in vec4 t1;in vec4 t2;in vec4 t3;\n"
"layout(location=0) out vec4 oc;\n"
"void alpha_test(float a){if(misc.z!=0.0 && int(round(a*255.0))<int(misc.x)) discard;}\n";

/* chamber ---------------------------------------------------------------- */
static const char *VS_CHAMBER =
"layout(location=0) in vec3 v0;layout(location=1) in vec3 va;layout(location=2) in vec3 vb;layout(location=3) in vec3 vn;\n"
"#ifdef BUMP\nlayout(location=4) in vec2 uv;\n#endif\n"
"void main(){\n"
"  vec4 p=vec4(v0,1.0); initv(); emit(place(mulc(p,0)));\n"
"  t3=vec4(dot(p,c[8]),dot(p,c[9]),dot(p,c[10]),max(dot(p,c[11]),0.0));\n"
"  vec3 q=v0*c[6].xyz; vec3 l=c[4].xyz-q; vec3 e=c[5].xyz-q;\n"
"  float l2=dot(l,l); float rl=rsq(l2); vec3 L=rl*l; vec3 H=rsq(dot(e,e))*e+L;\n"
"  d0=vec4(sat3(vec3(1.0/dot(vec3(1.0,l2*rl,l2),c[7].xyz))),1.0);\n"
"  t1=vec4(dot(L,va),dot(L,vb),dot(L,vn),1.0);\n"
"  t2=vec4(dot(H,va),dot(H,vb),dot(H,vn),1.0);\n"
"#ifdef BUMP\n  t0=vec4(uv,0.0,1.0);\n#endif\n"
"}\n";

static const char *FS_CHAMBER =
"uniform samplerCube cube;\n"
"#ifdef BUMP\nuniform sampler2D relief;\n#endif\n"
"uniform sampler2D light;\n"
"float light_tap(vec2 p){ivec2 q=ivec2(p);\n"
"  if(any(lessThan(q,ivec2(0)))||any(greaterThanEqual(q,ivec2(512)))) return 1.0;\n"
"  return texelFetch(light,q,0).r;}\n"
"float shadow(vec4 t){\n"
"  if(misc.w==0.0) return 1.0;\n"
"  if(t.w<=0.0) return (t.z<0.0)?1.0:0.0;\n"
"  vec2 p=t.xy/t.w-0.5; vec2 i=floor(p); vec2 f=p-i;\n"
"  float stored=mix(mix(light_tap(i),light_tap(i+vec2(1,0)),f.x),mix(light_tap(i+vec2(0,1)),light_tap(i+vec2(1,1)),f.x),f.y)*65535.0;\n"
"  return (stored>clamp(t.z/t.w,0.0,65535.0))?1.0:0.0;}\n"
"void main(){\n"
"  vec3 T1=ex3(textureLod(cube,t1.xyz,0.0).rgb);\n"
"  vec3 T2=ex3(textureLod(cube,t2.xyz,0.0).rgb);\n"
"#ifdef BUMP\n  vec3 nrm=ex3(textureLod(relief,t0.xy/t0.w,0.0).rgb);\n  const int N=4;\n"
"#else\n  vec3 nrm=vec3(0.0,0.0,1.0);\n  const int N=5;\n#endif\n"
"  float nl=clamp(dot(nrm,T1),-1.0,1.0);\n"
"  float s=max(clamp(dot(nrm,T2),-1.0,1.0),0.0);\n"
"  for(int i=0;i<N;i++) s=s*s;\n"
"  vec3 lit=st3(k[1].rgb*max(nl,0.0)+k[2].rgb*s);\n"
"  vec3 r0=max(st3(d0.rgb*lit+k[0].rgb),vec3(0.0));\n"
"  oc=vec4(r0*(63.0/255.0)+r0*shadow(t3),1.0);\n"
"}\n";

/* light view (U1) */
static const char *VS_LIGHT =
"layout(location=0) in vec3 v0;\n"
"void main(){initv();emit(place(mulc(vec4(v0,1.0),0)));}\n";
static const char *FS_EMPTY = "void main(){}\n";

/* disc / depth for the veil */
static const char *VS_DEPTH =
"layout(location=0) in vec3 v0;\n"
"void main(){\n"
"  initv();\n"
"  vec4 r=mulc(vec4(v0*vec3(wide.zw,1.0),1.0),0);\n"
"  emit(place(r));\n"
"  d0=vec4(sat3(max(c[16].xyz*(vec3(r.z)+c[17].xyz),vec3(0.0))),1.0);\n"
"  t0=vec4(r.xyz*(1.0/r.w)*c[18].xyz+c[19].xyz,1.0);\n"
"}\n";
static const char *FS_DEPTH =
"void main(){\n"
"  vec3 e=ex3(t0.rgb); float m=1.0-clamp(dot(e,e),0.0,1.0);\n"
"  alpha_test(1.0);\n"
"  oc=vec4(max(st3(d0.rgb*(m*m)),vec3(0.0)),1.0);\n"
"}\n";

/* blob */
static const char *VS_BLOB =
"layout(location=0) in vec3 v0;layout(location=1) in vec4 v1;\n"
"void main(){\n"
"  initv();\n"
"  vec3 dir=v0*c[11].xyz;\n"
"  vec4 q=vec4(v0*c[10].xyz+c[12].xyz+rsq(dot(dir,dir))*dir*v1.w, c[10].w+c[12].w+c[8].x*c[8].y);\n"
"  vec3 eye=c[9].xyz-q.xyz; vec3 n=v1.xyz*c[11].xyz;\n"
"  emit(place(mulc(q,4)));\n"
"  t1=vec4(rsq(dot(eye,eye))*eye,c[8].y);\n"
"  t0=vec4(rsq(dot(n,n))*n,c[8].y);\n"
"}\n";
static const char *FS_BLOB =
"uniform samplerCube cube;\n"
"void main(){\n"
"  float cc=clamp(dot(ex3(textureLod(cube,t0.xyz,0.0).rgb),ex3(textureLod(cube,t1.xyz,0.0).rgb)),-1.0,1.0);\n"
"  float r=(1.0-clamp(cc,0.0,1.0))*(1.0-clamp(cc,0.0,1.0));\n"
"  oc=vec4(st3(st3((1.0-r)*k[0].rgb)+k[1].rgb),k[0].a);\n"
"}\n";

/* drop */
static const char *VS_DROP =
"layout(location=0) in vec3 v0;\n"
"void main(){\n"
"  initv();\n"
"  vec4 q=vec4(c[12].xyz*v0+dot(v0,c[11].xyz)*c[13].xyz+c[10].xyz,c[8].y);\n"
"  vec3 eye=c[9].xyz-q.xyz;\n"
"  emit(place(mulc(q,4)));\n"
"  t0=vec4(v0,1.0);\n"
"  t1=vec4(rsq(dot(eye,eye))*eye,c[8].y);\n"
"}\n";
static const char *FS_DROP =
"uniform samplerCube cube;\n"
"void main(){\n"
"  float cc=clamp(dot(ex3(textureLod(cube,t0.xyz,0.0).rgb),ex3(textureLod(cube,t1.xyz,0.0).rgb)),-1.0,1.0);\n"
"  float r=(1.0-clamp(cc,0.0,1.0))*(1.0-clamp(cc,0.0,1.0));\n"
"  oc=vec4(st3(st3((1.0-r)*k[0].rgb)+k[1].rgb),clamp((1.0-r)*k[0].a,-1.0,1.0)*k[2].a);\n"
"}\n";

/* veil */
static const char *VS_VEIL =
"layout(location=0) in vec3 v0;layout(location=1) in vec2 v1;layout(location=2) in vec2 v2;\n"
"void main(){\n"
"  initv();\n"
"  vec4 s=vec4(v2*wide.wz,0.0,1.0);\n"
"  emit(place(vec4(v0*vec3(wide.zw,1.0),1.0)));\n"
"  t0=vec4(v1,0.0,1.0);\n"
"  t1=s*c[1]+c[0]; t2=s*c[3]+c[2]; t3=s*c[5]+c[4];\n"
"}\n";
static const char *FS_VEIL =
"uniform sampler2D aimed;uniform sampler2D noise1;uniform sampler2D noise2;uniform sampler2D noise3;\n"
"void main(){\n"
"  vec3 a=textureLod(aimed,t0.xy/t0.w,0.0).rgb;\n"
"  float n=min(textureLod(noise1,t1.xy/t1.w,0.0).r+textureLod(noise2,t2.xy/t2.w,0.0).r,1.0);\n"
"  n=min(n+textureLod(noise3,t3.xy/t3.w,0.0).r,1.0);\n"
"  alpha_test(1.0);\n"
"  oc=vec4(st3(st3(a*(n*k[0].rgb))+k[1].rgb),1.0);\n"
"}\n";

/* logo D (colour of the vertex) */
static const char *VS_LOGOD =
"layout(location=0) in vec3 v0;layout(location=1) in vec2 v1;\n"
"void main(){\n"
"  initv();\n"
"  vec3 a=c[5].xyz+(c[4].xyz-c[5].xyz)*v1.y;\n"
"  vec3 b=c[7].xyz+(c[6].xyz-c[7].xyz)*v1.y;\n"
"  emit(place(mulc(vec4(v0,1.0),0)));\n"
"  d0=vec4(sat3(a*c[8].xyz+b-b*c[8].xyz),1.0);\n"
"}\n";
static const char *FS_LOGOD = "void main(){oc=d0;}\n";

/* fixed function with stage-derived combiners */
static const char *VS_FIXED =
"layout(location=0) in vec3 v0;layout(location=1) in vec2 uv;\n"
"void main(){\n"
"  initv();\n"
"  emit(place(mulc(vec4(v0*vec3(wide.zw,1.0),1.0),0)));\n"
"  t0=vec4(uv,0.0,1.0);\n"
"}\n";
static const char *FS_FIXED =
"uniform sampler2D image;\n"
"vec4 tap(vec2 p){\n"
"  ivec2 size=textureSize(image,0); ivec2 q=ivec2(p);\n"
"  if(((int(misc.y)&8)!=0)&&(any(lessThan(q,ivec2(0)))||any(greaterThanEqual(q,size)))) return k[2];\n"
"  return texelFetch(image,clamp(q,ivec2(0),size-1),0);\n"
"}\n"
"void main(){\n"
"  int mode=int(misc.y);\n"
"  vec2 p=t0.xy/t0.w*vec2(textureSize(image,0))-0.5;\n"
"  vec2 i=floor(p); vec2 f=p-i;\n"
"  vec4 tt=mix(mix(tap(i),tap(i+vec2(1,0)),f.x),mix(tap(i+vec2(0,1)),tap(i+vec2(1,1)),f.x),f.y);\n"
"  vec4 cc=vec4(1.0,1.0,1.0,k[3].a);\n"
"  if((mode&1)!=0) cc=vec4(cc.rgb*tt.rgb,cc.a);\n"
"  if((mode&2)!=0) cc=vec4(cc.rgb*k[3].rgb,cc.a);\n"
"  if((mode&4)!=0) cc.a=cc.a*tt.a;\n"
"  alpha_test(cc.a);\n"
"  oc=cc;\n"
"}\n";

/* lettering */
static const char *VS_PLAIN =
"layout(location=0) in vec3 v0;\n"
"void main(){initv();emit(place(mulc(vec4(v0,1.0),0)));}\n";
static const char *FS_PLAIN = "void main(){oc=k[3];}\n";

/* presentation of the 1280x480 surface into a viewport (D5: mean of 2 pixels) */
static const char *VS_PRESENT =
SH_VER
"uniform vec4 box;\n"   /* centre x, centre y, half w, half h (NDC) */
"uniform vec2 rot;\n"   /* sin, cos, aspect(w/h px) packed as (sin,cos) ; aspect in box via uniform below */
"uniform float asp;\n"
"out vec2 uv;\n"
"void main(){\n"
"  vec2 corner=vec2(float(gl_VertexID&1),float((gl_VertexID>>1)&1))*2.0-1.0;\n"
"  uv=vec2((corner.x+1.0)*0.5,(1.0-corner.y)*0.5);\n"
"  vec2 p=corner*box.zw;\n"
"  p.x*=asp; p=vec2(p.x*rot.y-p.y*rot.x,p.x*rot.x+p.y*rot.y); p.x/=asp;\n"
"  gl_Position=vec4(box.xy+p,0.0,1.0);\n"
"}\n";
static const char *FS_PRESENT =
SH_VER
"uniform sampler2D screen;\n"
"uniform float fade;\nuniform float legacy;\nuniform float gray;\n"
"in vec2 uv;\n"
"layout(location=0) out vec4 oc;\n"
"vec4 pix(ivec2 q){q=clamp(q,ivec2(0),ivec2(639,479));return 0.5*(texelFetch(screen,ivec2(q.x*2,q.y),0)+texelFetch(screen,ivec2(q.x*2+1,q.y),0));}\n"
"void main(){\n"
"  vec4 c;\n"
"  if(legacy>0.5){\n"
"    vec2 p=uv*vec2(640.0,480.0)-0.5; vec2 i=floor(p); vec2 f=p-i; ivec2 ii=ivec2(i);\n"
"    c=mix(mix(pix(ii),pix(ii+ivec2(1,0)),f.x),mix(pix(ii+ivec2(0,1)),pix(ii+ivec2(1,1)),f.x),f.y);\n"
"  } else c=texture(screen,uv);\n"
"  vec2 e=min(uv,1.0-uv)/vec2(fade);\n"
"  vec2 s=clamp(e,0.0,1.0); s=s*s*(3.0-2.0*s);\n"
"  vec3 rgb=(gray>0.5)?vec3(dot(c.rgb,vec3(0.299,0.587,0.114))):c.rgb;\n"
"  oc=vec4(rgb*(s.x*s.y),1.0);\n"
"}\n";

/* --------------------------------------------------------------- GL utils */
typedef struct { GLuint id; GLint c, k, bias, misc, wide; } Prog;

static GLuint compile(GLenum type, const char *defs, const char *a, const char *b, const char *c)
{
    const char *src[6]; int n = 0;
    src[n++] = SH_VER;
    if (defs) src[n++] = defs;
    src[n++] = a; if (b) src[n++] = b; if (c) src[n++] = c;
    GLuint s = glCreateShader(type);
    glShaderSource(s, n, src, 0);
    glCompileShader(s);
    GLint ok = 0; glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) { char l[1024]; glGetShaderInfoLog(s, sizeof l, 0, l); LOG("shader compile failed: %s", l); return 0; }
    return s;
}

static int link(Prog *p, const char *defs, const char *vs_body, const char *fs_body, int is_fs_body_empty)
{
    GLuint vs = compile(GL_VERTEX_SHADER, defs, COMMON, VS_COMMON, vs_body);
    GLuint fs = is_fs_body_empty ? compile(GL_FRAGMENT_SHADER, defs, fs_body, 0, 0)
                                 : compile(GL_FRAGMENT_SHADER, defs, COMMON, FS_COMMON, fs_body);
    if (!vs || !fs) return -1;
    GLuint id = glCreateProgram();
    glAttachShader(id, vs); glAttachShader(id, fs);
    glLinkProgram(id);
    GLint ok = 0; glGetProgramiv(id, GL_LINK_STATUS, &ok);
    if (!ok) { char l[1024]; glGetProgramInfoLog(id, sizeof l, 0, l); LOG("link failed: %s", l); return -1; }
    glDeleteShader(vs); glDeleteShader(fs);
    p->id = id;
    p->c = glGetUniformLocation(id, "c"); p->k = glGetUniformLocation(id, "k");
    p->bias = glGetUniformLocation(id, "bias"); p->misc = glGetUniformLocation(id, "misc");
    p->wide = glGetUniformLocation(id, "wide");
    return 0;
}

/* --------------------------------------------------------------- state */
enum { K_LIGHT, K_SMOOTH, K_RELIEF, K_DEPTH, K_BLOB, K_DROP, K_VEIL, K_LOGOD, K_FIXED, K_PLAIN, K_COUNT };

typedef struct { GLuint vbo, attr; uint32_t floats, nv, ni, attr_floats; uint16_t *idx; } Mesh;
typedef struct { uint16_t mesh, detail, prim, indexed; uint32_t first, count; uint32_t byte_off, n; } ListKey;
typedef struct { GLuint tex, rb; int w, h; int depth; int cube; } Surf;
typedef struct { uint16_t color, zeta; GLuint fbo; } Fbo;

static xb_state *S;
static void *pack_copy; static size_t pack_bytes;
static Prog progs[K_COUNT];
static Prog present_prog; static GLint pr_box, pr_rot, pr_asp, pr_fade, pr_screen, pr_legacy, pr_gray;
static Mesh chamber[XB_CHAMBER_GROUPS][2], blob_m, drop_m, logo_m[XB_LOGO_MESHES], veil_m, quad_m, inline_m;
static GLuint deformed_vbo, ibo, vao, smp_clamped, smp_repeated, smp_nearest, empty_vao;
#define SURF_SCREEN_R (XB_SURFACES)
#define SURF_SCREEN_R_DEPTH (XB_SURFACES + 1)
static Surf surf[XB_SURFACES + 2];
static float st_ratio, st_hand = 1.0f, st_shift; static int st_active;
static unsigned stereo_frames;
static int scr_w = 1280, scr_h = 480, scr_legacy = 1;   /* legacy: the console's 1280x480, two pixels averaged */
static Fbo fbos[24]; static int nfbos;
static GLuint logo_copy_fbo; static GLuint last_fbo_of[XB_SURFACES + 2];
static ListKey lists[1024]; static int nlists; static uint32_t ibo_used;
static xb_draw *draws; static xb_real *params;

/* GL call elimination: consecutive draws mostly repeat the same program, uniforms, vertex layout, textures and state. */
static float c_u[K_COUNT][4 * CONSTANTS], c_k[K_COUNT][16], c_b[K_COUNT][4], c_m[K_COUNT][4], c_w[K_COUNT][4];
static uint8_t c_uv[K_COUNT];                                      /* uniform values live in the program object: persistent */
static GLuint c_prog; static const Mesh *c_mesh; static int c_kind; static unsigned c_attr_on;
static int c_tex[8], c_smp[8], c_cube[8];
static int c_dt, c_df, c_dm, c_bl, c_bs, c_bd, c_cm, c_cu, c_cf, c_po;
/* not memcmp: the compiler turns diff_bytes()==0 into bcmp(), which this system's libc does not export */
static int diff_bytes(const void *a, const void *b, size_t n)
{
    const uint32_t *x = (const uint32_t *)a, *y = (const uint32_t *)b; uint32_t d = 0;
    for (size_t i = 0; i < n / 4; i++) d |= x[i] ^ y[i];
    return d != 0;
}
static void cache_reset(void)
{
    c_prog = 0; c_mesh = 0; c_kind = -1;
    for (int i = 0; i < 8; i++) { c_tex[i] = -1; c_smp[i] = -1; c_cube[i] = -1; }
    c_dt = c_df = c_dm = c_bl = c_bs = c_bd = c_cm = c_cu = c_cf = c_po = -1;
    c_attr_on = 0xFFFFFFFFu;   /* unknown: first draw re-applies */
}
static int frame_cleared_depth; static uint32_t start_tick; static int first_tick_set;
static int done;
#define IBO_BYTES (8u << 20)

#define MESH_ID_PRESENT 0
static const uint32_t KIND_ADDR[] = { 0x80065B60u, 0x80065998u, 0x80065D28u, 0x800662E8u, 0x80066470u, 0x80066690u, 0x80066868u };
static const int KIND_OF[] = { K_SMOOTH, K_RELIEF, K_DEPTH, K_BLOB, K_DROP, K_VEIL, K_LOGOD };

/* ------------------------------------------------------------- textures */
static void unswizzle_index(uint32_t w, uint32_t h, uint32_t *out)
{
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++) {
            uint32_t i = 0, bit = 0;
            for (uint32_t k = 0; (1u << k) < w || (1u << k) < h; k++) {
                if ((1u << k) < w) i |= ((x >> k) & 1u) << bit++;
                if ((1u << k) < h) i |= ((y >> k) & 1u) << bit++;
            }
            out[y * w + x] = i;
        }
}

static int load_textures(void)
{
    for (uint32_t t = 0; t < XB_TEXTURES; t++) {
        xb_texture_desc d;
        if (xb_texture_info(S, t, &d) != XB_OK) return -1;
        uint8_t *bytes = malloc(d.bytes);
        if (xb_texture(S, t, bytes, d.bytes) != XB_OK) { free(bytes); return -1; }
        uint32_t w = d.width, h = d.height, n = d.texel_bytes;
        uint32_t *at = malloc(4u * w * h);
        unswizzle_index(w, h, at);
        uint8_t *rows = malloc((size_t)w * h * n);
        uint32_t face_bytes = d.bytes / d.faces;
        Surf *sf = &surf[XB_SURF_TEX + t];
        sf->w = (int)w; sf->h = (int)h; sf->cube = d.faces == 6;
        GLenum target = sf->cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D;
        glGenTextures(1, &sf->tex);
        glBindTexture(target, sf->tex);
        GLenum ifmt = n == 1 ? GL_R8 : GL_RGBA8, fmt = n == 1 ? GL_RED : GL_RGBA;
        for (uint32_t face = 0; face < d.faces; face++) {
            uint32_t from = face * face_bytes;
            for (uint32_t i = 0; i < w * h; i++) {
                uint32_t s = from + at[i] * n;
                if (n == 1) rows[i] = bytes[s];
                else {
                    rows[4 * i + 0] = bytes[s + 2]; rows[4 * i + 1] = bytes[s + 1]; rows[4 * i + 2] = bytes[s];
                    rows[4 * i + 3] = d.format == 7 ? 255 : bytes[s + 3];
                }
            }
            glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
            glTexImage2D(sf->cube ? GL_TEXTURE_CUBE_MAP_POSITIVE_X + face : GL_TEXTURE_2D, 0, ifmt, (GLsizei)w, (GLsizei)h, 0, fmt, GL_UNSIGNED_BYTE, rows);
        }
        glTexParameteri(target, GL_TEXTURE_BASE_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MAX_LEVEL, 0);
        glTexParameteri(target, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(target, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        free(bytes); free(at); free(rows);
    }
    return 0;
}

static void make_color(int id, int w, int h)
{
    Surf *s = &surf[id]; s->w = w; s->h = h;
    glGenTextures(1, &s->tex); glBindTexture(GL_TEXTURE_2D, s->tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
}
static void make_depth_tex(int id, int w, int h, GLenum ifmt)
{
    Surf *s = &surf[id]; s->w = w; s->h = h; s->depth = 1;
    glGenTextures(1, &s->tex); glBindTexture(GL_TEXTURE_2D, s->tex);
    glTexStorage2D(GL_TEXTURE_2D, 1, ifmt, w, h);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_COMPARE_MODE, GL_NONE);
}
static void make_depth_rb(int id, int w, int h)
{
    Surf *s = &surf[id]; s->w = w; s->h = h; s->depth = 1;
    glGenRenderbuffers(1, &s->rb); glBindRenderbuffer(GL_RENDERBUFFER, s->rb);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH_COMPONENT32F, w, h);
}

static GLuint fbo_for(int color, int zeta)
{
    for (int i = 0; i < nfbos; i++) if (fbos[i].color == color && fbos[i].zeta == zeta) return fbos[i].fbo;
    GLuint f; glGenFramebuffers(1, &f); glBindFramebuffer(GL_FRAMEBUFFER, f);
    if (color) {
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surf[color].tex, 0);
    } else {
        GLenum none = GL_NONE; glDrawBuffers(1, &none); glReadBuffer(GL_NONE);
    }
    if (surf[zeta].rb) glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_RENDERBUFFER, surf[zeta].rb);
    else glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_ATTACHMENT, GL_TEXTURE_2D, surf[zeta].tex, 0);
    GLenum st = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (st != GL_FRAMEBUFFER_COMPLETE) LOG("fbo (%d,%d) incomplete 0x%x", color, zeta, st);
    fbos[nfbos].color = (uint16_t)color; fbos[nfbos].zeta = (uint16_t)zeta; fbos[nfbos].fbo = f;
    return fbos[nfbos++].fbo;
}

/* --------------------------------------------------------------- meshes */
static GLuint make_vbo(const void *data, size_t bytes, GLenum usage)
{
    GLuint b; glGenBuffers(1, &b); glBindBuffer(GL_ARRAY_BUFFER, b);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)bytes, data, usage);
    return b;
}

static int load_meshes(void)
{
    for (uint32_t g = 0; g < XB_CHAMBER_GROUPS; g++)
        for (uint32_t d = 0; d < 2; d++) {
            xb_mesh_info mi;
            if (xb_chamber_mesh_info(S, g, d, &mi) != XB_OK) return -1;
            float *pos = malloc(12u * mi.vertices), *attr = malloc(4u * mi.vertices * mi.attr_floats);
            uint16_t *idx = malloc(2u * mi.indices); xb_form *forms = malloc(sizeof(xb_form) * (mi.forms + 1));
            if (xb_chamber_mesh(S, g, d, pos, attr, idx, forms) != XB_OK) return -2;
            Mesh *m = &chamber[g][d];
            m->floats = 3; m->nv = mi.vertices; m->ni = mi.indices; m->attr_floats = mi.attr_floats; m->idx = idx;
            m->vbo = make_vbo(pos, 12u * mi.vertices, GL_STATIC_DRAW);
            m->attr = make_vbo(attr, 4u * mi.vertices * mi.attr_floats, GL_STATIC_DRAW);
            free(pos); free(attr); free(forms);
        }
    for (int small = 0; small < 2; small++) {
        uint32_t nv = small ? XB_BLOB_SMALL_VERTICES : XB_BLOB_VERTICES, ni = small ? XB_BLOB_SMALL_INDICES : XB_BLOB_INDICES;
        float *u = malloc(12u * nv); uint16_t *idx = malloc(2u * ni);
        if (xb_blob_mesh(S, (uint32_t)small, u, idx) != XB_OK) return -3;
        Mesh *m = small ? &drop_m : &blob_m;
        m->floats = 3; m->nv = nv; m->ni = ni; m->idx = idx; m->vbo = make_vbo(u, 12u * nv, GL_STATIC_DRAW);
        free(u);
    }
    for (uint32_t i = 0; i < XB_LOGO_MESHES; i++) {
        xb_logo_mesh_desc d;
        if (xb_logo_mesh_info(S, i, &d) != XB_OK) return -4;
        float *v = malloc(4u * d.floats * d.vertices); uint16_t *idx = malloc(2u * d.indices);
        if (xb_logo_mesh(S, i, v, idx) != XB_OK) return -5;
        Mesh *m = &logo_m[i]; m->floats = d.floats; m->nv = d.vertices; m->ni = d.indices; m->idx = idx;
        m->vbo = make_vbo(v, 4u * d.floats * d.vertices, GL_STATIC_DRAW); free(v);
    }
    float veil[4][7], quad[4][3];
    if (xb_fx_quads(veil, quad) != XB_OK) return -6;
    veil_m.floats = 7; veil_m.nv = 4; veil_m.vbo = make_vbo(veil, sizeof veil, GL_STATIC_DRAW);
    quad_m.floats = 3; quad_m.nv = 4; quad_m.vbo = make_vbo(quad, sizeof quad, GL_STATIC_DRAW);
    inline_m.floats = 5; inline_m.nv = 4; inline_m.vbo = make_vbo(0, 80, GL_DYNAMIC_DRAW);
    deformed_vbo = make_vbo(0, 16u * XB_BLOB_VERTICES, GL_DYNAMIC_DRAW);
    return 0;
}

static Mesh *mesh_of(const xb_draw *d)
{
    if (d->mesh == XB_MESH_INLINE) return &inline_m;
    if (d->mesh >= XB_MESH_CHAMBER && d->mesh < XB_MESH_BLOB) return &chamber[d->mesh - XB_MESH_CHAMBER][d->detail & 1];
    if (d->mesh == XB_MESH_BLOB) return &blob_m;
    if (d->mesh == XB_MESH_DROP) return &drop_m;
    if (d->mesh >= XB_MESH_LOGO && d->mesh < XB_MESH_VEIL) return &logo_m[d->mesh - XB_MESH_LOGO];
    if (d->mesh == XB_MESH_VEIL) return &veil_m;
    if (d->mesh == XB_MESH_FX_QUAD) return &quad_m;
    return 0;
}

/* triangle list of a draw; returns byte offset in the index buffer and count */
static int list_for(const xb_draw *d, const Mesh *m, uint32_t *byte_off, uint32_t *count)
{
    for (int i = 0; i < nlists; i++) {
        ListKey *k = &lists[i];
        if (k->mesh == d->mesh && k->detail == d->detail && k->prim == d->prim && k->indexed == (d->flags & XB_DRAW_INDEXED)
            && k->first == d->first && k->count == d->count) { *byte_off = k->byte_off; *count = k->n; return 0; }
    }
    uint32_t n = d->count;
    uint16_t *tmp = malloc(2u * (n > 2 ? 3u * (n - 2) : 3u) + 16);
    uint32_t out = 0;
    #define IDX(i) ((d->flags & XB_DRAW_INDEXED) ? m->idx[d->first + (i)] : (uint16_t)(d->first + (i)))
    if (d->prim == 5) {
        for (uint32_t i = 0; i + 2 < n; i += 3) { tmp[out++] = IDX(i); tmp[out++] = IDX(i + 1); tmp[out++] = IDX(i + 2); }
    } else {
        for (uint32_t i = 2; i < n; i++) {
            if (d->prim == 7) { tmp[out++] = IDX(0); tmp[out++] = IDX(i - 1); tmp[out++] = IDX(i); }
            else if (i & 1u) { tmp[out++] = IDX(i - 1); tmp[out++] = IDX(i - 2); tmp[out++] = IDX(i); }
            else { tmp[out++] = IDX(i - 2); tmp[out++] = IDX(i - 1); tmp[out++] = IDX(i); }
        }
    }
    #undef IDX
    if (nlists >= 1024 || ibo_used + 2u * out > IBO_BYTES) { free(tmp); return -1; }
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, ibo_used, 2 * out, tmp);
    ListKey *k = &lists[nlists++];
    k->mesh = d->mesh; k->detail = d->detail; k->prim = d->prim; k->indexed = d->flags & XB_DRAW_INDEXED;
    k->first = d->first; k->count = d->count; k->byte_off = ibo_used; k->n = out;
    ibo_used += 2 * out;
    free(tmp);
    *byte_off = k->byte_off; *count = out;
    return 0;
}

/* ----------------------------------------------------------------- init */
int xbr_init(const void *pack, size_t pack_size, uint32_t flags)
{
    size_t ss = xb_state_size();
    S = aligned_alloc(XB_ALIGN, (ss + 15) & ~(size_t)15);
    pack_copy = aligned_alloc(XB_ALIGN, (pack_size + 15) & ~(size_t)15);
    if (!S || !pack_copy) return -10;
    memcpy(pack_copy, pack, pack_size); pack_bytes = pack_size;
    xb_config cfg; memset(&cfg, 0, sizeof cfg); cfg.flags = flags; cfg.start_tick = 0;
    int rc = xb_init(S, pack_copy, pack_size, &cfg);
    if (rc != XB_OK) { LOG("xb_init %d", rc); return rc; }
    draws = malloc(sizeof(xb_draw) * XB_FRAME_DRAWS_MAX);
    params = malloc(sizeof(xb_real) * XB_FRAME_PARAMS_MAX);

    glDisable(GL_DITHER); glDisable(GL_SCISSOR_TEST);
    glGenVertexArrays(1, &vao); glBindVertexArray(vao);
    glGenBuffers(1, &ibo); glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, IBO_BYTES, 0, GL_DYNAMIC_DRAW);
    glGenVertexArrays(1, &empty_vao);

    glGenSamplers(1, &smp_clamped); glGenSamplers(1, &smp_repeated); glGenSamplers(1, &smp_nearest);
    GLuint all[3] = { smp_clamped, smp_repeated, smp_nearest };
    for (int i = 0; i < 3; i++) {
        GLenum f = i == 2 ? GL_NEAREST : GL_LINEAR;
        glSamplerParameteri(all[i], GL_TEXTURE_MIN_FILTER, f); glSamplerParameteri(all[i], GL_TEXTURE_MAG_FILTER, f);
        GLenum wr = i == 1 ? GL_REPEAT : GL_CLAMP_TO_EDGE;
        glSamplerParameteri(all[i], GL_TEXTURE_WRAP_S, wr); glSamplerParameteri(all[i], GL_TEXTURE_WRAP_T, wr);
        glSamplerParameteri(all[i], GL_TEXTURE_WRAP_R, GL_CLAMP_TO_EDGE);
    }

    if ((rc = load_textures())) return -20;
    if ((rc = load_meshes())) return rc - 30;
    make_depth_tex(XB_SURF_LIGHT0, 512, 512, GL_DEPTH_COMPONENT16);
    make_depth_tex(XB_SURF_LIGHT1, 512, 512, GL_DEPTH_COMPONENT16);
    make_color(XB_SURF_FX_A, 1024, 512); make_color(XB_SURF_FX_B, 1024, 512); make_depth_rb(XB_SURF_FX_DEPTH, 1024, 512);
    make_color(XB_SURF_LOGO, 1024, 1024); make_color(XB_SURF_LOGO_TARGET, 1024, 1024); make_depth_rb(XB_SURF_LOGO_DEPTH, 1024, 1024);
    make_color(XB_SURF_SCREEN, scr_w, scr_h); make_depth_rb(XB_SURF_SCREEN_DEPTH, scr_w, scr_h);
    make_color(SURF_SCREEN_R, scr_w, scr_h); make_depth_rb(SURF_SCREEN_R_DEPTH, scr_w, scr_h);
    glGenFramebuffers(1, &logo_copy_fbo); glBindFramebuffer(GL_FRAMEBUFFER, logo_copy_fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, surf[XB_SURF_LOGO].tex, 0);

    const char *vsn[K_COUNT] = { VS_LIGHT, VS_CHAMBER, VS_CHAMBER, VS_DEPTH, VS_BLOB, VS_DROP, VS_VEIL, VS_LOGOD, VS_FIXED, VS_PLAIN };
    const char *fsn[K_COUNT] = { FS_EMPTY, FS_CHAMBER, FS_CHAMBER, FS_DEPTH, FS_BLOB, FS_DROP, FS_VEIL, FS_LOGOD, FS_FIXED, FS_PLAIN };
    for (int i = 0; i < K_COUNT; i++) {
        const char *defs = i == K_RELIEF ? "#define BUMP 1\n" : 0;
        if (link(&progs[i], defs, vsn[i], fsn[i], i == K_LIGHT)) { LOG("program %d failed", i); return -40 - i; }
        glUseProgram(progs[i].id);
        static const char *names[] = { "cube", "light", "relief", "image", "aimed", "noise1", "noise2", "noise3" };
        for (int n = 0; n < 8; n++) { GLint l = glGetUniformLocation(progs[i].id, names[n]); (void)l; }
    }
    /* texture units: smooth cube0 light1; relief relief0 cube1 light2; blob/drop cube0; veil aimed0 noise1-3 1-3; fixed image0 */
    #define U1I(p, name, u) do { GLint l = glGetUniformLocation(progs[p].id, name); if (l >= 0) { glUseProgram(progs[p].id); glUniform1i(l, u); } } while (0)
    U1I(K_SMOOTH, "cube", 0); U1I(K_SMOOTH, "light", 1);
    U1I(K_RELIEF, "relief", 0); U1I(K_RELIEF, "cube", 1); U1I(K_RELIEF, "light", 2);
    U1I(K_BLOB, "cube", 0); U1I(K_DROP, "cube", 0);
    U1I(K_VEIL, "aimed", 0); U1I(K_VEIL, "noise1", 1); U1I(K_VEIL, "noise2", 2); U1I(K_VEIL, "noise3", 3);
    U1I(K_FIXED, "image", 0);

    GLuint pv = glCreateShader(GL_VERTEX_SHADER), pf = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(pv, 1, &VS_PRESENT, 0); glShaderSource(pf, 1, &FS_PRESENT, 0);
    glCompileShader(pv); glCompileShader(pf);
    GLint ok; char lg[512];
    glGetShaderiv(pv, GL_COMPILE_STATUS, &ok); if (!ok) { glGetShaderInfoLog(pv, 512, 0, lg); LOG("present vs: %s", lg); return -60; }
    glGetShaderiv(pf, GL_COMPILE_STATUS, &ok); if (!ok) { glGetShaderInfoLog(pf, 512, 0, lg); LOG("present fs: %s", lg); return -61; }
    present_prog.id = glCreateProgram(); glAttachShader(present_prog.id, pv); glAttachShader(present_prog.id, pf);
    glLinkProgram(present_prog.id);
    glGetProgramiv(present_prog.id, GL_LINK_STATUS, &ok); if (!ok) { glGetProgramInfoLog(present_prog.id, 512, 0, lg); LOG("present link: %s", lg); return -62; }
    pr_box = glGetUniformLocation(present_prog.id, "box"); pr_rot = glGetUniformLocation(present_prog.id, "rot");
    pr_asp = glGetUniformLocation(present_prog.id, "asp"); pr_fade = glGetUniformLocation(present_prog.id, "fade");
    pr_screen = glGetUniformLocation(present_prog.id, "screen"); pr_legacy = glGetUniformLocation(present_prog.id, "legacy"); pr_gray = glGetUniformLocation(present_prog.id, "gray");

    /* logo textures start black (renderer.js clearLogo) */
    for (int pass = 0; pass < 2; pass++) {
        int color = pass ? XB_SURF_LOGO : XB_SURF_LOGO_TARGET;
        glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(color, XB_SURF_LOGO_DEPTH));
        glDepthMask(GL_TRUE); glClearColor(0, 0, 0, 1); glClearDepthf(1.0f);
        glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    }
    LOG("xbr ready: %d fbos, state %zu bytes", nfbos, ss);
    return 0;
}

/* ----------------------------------------------------------- frame draw */
static inline float packed(float x)
{
    if (x < 0) x = 0;
    if (x > 1) x = 1;
    return (float)(uint32_t)(x * 255.0f + 0.5f) / 255.0f;
}

static int kind_of(const xb_draw *d, int *stages)
{
    if (d->step == XB_STEP_U1) { stages[0] = -1; return K_LIGHT; }
    for (int i = 0; i < 7; i++) if (KIND_ADDR[i] == d->program) {
        int k = KIND_OF[i];
        switch (k) {
        case K_SMOOTH: stages[0] = 1; stages[1] = 3; stages[2] = -1; break;
        case K_RELIEF: stages[0] = 0; stages[1] = 1; stages[2] = 3; stages[3] = -1; break;
        case K_BLOB: case K_DROP: stages[0] = 0; stages[1] = -1; break;
        case K_VEIL: stages[0] = 0; stages[1] = 1; stages[2] = 2; stages[3] = 3; stages[4] = -1; break;
        default: stages[0] = -1; break;
        }
        return k;
    }
    if (d->what == XB_DRAW_LOGO_E) { stages[0] = -1; return K_PLAIN; }
    stages[0] = 0; stages[1] = -1; return K_FIXED;
}

static void bind_tex(int unit, int surf_id, GLuint sampler, int cube)
{
    if (c_tex[unit] == surf_id && c_smp[unit] == (int)sampler && c_cube[unit] == cube) return;
    glActiveTexture(GL_TEXTURE0 + unit);
    if (c_tex[unit] != surf_id || c_cube[unit] != cube) glBindTexture(cube ? GL_TEXTURE_CUBE_MAP : GL_TEXTURE_2D, surf[surf_id].tex);
    if (c_smp[unit] != (int)sampler) glBindSampler(unit, sampler);
    c_tex[unit] = surf_id; c_smp[unit] = (int)sampler; c_cube[unit] = cube;
}

static void set_attr(int loc, GLuint vbo, int n, size_t stride, size_t off)
{
    glBindBuffer(GL_ARRAY_BUFFER, vbo);
    glEnableVertexAttribArray(loc);
    glVertexAttribPointer(loc, n, GL_FLOAT, GL_FALSE, (GLsizei)stride, (const void *)off);
}

/* returns 0 if drawn */
static int draw_one(const xb_draw *d, int target_w, int target_h)
{
    Mesh *m = mesh_of(d);
    if (!m) return -1;
    int stages[8]; int kind = kind_of(d, stages);
    Prog *P = &progs[kind];

    float u[4 * CONSTANTS]; memset(u, 0, sizeof u);
    if (d->flags & XB_DRAW_MATRICES) {
        double a[16], b[16];
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
            double s = 0; for (int k = 0; k < 4; k++) s += (double)params[d->world + 4 * r + k] * (double)params[d->view + 4 * k + c]; a[4 * r + c] = s;
        }
        for (int r = 0; r < 4; r++) for (int c = 0; c < 4; c++) {
            double s = 0; for (int k = 0; k < 4; k++) s += a[4 * r + k] * (double)params[d->proj + 4 * k + c]; b[4 * r + c] = s;
        }
        for (int j = 0; j < 4; j++) for (int i = 0; i < 4; i++) u[4 * j + i] = (float)b[4 * i + j];
    } else {
        for (int r = 0; r < 2; r++) {
            const xb_const_run *run = &d->vs[r];
            for (uint32_t k = 0; k < run->count && run->base + k < CONSTANTS; k++)
                memcpy(&u[4 * (run->base + k)], params + run->first + 4 * k, 16);
        }
    }
    for (int i = 0; i < 4 * CONSTANTS; i++) if (u[i] != u[i]) return -2;   /* NaN: not drawn */

    float k[16]; memset(k, 0, sizeof k);
    uint32_t npc = d->ps_count < 3 ? d->ps_count : 3;
    for (uint32_t i = 0; i < 4 * npc; i++) k[i] = packed(params[d->ps_first + i]);
    int mode = 9;   /* TEXTURE | BORDER */
    if (d->what == XB_DRAW_BLOB_GLOW) mode = 3;
    else if (d->what == XB_DRAW_GLOW) mode = 7;
    else if (d->what == XB_DRAW_LOGO_Q1 || d->what == XB_DRAW_LOGO_Q2) mode = 13;
    if (kind == K_FIXED || kind == K_PLAIN) {
        uint32_t f = (d->flags & XB_DRAW_FACTOR) ? d->factor : 0xFFFFFFFFu;
        k[12] = (float)((f >> 16) & 255) / 255.0f; k[13] = (float)((f >> 8) & 255) / 255.0f;
        k[14] = (float)(f & 255) / 255.0f; k[15] = (float)(f >> 24) / 255.0f;
        k[8] = 0; k[9] = 0; k[10] = 0; k[11] = 1;
    }
    float bias[4] = { 0.53125f, 0.0f, target_w / 2.0f, target_h / 2.0f };
    float misc[4] = { (float)d->state.alpha_ref, (float)mode, (float)d->state.alpha_test, (d->state.shadow_func == 0x204) ? 1.0f : 0.0f };
    float wide[4] = { 1, 1, 1, 1 };
#ifdef XBR_NOSHADOW
    misc[3] = 0.0f;
#endif

    uint32_t off, cnt;
    if (d->mesh == XB_MESH_INLINE) {
        glBindBuffer(GL_ARRAY_BUFFER, inline_m.vbo);
        glBufferSubData(GL_ARRAY_BUFFER, 0, (GLsizeiptr)(d->vtx_count * 4u), params + d->vtx_first);
    }
    if (list_for(d, m, &off, &cnt)) return -3;

    if (c_prog != P->id) { glUseProgram(P->id); c_prog = P->id; }
    if (!c_uv[kind] || diff_bytes(c_u[kind], u, sizeof u)) { glUniform4fv(P->c, CONSTANTS, u); memcpy(c_u[kind], u, sizeof u); }
    if (P->k >= 0 && (!c_uv[kind] || diff_bytes(c_k[kind], k, sizeof k))) { glUniform4fv(P->k, 4, k); memcpy(c_k[kind], k, sizeof k); }
    if (!c_uv[kind] || diff_bytes(c_b[kind], bias, sizeof bias)) { glUniform4fv(P->bias, 1, bias); memcpy(c_b[kind], bias, sizeof bias); }
    if (!c_uv[kind] || diff_bytes(c_m[kind], misc, sizeof misc)) { glUniform4fv(P->misc, 1, misc); memcpy(c_m[kind], misc, sizeof misc); }
    if (!c_uv[kind] || diff_bytes(c_w[kind], wide, sizeof wide)) { glUniform4fv(P->wide, 1, wide); memcpy(c_w[kind], wide, sizeof wide); }
    c_uv[kind] = 1;

    /* vertex layout: only when mesh or kind changed */
    if (c_mesh != m || c_kind != kind) {
        size_t stride = m->floats * 4u;
        unsigned want = 1u;                                 /* attribute 0 always */
        switch (kind) {
        case K_SMOOTH: want |= 0xEu; break;                 /* 1,2,3 */
        case K_RELIEF: want |= 0x1Eu; break;                /* 1,2,3,4 */
        case K_BLOB: case K_LOGOD: case K_FIXED: want |= 0x2u; break;
        case K_VEIL: want |= 0x6u; break;
        default: break;
        }
        for (int i = 0; i < 6; i++) {
            unsigned bit = 1u << i;
            if (c_attr_on == 0xFFFFFFFFu || ((c_attr_on ^ want) & bit)) { if (want & bit) glEnableVertexAttribArray(i); else glDisableVertexAttribArray(i); }
        }
        c_attr_on = want;
        set_attr(0, m->vbo, 3, stride, 0);
        switch (kind) {
        case K_SMOOTH: set_attr(1, m->attr, 3, 36, 0); set_attr(2, m->attr, 3, 36, 12); set_attr(3, m->attr, 3, 36, 24); break;
        case K_RELIEF: set_attr(4, m->attr, 2, 44, 0); set_attr(1, m->attr, 3, 44, 8); set_attr(2, m->attr, 3, 44, 20); set_attr(3, m->attr, 3, 44, 32); break;
        case K_BLOB: set_attr(1, deformed_vbo, 4, 16, 0); break;
        case K_VEIL: set_attr(1, m->vbo, 2, stride, 12); set_attr(2, m->vbo, 2, stride, 20); break;
        case K_LOGOD: case K_FIXED: set_attr(1, m->vbo, 2, stride, 12); break;
        default: break;
        }
        c_mesh = m; c_kind = kind;
    }
    /* textures */
    switch (kind) {
    case K_SMOOTH: bind_tex(0, d->tex[stages[0]], smp_clamped, 1); bind_tex(1, d->tex[stages[1]], smp_nearest, 0); break;
    case K_RELIEF: bind_tex(0, d->tex[stages[0]], smp_repeated, 0); bind_tex(1, d->tex[stages[1]], smp_clamped, 1); bind_tex(2, d->tex[stages[2]], smp_nearest, 0); break;
    case K_BLOB: case K_DROP: bind_tex(0, d->tex[stages[0]], smp_clamped, 1); break;
    case K_VEIL:
        bind_tex(0, d->tex[stages[0]], smp_clamped, 0);
        for (int i = 1; i < 4; i++) bind_tex(i, d->tex[stages[i]], smp_repeated, 0);
        break;
    case K_FIXED: bind_tex(0, d->tex[stages[0]], smp_nearest, 0); break;
    default: break;
    }

    /* render state (each call only when the value changes) */
    const xb_render_state *st = &d->state;
    int dt = st->depth_test ? 1 : 0, df = (int)(0x200u + (st->depth_func & 7u)), dm = (dt && st->depth_write) ? 1 : 0;
    if (c_dt != dt) { if (dt) glEnable(GL_DEPTH_TEST); else glDisable(GL_DEPTH_TEST); c_dt = dt; }
    if (dt && c_df != df) { glDepthFunc((GLenum)df); c_df = df; }
    if (c_dm != dm) { glDepthMask(dm ? GL_TRUE : GL_FALSE); c_dm = dm; }
    int bl = st->blend ? 1 : 0;
    if (c_bl != bl) { if (bl) glEnable(GL_BLEND); else glDisable(GL_BLEND); c_bl = bl; }
    if (bl && (c_bs != (int)st->blend_src || c_bd != (int)st->blend_dst)) { glBlendFunc(st->blend_src, st->blend_dst); c_bs = (int)st->blend_src; c_bd = (int)st->blend_dst; }
    int cm = st->colour_mask ? 1 : 0;
    if (c_cm != cm) { glColorMask(cm, cm, cm, cm); c_cm = cm; }
    int cu = st->cull ? 1 : 0, cf = st->cull_face == 0x404 ? 1 : 0;
    if (c_cu != cu) { if (cu) { glEnable(GL_CULL_FACE); glFrontFace(XBR_FRONT_FACE); } else glDisable(GL_CULL_FACE); c_cu = cu; }
    if (cu && c_cf != cf) { glCullFace(cf ? GL_FRONT : GL_BACK); c_cf = cf; }
    int po = kind == K_LIGHT ? 1 : 0;
    if (c_po != po) { if (po) { glEnable(GL_POLYGON_OFFSET_FILL); glPolygonOffset(4.0f, 10.0f); } else glDisable(GL_POLYGON_OFFSET_FILL); c_po = po; }

    glDrawElements(GL_TRIANGLES, (GLsizei)cnt, GL_UNSIGNED_SHORT, (const void *)(uintptr_t)off);
    return 0;
}

static void begin_group(int color, int zeta, int first, int clear_depth_now)
{
    glBindFramebuffer(GL_FRAMEBUFFER, fbo_for(color, zeta));
    glViewport(0, 0, surf[zeta].w, surf[zeta].h);
    glDisable(GL_SCISSOR_TEST);
    last_fbo_of[zeta] = fbo_for(color, zeta);
    if (first || clear_depth_now) {
        glDepthMask(GL_TRUE); c_dm = -1; glClearDepthf(1.0f);
        GLbitfield bits = GL_DEPTH_BUFFER_BIT;
        if (first && color) {
            glColorMask(1, 1, 1, 1); c_cm = -1;
            if (color == XB_SURF_FX_A || color == XB_SURF_FX_B) glClearColor(1, 0, 0, 1); else glClearColor(0, 0, 0, 1);
            bits |= GL_COLOR_BUFFER_BIT;
        }
        glClear(bits);
    }
}

enum { F_ONLY_LOGO = 1, F_NO_LOGO = 2, F_NO_LIGHT = 4 };

/* replays one frame's draw list; eye 1 draws into the right-eye surface */
static void exec(const xb_frame_out *out, int eye, unsigned filter)
{
    uint8_t begun[XB_SURFACES + 2]; memset(begun, 0, sizeof begun);
    int scr = eye ? SURF_SCREEN_R : XB_SURF_SCREEN, scr_z = eye ? SURF_SCREEN_R_DEPTH : XB_SURF_SCREEN_DEPTH;
    int cur_color = -1, cur_zeta = -1, cleared = !out->clear_depth, logo_pending = 0;
    for (uint32_t i = 0; i < out->draw_count; i++) {
        const xb_draw *d = &out->draws[i];
        if (d->color == XB_SURF_DISPLAY || d->what == XB_DRAW_PRESENT) continue;
        if (!surf[d->zeta].depth) continue;
        int is_logo = d->color == XB_SURF_LOGO_TARGET;
        if ((filter & F_ONLY_LOGO) && !is_logo) continue;
        if ((filter & F_NO_LOGO) && is_logo) continue;
        if ((filter & F_NO_LIGHT) && d->step == XB_STEP_U1) continue;
        int color = d->color == XB_SURF_SCREEN ? scr : d->color;
        int zeta = d->zeta == XB_SURF_SCREEN_DEPTH ? scr_z : d->zeta;
        int clear_now = d->color == XB_SURF_SCREEN && d->step == XB_STEP_D3 && !cleared;
        if (color != cur_color || zeta != cur_zeta || clear_now) {
            if (logo_pending) {   /* logo_render_to_texture: target -> texture */
                glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_for(XB_SURF_LOGO_TARGET, XB_SURF_LOGO_DEPTH));
                glBindFramebuffer(GL_DRAW_FRAMEBUFFER, logo_copy_fbo);
                glBlitFramebuffer(0, 0, 1024, 1024, 0, 0, 1024, 1024, GL_COLOR_BUFFER_BIT, GL_NEAREST);
                logo_pending = 0;
            }
            int first = !begun[zeta]; begun[zeta] = 1;
            begin_group(color, zeta, first, clear_now);
            cur_color = color; cur_zeta = zeta;
        }
        if (clear_now) cleared = 1;
        if (!draw_one(d, surf[zeta].w, surf[zeta].h) && is_logo) logo_pending = 1;
    }
    if (logo_pending) {
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo_for(XB_SURF_LOGO_TARGET, XB_SURF_LOGO_DEPTH));
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, logo_copy_fbo);
        glBlitFramebuffer(0, 0, 1024, 1024, 0, 0, 1024, 1024, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    if (!(filter & F_ONLY_LOGO) && !begun[scr_z]) begin_group(scr, scr_z, 1, 1);
    /* depth is never read again: tell the tiled GPU not to store it */
    for (int z = 0; z < XB_SURFACES + 2; z++) {
        if (!begun[z] || !surf[z].rb || !last_fbo_of[z]) continue;
        const GLenum att = GL_DEPTH_ATTACHMENT;
        glBindFramebuffer(GL_FRAMEBUFFER, last_fbo_of[z]);
        glInvalidateFramebuffer(GL_FRAMEBUFFER, 1, &att);
    }
}

/* h > 0: square pixels, 4:3, h rows (call before xbr_init). h == 0: the console's 1280x480 */
void xbr_set_resolution(int h)
{
    if (h <= 0) { scr_w = 1280; scr_h = 480; scr_legacy = 1; return; }
    if (h < 120) h = 120;
    if (h > 2160) h = 2160;
    scr_h = h; scr_w = ((h * 4 / 3) + 1) & ~1; scr_legacy = 0;
}
void xbr_screen_size(int *w, int *h) { *w = scr_w; *h = scr_h; }
void xbr_set_stereo(float ratio, float hand) { st_ratio = ratio; st_hand = hand < 0 ? -1.0f : 1.0f; }
float xbr_eye_shift(void) { return st_shift; }
int xbr_stereo_active(void) { return st_active; }

void xbr_render(uint32_t tick_ms)
{
    if (!first_tick_set) { first_tick_set = 1; start_tick = tick_ms; }
    if (!done) {
        int rc = xb_advance(S, tick_ms);
        if (rc == XB_DONE) done = 1;
        else if (rc < 0) { LOG("xb_advance %d", rc); return; }
    }
    glBindVertexArray(vao); cache_reset();
    glBindBuffer(GL_ARRAY_BUFFER, deformed_vbo);
    { static float def[XB_BLOB_VERTICES][4];
      xb_blob_deformed(S, def);
      glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof def, def); }

    xb_frame_out out; memset(&out, 0, sizeof out);
    out.draws = draws; out.draw_cap = XB_FRAME_DRAWS_MAX; out.params = params; out.param_cap = XB_FRAME_PARAMS_MAX;

    xb_camera cam; int have_cam = st_ratio > 0.0f && xb_camera_at(S, xb_time(S), &cam) == XB_OK && cam.chamber_on;
    st_active = 0; st_shift = 0.0f;
    if (have_cam) {
        float f[3] = { cam.target[0] - cam.eye[0], cam.target[1] - cam.eye[1], cam.target[2] - cam.eye[2] };
        float dist = __builtin_sqrtf(f[0] * f[0] + f[1] * f[1] + f[2] * f[2]);
        float r[3] = { f[1] * cam.up[2] - f[2] * cam.up[1], f[2] * cam.up[0] - f[0] * cam.up[2], f[0] * cam.up[1] - f[1] * cam.up[0] };
        float rl = __builtin_sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
        if (dist > 1e-3f && rl > 1e-6f) {
            /* The logo texture is only looked at after the chamber is gone, so while the chamber is on it is
             * refreshed every 8th frame (the plain frame is the only source of its draws). */
            if ((stereo_frames++ & 7u) == 0) {
                if (xb_frame(S, &out) != XB_OK) { LOG("xb_frame failed"); return; }
                exec(&out, 0, F_ONLY_LOGO);
            }
            float base = st_ratio * dist * st_hand / rl;      /* r scaled to the baseline */
            for (int e = 0; e < 2; e++) {
                float o = (e ? 0.5f : -0.5f) * base;
                float eye[3] = { cam.eye[0] + r[0] * o, cam.eye[1] + r[1] * o, cam.eye[2] + r[2] * o };
                float tgt[3] = { cam.target[0] + r[0] * o, cam.target[1] + r[1] * o, cam.target[2] + r[2] * o };
                xb_frame_out eo; memset(&eo, 0, sizeof eo);
                eo.draws = draws; eo.draw_cap = XB_FRAME_DRAWS_MAX; eo.params = params; eo.param_cap = XB_FRAME_PARAMS_MAX;
                if (xb_frame_from(S, eye, tgt, cam.up, &eo) != XB_OK) { LOG("xb_frame_from failed"); return; }
                exec(&eo, e, F_NO_LOGO | (e ? F_NO_LIGHT : 0));   /* light views do not depend on the camera */
            }
            st_active = 1;
            st_shift = 0.5f * st_ratio * cam.proj[0];          /* picture half-widths: convergence on the blob */
        }
    }
    if (!st_active) {
        stereo_frames = 0;                                     /* the next stereo frame refreshes the logo first */
        if (xb_frame(S, &out) != XB_OK) { LOG("xb_frame failed"); return; }
        exec(&out, 0, 0);
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
}

/* Starts the intro over from t=0 (the core is re-initialised; GL resources are static data and stay).
 * The next xbr_render() tick is taken relative to the new start. */
void xbr_restart(void)
{
    xb_config cfg; memset(&cfg, 0, sizeof cfg);
    if (xb_init(S, pack_copy, pack_bytes, &cfg) != XB_OK) { LOG("xbr_restart: xb_init failed"); return; }
    done = 0; first_tick_set = 0; stereo_frames = 0; st_active = 0; st_shift = 0.0f;
}

int xbr_done(void) { return done; }
float xbr_time(void) { return xb_time(S); }

/* Draws the picture into a viewport of the currently bound framebuffer.
 * cx, cy, hw, hh: NDC box (centre and half size), rot: radians, asp: viewport w/h in pixels. */
static int pm_r = 1, pm_g = 1, pm_b = 1, pm_gray;
void xbr_present_mask(int r, int g, int b) { pm_r = r; pm_g = g; pm_b = b; }
void xbr_present_gray(int on) { pm_gray = on; }

void xbr_present(int eye, float cx, float cy, float hw, float hh, float rot, float asp, float fade)
{
    glBindVertexArray(empty_vao);
    glDisable(GL_DEPTH_TEST); glDisable(GL_BLEND); glDisable(GL_CULL_FACE); glDisable(GL_POLYGON_OFFSET_FILL);
    glColorMask(pm_r, pm_g, pm_b, 1);
    glUseProgram(present_prog.id);
    glUniform4f(pr_box, cx, cy, hw, hh);
    glUniform2f(pr_rot, __builtin_sinf(rot), __builtin_cosf(rot));
    glUniform1f(pr_asp, asp); glUniform1f(pr_fade, fade);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, surf[(eye && st_active) ? SURF_SCREEN_R : XB_SURF_SCREEN].tex);
    glBindSampler(0, scr_legacy ? smp_nearest : smp_clamped);
    glUniform1i(pr_screen, 0);
    glUniform1f(pr_legacy, scr_legacy ? 1.0f : 0.0f);
    glUniform1f(pr_gray, pm_gray ? 1.0f : 0.0f);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

/* host/testing: read the surface as RGBA rows, row 0 = top of the picture */
void xbr_read_screen(uint8_t *rgba, int eye)
{
    glBindFramebuffer(GL_FRAMEBUFFER, eye ? fbo_for(SURF_SCREEN_R, SURF_SCREEN_R_DEPTH) : fbo_for(XB_SURF_SCREEN, XB_SURF_SCREEN_DEPTH));
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, scr_w, scr_h, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
}
