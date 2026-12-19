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
    device: dict = dict(id='synthetic', online=True, address='192.0.2.10', brightness=70,
                  night=False, autoDim=True, flags=127, index=1, count=2,
                  ota='Up to date', release='Synthetic preview', pages='rb', bindings='np0',
                  github=dict(state='connected', login='octocat', code=''))
    actions, external = [], []
    connect_state = 'missing'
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
                elif action == 'gh-connect':
                    device['github'] = dict(state=connect_state, login='', code='ABCD-EFGH' if connect_state == 'pending' else '')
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
    expect(page.locator('#github-info')).to_contain_text('Public profile only')
    device['github'] = dict(state='connected', login='octocat', authenticated=True)
    load('account', phone=True)
    expect(page.locator('#github-info')).to_contain_text('private and organization')
    capture('phone-authenticated')
    page.set_viewport_size(dict(width=1280, height=1050))
    load('account')
    expect(page.locator('#github-info')).to_contain_text('Read-only')
    capture('desktop-authenticated')
    page.set_viewport_size(dict(width=390, height=844))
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
    install = page.locator('#github-install')
    connect = page.locator('#github-connect')
    page.click('#add-toggle'); page.click('#add-github')
    assert not page.locator('#github-user').count()
    expect(install).to_be_hidden()
    expect(connect).to_be_visible()
    assert not page.locator('#github-client').count()
    page.set_viewport_size(dict(width=1280, height=1050))
    capture('desktop-account-connect')
    connect.click()
    expect(install).to_be_visible()
    expect(install).to_have_attribute('href','https://cli.github.com/')
    expect(install).to_have_attribute('rel','noopener noreferrer')
    expect(connect).to_have_text('Try again')
    capture('desktop-cli-missing')
    connect_state = 'signin'; connect.click()
    expect(install).to_be_hidden()
    expect(page.locator('#github-help')).to_contain_text('gh auth login')
    connect_state = 'error'; connect.click()
    expect(page.locator('#github-help')).to_be_hidden()
    expect(page.locator('#github-info')).to_contain_text('permissions')
    page.locator('#github-back').click()
    expect(page.locator('#github-status')).to_contain_text('Off')
    page.set_viewport_size(dict(width=390, height=844))
    load('account', phone=True)
    capture('phone-account-connect')
    page.click('#add-toggle'); page.click('#add-github')
    connect_state = 'pending'
    connect.click()
    expect(page.locator('#github-settings')).to_contain_text('ABCD-EFGH')
    expect(page.locator('a[href="https://github.com/login/device"]')).to_be_visible()
    assert actions[-1] == 'gh-connect'
    page.locator('#github-back').click()
    expect(page.locator('#github-status')).to_have_text('Off')
    assert actions[-1] == 'gh-off'
    load(phone=True)
    before = len(actions)
    add('Review requests')
    dialog = page.locator('#github-dialog')
    expect(dialog).to_be_visible()
    if screenshots: page.screenshot(path=str(screenshots/'phone-add-github.png'))
    page.locator('#github-back').click()
    expect(dialog).to_be_hidden()
    assert len(actions) == before
    check('rbs')
    add('Assigned issues'); connect.click()
    expect(page.locator('#github-code')).to_be_visible()
    page.locator('#github-back').click()
    expect(dialog).to_be_hidden()
    expect(page.locator('#widget-add')).to_be_enabled()
    assert actions[-1] == 'gh-off'
    check('rbs')
    add('Review requests'); connect.click()
    expect(page.locator('#github-code')).to_be_visible()
    device['pages'] = 'br'
    device['github'] = dict(state='connected',login='octocat')
    expect(dialog).to_be_hidden(timeout=7000)
    expect(order.locator('[data-key="v"]')).to_be_visible()
    saved('brv')
    assert actions[-2:] == ['gh-connect','pages-brv']
    device['pages'] = 'rb'; device['github'] = dict(state='off')
    load(phone=True); connect_state = 'missing'; add('Pull requests'); connect.click()
    expect(install).to_be_visible(); saved('rb')
    if screenshots: page.screenshot(path=str(screenshots/'phone-cli-missing.png'))
    connect_state = 'signin'; connect.click()
    expect(install).to_be_hidden(); expect(page.locator('#github-help')).to_be_visible()
    if screenshots: page.screenshot(path=str(screenshots/'phone-cli-login.png'))
    connect_state = 'connected'; connect.click()
    expect(order.locator('[data-key="p"]')).to_be_visible(); saved('rbp')
    device['pages'] = 'rb'
    for state in ['cached', 'error', 'denied', 'expired', 'loading']:
        device['github'] = dict(state=state, login='octocat', code='')
        load('account', phone=True)
        if state != 'cached':
            page.click('#add-toggle'); page.click('#add-github')
        expect(page.locator('#github-settings')).to_be_visible()
        expect(page.locator('#github-title .github-mark')).to_be_visible()
        assert 'undefined' not in page.locator('#github-settings').inner_text()
        load(phone=True)
        page.locator('#widget-add').click()
        expect(page.locator('.library-group-title .github-mark')).to_be_visible()
        button = page.get_by_role('button', name='Add Pull requests', exact=True)
        expect(button).to_be_enabled()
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
