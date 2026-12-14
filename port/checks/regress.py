"""regress.py: the ultrawide HUD and menu fixes checked again with each option that draws the frame another way (MSAA, DLSS), headless.
Run it after any change to how the frame is drawn, and add new such options to CASES: on 2026-12-12 the main menu's side bars were found lost
under MSAA, added two days after them, because MSAA had been tested alone.
  py -3.12 regress.py [CASE...]        (about 3 minutes a case, one at a time, BelowNormal, no window)
Checks by itself: the main menu's bars beside the 16:9 picture are black, with the picture starting at their edge; the run ended with no STOP.
Writes out/hud_CASE.jpg to look at: the pellet box with its ring and stars, at the right edge (edges layout);
for the flight cases the copter past the 16:9 middle (at 32:9) with the crosshair ahead of it, no jump.
Needs two saves beside it, not published (copies of data/saves): save_walk, its board opening on Pac Patrol, and save_flight, on Spiral Chopper.
Nearest existing: drive.py (the route this runs) - it only drives the game and saves pictures, it checks nothing."""
import os, subprocess, sys
import numpy as np
from PIL import Image

H = os.path.dirname(os.path.abspath(__file__))
CASES = {'plain': '--msaa off --dlss off --hdr off', 'msaa2': '--msaa 2x --dlss off --hdr on', 'dlss': '--msaa off --dlss quality --hdr on',
         'flight': '--msaa off --dlss off --hdr off --hud-layout edges', 'flight16': '--msaa off --dlss off --hdr off --hud-layout edges --aspect 16:9'}
# flight: the level Spiral Chopper (save_flight, a save whose board opens on it), held right then left; flight16: the same at 16:9, where nothing may be widened
bad = 0
for c in sys.argv[1:] or CASES:
    env = dict(os.environ, RUNARGS=CASES[c], HUDSEQ='40', MEASURE='1920x540', SAVE=rf'{H}\save_walk', NODE='LSLEFT')   # a fixed save, one left on its board: the level Just Chillin', pellets straight ahead (the player's own save moved on, 2026-12-12)
    fly = c.startswith('flight')
    if fly: env.update(SAVE=rf'{H}\save_flight', PRE='600|;240|A@3+6;300|A@3+6', HUDSEQ='36', HUDDIR='LSRIGHT,LSLEFT', XB_GQ='0', NODE='')
    menu = rf'{H}\out\menu_{c}.png'
    if os.path.exists(menu): os.remove(menu)
    r = subprocess.run([sys.executable, rf'{H}\drive.py', c], env=env, capture_output=True, text=True)
    log = open(rf'{H}\out\run_{c}.log', errors='replace').read()
    why = []
    if 'hudseq end' not in r.stdout: why.append('the route did not finish')
    if '\nSTOP' in log: why.append(log[log.index('\nSTOP') + 1:].splitlines()[0])
    if not os.path.exists(menu): why.append('no main menu picture')
    else:
        a = np.asarray(Image.open(menu).convert('RGB')).astype(int).sum(2)
        w = a.shape[1]; lit = np.where(a.max(0) > 0)[0]
        if abs(lit.min() - w // 4) > 1 or abs(lit.max() - (3 * w // 4 - 1)) > 1: why.append(f'the menu is lit from column {lit.min()} to {lit.max()}, not {w // 4} to {3 * w // 4 - 1}')
    if fly:
        for t in ("flight: the player's reach", "world-to-screen answers scaled"):
            if (t in log) != (c == 'flight'): why.append(('missing' if c == 'flight' else 'unwanted at 16:9') + f' in the log: {t}')
    elif "the HUD scene's particles" not in log: why.append('no HUD particle was drawn (no pellet eaten?)')
    if fly and not why:
        o = Image.new('RGB', (1920, 9 * 137))
        for i in range(36): o.paste(Image.open(rf'{H}\out\hs_{c}_{i:03d}.jpg').resize((480, 135)), (i % 4 * 480, i // 4 * 137))
        o.save(rf'{H}\out\hud_{c}.jpg')
    elif not why:
        o = Image.new('RGB', (1500, 20 * 90))
        for i in range(40): o.paste(Image.open(rf'{H}\out\hs_{c}_{i:03d}.jpg').crop((1170, 175, 1920, 262)), (i % 2 * 750, i // 2 * 90))
        o.save(rf'{H}\out\hud_{c}.jpg')
    print(c, 'FAIL: ' + '; '.join(why) if why else 'ok', flush=True)
    bad += bool(why)
sys.exit(bad)
