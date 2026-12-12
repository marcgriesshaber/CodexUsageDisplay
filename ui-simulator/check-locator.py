"""Check the GPIO18 chevron in physical panel coordinates, not just its rotation."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

from PIL import Image


with TemporaryDirectory() as tmp:
    # Application rotation -> USB edge in the upright image. The panel adapter
    # sends BSP 0, 270, 180, 90 respectively (MADCTL 00, A0, C0, 60).
    usb_edges = ('right', 'bottom', 'left', 'top')
    commands = ['50 remote identify-key']
    cases = []
    for i in (0, 1, 2, 3, 0, 3, 2, 1):
        t = 100 + len(cases)*370
        if len(cases) >= 4:
            commands.append(f'{t} key18 short')
        commands.append(f'{t+60} rotate-key {i}')
        if len(cases) >= 4:
            commands.append(f'{t+150} remote identify-key')
        commands.append(f'{t+310} shot {len(cases)}.bmp')
        cases.append(i)
    commands.append('3200 end x')
    subprocess.run([Path(sys.argv[1]).resolve(), '--interaction-script', '/dev/stdin'],
                   input='\n'.join(commands)+'\n', text=True, cwd=tmp, timeout=10,
                   env={**os.environ, 'SDL_VIDEODRIVER':'dummy'}, check=True)
    for index, i in enumerate(cases):
        frame = Image.open(Path(tmp)/f'{index}.bmp').convert('RGB')
        if len(sys.argv) > 2:
            frame.save(Path(sys.argv[2])/f'arrow-{90*i}.png')
        # Return the case to USB-right before inspecting the speaker-side key.
        angle = {'right': 0, 'bottom': 90, 'left': 180, 'top': -90}[usb_edges[i]]
        edge = frame.rotate(angle).crop((0, 0, 80, 480))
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
