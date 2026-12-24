"""drive.py TAG [ENV=V ...]: a headless real-clock run at the user's settings (7680x2160, 32:9, unlimited, vsync off, shadows very high and
very soft) from boot into level 2 (Just Chillin'), driven by its pictures, then two measured stretches: STILL frames standing at the start,
WALK frames walking up the stick. Saves pf_TAG.png (the pictures at the map, the level, after the still and after the walk) and prints the
vertical blank at each stretch's start for the profile reader."""
import os, sys, time, shutil, subprocess
from PIL import Image, ImageChops, ImageStat

S = os.path.dirname(os.path.abspath(__file__))
L = S + r'\out'
os.makedirs(L, exist_ok=True)
tag, envs = sys.argv[1], sys.argv[2:]
for p in ('shots', 'save'):
    shutil.rmtree(os.path.join(L, p), ignore_errors=True)
for p in ('live', 'live.at'):
    if os.path.exists(os.path.join(L, p)): os.remove(os.path.join(L, p))
shutil.copytree(os.environ.get('SAVE', S + r'\..\..\data\saves') + r'\ContentData.bin', L + r'\save\ContentData.bin')
open(L + r'\live', 'w').close()
env = dict(os.environ, XB_SAVE_DIR=L + r'\save', XB_LIVE=L + r'\live', XB_LIVE_AT='300', XB_SHOT_DIR=L + r'\shots')
for e in envs:
    k, v = e.split('=', 1)
    env[k] = v
size = os.environ.get('SIZE', '1920x540')   # the route's size; MEASURE the stretches' (a live size line)
measure = os.environ.get('MEASURE', '7680x2160')
proc = subprocess.Popen(['cmd', '/c', S + r'\run4.cmd', '--size', size, '--aspect', '32:9', '--field-of-view', '100', '--hud-layout',
                         'edges', '--fxaa', 'off', '--bloom', 'on', '--depth-of-field', 'off', '--frame-rate', 'unlimited', '--vsync', 'off',
                         '--shadow-quality', 'very-high', '--shadow-softness', 'very-soft', '--even-step', os.environ.get('EVEN', 'on'), '--log', L + rf'\run_{tag}.log']
                        + os.environ.get('RUNARGS', '').split(), env=env, stdout=open(L + r'\out.txt', 'w'), stderr=subprocess.STDOUT)
refs = {n: Image.open(rf'{S}\refs\{n}.png').convert('RGB').resize((64, 36)) for n in ('loading', 'title', 'tiploading', 'menu', 'notice', 'map', 'board', 'wmap')}
last = None


def at():
    try: return max(int(n[5:10]) for n in os.listdir(L + r'\shots') if n.startswith('live_') and n.endswith('.bmp'))
    except Exception: return None


def step(line):
    """one live step; the picture where the run waits next"""
    global last
    if line is not None:
        for _ in range(100):   # the run reads the file at the same time now and then
            try:
                with open(L + r'\live', 'a') as f: f.write(line + '\n')
                break
            except PermissionError: time.sleep(0.05)
    for _ in range(4800):
        a = at()
        if a is not None and a != last: break
        if proc.poll() is not None: sys.exit('the run ended')
        time.sleep(0.25)
    last = a
    time.sleep(0.5)
    for _ in range(40):
        try:
            im = Image.open(rf'{L}\shots\live_{a:05d}.bmp').convert('RGB')
            if '--stereo sbs' in os.environ.get('RUNARGS', ''): im.save(L + rf'\raw_{tag}.png'); im = im.crop((0, 0, im.width // 2, im.height)).resize(im.size)   # side by side: the left eye's half, the whole picture's shape again; the last whole frame kept
            if im.width * 9 < im.height * 17: c = Image.new('RGB', (1920, 540)); c.paste(im.resize((960, 540)), (480, 0)); im = c   # --aspect 16:9: the picture alone, put in the middle
            im = im.resize((1920, 540))
            break
        except Exception: time.sleep(0.25)
    return a, im


def kind(im):
    w, h = im.size
    c = im.crop((w // 4, 0, 3 * w // 4, h)).resize((64, 36))
    d = {n: sum(ImageStat.Stat(ImageChops.difference(c, r)).mean) for n, r in refs.items()}
    n = min(d, key=d.get)
    return n if d[n] < 60 else 'other', d[n]


def card(im):
    """the tutorial card: the picture's middle mostly bright yellow"""
    w, h = im.size
    r, g, b = ImageStat.Stat(im.crop((w // 4, 0, 3 * w // 4, h))).mean
    return r > 160 and g > 140 and b < 90


def near(im, ref):
    """the mean difference of two pictures as kind() measures it"""
    w, h = im.size
    c = im.crop((w // 4, 0, 3 * w // 4, h)).resize((64, 36))
    w, h = ref.size
    r = ref.crop((w // 4, 0, 3 * w // 4, h)).resize((64, 36))
    return sum(ImageStat.Stat(ImageChops.difference(c, r)).mean)


def run_log_vblank():
    try:
        t = open(L + rf'\run_{tag}.log', errors='replace').read().splitlines()
    except Exception: return None
    for ln in reversed(t):
        if ln.startswith('d3d frames:') or ' v' in ln[:40]:
            return ln[:120]
    return None


f, im = step(None)
state, t0, pics = 'boot', time.time(), []
STILL, WALK = int(os.environ.get('STILL', '2400')), int(os.environ.get('WALK', '2400'))
while time.time() - t0 < 1500:
    k, dist = kind(im)
    print(f, state, k, round(dist), flush=True)
    if state == 'boot':
        if k == 'title': f, im = step('60|START@3'); state = 'title'; continue
        f, im = step('300|' if k == 'notice' and f < 4800 else '60|'); continue
    if state == 'title':
        if k == 'menu': f, im = step('120|'); state = 'menu'; continue
        if k == 'title': f, im = step('60|START@3'); continue
        f, im = step('60|'); continue
    if state == 'menu':
        if k == 'menu' and not os.path.exists(L + rf'\menu_{tag}.png'): im.save(L + rf'\menu_{tag}.png')
        if k == 'menu': f, im = step('60|A@3'); state = 'load'; continue
        f, im = step('60|'); continue
    if state == 'load':
        if k in ('menu',): f, im = step('60|A@3'); continue
        if k in ('loading', 'tiploading', 'notice'): f, im = step('60|'); continue
        state = 'hub'
        f, im = step('240|'); continue
    if state == 'hub' and os.environ.get('HUBSTAND'):   # HUBSTAND=n: walk up to the console for n frames, then stand 600 frames (no B): the prompt
        f, im = step('60|LSUP@3+%s' % os.environ['HUBSTAND']); print('walked to', f, flush=True)
        f, im = step('600|'); pics.append(im); print('stood to', f, flush=True)
        break
    if state == 'hub':
        f, im = step('60|LSUP@3+56')   # +40 stopped short of the console's prompt now and then at real clock (2026-12-08)
        f, im = step('60|')
        f, im = step('900|B@3+6')
        for _ in range(2): f, im = step('600|')
        for _ in range(3):   # stopped short of the console (real clock, 2026-12-09): a little further up, and the prompt again
            if kind(im)[0] in ('map', 'wmap'): break
            print(f, 'hub again', round(kind(im)[1]), flush=True)
            f, im = step('60|LSUP@3+20'); f, im = step('60|'); f, im = step('900|B@3+6'); f, im = step('600|')
        pics.append(im); state = 'map'; continue
    if state == 'map':
        f, im = step('240|A@3+6'); f, im = step('240|')
        for _ in range(6):   # the world map's A not taken: again
            if kind(im)[0] != 'wmap': break
            print(f, 'map again', flush=True); f, im = step('240|A@3+6'); f, im = step('240|')
        for i, nd in enumerate(filter(None, os.environ.get('NODE', '').split(','))):
            f, im = step('120|%s@3+20' % nd); f, im = step('180|'); im.save(L + rf'\bd_{tag}_{i:02d}.png')
        if os.environ.get('BOARDONLY'): print('board only', flush=True); break   # NODE=LSLEFT etc.: another level than the board's first
        pics.append(im); board = im   # the board as this run shows it (the stored 'board' picture is matched at 163 now and then)
        f, im = step('120|A@3+6'); state = 'lload'; n = 0; continue
    if state == 'lload':
        n += 1
        if (k == 'board' or near(im, board) < 25) and n >= 2 and n < 12:   # the board's A not taken: again
            print(f, 'board again', round(near(im, board)), flush=True); f, im = step('60|A@3+6'); continue
        if k in ('loading', 'tiploading', 'notice', 'map') or n < 4: f, im = step('300|'); continue
        with open(L + r'\live', 'a') as f2: f2.write('size %s\n' % measure)
        f, im = step('600|'); pics.append(im)   # the level's opening
        if os.environ.get('HUDSEQ'):   # HUDSEQ=n: n steps of 12 frames walking (HUDDIR), each picture kept: the HUD's pop-ins as dots are eaten
            for i in range(4):
                if not card(im): break
                f, im = step('180|A@3+6')
            d = os.environ.get('HUDDIR', 'LSUP').split(',')
            for ln in filter(None, os.environ.get('PRE', '').split(';')): f, im = step(ln)   # PRE='600|;180|A@3+6': steps before the pictures
            for i in range(int(os.environ['HUDSEQ'])):
                if os.environ.get('HUDLOGAT') and i in range(*map(int, os.environ['HUDLOGAT'].split(','))): open(L + r'\live', 'a').write('hudlog 10\n')
                f, im = step('12|%s@0+12' % d[i * len(d) // int(os.environ['HUDSEQ'])]); im.save(L + rf'\hs_{tag}_{i:03d}.jpg', quality=92)
            print('hudseq end', f, flush=True)
            break
        print('still from', f, flush=True)
        f, im = step('%d|' % STILL); pics.append(im)
        for _ in range(4):   # the tutorial card comes up at the end of standing: "Continue" (A) before walking (2026-12-09: the walk measured the card)
            if not card(im): break
            print(f, 'card: continue', flush=True); f, im = step('180|A@3+6')
        print('walk from', f, flush=True)
        f, im = step('%d|LSUP@0+%d' % (WALK, WALK)); pics.append(im)
        print('end', f, flush=True)
        break
for _ in range(100):
    try:
        with open(L + r'\live', 'a') as f2: f2.write('quit\n')
        break
    except PermissionError: time.sleep(0.05)
try:
    proc.wait(120)
except subprocess.TimeoutExpired:   # stop this run's game by PID (found by its own log path), so a stuck run never keeps loading the PC
    q = "Get-CimInstance Win32_Process -Filter \"Name='pmga2.exe'\" | Where-Object { $_.CommandLine -like '*run_%s.log*' } | ForEach-Object { Stop-Process -Id $_.ProcessId -Confirm:$false; $_.ProcessId }" % tag
    print('route timed out; stopped game PID', subprocess.run(['powershell', '-NoProfile', '-Command', q], capture_output=True, text=True).stdout.strip())
    raise
if pics:
    out = Image.new('RGB', (960, 270 * len(pics)))
    for i, p in enumerate(pics): out.paste(p.resize((960, 270)), (0, 270 * i))
    out.save(rf'{L}\pf_{tag}.png')
    print('saved', tag)
