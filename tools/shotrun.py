#!/usr/bin/env python3
"""shotrun.py OUT.png SECONDS "T,T,..." [boxrt args...] - headless run, screenshots at the
given times, tiled 4 per row into OUT.png (dev aid)."""
import os, subprocess, sys
from PIL import Image
out, secs, times, rest = sys.argv[1], sys.argv[2], sys.argv[3].split(','), sys.argv[4:]
d = os.path.join(os.path.dirname(os.path.abspath(out)), '_shots'); os.makedirs(d, exist_ok=True)
shots = ','.join(f'{t}:{d}/{i}.ppm' for i, t in enumerate(times))
env = dict(os.environ, FR2_TRACE_EXEC='1')
r = subprocess.run(['build/boxrt', '--no-launcher', '--game', 'work/game', '--headless', '--seconds', secs,
                    '--shots', shots] + rest, capture_output=True, text=True, env=env, timeout=float(secs) * 3 + 60)
print('\n'.join(l for l in r.stderr.splitlines() if l.startswith('fr2:') or 'rror' in l or 'unknown' in l.lower()))
ims = [Image.open(f'{d}/{i}.ppm') for i in range(len(times)) if os.path.exists(f'{d}/{i}.ppm')]
W = Image.new('RGB', (320 * min(4, len(ims)), 200 * ((len(ims) + 3) // 4)))
for i, im in enumerate(ims): W.paste(im, ((i % 4) * 320, (i // 4) * 200))
W.save(out)
