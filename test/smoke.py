#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Automated tests.  Needs: make x86 tools pack (the Makefile's `test` target does it).  Software GL is enough:
    EGL_PLATFORM=surfaceless LIBGL_ALWAYS_SOFTWARE=1 python3 test/smoke.py
Checks the renderer on real frames, the stereo geometry, the LD_PRELOAD path, the sound (bit-exact against the
core), and the ELF patcher on a synthetic binary (no vendor files needed)."""
import os, re, struct, subprocess, sys, tempfile, shutil
import numpy as np
from PIL import Image

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT = os.path.join(ROOT, 'out')
env = dict(os.environ, EGL_PLATFORM=os.environ.get('EGL_PLATFORM', 'surfaceless'), LIBGL_ALWAYS_SOFTWARE='1')
fails, passes = [], 0

def check(name, ok, detail=''):
    global passes
    if ok:
        passes += 1; print(f'  ok    {name}')
    else:
        fails.append(name); print(f'  FAIL  {name} {detail}')

def run(cmd, **kw):
    return subprocess.run(cmd, capture_output=True, text=True, env=kw.pop('env', env), **kw)

def need(path):
    if not os.path.exists(path):
        sys.exit(f'missing {path}: run `make x86 tools pack` first')
    return path

pack = need(os.path.join(OUT, 'xboot.pak'))
host = need(os.path.join(OUT, 'host_xbr')); fake = need(os.path.join(OUT, 'fake_app'))
lib = need(os.path.join(OUT, 'libxboot_x86.so')); aref = need(os.path.join(OUT, 'audio_ref'))
tmp = tempfile.mkdtemp()

print('renderer: frames of the real intro')
r = run([host, pack, tmp, '1.0', '3.5', '6.2', '7.9'], env=dict(env, XBR_RES='240', XBR_RATIO='0.06'))
shift = float(re.search(r'stereo=1 shift=([\d.]+)', r.stderr).group(1)) if 'stereo=1' in r.stderr else None
def load(n): return np.asarray(Image.open(os.path.join(tmp, n)).convert('RGB'), float)
L, R = load('t03.50_L.ppm'), load('t03.50_R.ppm')
check('stereo frames were produced', shift is not None and os.path.exists(os.path.join(tmp, 't03.50_R.ppm')))
m = L.mean((0, 1)); check('chamber is green and lit (t=3.5)', m[1] > m[0] * 1.5 and m[1] > m[2] * 1.5 and m.mean() > 15, f'mean rgb {m}')
check('first frame is mostly dark (t=1.0)', load('t01.00_L.ppm').mean() < 40)
fin = load('t07.90.ppm'); g = ((fin[..., 1] > 120) & (fin[..., 1] > fin[..., 0] * 1.3) & (fin[..., 1] > fin[..., 2] * 1.5)).mean()
check('final logo frame has the green X / lettering (t=7.9)', 0.002 < g < 0.2, f'green fraction {g:.4f}')

print('stereo geometry')
def centroid(a):
    lum = a.sum(2); ys, xs = np.nonzero(lum > np.percentile(lum, 99.7)); return xs.mean(), ys.mean()
(lx, ly), (rx, ry) = centroid(L), centroid(R)
expect = 2 * shift * L.shape[1] / 2
check('blob is right of centre in the left eye and left in the right', lx > rx, f'{lx:.1f} vs {rx:.1f}')
check('eye separation matches the convergence maths', abs((lx - rx) - expect) < 0.12 * expect + 1, f'{lx - rx:.1f} px, expected {expect:.1f}')
check('no vertical disparity', abs(ly - ry) < 1.0, f'{ly - ry:.2f}')

print('LD_PRELOAD path (stand-in for vr_bootanimation)')
wav = os.path.join(tmp, 'a.wav')
penv = dict(env, LD_PRELOAD=lib, XBOOT_PACK=pack, XBOOT_RES='240', XBOOT_AUDIO_WAV=wav)
r = run([fake, '4'], env=penv, cwd=tmp)                 # the stand-in writes fake_out.ppm into cwd
img_path = os.path.join(tmp, 'fake_out.ppm')
img = np.asarray(Image.open(img_path).convert('RGB')) if os.path.exists(img_path) else None
check('library started and drew stereo', '[stereo]' in r.stderr, r.stderr[-300:])
dropped = re.findall(r'stock draws dropped (\d+)', r.stderr)
check("the stock app's draw calls are dropped", bool(dropped) and int(dropped[-1]) > 0)
check("the stock app's clear colour does not reach the surface",
      img is not None and tuple(img[5, 5]) == (0, 0, 0) and tuple(img[-5, -5]) == (0, 0, 0))

if img is not None:
    half = img.shape[1] // 2
    def blob_x(a):
        lum = a.sum(2).astype(float); ys, xs = np.nonzero(lum > np.percentile(lum, 99.7)); return xs.mean()
    lx_, rx_ = blob_x(img[:, :half]), blob_x(img[:, half:])
    check("the shim keeps the stereo handedness (blob sits right of centre in the left eye's half)", lx_ > rx_ + 4, f'left eye x={lx_:.1f}, right eye x={rx_:.1f}')

print('sound: bit-exact against the core')
subprocess.run([aref, pack, os.path.join(tmp, 'ref.raw'), '240000'], check=True)
ref = np.frombuffer(open(os.path.join(tmp, 'ref.raw'), 'rb').read(), '<i2')
rec = np.frombuffer(open(wav, 'rb').read()[44:], '<i2') if os.path.exists(wav) else np.zeros(0, '<i2')
n = min(len(rec), len(ref))
check('recorded at least 2 s', n / 2 / 48000 >= 2.0, f'{n / 2 / 48000:.2f} s')
check('identical to the core output, sample for sample', n > 0 and np.array_equal(rec[:n], ref[:n]))
check('not silent, not clipping', 0.05 < np.abs(rec).max() / 32768 < 0.99)
wav2 = os.path.join(tmp, 'b.wav')
run([fake, '5'], env=dict(penv, XBOOT_AUDIO_WAV=wav2, XBOOT_AUDIO_DELAY_MS='1800', XBOOT_AUDIO_SYNC='0'), cwd=tmp)
late = np.frombuffer(open(wav2, 'rb').read()[44:], '<i2') if os.path.exists(wav2) else np.zeros(0, '<i2')
start = next((s for s in range(int(1.7 * 48000), int(2.9 * 48000)) if len(late) > 4000 and np.array_equal(ref[s * 2:s * 2 + 4000], late[:4000])), None)
check('a device that opens late is fast-forwarded to the right moment', start is not None)
if start is not None:
    k = min(len(late), len(ref) - start * 2)
    check('...and then stays exact', np.array_equal(late[:k], ref[start * 2:start * 2 + k]))

print('audio sync at boot (the audio service comes up 1.5 s late)')
for mode, name, want in (('1', 'wait', 'starting the intro'), ('2', 'restart', 'restarting the intro')):
    w = os.path.join(tmp, f'sync{mode}.wav')
    r = run([fake, '5'], env=dict(penv, XBOOT_AUDIO_WAV=w, XBOOT_AUDIO_DELAY_MS='1500', XBOOT_AUDIO_SYNC=mode), cwd=tmp)
    d = np.frombuffer(open(w, 'rb').read()[44:], '<i2') if os.path.exists(w) else np.zeros(0, '<i2')
    k = min(len(d), len(ref))
    check(f'{name}: the sound starts from its very first sample', k > 48000 and np.array_equal(d[:k], ref[:k]), f'{k / 2 / 48000:.2f} s')
    check(f'{name}: the intro was (re)started when the audio was ready', want in r.stderr, r.stderr[-300:])
    if mode == '1':
        check('wait: the stock animation was left alone meanwhile', 'waiting for the audio service' in r.stderr)

print('while waiting for the audio: black, and the intro is not cut off')
import time
def timed(secs, **kw):
    t = time.time(); r = run([fake, str(secs)], env=dict(penv, **kw), cwd=tmp); return time.time() - t, r
for name, extra, corner in (('black (default)', {}, (0, 0, 0)), ('the stock animation with wait_screen 1', {'XBOOT_WAIT_SCREEN': '1'}, (255, 0, 255))):
    timed(2, XBOOT_AUDIO_DELAY_MS='4000', XBOOT_AUDIO_SYNC='1', XBOOT_AUDIO_WAV=os.path.join(tmp, 'wait.wav'), **extra)
    p = os.path.join(tmp, 'fake_out.ppm'); im = np.asarray(Image.open(p).convert('RGB')) if os.path.exists(p) else None
    check(f'screen while waiting: {name}', im is not None and tuple(im[5, 5]) == corner, str(None if im is None else im[5, 5]))
lived, r = timed(1, XBOOT_FINISH_MS='4000', XBOOT_AUDIO_WAV=os.path.join(tmp, 'hold.wav'))
d = np.frombuffer(open(os.path.join(tmp, 'hold.wav'), 'rb').read()[44:], '<i2')
check("the stock loop is held until the intro has played (it wanted to leave after 1 s)", lived > 3.8 and 'holding the boot animation' in r.stderr, f'{lived:.1f} s')
check('...and the sound plays on through the hold, exact', len(d) / 2 / 48000 > 3.5 and np.array_equal(d[:min(len(d), len(ref))], ref[:min(len(d), len(ref))]))
lived0, _ = timed(1, XBOOT_FINISH_MS='0', XBOOT_AUDIO_WAV=os.path.join(tmp, 'nohold.wav'))
check('finish_ms=0 lets the stock loop leave when it wants', lived0 < 2.5, f'{lived0:.1f} s')

print('desktop defaults: nothing waits, nothing holds (the window must stay usable)')
lived_d, r = timed(1, XBOOT_AUDIO_DELAY_MS='3000', XBOOT_AUDIO_WAV=os.path.join(tmp, 'dd.wav'))
check('the app can leave when it wants and nothing waits for the audio', lived_d < 2.5 and 'holding the boot animation' not in r.stderr and 'waiting for the audio' not in r.stderr, f'{lived_d:.1f} s')

print('desktop sound through PulseAudio (a stand-in server that fails its first two opens)')
fp = os.path.join(OUT, 'fakepulse'); pr = os.path.join(tmp, 'pulse.raw')
penv2 = {k: v for k, v in penv.items() if k != 'XBOOT_AUDIO_WAV'}
penv2.update(LD_LIBRARY_PATH=fp + ':' + os.environ.get('LD_LIBRARY_PATH', ''), FAKE_PULSE_OUT=pr, FAKE_PULSE_FAIL_FIRST='2')
r = run([fake, '3'], env=penv2, cwd=tmp)
spec = open(pr + '.spec').read().split() if os.path.exists(pr + '.spec') else []
check('asks for S16LE, 48 kHz, stereo and a 50 ms buffer', spec == ['3', '48000', '2', '9600'], str(spec))
check('retries until the server is up', 'retrying' in r.stderr)
dp = np.frombuffer(open(pr, 'rb').read(), '<i2') if os.path.exists(pr) else np.zeros(0, '<i2')
st = next((x for x in range(0, int(2.5 * 48000)) if len(dp) > 4000 and np.array_equal(ref[x * 2:x * 2 + 4000], dp[:4000])), None)
kk = min(len(dp), len(ref) - (st or 0) * 2)
check('what it plays is the core output, exact', st is not None and np.array_equal(dp[:kk], ref[st * 2:st * 2 + kk]), f'{len(dp) / 2 / 48000:.2f} s, start {st}')

print('preview modes and the launcher')
def shot(**kw):
    run([fake, '4'], env=dict(penv, XBOOT_AUDIO='0', **kw), cwd=tmp)
    return np.asarray(Image.open(os.path.join(tmp, 'fake_out.ppm')).convert('RGB')).astype(int)
sbs, mono, ana = shot(), shot(XBOOT_PREVIEW='1'), shot(XBOOT_PREVIEW='2')
H, W = sbs.shape[:2]
check('headset layout: the seam between the two eyes is empty', sbs[:, W // 2 - 4:W // 2 + 4].max() < 12)
check('mono: one picture in the middle, empty edges', mono[H // 2 - 100:H // 2 + 100, W // 2 - 100:W // 2 + 100].mean() > 8 and mono[:, :40].max() < 5)
check('anaglyph: red from the left eye, cyan (G == B) from the right', np.array_equal(ana[..., 1], ana[..., 2]) and not np.array_equal(ana[..., 0], ana[..., 1]))
pv = subprocess.run(['sh', os.path.join(ROOT, 'tools', 'preview.sh'), '--mono', '--res', '240', '--no-audio', '--', os.path.relpath(fake, tmp), '2'],
                    capture_output=True, text=True, env=env, cwd=tmp)
im = np.asarray(Image.open(os.path.join(tmp, 'fake_out.ppm')).convert('RGB')).astype(int) if os.path.exists(os.path.join(tmp, 'fake_out.ppm')) else None
check('tools/preview.sh runs a command from its own directory with the intro in place', pv.returncode == 0 and im is not None and tuple(im[5, 5]) == (0, 0, 0), pv.stderr[-200:])

print('restart equals a fresh run')
A_, B_ = os.path.join(tmp, 'fresh'), os.path.join(tmp, 'restarted'); os.makedirs(A_); os.makedirs(B_)
renv = dict(env, XBR_RES='240', XBR_RATIO='0.06')
run([host, pack, A_, '1.0', '3.5', '6.2', '7.9'], env=renv); run([host, pack, B_, '6.0', 'r', '1.0', '3.5', '6.2', '7.9'], env=renv)
same = [np.array_equal(np.asarray(Image.open(os.path.join(A_, f))), np.asarray(Image.open(os.path.join(B_, f)))) for f in sorted(os.listdir(A_))]
check('frames after xbr_restart() are identical to a fresh run (stereo, flat, logo)', len(same) >= 6 and all(same), f'{sum(same)}/{len(same)}')

print('ELF patcher on a synthetic binary')
zig = [sys.executable, '-m', 'ziglang', 'cc', '-target', 'aarch64-linux-android', '-w']
if run(zig + ['--version']).returncode != 0:
    print('  skip  ziglang not available')
else:
    d = os.path.join(tmp, 'elf'); os.makedirs(d)
    def stub(name, soname):
        open(f'{d}/{name}.c', 'w').write(f'void {name}_f(void);void {name}_f(void){{}}\n')
        subprocess.run(zig + ['-shared', '-fPIC', '-nostdlib', f'-Wl,-soname,{soname}', '-o', f'{d}/{name}.so', f'{d}/{name}.c'], check=True)
    stub('egl', 'libEGL.so'); stub('gles', 'libGLESv3.so'); stub('fw', 'vendor.meta.hardware.fwupdate-V1-ndk.so')
    open(f'{d}/m.c', 'w').write('void egl_f(void);void gles_f(void);void fw_f(void);void m(void){egl_f();gles_f();fw_f();}\n')
    subprocess.run(zig + ['-shared', '-fPIC', '-nostdlib', '-Wl,--no-as-needed', '-o', f'{d}/fake_stock', f'{d}/m.c', f'{d}/egl.so', f'{d}/gles.so', f'{d}/fw.so'], check=True)
    p = run([sys.executable, os.path.join(ROOT, 'tools', 'patch_needed.py'), f'{d}/fake_stock', f'{d}/patched'])
    def needed(f):
        return re.findall(r'NEEDED\)\s+Shared library: \[(.*?)\]', run(['readelf', '-d', f]).stdout)
    a, b = needed(f'{d}/fake_stock'), needed(f'{d}/patched')
    victim = 'vendor.meta.hardware.fwupdate-V1-ndk.so'
    check('patcher ran', p.returncode == 0, p.stderr[-200:])
    check('libxboot.so is the first dependency', b[:1] == ['libxboot.so'], str(b))
    check('the displaced dependency is the only one replaced', len(a) == len(b) and set(b) == (set(a) - {victim}) | {'libxboot.so'}, str((a, b)))
    s1, s2 = open(f'{d}/fake_stock', 'rb').read(), open(f'{d}/patched', 'rb').read()
    check('same size, only a few bytes differ', len(s1) == len(s2) and sum(x != y for x, y in zip(s1, s2)) < 40)

shutil.rmtree(tmp, ignore_errors=True)
print(f'\n{passes} passed, {len(fails)} failed')
sys.exit(1 if fails else 0)
