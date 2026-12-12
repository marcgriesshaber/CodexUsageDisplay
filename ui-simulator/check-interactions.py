"""Run with Linux Xvfb, SDL2, Pillow (XCB), Tesseract and libXtst installed."""
import argparse
import ctypes as c
import os
from pathlib import Path
import subprocess
from time import monotonic, sleep

from PIL import Image, ImageChops, ImageGrab

PHONE_DETAILS = ('prov_sample', '0123456789abcdef01234567', 'fedcba9876543210fedcba98')


def snapshot(sim, target, scenario, page):
    bmp = target.with_suffix('.bmp')
    subprocess.run([sim, '--scenario', scenario, '--page', page, '--screenshot', bmp],
                   env={**os.environ, 'SDL_VIDEODRIVER': 'dummy'},
                   stdout=subprocess.DEVNULL, check=True)
    with Image.open(bmp) as frame:
        frame = frame.convert('RGB')
        assert frame.size == (480, 480) and frame.getbbox(), target
        frame.save(target)
    bmp.unlink()
    return frame


def text(frame):
    import io
    buf = io.BytesIO()
    frame.resize((frame.width * 2, frame.height * 2)).save(buf, 'PNG')
    out = subprocess.check_output(['tesseract', 'stdin', 'stdout', '--psm', '11'],
                                  input=buf.getvalue(), stderr=subprocess.DEVNULL)
    # Tesseract can read the counter's zero as a lowercase o at panel resolution.
    content = ' '.join(out.decode().lower().split())
    return content.replace('password: o characters', 'password: 0 characters').replace('cached im ago', 'cached 1m ago')


def matches_static(shot, ref):
    if not ImageChops.difference(shot, ref).getbbox():
        return True
    # A busy runner may cross the production pixel-shift interval mid-flow.
    inner = ref.crop((3, 3, 477, 477))
    return any(not ImageChops.difference(shot.crop((3 + x, 3 + y, 477 + x, 477 + y)), inner).getbbox()
               for x, y in ((-3, -3), (3, -3), (3, 3), (-3, 3), (0, 0)))


class Pointer:
    def __init__(self):
        self.x11 = c.CDLL('libX11.so.6')
        self.xtst = c.CDLL('libXtst.so.6')
        self.x11.XOpenDisplay.restype = c.c_void_p
        self.display = self.x11.XOpenDisplay(None)
        assert self.display, 'Run under Xvfb'
        self.x11.XSync.argtypes = [c.c_void_p, c.c_int]
        self.x11.XKeysymToKeycode.argtypes = [c.c_void_p, c.c_ulong]
        self.x11.XKeysymToKeycode.restype = c.c_ubyte
        self.xtst.XTestFakeMotionEvent.argtypes = [c.c_void_p, c.c_int, c.c_int, c.c_int, c.c_ulong]
        self.xtst.XTestFakeButtonEvent.argtypes = [c.c_void_p, c.c_uint, c.c_int, c.c_ulong]
        self.xtst.XTestFakeKeyEvent.argtypes = self.xtst.XTestFakeButtonEvent.argtypes

    def key(self, keysym):
        keycode = self.x11.XKeysymToKeycode(self.display, keysym)
        assert keycode
        assert self.xtst.XTestFakeKeyEvent(self.display, keycode, 1, 0)
        assert self.xtst.XTestFakeKeyEvent(self.display, keycode, 0, 0)
        self.x11.XSync(self.display, 0)

    def click(self, x, y):
        assert self.xtst.XTestFakeMotionEvent(self.display, -1, x, y, 0)
        assert self.xtst.XTestFakeButtonEvent(self.display, 1, 1, 0)
        self.x11.XSync(self.display, 0)
        sleep(.08)
        assert self.xtst.XTestFakeButtonEvent(self.display, 1, 0, 0)
        self.x11.XSync(self.display, 0)
        sleep(.14)


def check_window(sim, output, direct, standalone, burn_in, reset_fails=False):
    output.mkdir(exist_ok=True)
    pointer = Pointer()
    process = subprocess.Popen([sim] + (['--reset-fails'] if reset_fails else []),
                               env={**os.environ, 'SDL_VIDEODRIVER': 'x11'},
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    click = pointer.click

    def frame():
        shot = ImageGrab.grab(xdisplay=os.environ['DISPLAY']).convert('RGB')
        assert shot.size == (480, 480), 'Use a 480x480 Xvfb screen'
        return shot

    def expect(label, words=None, ref=None, timeout=4, absent=()):
        deadline = monotonic() + timeout
        shot = frame()
        while monotonic() < deadline:
            shot = frame()
            if ref is not None:
                if matches_static(shot, ref):
                    break
            elif words:
                content = text(shot)
                if words in content and not any(word in content for word in absent):
                    break
            sleep(.07)
        else:
            shot.save(output / f'unexpected-{label}.png')
            raise AssertionError((label, words, text(shot)))
        shot.save(output / f'{label}.png')
        return shot

    try:
        overview_text = 'no codex provider' if standalone else 'reset 6d'
        expect('overview', overview_text, absent=('usage details',))
        if not burn_in:
            pointer.key(0xff53)  # XK_Right
            expect('keyboard-details', 'usage details')
            pointer.key(0xff51)  # XK_Left
            expect('keyboard-overview', overview_text, absent=('usage details',))
            if not standalone:
                for key, label, words in (('y', 'connecting', 'connecting to your home wi-fi'),
                                          ('f', 'finding', 'finding your computer')):
                    pointer.key(ord(key))
                    before = expect(label, words).crop((86, 246, 394, 268))
                    sleep(.31)
                    after = frame().crop((86, 246, 394, 268))
                    assert ImageChops.difference(before, after).getbbox(), label
                pointer.key(ord('1'))
                expect('overview-after-loading', overview_text, absent=('usage details',))
        click(240, 190)
        expect('details', 'usage details')
        click(370, 434)
        home = expect('settings-from-details', ref=direct['settings'])
        if burn_in:
            # Test the production interval, not a separately shortened simulator timer.
            deadline = monotonic() + 64
            while monotonic() < deadline:
                shifted = frame()
                if ImageChops.difference(shifted, home).getbbox():
                    break
                sleep(.25)
            else:
                raise AssertionError('pixel shift did not occur')
            assert not ImageChops.difference(shifted.crop((0, 0, 477, 477)),
                                             home.crop((3, 3, 480, 480))).getbbox()
            shifted.save(output / 'settings-pixel-shift.png')
            return
        click(240, 105)
        widgets = expect('widgets', 'rings then bars')
        click(240, 222)
        assert ImageChops.difference(widgets, expect('bars-first', 'bars then rings')).getbbox()
        click(240, 153)
        expect('widgets-restored', ref=widgets)
        click(240, 433)
        click(240, 305)
        expect('system-wifi', ref=direct['system'])
        click(240, 175)
        if standalone:
            expect('wifi-idle', ref=direct['wifi'])
            click(240, 218)
            starting = text(expect('wifi-phone-starting', 'starting phone setup'))
            assert not any(value in starting for value in PHONE_DETAILS)
            click(240, 433)
            expect('wifi-phone-cancel-starting', ref=direct['wifi'])
            click(240, 218)
            expect('wifi-phone-active', ref=direct['wifi-phone'])
            click(240, 433)
            expect('wifi-phone-cancel-active', ref=direct['wifi'])
            click(240, 218)
            expect('wifi-phone-reopened', ref=direct['wifi-phone'])
            ended = text(expect('wifi-phone-ended', 'setup hotspot is off', timeout=10))
            assert 'close' in ended and 'cancel' not in ended
            assert not any(value in ended for value in PHONE_DETAILS)
            click(240, 433)
            expect('wifi-phone-closed', ref=direct['wifi'])
            click(240, 286)
            empty_name = expect('wifi-ssid', 'network name')
            click(291, 433)
            expect('wifi-no-ssid', 'network name required')
            click(32, 144)
            entered = expect('wifi-ssid-entered', 'network name')
            assert ImageChops.difference(empty_name, entered).getbbox()
            click(291, 433)
            empty_password = expect('wifi-password', 'password: 0 characters')
            click(291, 433)
            expect('wifi-short-password', 'use at least 8 characters')
            for _ in range(8):
                click(32, 144)
            masked = expect('wifi-hidden-password', 'password: 8 characters')
            assert '11111111' not in text(masked)
            click(110, 433)
            expect('wifi-edit-name-preserved', ref=entered)
            click(370, 433)
            expect('wifi-password-cleared', ref=empty_password)
            for _ in range(8):
                click(32, 144)
            click(291, 433)
            expect('wifi-fixture-failed', 'connection failed')
            click(240, 433)
        else:
            expect('wifi-preview', ref=direct['wifi'])
            click(240, 433)
        click(240, 433)
        click(240, 239)
        expect('account-no-sign-in', ref=direct['account'])
        click(240, 433)
        click(240, 170)
        expect('display', ref=direct['display'])
        click(240, 374)
        assert expect('light', 'theme: light').getpixel((10, 10))[0] > 220
        click(240, 374)
        expect('dark', ref=direct['display'])
        click(160, 178)
        expect('display-dimmer', 'screen: 55%')
        click(319, 178)
        expect('display-restored', ref=direct['display'])
        click(240, 243)
        assert 'normal brightness: 65%' in text(expect('display-night', 'screen: 20%'))
        click(160, 178)
        assert 'screen: 20%' in text(expect('display-night-dimmer', 'normal brightness: 55%'))
        click(240, 243)
        expect('display-night-off', 'screen: 55%')
        click(240, 306)
        off = text(expect('display-auto-dim-off', 'auto-dim: off'))
        assert 'screen: 55%' in off and 'night mode: off' in off, off
        click(240, 243)
        assert 'auto-dim: off' in text(expect('display-auto-dim-off-night', 'screen: 20%'))
        click(240, 433)
        click(240, 170)
        expect('display-auto-dim-off-reopened', 'auto-dim: off')
        click(240, 306)
        assert 'screen: 20%' in text(expect('display-auto-dim-on', 'auto-dim: on'))
        click(240, 243)
        expect('display-auto-dim-on-night-off', 'screen: 55%')
        click(240, 433)
        click(240, 305)
        click(240, 248)
        if standalone:
            expect('update-idle', ref=direct['update'])
            click(240, 216)
            expect('update-checking', 'checking for an update')
            expect('update-offered', 'verified update available')
            click(240, 287)
            expect('update-confirm', 'keep usb plugged in')
            click(185, 433)
            expect('update-cancel', 'verified update available')
            click(240, 287)
            click(293, 433)
            expect('update-installing', 'downloading and verifying')
            expect('update-failed', 'update failed')
            click(240, 216)
            expect('update-retry', 'verified update available')
            click(240, 433)
        else:
            expect('update-usb-only', ref=direct['update'])
            click(240, 433)
        expect('system', ref=direct['system'])
        click(240, 336)
        expect('reset-confirm', ref=direct['reset'])
        click(110, 433)
        expect('reset-cancel', ref=direct['system'])
        click(240, 433)
        click(240, 433)
        expect('close-first-page', overview_text, absent=('usage details',))
        click(240, 190)
        click(370, 433)
        click(240, 305)
        click(240, 336)
        click(370, 433)
        if reset_fails:
            expect('reset-failed', 'could not schedule reset')
        else:
            expect('reset-restarting', 'restarting to reset settings')
            click(293, 433)
            expect('reset-no-duplicate', 'restarting to reset settings')
    finally:
        process.terminate()
        log = process.communicate(timeout=5)[0].decode()
        (output / 'simulator.log').write_text(log)
    assert log.count('reset confirmed') == 1, log
    if standalone:
        assert not any(value in log.lower() for value in PHONE_DETAILS)


def main():
    cli = argparse.ArgumentParser()
    cli.add_argument('sim', type=Path)
    cli.add_argument('output', type=Path)
    cli.add_argument('--standalone', action='store_true')
    cli.add_argument('--burn-in', action='store_true')
    args = cli.parse_args()
    sim, output = args.sim.resolve(), args.output.resolve()
    output.mkdir(parents=True, exist_ok=True)
    direct = {p: snapshot(sim, output / f'{p}.png', 'healthy', p)
              for p in ('overview', 'details', 'settings', 'wifi', 'account', 'display', 'update', 'system', 'reset')}
    if args.standalone:
        direct['wifi-phone'] = snapshot(sim, output / 'wifi-phone.png', 'healthy', 'wifi-phone')
        instructions = text(direct['wifi-phone'])
        assert all(word in instructions for word in ('esp softap provisioning app', 'within 3 min', 'cancel', *PHONE_DETAILS)), instructions
    else:
        assert 'set up with phone' not in text(direct['wifi'])
        overview = text(direct['overview'])
        details = text(direct['details'])
        footer = text(direct['details'].crop((60, 400, 420, 470)))
        account = text(direct['account']).replace(' ', '')
        assert not any(word in overview for word in ('@', 'remaining', 'plenty', 'updated', 'settings', 'details')), overview
        assert '@' not in details and not any(word in footer for word in ('overview', 'settings')), (details, footer)
        assert 'personal.owner@example.com' in account, account
    if not args.standalone and not args.burn_in:
        for scenario in ('cached', 'offline', 'setup', 'five-hour', 'no-secondary',
                         'primary-expired', 'extra-expired', 'long-labels'):
            for page in ('overview', 'details'):
                shot = snapshot(sim, output / f'{scenario}-{page}.png', scenario, page)
                if scenario.endswith('-expired') and page == 'details':
                    content = text(shot)
                    assert 'awaiting refresh' in content and 'cached 1m ago' in content, content
                    if scenario == 'primary-expired':
                        assert '100%' in content and '73%' not in content and '27% used' not in content, content
                    else:
                        assert '73%' in content and '100%' not in content, content
    check_window(sim, output / 'interactions', direct, args.standalone, args.burn_in)
    if not args.standalone and not args.burn_in:
        check_window(sim, output / 'reset-failure', direct, False, False, reset_fails=True)
    print(f'SDL layout and pointer checks passed: {output}')


if __name__ == '__main__':
    main()
