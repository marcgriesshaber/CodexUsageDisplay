"""Synthetic Phone UI: real SDL mouse presses, captures and libzbar QR scans."""
import ctypes as c
import os
from pathlib import Path
import subprocess
import sys
from time import sleep, monotonic
from PIL import Image, ImageGrab
from importlib.util import spec_from_file_location, module_from_spec
spec = spec_from_file_location('interactions', Path(__file__).with_name('check-interactions.py'))
m = module_from_spec(spec)
spec.loader.exec_module(m)


def scan(frame):
    z = c.CDLL('libzbar.so.0')
    for name in ('zbar_image_scanner_create', 'zbar_image_create'):
        getattr(z, name).restype = c.c_void_p
    z.zbar_image_set_format.argtypes = [c.c_void_p, c.c_ulong]
    z.zbar_image_set_size.argtypes = [c.c_void_p, c.c_uint, c.c_uint]
    z.zbar_image_set_data.argtypes = [c.c_void_p, c.c_void_p, c.c_ulong, c.c_void_p]
    z.zbar_scan_image.argtypes = [c.c_void_p, c.c_void_p]
    z.zbar_image_first_symbol.argtypes = [c.c_void_p]
    z.zbar_image_first_symbol.restype = c.c_void_p
    z.zbar_symbol_get_data.argtypes = [c.c_void_p]
    z.zbar_symbol_get_data.restype = c.c_char_p
    z.zbar_image_destroy.argtypes = [c.c_void_p]
    z.zbar_image_scanner_destroy.argtypes = [c.c_void_p]
    scanner, image = z.zbar_image_scanner_create(), z.zbar_image_create()
    pixels = c.create_string_buffer(frame.convert('L').tobytes())
    try:
        z.zbar_image_set_format(image, int.from_bytes(b'Y800', 'little'))
        z.zbar_image_set_size(image, *frame.size)
        z.zbar_image_set_data(image, pixels, frame.width * frame.height, None)
        if z.zbar_scan_image(scanner, image) <= 0:
            return None
        return z.zbar_symbol_get_data(z.zbar_image_first_symbol(image)).decode()
    finally:
        z.zbar_image_destroy(image)
        z.zbar_image_scanner_destroy(scanner)


def main():
    sim, out = Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve()
    out.mkdir(parents=True, exist_ok=True)
    shot = m.snapshot(sim, out / 'phone.png', 'healthy', 'phone')
    assert scan(shot) == 'http://192.0.2.1/phone'
    # White border remains uninterrupted, well outside the symbol.
    for box in ((112,108,368,148), (112,324,368,364), (112,108,152,364), (328,108,368,364)):
        assert shot.crop(box).getextrema() == ((255,255),)*3
    events = []
    def click(at, x, y):
        events.extend([f'{at} down {x},{y}', f'{at+80} up {x},{y}'])
    def capture(at, name):
        events.append(f'{at} shot {out / (name + ".bmp")}')
    capture(100, 'settings')
    click(200, 240, 367)
    capture(600, 'opened')
    events.extend(['650 remote phone', '700 remote approve'])
    capture(800, 'remote-denied')
    click(900, 420, 438)
    capture(1300, 'forgotten')
    click(1400, 130, 438)
    capture(1800, 'ended')
    click(1900, 240, 367)
    capture(2300, 'reopened')
    capture(10700, 'expired')
    click(10800, 455, 396)
    capture(11200, 'expired-click')
    click(11300, 130, 438)
    click(11700, 240, 367)
    capture(12100, 'fresh')
    events.append('12200 remote reset')
    capture(12600, 'remote-left')
    events.append('12700 page 2')
    click(13000, 240, 367)
    capture(13400, 'fresh-again')
    events.append('13500 page 0')
    capture(13900, 'overview')
    events.append('14000 end done')
    script = out / 'clicks.txt'
    script.write_text('\n'.join(events) + '\n')
    log = subprocess.check_output([sim, '--page', 'settings', '--interaction-script', script],
                                 env={**os.environ, 'SDL_VIDEODRIVER':'dummy'}).decode()
    (out / 'clicks.log').write_text(log)
    shots = {}
    for bmp in out.glob('*.bmp'):
        frame = Image.open(bmp).convert('RGB')
        shots[bmp.stem] = frame
        frame.save(bmp.with_suffix('.png'))
    for name in ('opened', 'remote-denied', 'reopened', 'fresh', 'fresh-again'):
        assert scan(shots[name]) == 'http://192.0.2.1/phone', name
    for name in ('opened', 'remote-denied', 'fresh'):
        content = m.text(shots[name])
        assert '1234' in content and 'pin' in content, (name, content)
        assert 'codes match' not in content, content
    assert 'forgotten' in m.text(shots['forgotten'])
    for name in ('forgotten','ended','expired','expired-click','remote-left','overview'):
        assert scan(shots[name]) is None, name
    for name in ('expired','expired-click'):
        content = m.text(shots[name])
        assert 'expired' in content and '1234' not in content, (name,content)
    assert 'factory reset' in m.text(shots['remote-left'])
    assert 'Phone fixture: approved' not in log, log
    assert log.count('Phone fixture: cancel') == 4, log
    assert 'Remote fixture: phone 0' in log and 'Remote fixture: approve 0' in log, log
    print('Phone QR scan, quiet zone, PIN visibility, expiry, cancellation and remote denial passed')

if __name__ == '__main__':
    main()
