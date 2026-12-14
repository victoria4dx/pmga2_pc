import sys, numpy as np
from PIL import Image
d, f0, f1, s0, s1 = sys.argv[1], int(sys.argv[2]), int(sys.argv[3]), [float(x) for x in sys.argv[4].split(',')], [float(x) for x in sys.argv[5].split(',')]
raw = open(f'{d}/dl{f1}_mv.raw','rb').read()
w, h = np.frombuffer(raw[:8], np.uint32)
mv = np.frombuffer(raw[8:], np.float16).astype(np.float32).reshape(h, w, 2)
a = np.asarray(Image.open(f'{d}/dl{f0}_in.bmp').convert('L'), np.float32)
b = np.asarray(Image.open(f'{d}/dl{f1}_in.bmp').convert('L'), np.float32)
H = int(sys.argv[6]) if len(sys.argv) > 6 else 360
yy, xx = np.mgrid[0:H, 0:w].astype(np.float32) + 0.5
def samp(img, x, y):
    x = np.clip(x - 0.5, 0, img.shape[1] - 1.001); y = np.clip(y - 0.5, 0, H - 1.001)
    x0 = x.astype(int); y0 = y.astype(int); fx = x - x0; fy = y - y0
    return (img[y0, x0] * (1 - fx) * (1 - fy) + img[y0, x0 + 1] * fx * (1 - fy) + img[y0 + 1, x0] * (1 - fx) * fy + img[y0 + 1, x0 + 1] * fx * fy)
q = (xx - s1[0], yy - s1[1])
m = mv[:H]
for name, (dx, dy) in (('with motion vectors', (m[..., 0], m[..., 1])), ('no motion', (0, 0))):
    px, py = q[0] + dx + s0[0], q[1] + dy + s0[1]
    e = np.abs(samp(a, px, py) - b[:H])
    inside = (px > 2) & (px < w - 2) & (py > 2) & (py < H - 2)
    print(f'{name}: mean abs error {e[inside].mean():.3f}, 90th pct {np.percentile(e[inside], 90):.2f}')
print('motion vectors: mean length %.3f px, max %.2f' % (np.hypot(m[..., 0], m[..., 1]).mean(), np.hypot(m[..., 0], m[..., 1]).max()))
