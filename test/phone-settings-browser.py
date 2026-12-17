"""Run with Playwright with Chromium or WebKit; synthetic endpoint, production web assets and SDL controls."""
import argparse
import os
from pathlib import Path
import subprocess
from urllib.parse import parse_qs, urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://display.invalid'


def run(browser, sim, screenshot, widgets_screenshot):
    page = browser.new_page(viewport={'width': 390, 'height': 844}, is_mobile=True, has_touch=True, device_scale_factor=2)
    active = False
    ended = False
    claims = []
    remembered = False
    remember_requests = 0
    remember_failure = False
    resumes = 0
    widget_commands = []
    pending = False
    pending_pages = None
    offline = False
    rejected = False
    extra_devices = False
    hold_next_read = False
    held_reads = []
    def state(action):
        sim.stdin.write(action+'\n'); sim.stdin.flush()
        report = sim.stdout.readline().strip().split(':')
        assert len(report) == 11, report
        b, night, dim, flags, index, count, _, ok, ota, layout, bindings = report
        assert ok == '1', report
        return dict(id='local', online=True, address='192.0.2.10', brightness=int(b), night=night=='1', autoDim=dim=='1', flags=int(flags), index=int(index), count=int(count), ota=ota, release='Preview', pages=layout, bindings=bindings)
    def route(r):
        nonlocal ended, active, remembered, remember_requests, resumes, pending_pages, hold_next_read
        u = urlsplit(r.request.url)
        if u.netloc != 'display.invalid': raise AssertionError('external resource')
        assets = {'/phone':'phone.html','/phone.js':'phone.js','/phone/settings':'settings.html','/settings':'settings.html','/settings.js':'settings.js','/styles.css':'styles.css'}
        if u.path == '/tiles.webp':
            return r.fulfill(path=PUBLIC / 'tiles.webp', content_type='image/webp')
        if u.path in assets:
            return r.fulfill(path=PUBLIC / assets[u.path], headers={'Content-Security-Policy':"default-src 'self'; base-uri 'none'; frame-ancestors 'none'", 'Cache-Control':'no-store'})
        if u.path in ('/phone/resume', '/phone/remember'):
            assert r.request.method == 'POST'
            assert r.request.headers.get('x-meter-dashboard') == '1'
            assert not r.request.post_data
            if u.path == '/phone/resume':
                resumes += 1
                if remembered:
                    active = True
                return r.fulfill(status=200 if remembered else 403, json={})
            assert active and not ended
            remember_requests += 1
            if not remember_failure:
                remembered = True
            return r.fulfill(status=503 if remember_failure else 200, json={})
        if u.path == '/phone/claim':
            assert r.request.method == 'POST'
            assert r.request.headers.get('x-meter-dashboard') == '1'
            assert r.request.headers.get('content-type') == 'text/plain'
            body = r.request.post_data
            assert len(body) == 4 and body.isascii() and body.isdigit()
            claims.append(body)
            if body != '0123':
                return r.fulfill(status=403, json={})
            active = True
            return r.fulfill(status=200, json={})
        if u.path == '/phone/status':
            raise AssertionError('Phone claim must not poll status')
        if u.path == '/phone/end':
            ended = True
            return r.fulfill(json={})
        if u.path == '/api/display-settings':
            assert active and not ended
            if r.request.method=='POST':
                assert r.request.headers.get('x-meter-dashboard')=='1'
                fields=parse_qs(u.query); assert fields['id']==['local']
                action = fields['action'][0]
                if action.startswith('pages-'):
                    assert action in ('pages-rb', 'pages-br', 'pages-r', 'pages-b')
                    widget_commands.append(action)
                    if rejected: return r.fulfill(status=409, json={})
                    pending_pages = action if pending else None
                    if not pending: state(action)
                else: state(action)
                return r.fulfill(json={})
            if pending_pages and not pending:
                state(pending_pages)
                pending_pages = None
            device = state('read')
            device.update(pending=pending, online=not offline)
            devices = [device]
            if extra_devices:
                legacy = {**device, 'id':'legacy', 'address':'192.0.2.11', 'pending':False, 'online':True}
                del legacy['pages']
                del legacy['bindings']
                devices.append(legacy)
            if hold_next_read:
                hold_next_read = False
                held_reads.append((r, devices))
                return
            return r.fulfill(json={'devices':devices})
        r.fulfill(status=404,body='')
    page.route('**/*',route)
    page.goto(BASE+'/phone')
    expect(page.locator('#pin')).to_be_visible()
    expect(page.locator('#remember')).not_to_be_checked()
    expect(page.locator('#claim')).to_be_enabled()
    assert resumes == 1
    assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
    # HTML validation rejects non-ASCII and non-four-digit input without requests.
    for invalid in ('123', 'abcd', '１２３４'):
        page.locator('#pin').fill(invalid)
        page.get_by_role('button', name='Connect to display').click()
        assert claims == []
    page.locator('#pin').fill('9999')
    page.get_by_role('button', name='Connect to display').click()
    expect(page.locator('#feedback')).to_contain_text('Retry the PIN or reopen')
    expect(page).to_have_url(BASE+'/phone')
    expect(page.locator('#pin')).to_have_value('')
    page.locator('#pin').fill('0123')
    page.get_by_role('button', name='Connect to display').click()
    expect(page).to_have_url(BASE+'/phone/settings')
    expect(page.locator('#link')).to_have_text('Connected')
    assert claims == ['9999', '0123']
    assert remember_requests == 0
    page.locator('nav a[href="#button"]').click()
    expect(page.locator('#key-short')).to_have_value('n')
    page.locator('#key-short').select_option('f')
    page.locator('#key-hold').select_option('s')
    page.locator('#key-double').select_option('t')
    page.locator('#identify-key').tap()
    expect(page.locator('#key-save')).to_be_enabled()
    page.locator('#key-save').tap()
    expect(page.locator('#key-hint')).to_have_text('Saved on this display')
    assert state('read')['bindings'] == 'fst'
    page.reload()
    expect(page.locator('#key-double')).to_have_value('t')
    if screenshot:
        for width, path, mode in [(1100, '/settings', 'dark'), (390, '/phone/settings', 'light')]:
            state('theme-'+mode)
            page.set_viewport_size({'width':width, 'height':900 if width>400 else 844})
            page.goto(BASE+path+'#button')
            expect(page.locator('#key-double')).to_have_value('t')
            assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
            page.screenshot(path=str(Path(screenshot).with_name('button-'+mode+'.png')), full_page=True, scale='css')
        state('theme-dark'); page.reload()
        expect(page.locator('#key-double')).to_have_value('t')
    page.locator('#key-defaults').click()
    assert state('read')['bindings'] == 'fst'
    page.locator('#key-save').click()
    expect(page.locator('#key-hint')).to_have_text('Saved on this display')
    assert state('read')['bindings'] == 'np0'
    page.get_by_role('link', name='Appearance').click()
    expect(page.locator('#widgets')).to_be_hidden()
    for mode in ('light', 'dark'):
        page.locator(f'[data-action="theme-{mode}"]').click()
        expect(page.locator('body')).to_have_attribute('data-theme', mode)
        assert bool(state('read')['flags'] & 32) == (mode == 'light')
        page.reload()
        expect(page.locator(f'[data-action="theme-{mode}"]')).to_have_attribute('aria-pressed','true')
    page.locator('#brightness').fill('55'); page.get_by_role('button',name='Apply').click()
    expect(page.locator('#level')).to_have_text('55%'); assert state('read')['brightness']==55
    old=state('read')['night']; page.get_by_role('switch',name='Night mode').click(); expect(page.locator('#night-switch')).to_have_attribute('aria-checked',str(not old).lower()); assert state('read')['night']!=old
    for group, headings in [('Appearance',['Display']),('Account',['Account']),('System',['Wi-Fi','Software update','System']),('Widgets',['Screen lineup'])]:
        page.get_by_role('link', name=group).click()
        for name in headings: expect(page.get_by_role('heading',name=name,exact=True)).to_be_visible()
        assert page.locator('[data-page]:visible').count() == 1
        if group == 'Account':
            for action, index in [('next',2), ('previous',1)]:
                page.locator(f'[data-action={action}]').click()
                expect(page.locator('#account')).to_have_text(f'Account {index} of 2')
    assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
    # Production screenshot tiles, with device readback as the committed order.
    order = page.locator('#widget-order')
    hidden = page.locator('#widget-hidden')
    def tile(key):
        return order.locator(f'li.widget-tile[data-key="{key}"]')
    def toggle(name):
        return page.locator('button.tile-toggle').and_(page.get_by_role('button', name=name, exact=True))
    def check_order(keys):
        expect(order.locator('li.widget-tile')).to_have_count(len(keys))
        assert order.locator('li.widget-tile').evaluate_all('(rows) => rows.map(row => row.dataset.key)') == list(keys)
        expect(tile('s').locator('.tile-title')).to_have_text('Settings')
        assert tile('s').locator('button:not([disabled]), input').count() == 0
    def confirmed(keys):
        expect(order.locator('li.widget-tile')).to_have_count(len(keys))
        expect(order.locator('li.widget-tile').first).to_have_attribute('data-key', keys[0])
        expect(page.locator('#widgets-state')).to_contain_text('Layout saved on display')
        check_order(keys)
        assert order.locator('.is-dragging, .drop-before, .drop-after, [style*="transform"]').count() == 0
        assert state('read')['pages'] == keys.replace('s', '')
    def points(source, target):
        grip = tile(source).locator('button.tile-grip').and_(page.get_by_role('button', name=f'Reorder Usage {"rings" if source == "r" else "bars"}', exact=True))
        grip.scroll_into_view_if_needed()
        origin, destination = grip.bounding_box(), tile(target).bounding_box()
        assert origin and destination
        return (origin['x'] + origin['width']/2, origin['y'] + origin['height']/2), (destination['x'] + destination['width']/2, destination['y'] + destination['height']/2)
    def touch(cdp, kind, point=None):
        cdp.send('Input.dispatchTouchEvent', {'type':kind, 'touchPoints':[] if point is None else [{'x':point[0], 'y':point[1], 'id':1, 'radiusX':5, 'radiusY':5, 'force':1}]})
    state('pages-rb'); page.goto(BASE+'/phone/settings')
    expect(order).to_be_visible()
    assert order.evaluate('(node) => node.tagName') == 'OL'
    confirmed('rbs')
    for key, title in [('r','Usage rings'), ('b','Usage bars'), ('s','Settings')]:
        expect(tile(key).locator('.tile-title')).to_have_text(title)
        expect(tile(key).locator('.tile-preview')).to_be_visible()
        assert '/tiles.webp' in tile(key).locator('.tile-preview').evaluate('(node) => getComputedStyle(node).backgroundImage')
    # Wait for the actual sprite to decode; a CSS URL alone is insufficient.
    page.evaluate("""async () => { const image = new Image(); image.src='/tiles.webp'; await image.decode(); if (!image.naturalWidth || !image.naturalHeight) throw Error('Empty tile sprite'); }""")
    expect(page.locator('#widget-hidden-wrap')).to_be_hidden()
    library_button = page.get_by_role('button', name='Add widget', exact=True)
    library_button.click()
    expect(page.locator('#library-hint')).to_contain_text('All available widgets are already on your display')
    expect(hidden.locator('li.widget-tile')).to_have_count(0)
    library_button.press('Escape'); expect(library_button).to_have_attribute('aria-expanded','false')
    before = len(widget_commands)
    start, end = points('b', 'r')
    page.mouse.move(*start); page.mouse.down()
    page.mouse.move(*end, steps=12)
    # Poll while dragging must neither commit a command nor reset the gesture.
    page.wait_for_timeout(2700)
    assert len(widget_commands) == before and state('read')['pages'] == 'rb'
    check_order('rbs')
    page.mouse.up(); confirmed('brs')
    page.reload(); confirmed('brs')
    if browser.browser_type.name == 'chromium':
        # Genuine Chromium touch input exercises pointer capture and touch-action.
        cdp = page.context.new_cdp_session(page)
        start, end = points('r', 'b')
        before = len(widget_commands)
        touch(cdp, 'touchStart', start)
        for step in range(1, 13):
            touch(cdp, 'touchMove', tuple(start[i] + (end[i]-start[i])*step/12 for i in range(2)))
        page.wait_for_timeout(2700)
        assert len(widget_commands) == before and state('read')['pages'] == 'br'
        check_order('brs')
        touch(cdp, 'touchEnd'); confirmed('rbs')
        # Cancellation discards the preview and restores the acknowledged order.
        start, end = points('b', 'r')
        before = len(widget_commands)
        touch(cdp, 'touchStart', start); touch(cdp, 'touchMove', end)
        touch(cdp, 'touchCancel')
        confirmed('rbs')
        assert len(widget_commands) == before and state('read')['pages'] == 'rb'
        cdp.detach()
    else:
        # WebKit has no CDP touch injection. Exercise the reverse drag via pointer events.
        start, end = points('r', 'b')
        page.mouse.move(*start)
        page.mouse.down()
        page.mouse.move(*end, steps=12)
        page.mouse.up()
        confirmed('rbs')
    grip = tile('r').get_by_role('button', name='Reorder Usage rings', exact=True)
    grip.focus(); page.keyboard.press('ArrowDown'); confirmed('brs')
    expect(grip).to_be_focused()
    page.keyboard.press('ArrowUp'); confirmed('rbs')
    expect(grip).to_be_focused()
    up = page.get_by_role('button', name='Move Usage rings up')
    down = page.get_by_role('button', name='Move Usage rings down')
    expect(up).to_be_disabled()
    down.tap(); confirmed('brs')
    expect(down).to_be_disabled()
    up.click(); confirmed('rbs')
    toggle('Remove Usage bars').click(); confirmed('rs')
    expect(toggle('Remove Usage rings')).to_be_disabled()
    library_button.click()
    expect(page.locator('#widget-hidden-wrap')).to_be_visible()
    expect(hidden.locator('li[data-key="b"]')).to_be_visible()
    if widgets_screenshot: page.locator('#widgets').screenshot(path=str(Path(widgets_screenshot).with_name('library.png')))
    toggle('Add Usage bars').click(); confirmed('rbs')
    toggle('Remove Usage rings').click(); confirmed('bs')
    expect(toggle('Remove Usage bars')).to_be_disabled()
    library_button.click()
    expect(hidden.locator('li[data-key="r"]')).to_be_visible()
    toggle('Add Usage rings').click(); confirmed('brs')
    tile('r').get_by_role('button', name='Reorder Usage rings', exact=True).press('ArrowUp'); confirmed('rbs')
    # Preview the draft immediately; unrelated controls and the last usage stay locked.
    pending = True
    toggle('Remove Usage bars').click()
    expect(page.locator('#widgets-state')).to_contain_text('Waiting for display confirmation')
    check_order('rs')
    expect(library_button).to_be_enabled()
    expect(toggle('Remove Usage rings')).to_be_disabled()
    expect(page.locator('#brightness')).to_be_disabled()
    pending = False
    page.reload(); confirmed('rs')
    rejected = True
    library_button.click()
    toggle('Add Usage bars').click()
    expect(page.locator('#feedback')).to_contain_text('Request not accepted')
    check_order('rs')
    rejected = False
    library_button.click()
    toggle('Add Usage bars').click(); confirmed('rbs')
    offline = True
    page.reload()
    expect(page.locator('#widgets-state')).to_contain_text('offline')
    check_order('rbs')
    for button in order.locator('button').all(): expect(button).to_be_disabled()
    offline = False
    page.reload(); confirmed('rbs')
    # An old poll completing after a command cannot restore stale tiles.
    hold_next_read = True
    page.wait_for_timeout(2700)
    assert len(held_reads) == 1
    toggle('Remove Usage bars').click(); confirmed('rs')
    stale_route, stale_devices = held_reads.pop()
    stale_route.fulfill(json={'devices':stale_devices})
    page.wait_for_timeout(100)
    check_order('rs')
    library_button.click()
    toggle('Add Usage bars').click(); confirmed('rbs')
    tile('b').get_by_role('button', name='Reorder Usage bars', exact=True).press('ArrowUp'); confirmed('brs')
    page.evaluate('scrollTo(0, 0)')
    assert page.viewport_size['width'] == 390
    assert page.evaluate('devicePixelRatio') == 2
    page.evaluate('document.fonts.ready')
    if screenshot: page.screenshot(path=screenshot, full_page=True)
    if widgets_screenshot: page.locator('#widgets').screenshot(path=widgets_screenshot)
    # Desktop shares the editor; legacy devices cannot inherit an active edit.
    extra_devices = True
    page.goto(BASE+'/settings'); page.set_viewport_size({'width':1100, 'height':900})
    expect(page.locator('#panel')).to_be_visible()
    page.locator('#panel').select_option('legacy')
    expect(page.locator('#identify-key')).to_be_disabled()
    expect(page.locator('#key-save')).to_be_disabled()
    expect(page.locator('#key-short')).to_have_value('')
    expect(page.locator('#widgets-state')).to_contain_text('unavailable')
    assert order.locator('li[data-key="r"], li[data-key="b"]').count() == 0
    assert page.locator('#widgets button:not([disabled])').count() == 0
    before = len(widget_commands)
    page.reload(); confirmed('brs')
    page.locator('#panel').select_option('legacy')
    expect(page.locator('#widgets-state')).to_contain_text('unavailable')
    assert len(widget_commands) == before
    page.locator('#panel').select_option('local'); confirmed('brs')
    expect(page.locator('#preview-name')).to_have_text('Usage bars')
    for label in ['Usage rings','Settings','Usage bars']:
        page.locator('#preview-next').click()
        expect(page.locator('#preview-name')).to_have_text(label)
    page.locator('#preview-prev').click()
    expect(page.locator('#preview-name')).to_have_text('Settings')
    assert len(widget_commands) == before
    for group in ['Appearance','Account','System','Widgets']:
        page.get_by_role('link', name=group).click()
        expect(page.locator('h1')).to_have_text(group)
        assert page.locator('[data-page]:visible').count() == 1
    assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
    assert set(widget_commands) == {'pages-rb','pages-br','pages-r','pages-b'}
    extra_devices = False
    page.set_viewport_size({'width':390,'height':844}); page.goto(BASE+'/phone/settings')
    page.locator('#phone-end').click(); expect(page.locator('#link')).to_have_text('Disconnected'); assert ended
    # Opt in after a fresh PIN login, then return without submitting another PIN.
    active = False
    ended = False
    page.goto(BASE+'/phone')
    expect(page.locator('#claim')).to_be_enabled()
    expect(page.locator('#remember')).not_to_be_checked()
    page.locator('#remember').check()
    page.locator('#pin').fill('0123')
    page.locator('#claim').click()
    expect(page).to_have_url(BASE+'/phone/settings')
    assert remember_requests == 1 and remembered
    claim_count = len(claims)
    expect(page.locator('#link')).to_have_text('Connected')
    page.goto('about:blank')
    active = False
    page.goto(BASE+'/phone')
    expect(page).to_have_url(BASE+'/phone/settings')
    assert len(claims) == claim_count and active
    # Failed remembering must retain the PIN session and offer an explicit link.
    expect(page.locator('#link')).to_have_text('Connected')
    page.goto('about:blank')
    remembered = False
    active = False
    remember_failure = True
    page.goto(BASE+'/phone')
    expect(page.locator('#claim')).to_be_enabled()
    page.locator('#remember').check()
    page.locator('#pin').fill('0123')
    page.locator('#claim').click()
    expect(page.locator('#feedback')).to_contain_text('could not be remembered')
    expect(page).to_have_url(BASE+'/phone')
    page.get_by_role('link', name='Continue to settings').click()
    expect(page).to_have_url(BASE+'/phone/settings')
    expect(page.locator('#link')).to_have_text('Connected')
    assert not remembered and remember_requests == 2
    assert page.evaluate('localStorage.length === 0 && sessionStorage.length === 0')
    page.close()


if __name__ == '__main__':
    parser=argparse.ArgumentParser(description=__doc__); parser.add_argument('simulator'); parser.add_argument('--screenshot', help='Full actual mobile settings page'); parser.add_argument('--widgets-screenshot', help='Configured Widget pages section')
    parser.add_argument('--browser', choices=['chromium', 'webkit'], default='chromium')
    args=parser.parse_args()
    with subprocess.Popen([args.simulator,'--settings-stdin'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,env={**os.environ,'SDL_VIDEODRIVER':'dummy'}) as sim:
        try:
            with sync_playwright() as p:
                browser = getattr(p, args.browser).launch()
                run(browser, sim, args.screenshot, args.widgets_screenshot)
                browser.close()
        finally:
            assert sim.stdin is not None
            sim.stdin.close()
    print('PASS: default-off remember device, opt-in, PIN-free return, remember failure continuation, no external traffic or JS storage, four-digit PIN validation, generic 403 retry, immediate browser handoff, shared mobile/desktop widget selection and ordering, fixed required Settings, pending/ack/rejection/offline readback, refresh persistence, old-device isolation, shared dashboard, brightness and night mode via production SDL controller, session end (HTTP transport fixture).')
