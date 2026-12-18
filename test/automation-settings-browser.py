"""Isolated synthetic automation settings checks; no device or account access."""
import argparse
from pathlib import Path
from urllib.parse import urlsplit, parse_qs
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://display.invalid'


def run(browser, screenshots):
    for phone, width in [(False, 1280), (True, 390)]:
        automation = dict(enabled=False, start=1320, end=420, cap=10, zone=0, seconds=0, clock=False, active=False, minutes=0, offlineCap=10)
        devices = [dict(id=str(i), address='192.0.2.10', pages='rb', widgets=5, online=True,
                        pending=False, flags=127, brightness=70, bindings='np0', count=1,
                        automation=dict(automation)) for i in range(2)]
        actions, errors = [], []
        hold, reject = False, False
        page = browser.new_page(viewport=dict(width=width, height=900), locale='en-GB')
        page.on('pageerror', lambda e: errors.append(str(e)))

        def route(r):
            u = urlsplit(r.request.url)
            assert u.netloc == 'display.invalid', r.request.url
            if u.path in ['/settings', '/phone/settings']:
                return r.fulfill(path=str(PUBLIC / 'settings.html'), content_type='text/html')
            if u.path in ['/styles.css', '/settings.js', '/tiles.webp']:
                return r.fulfill(path=str(PUBLIC / u.path[1:]))
            if u.path == '/api/display-settings':
                if r.request.method == 'POST':
                    q = parse_qs(u.query)
                    d = devices[int(q['id'][0])]
                    action = q['action'][0]
                    actions.append((d['id'], action))
                    if reject:
                        return r.fulfill(status=409)
                    if hold:
                        d['pending'] = True
                    elif action.startswith('schedule-'):
                        values = list(map(int, action.split('-')[1:]))
                        d['automation'].update(zip(['enabled','start','end','cap','zone'], values))
                        d['automation']['enabled'] = bool(values[0])
                    elif action.startswith('offline-'):
                        import re
                        assert re.fullmatch(r'offline-(0|[1-9]\d*)-([1-9]\d*)', action)
                        minutes, cap = map(int, action.split('-')[1:])
                        assert 0 <= minutes <= 1440 and 5 <= cap <= 100
                        d['automation'].update(minutes=minutes, offlineCap=cap)
                    elif action.startswith('carousel-'):
                        d['automation']['seconds'] = int(action.split('-')[1])
                    return r.fulfill(json={'ok': True})
                return r.fulfill(json={'devices': devices})
            return r.fulfill(status=404)

        page.route('**/*', route)

        def poll():
            page.wait_for_event('response', timeout=7000, predicate=lambda r:
                                urlsplit(r.url).path == '/api/display-settings' and r.request.method == 'GET')
            page.wait_for_timeout(80)

        page.goto(BASE + ('/phone/settings' if phone else '/settings') + '#appearance')
        expect(page.locator('#schedule-switch')).to_be_enabled()
        for kind in ['schedule', 'offline']:
            expect(page.locator('#'+kind+'-form')).to_be_hidden()
            expect(page.locator('#'+kind+'-save')).to_be_hidden()
        page.locator('#schedule-switch').click()
        expect(page.locator('#schedule-form')).to_be_visible()
        page.locator('#schedule-switch').click()
        expect(page.locator('#schedule-form')).to_be_hidden()
        assert not actions
        if screenshots:
            screenshots.mkdir(parents=True, exist_ok=True)
            page.screenshot(path=str(screenshots / f'{width}-schedule-before.png'), full_page=True)
        page.locator('#schedule-switch').click()
        expect(page.locator('#schedule-start')).to_have_value('22:00')
        page.locator('#schedule-cap').fill('12')
        poll()
        expect(page.locator('#schedule-cap')).to_have_value('12')
        page.locator('#panel').select_option('1')
        expect(page.locator('#schedule-cap')).to_have_value('10')
        page.locator('#panel').select_option('0')
        expect(page.locator('#schedule-cap')).to_have_value('12')
        page.locator('#schedule-end').fill('22:00')
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-state')).to_contain_text('different')
        assert not actions
        page.locator('#schedule-end').fill('07:00')
        page.locator('#schedule-cap').fill('010')
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-state')).to_contain_text('Saved')
        assert actions[-1] == ('0', 'schedule-1-1320-420-10-0')
        expect(page.locator('#schedule-live')).to_contain_text('Waiting for clock')
        devices[0]['automation'].update(clock=True, active=True)
        poll()
        expect(page.locator('#schedule-live')).to_contain_text('dimming active')
        if screenshots:
            page.screenshot(path=str(screenshots / f'{width}-schedule.png'), full_page=True)
            page.locator('#schedule-settings').screenshot(path=str(screenshots / f'{width}-detail.png'))
        page.locator('#schedule-zone').select_option('fixed')
        page.locator('#schedule-offset').fill('-720')
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-state')).to_contain_text('Saved')
        assert actions[-1][1].endswith('-1')
        page.locator('#schedule-offset').fill('840')
        reject = True
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-state')).to_contain_text('Not confirmed')
        expect(page.locator('#schedule-offset')).to_have_value('840')
        reject = False
        hold = True
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-start')).to_be_disabled()
        expect(page.locator('#schedule-state')).to_contain_text('Waiting')
        devices[0]['pending'] = False
        hold = False
        poll()
        page.locator('#schedule-save').click()
        expect(page.locator('#schedule-state')).to_contain_text('Saved')
        assert actions[-1][1].endswith('-1561')
        page.locator('#schedule-cap').fill('')
        page.locator('#schedule-switch').click()
        expect(page.locator('#schedule-form')).to_be_hidden()
        expect(page.locator('#schedule-switch')).to_be_enabled()
        expect(page.locator('#schedule-state')).to_contain_text('Saved')
        assert actions[-1][1] == 'schedule-0-1320-420-10-1561'
        # Offline dimming has its own draft and confirmed readback.
        expect(page.locator('#offline-switch')).to_have_attribute('aria-checked', 'false')
        page.locator('#offline-switch').click()
        expect(page.locator('#offline-minutes')).to_have_value('5')
        page.locator('#offline-minutes').fill('12')
        poll()
        expect(page.locator('#offline-minutes')).to_have_value('12')
        page.locator('#panel').select_option('1')
        expect(page.locator('#offline-minutes')).to_have_value('5')
        page.locator('#panel').select_option('0')
        expect(page.locator('#offline-minutes')).to_have_value('12')
        for field, invalid in [('minutes', ['', '0', '1441', '05', '1.5', '1e1']),
                               ('offlineCap', ['', '4', '101', '010', '5.5', '1e1'])]:
            for value in invalid:
                before = len(actions)
                page.locator('#offline-' + field).fill(value)
                page.locator('#offline-save').click()
                expect(page.locator('#offline-' + field)).to_have_attribute('aria-invalid', 'true')
                assert len(actions) == before
            page.locator('#offline-' + field).fill('5' if field == 'minutes' else '10')
        page.locator('#offline-save').click()
        expect(page.locator('#offline-state')).to_contain_text('Saved')
        assert actions[-1] == ('0', 'offline-5-10')
        expect(page.locator('#offline-live')).to_contain_text('10% after 5 minutes')
        expect(page.locator('#schedule-switch')).to_have_attribute('aria-checked', 'false')
        if screenshots:
            page.locator('#offline-settings').screenshot(path=str(screenshots / f'{width}-offline.png'))
        page.locator('#offline-minutes').fill('1440')
        page.locator('#offline-offlineCap').fill('100')
        reject = True
        page.locator('#offline-save').click()
        expect(page.locator('#offline-state')).to_contain_text('Not confirmed')
        expect(page.locator('#offline-minutes')).to_have_value('1440')
        expect(page.locator('#offline-live')).to_contain_text('10% after 5 minutes')
        reject = False
        hold = True
        page.locator('#offline-save').click()
        expect(page.locator('#offline-switch')).to_be_disabled()
        expect(page.locator('#offline-minutes')).to_be_disabled()
        expect(page.locator('#offline-state')).to_contain_text('Waiting')
        devices[0]['pending'] = False
        hold = False
        poll()
        expect(page.locator('#offline-state')).to_contain_text('Not confirmed')
        page.locator('#offline-save').click()
        expect(page.locator('#offline-state')).to_contain_text('Saved')
        assert actions[-1][1] == 'offline-1440-100'
        page.locator('#offline-minutes').fill('1')
        page.locator('#offline-offlineCap').fill('5')
        page.locator('#offline-save').click()
        expect(page.locator('#offline-state')).to_contain_text('Saved')
        assert actions[-1][1] == 'offline-1-5'
        page.locator('#offline-minutes').fill('')
        page.locator('#offline-switch').click()
        expect(page.locator('#offline-form')).to_be_hidden()
        expect(page.locator('#offline-switch')).to_be_enabled()
        expect(page.locator('#offline-state')).to_contain_text('Saved')
        assert actions[-1][1] == 'offline-0-5'
        devices[0]['stale'] = True
        poll()
        expect(page.locator('#offline-switch')).to_be_disabled()
        expect(page.locator('#offline-state')).to_contain_text('stale')
        devices[0]['stale'] = False
        devices[0]['online'] = False
        poll()
        expect(page.locator('#offline-switch')).to_be_disabled()
        devices[0]['online'] = True
        for field in ['minutes', 'offlineCap']:
            value = devices[0]['automation'].pop(field)
            poll()
            expect(page.locator('#offline-settings')).to_be_hidden()
            expect(page.locator('#schedule-settings')).to_be_visible()
            devices[0]['automation'][field] = value
        poll()
        expect(page.locator('#offline-settings')).to_be_visible()
        assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
        page.goto(BASE + ('/phone/settings' if phone else '/settings') + '#widgets')
        expect(page.locator('#carousel-switch')).to_be_enabled()
        expect(page.locator('#carousel-form')).to_be_hidden()
        page.locator('#carousel-switch').click()
        page.locator('#carousel-seconds').fill('2')
        page.locator('#carousel-save').click()
        expect(page.locator('#carousel-state')).to_contain_text('3 to 3600')
        page.locator('#carousel-seconds').fill('15')
        devices[0]['pages'] = 'r'
        poll()
        page.locator('#carousel-save').click()
        expect(page.locator('#carousel-state')).to_contain_text('two active')
        devices[0]['pages'] = 'rb'
        poll()
        page.locator('#carousel-save').click()
        expect(page.locator('#carousel-state')).to_contain_text('Saved')
        assert actions[-1] == ('0','carousel-15')
        expect(page.locator('#carousel-seconds')).not_to_have_attribute('aria-invalid','true')
        if screenshots:
            page.locator('#carousel-settings').screenshot(path=str(screenshots / f'{width}-interval.png'))
            page.screenshot(path=str(screenshots / f'{width}-carousel.png'), full_page=True)
        reject = True
        page.locator('#carousel-switch').click()
        expect(page.locator('#carousel-state')).to_contain_text('Not confirmed')
        expect(page.locator('#carousel-form')).to_be_visible()
        expect(page.locator('#carousel-switch')).to_have_attribute('aria-checked','true')
        reject = False
        page.locator('#carousel-switch').click()
        expect(page.locator('#carousel-form')).to_be_hidden()
        expect(page.locator('#carousel-switch')).to_be_enabled()
        expect(page.locator('#carousel-state')).to_contain_text('Saved')
        assert actions[-1][1] == 'carousel-0'
        poll()
        expect(page.locator('#carousel-seconds')).to_be_hidden()
        expect(page.locator('#carousel-save')).to_be_hidden()
        if screenshots:
            page.screenshot(path=str(screenshots / f'{width}-carousel-off.png'), full_page=True)
        devices[0]['stale'] = True
        poll()
        expect(page.locator('#carousel-switch')).to_be_disabled()
        expect(page.locator('#carousel-state')).to_contain_text('stale')
        devices[0]['stale'] = False
        devices[0]['online'] = False
        poll()
        expect(page.locator('#carousel-switch')).to_be_disabled()
        del devices[0]['automation']
        poll()
        expect(page.locator('#carousel-settings')).to_be_hidden()
        assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
        assert not errors, errors
        page.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--screenshots', type=Path)
    args = parser.parse_args()
    with sync_playwright() as p:
        browser = p.chromium.launch()
        run(browser, args.screenshots)
        browser.close()
    print('PASS: desktop + phone automation, drafts, canonical commands, validation, readback, pending, offline and capability gating.')
