# Stripe metric for an Andromarchy screencap: pixels much darker (luma drop > 20) than BOTH neighbours 12 px left and
# right, counted per column. A stripe column has such pixels in > 150 rows (7%). Real UI edges are rarely thin dark
# vertical lines a full screen tall, so a clean desktop gives ~0 stripe columns.
# Usage: stripes.py PNG...   Prints: stripe columns, anomalous pixels, the columns (grouped) and their spacing.
import sys
import numpy as np
from PIL import Image
for p in sys.argv[1:]:
    a = np.asarray(Image.open(p).convert('RGB')).astype(np.int16)
    y = (a[..., 0] * 3 + a[..., 1] * 6 + a[..., 2]) // 10
    d = 12
    c = y[:, d:-d]
    dark = (y[:, :-2 * d] - c > 20) & (y[:, 2 * d:] - c > 20)
    per_col = dark.sum(0)
    h, w = y.shape
    cols = np.nonzero(per_col > 150)[0] + d
    groups = []
    for x in cols:
        if groups and x - groups[-1][1] <= 3: groups[-1][1] = x
        else: groups.append([x, x])
    centers = [(g[0] + g[1]) // 2 for g in groups]
    near = np.zeros(w, bool)
    for k in range(0, w, 480): near[max(0, k - 24):k + 48] = True  # bin edges of 480 px bins
    band = int(dark[:, near[d:-d]].sum())
    print(f'{p}: {w}x{h} stripe_columns={len(cols)} anomalous_px={int(dark.sum())} at_480px_bin_edges={band} groups={len(groups)}'
          f' centers={centers[:20]} spacing={list(np.diff(centers))[:20]}')
