"""Exercise the shared LVGL progress view with deterministic OTA worker snapshots."""
import os
from pathlib import Path
import subprocess
import sys

from PIL import Image, ImageChops

sim, dest = sys.argv[1:]
out = Path(dest).resolve()
out.mkdir(exist_ok=True, parents=True)
states = ['connecting', 'writing', 'verifying', 'restarting', 'failed', 'success']
for theme in ['dark', 'light']:
    actions = [f'20 remote theme-{theme}']
    for i, state in enumerate(states):
        start = 100 + i * 550
        actions.append(f'{start} ota {state}')
        if state == 'writing':
            actions.append(f'{start + 200} remote reset')
        actions.append(f'{start + 450} shot {out}/{state}-{theme}.bmp')
    actions.append(f'{start + 510} end x')
    run = subprocess.run([sim, '--scenario', 'parallel', '--interaction-script', '/dev/stdin'],
                         env=dict(os.environ, SDL_VIDEODRIVER='dummy'), check=True,
                         input='\n'.join(actions) + '\n', text=True, stdout=subprocess.PIPE, timeout=20)
    assert 'Remote fixture: reset 0' in run.stdout
    frames = []
    for state in states:
        image = Image.open(out / f'{state}-{theme}.bmp').convert('RGB')
        assert image.size == (480, 480)
        image.save(out / f'{state}-{theme}.png')
        frames.append(image)
    # Inspect the actual arc, not just changing text. A 64% clockwise sweep
    # crosses 3 and 6 o'clock but not 9. Verification fills the track.
    empty, partial, full, restart, failed, success = frames
    for point in [(367, 203), (240, 330)]:
        assert empty.getpixel(point) != partial.getpixel(point) == full.getpixel(point)
    assert empty.getpixel((113, 203)) == partial.getpixel((113, 203)) != full.getpixel((113, 203))
    assert restart.getpixel((367, 203)) != full.getpixel((367, 203))
    for a, b in zip(frames, frames[1:]):
        assert ImageChops.difference(a, b).getbbox()
    print(f'{theme}: transfer, verification, restart, failure and boot confirmation captured')
