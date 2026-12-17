"""Exercise real SDL mouse events through LVGL using the fixture script CLI."""
import argparse
import importlib.util
import os
from pathlib import Path
import subprocess
import tempfile
from PIL import Image

spec = importlib.util.spec_from_file_location('checks', Path(__file__).with_name('check-interactions.py'))
checks = importlib.util.module_from_spec(spec)
spec.loader.exec_module(checks)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('sim', type=Path)
    parser.add_argument('output', type=Path)
    parser.add_argument('--phone', action='store_true', help='Simulator built with Phone settings enabled')
    args = parser.parse_args()
    args.output = args.output.resolve()
    args.output.mkdir(parents=True, exist_ok=True)
    changes = checks.snapshot(args.sim, args.output / 'code-changes.png', 'healthy', 'widget-x')
    for top, channel in [(158, 1), (276, 0)]:
        # A separator occupies only the baseline, unlike a digit or the sign.
        pixels = changes.load()
        ink = [(x, y) for x in range(28, 250) for y in range(top, top + 60)
               if pixels[x, y][channel] > 170 and pixels[x, y][1-channel] < 120]
        assert len(ink) > 500, 'Missing green additions or red deletions'
        baseline = max(y for x, y in ink)
        assert {x for x, y in ink} - {x for x, y in ink if y < baseline - 7}, 'Missing thousands dot'
    for layout in ('prvib', 'rb', 'br', 'r', 'b'):
        events, expected = [], []
        tick = 100

        def event(op, arg):
            nonlocal tick
            events.append(f'{tick} {op} {arg}')
            tick += 100

        def shot(label, page):
            path = args.output / f'{layout}-{label}.bmp'
            event('shot', path)
            expected.append((path, page))

        if 'p' in layout:
            event('page', '100')  # load sample before exercising real navigation
        event('remote', 'pages-' + layout)
        pages, index = layout + 's', 0
        shot('start', pages[0])
        for direction in (1, -1):
            for step in range(len(pages)):
                start, end = (350, 110) if direction == 1 else (110, 350)
                event('down', f'{start},180')
                event('down', f'{(start + end)//2},180')
                event('down', f'{end},180')
                event('up', f'{end},180')
                index = (index + direction) % len(pages)
                shot(f'{direction}-{step}', pages[index])
        # Follow the configured order, including both former bar footer targets.
        for x in (110, 370):
            for step, page in enumerate(layout):
                point = f'{x},434' if page == 'b' else '240,190'
                event('down', point)
                event('up', point)
                shot(f'tap-{x}-{step}', pages[step + 1])
            event('down', '240,434')
            event('up', '240,434')
            shot(f'close-{x}', pages[0])
        # Explicit fixture navigation only sets up the next real pointer test.
        event('page', '2')
        event('down', '240,170')
        event('up', '240,170')
        path = args.output / f'{layout}-display.bmp'
        event('shot', path)
        # A drag over Dimmer must neither change brightness nor leave the subpage.
        event('down', '160,178')
        event('down', '260,178')
        event('up', '340,178')
        after = args.output / f'{layout}-display-after.bmp'
        event('shot', after)
        phone_shot = None
        if args.phone:
            event('page', '9')  # HOME(0) + PHONE(7) + simulator offset(2)
            event('remote', 'pages-' + layout)
            event('remote', 'brightness-55')
            phone_shot = args.output / f'{layout}-phone-retained.bmp'
            event('shot', phone_shot)
        event('end', '-')
        with tempfile.NamedTemporaryFile(mode='w') as script:
            script.write('\n'.join(events) + '\n')
            script.flush()
            result = subprocess.run([str(args.sim.resolve()), '--interaction-script', script.name],
                                    env={**os.environ, 'SDL_VIDEODRIVER': 'dummy'},
                                    capture_output=True, text=True, timeout=30)
            assert result.returncode == 0, result.stderr
        for path, page in expected:
            frame = Image.open(path).convert('RGB')
            frame.save(path.with_suffix('.png'))
            words = checks.text(frame)
            actual = 'b' if 'usage details' in words else 's' if 'settings' in words else 'r'
            if 'pull requests' in words: actual = 'p'
            if 'review requests' in words: actual = 'v'
            if 'assigned issues' in words: actual = 'i'
            if page == 'b':
                assert 'overview' not in words and 'settings' not in words, (path.name, words)
            assert actual == page, (path.name, page, words)
        if phone_shot:
            assert 'phone settings' in checks.text(Image.open(phone_shot))
        before_words = checks.text(Image.open(path.parent / f'{layout}-display.bmp'))
        after_words = checks.text(Image.open(after))
        assert 'screen: 65%' in before_words and before_words == after_words, (before_words, after_words)
    print('Mixed GitHub and all four classic layouts: both swipe directions, wrap, Settings last, taps, Close, clickable rows and subpage drag suppression passed.')


if __name__ == '__main__':
    main()
