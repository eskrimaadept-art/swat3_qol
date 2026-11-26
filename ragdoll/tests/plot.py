# Draws the recorded frames of each scenario as stick figures (side and front view).
import sys, struct, os
import matplotlib; matplotlib.use('Agg')
import matplotlib.pyplot as plt
PAR = [-1,0,1,2,3,4,5,6,7,4,9,10,11,12,13,12,15,12,17,4,19,20,21,22,23,22,25,22,27,0,29,30,31,0,33,34,35]
d = sys.argv[1]
names = {0:'standing, dies', 1:'shot in the chest', 2:'wall behind', 3:'falls onto a box', 4:'lying, shot later', 5:'no gravity, shot 3 times'}
fig, axes = plt.subplots(6, 2, figsize=(12, 31))
for s in range(6):
    raw = open(os.path.join(d, 's%d.bin' % s), 'rb').read()
    n = len(raw) // (37 * 12)
    fr = [struct.unpack_from('<111f', raw, i * 37 * 12) for i in range(n)]
    picks = [18, 30, 42, 54, 66, 78, 96, n - 1]
    for k, (a, b, lab) in enumerate([(2, 1, 'side (z, y)'), (0, 1, 'front (x, y)')]):
        ax = axes[s][k]
        for j, fi in enumerate(picks):
            f = fr[min(fi, n - 1)]
            c = plt.cm.viridis(j / (len(picks) - 1))
            for i in range(1, 37):
                p = PAR[i]
                ax.plot([f[p*3+a], f[i*3+a]], [f[p*3+b], f[i*3+b]], color=c, lw=1.2)
        ax.axhline(0, color='k', lw=0.8)
        if s == 2 and a == 2: ax.axvline(-12, color='r', lw=0.8)
        if s == 3 and a == 2: ax.plot([6, 6, 30], [0, 18, 18], 'r', lw=0.8)
        ax.set_aspect('equal'); ax.set_title('%s - %s (frames %s)' % (names[s], lab, picks))
plt.tight_layout(); plt.savefig(os.path.join(d, 'poses.png'), dpi=70)
print('wrote', os.path.join(d, 'poses.png'))
