"""Check the GPIO18 chevron in physical panel coordinates, not just its rotation."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from PIL import Image


with TemporaryDirectory() as tmp:
    commands = ['50 remote identify-key']
    for i in range(4):
        commands.extend([f'{100+i*150} rotate-key {i}', f'{200+i*150} shot {i}.bmp'])
    commands.append('750 end x')
    subprocess.run([Path(sys.argv[1]).resolve(), '--interaction-script', '/dev/stdin'],
                   input='\n'.join(commands)+'\n', text=True, cwd=tmp, timeout=10,
                   env={**os.environ, 'SDL_VIDEODRIVER':'dummy'}, check=True)
    for i in range(4):
        frame = Image.open(Path(tmp)/f'{i}.bmp').convert('RGB')
        if len(sys.argv) > 2:
            frame.save(Path(sys.argv[2])/f'arrow-{90*i}.png')
        # Undo the logical rotation. USB-C right, speaker above the three keys.
        edge = frame.rotate(-90*i).crop((0, 0, 80, 480))
        pixels = edge.getchannel('G').point(lambda g: 255 if g > 150 else 0)
        box = pixels.getbbox()
        assert box, f'{90*i}: missing arrow on physical left edge'
        x0, y0, x1, y1 = box
        assert abs((y0+y1)/2 - 117) < 6, (i, box)
        # Left-pointing tip at mid-height; the two arms must lie further right.
        mid = (y0+y1)//2
        assert pixels.crop((x0, mid-5, x0+6, mid+5)).getbbox(), (i, box)
        assert not pixels.crop((x1-6, mid-5, x1, mid+5)).getbbox(), (i, box)
        print(f'PASS {90*i} degrees: left-facing arrow at upper button, bounds {box}')
