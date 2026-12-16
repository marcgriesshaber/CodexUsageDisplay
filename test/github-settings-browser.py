"""Synthetic production-asset GitHub settings checks; no device, account or token required.

Run: python test/github-settings-browser.py --screenshots /tmp/github-settings
Requires Playwright and its Chromium browser. Every network request stays in the mock.
"""
import argparse
from pathlib import Path
from urllib.parse import parse_qs, urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://display.invalid'


def run(browser, screenshots):
    device = dict(id='synthetic', online=True, address='192.0.2.10', brightness=70,
                  night=False, autoDim=True, flags=127, index=1, count=2,
                  ota='Up to date', release='Synthetic preview', pages='rb', bindings='np0',
                  github=dict(state='connected', login='octocat', code=''))
    actions, external = [], []
    page = browser.new_page(viewport=dict(width=1280, height=1050), device_scale_factor=1)

    def route(request):
        url = urlsplit(request.request.url)
        if url.netloc != 'display.invalid':
            external.append(request.request.url)
            return request.abort()
        assets = {'/settings': 'settings.html', '/phone/settings': 'settings.html',
                  '/settings.js': 'settings.js', '/styles.css': 'styles.css', '/tiles.webp': 'tiles.webp'}
        if url.path in assets:
            return request.fulfill(path=PUBLIC / assets[url.path])
        if url.path == '/api/display-settings':
            if request.request.method == 'POST':
                assert request.request.headers.get('x-meter-dashboard') == '1'
                fields = parse_qs(url.query)
                assert fields['id'] == ['synthetic']
                action = fields['action'][0]
                actions.append(action)
                if action.startswith('pages-'):
                    pages = action[6:]
                    assert len(set(pages)) == len(pages) and set(pages) <= set('rbpvi')
                    assert set(pages) & set('rb')
                    device['pages'] = pages
                elif action.startswith('gh-user-'):
                    device['github'] = dict(state='connected', login=action[8:], code='')
                elif action.startswith('gh-auth-'):
                    device['github'] = dict(state='pending', login='', code='ABCD-EFGH')
                elif action == 'gh-off':
                    device['github'] = dict(state='off', login='', code='')
                else:
                    raise AssertionError('Unexpected action: ' + action)
                return request.fulfill(json={})
            return request.fulfill(json={'devices': [device]})
        return request.fulfill(status=404, body='')

    page.route('**/*', route)
    def load(hash='widgets', phone=False):
        page.goto('about:blank')
        page.goto(BASE + ('/phone/settings' if phone else '/settings') + '#' + hash)
        expect(page.locator('#link')).to_have_text('Connected')
    order = page.locator('#widget-order')
    def check(keys):
        expect(order.locator('.widget-tile')).to_have_count(len(keys))
        assert order.locator('.widget-tile').evaluate_all('(rows) => rows.map(row => row.dataset.key).join("")') == keys
        assert order.locator('[data-key="s"] button').count() == 0
    def saved(keys):
        expect(page.locator('#widgets-state')).to_contain_text('Layout saved')
        check(keys + 's')
        assert device['pages'] == keys
    def add(name):
        if page.locator('#widget-hidden-wrap').is_hidden(): page.locator('#widget-add').click()
        page.get_by_role('button', name='Add ' + name, exact=True).click()
    def capture(name):
        if screenshots:
            screenshots.mkdir(parents=True, exist_ok=True)
            page.evaluate('document.fonts.ready')
            assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
            page.screenshot(path=str(screenshots / (name + '.png')), full_page=True)

    load()
    saved('rb')
    page.locator('#widget-add').click()
    expect(page.locator('#widget-hidden-wrap')).to_contain_text('Harness')
    expect(page.locator('#widget-hidden-wrap')).to_contain_text('GitHub')
    for name in ['Pull requests', 'Review requests', 'Assigned issues']:
        expect(page.get_by_role('button', name='Add ' + name, exact=True)).to_be_enabled()
    capture('desktop-library')
    for name, keys in [('Pull requests','rbp'), ('Review requests','rbpv'), ('Assigned issues','rbpvi')]:
        add(name); saved(keys)
    # Any widget can cross every other widget. Settings stays pinned at the end.
    page.get_by_role('button', name='Move Assigned issues up', exact=True).click(); saved('rbpiv')
    page.get_by_role('button', name='Reorder Assigned issues', exact=True).press('ArrowUp'); saved('rbipv')
    page.get_by_role('button', name='Reorder Assigned issues', exact=True).press('ArrowUp'); saved('ribpv')
    page.get_by_role('button', name='Reorder Assigned issues', exact=True).press('ArrowUp'); saved('irbpv')
    # Full-distance drag: move the last tile above the first tile.
    source = order.locator('[data-key="v"] .tile-grip')
    source.scroll_into_view_if_needed()
    a, b = source.bounding_box(), order.locator('[data-key="i"]').bounding_box()
    page.mouse.move(a['x'] + a['width']/2, a['y'] + a['height']/2)
    page.mouse.down()
    page.mouse.move(b['x'] + b['width']/2, b['y'] + b['height']/2, steps=20)
    before_drag = len(actions)
    page.wait_for_timeout(2700)
    assert len(actions) == before_drag
    check('irbpvs')
    page.mouse.up(); saved('virbp')
    source = order.locator('[data-key="v"] .tile-grip')
    source.scroll_into_view_if_needed()
    a, b = source.bounding_box(), order.locator('[data-key="p"]').bounding_box()
    page.mouse.move(a['x'] + a['width']/2, a['y'] + a['height']/2)
    page.mouse.down()
    page.mouse.move(b['x'] + b['width']/2, b['y'] + b['height'] - 4, steps=20)
    page.mouse.up(); saved('irbpv')
    for keys in ['irbvp', 'irvbp', 'ivrbp', 'virbp']:
        page.get_by_role('button', name='Move Review requests up', exact=True).click(); saved(keys)
    page.get_by_role('button', name='Remove Usage bars', exact=True).click(); saved('virp')
    expect(page.get_by_role('button', name='Remove Usage rings', exact=True)).to_be_disabled()
    before = len(actions)
    names = []
    for _ in range(5):
        names.append(page.locator('#preview-name').inner_text())
        page.locator('#preview-next').click()
    assert set(names) == {'Review requests','Assigned issues','Usage rings','Pull requests','Settings'}
    assert len(actions) == before
    capture('desktop-connected')
    device['flags'] &= ~32
    load(); capture('desktop-connected-dark')
    device['flags'] |= 32
    # Phone uses the same production editor and grouping.
    page.set_viewport_size(dict(width=390, height=844))
    load(phone=True); saved('virp'); capture('phone-connected')
    device['flags'] &= ~32
    load(phone=True); capture('phone-connected-dark')
    device['flags'] |= 32
    load(phone=True)
    page.locator('#widget-add').click(); capture('phone-library')
    load('account', phone=True)
    capture('phone-account-connected')
    # Unknown or absent capability must not expose GitHub controls or addable tiles.
    device.pop('github')
    device['pages'] = 'rb'
    load('account'); expect(page.locator('#github-settings')).to_be_hidden()
    load(); page.locator('#widget-add').click()
    assert page.get_by_role('button', name='Add Assigned issues', exact=True).count() == 0
    device['github'] = dict(state='future-state', login='ignored', code='ignored')
    load('account'); expect(page.locator('#github-settings')).to_be_hidden()
    device['github'] = dict(state='off', login='', code='')
    device['pages'] = 'rb'
    load('account')
    # Form validation must reject invalid input without sending any command.
    username = page.locator('#github-user')
    client = page.locator('#github-client')
    before = len(actions)
    for value in ['', '-octocat', 'octocat-', 'octo--cat', 'octo_cat', 'octo cat']:
        username.fill(value)
        page.locator('#github-user-connect').click()
        assert len(actions) == before, value
    username.fill('octocat')
    page.locator('#github-user-connect').click()
    expect(page.locator('#github-status')).to_contain_text('octocat')
    assert actions[-1] == 'gh-user-octocat'
    page.locator('#github-off').click()
    expect(page.locator('#github-status')).to_contain_text('Off')
    page.locator('details.github-advanced summary').click()
    before = len(actions)
    for value in ['', 'short', 'abcdefghij-', 'abcdefghij_']:
        client.fill(value)
        page.locator('#github-auth').click()
        assert len(actions) == before, value
    username.fill('octocat')
    client.fill('Ov23liSynthetic12345')
    page.locator('#github-title').click()
    page.set_viewport_size(dict(width=1280, height=1050))
    capture('desktop-account-connect')
    page.set_viewport_size(dict(width=390, height=844))
    load('account', phone=True)
    page.locator('details.github-advanced summary').click()
    username.fill('octocat')
    client.fill('Ov23liSynthetic12345')
    page.locator('#github-title').click()
    capture('phone-account-connect')
    page.locator('#github-auth').click()
    expect(page.locator('#github-settings')).to_contain_text('ABCD-EFGH')
    expect(page.locator('a[href="https://github.com/login/device"]')).to_be_visible()
    assert actions[-1] == 'gh-auth-Ov23liSynthetic12345'
    page.locator('#github-off').click()
    expect(page.locator('#github-status')).to_have_text('Off')
    assert actions[-1] == 'gh-off'
    for state in ['cached', 'error', 'denied', 'expired', 'loading']:
        device['github'] = dict(state=state, login='octocat', code='')
        load('account', phone=True)
        expect(page.locator('#github-settings')).to_be_visible()
        expect(page.locator('#github-title .github-mark')).to_be_visible()
        assert 'undefined' not in page.locator('#github-settings').inner_text()
        load(phone=True)
        page.locator('#widget-add').click()
        expect(page.locator('.library-group-title .github-mark')).to_be_visible()
        button = page.get_by_role('button', name='Add Pull requests', exact=True)
        if state == 'cached': expect(button).to_be_enabled()
        else: expect(button).to_be_disabled()
    assert not external
    assert page.evaluate('localStorage.length === 0 && sessionStorage.length === 0')
    page.close()


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--screenshots', type=Path)
    parser.add_argument('--browser', choices=['chromium', 'firefox', 'webkit'], default='chromium')
    args = parser.parse_args()
    with sync_playwright() as playwright:
        browser = getattr(playwright, args.browser).launch()
        run(browser, args.screenshots)
        browser.close()
    print('PASS: synthetic desktop/phone GitHub grouping, arbitrary ordering, drag, required usage, preview, capability, connect validation, pending/cancel and statuses; no external traffic or browser storage.')
