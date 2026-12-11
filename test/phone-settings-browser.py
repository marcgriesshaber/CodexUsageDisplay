"""Run with playwright + Chromium; synthetic endpoint, production web assets and SDL controls."""
import argparse
import os
from pathlib import Path
import subprocess
from urllib.parse import parse_qs, urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://display.invalid'


def run(browser, sim, screenshot, widgets_screenshot):
    page = browser.new_page(viewport={'width': 390, 'height': 844}, is_mobile=True, has_touch=True)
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
        report = sim.stdout.readline().strip().split(':', 9)
        assert len(report) == 10, report
        b, night, dim, flags, index, count, _, ok, ota, layout = report
        assert ok == '1', report
        return dict(id='local', online=True, address='192.0.2.10', brightness=int(b), night=night=='1', autoDim=dim=='1', flags=int(flags), index=int(index), count=int(count), ota=ota, release='Preview', pages=layout)
    def route(r):
        nonlocal ended, active, remembered, remember_requests, resumes, pending_pages, hold_next_read
        u = urlsplit(r.request.url)
        if u.netloc != 'display.invalid': raise AssertionError('external resource')
        assets = {'/phone':'phone.html','/phone.js':'phone.js','/phone/settings':'settings.html','/settings':'settings.html','/settings.js':'settings.js','/styles.css':'styles.css'}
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
    page.locator('#brightness').fill('55'); page.get_by_role('button',name='Apply').click()
    expect(page.locator('#level')).to_have_text('55%'); assert state('read')['brightness']==55
    old=state('read')['night']; page.get_by_role('switch',name='Night mode').click(); expect(page.locator('#night-switch')).to_have_attribute('aria-checked',str(not old).lower()); assert state('read')['night']!=old
    for name in ['Display','Wi-Fi','Account','Software update','System']: expect(page.get_by_role('heading',name=name,exact=True)).to_be_visible()
    assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
    # Production SDL layout readback, both independent choices and accessible ordering.
    state('pages-rb'); page.goto(BASE+'/phone/settings'); page.evaluate('window.scrollTo(0, 0)')
    rings = page.get_by_role('checkbox', name='Usage rings')
    bars = page.get_by_role('checkbox', name='Usage bars')
    expect(rings).to_be_checked(); expect(bars).to_be_checked()
    page.evaluate('scrollTo(0, 0)')
    expect(page.locator('#widgets')).to_be_in_viewport()
    bars.click()
    expect(rings).to_be_disabled(); expect(bars).not_to_be_checked()
    assert state('read')['pages'] == 'r'
    bars.click(); expect(rings).to_be_enabled()
    page.get_by_role('button', name='Move up: Usage bars', exact=True).click()
    expect(page.locator('#widget-order li').first).to_contain_text('Usage bars')
    assert state('read')['pages'] == 'br'
    page.reload()
    expect(page.locator('#widget-order li').first).to_contain_text('Usage bars')
    rings.click(); expect(bars).to_be_disabled()
    assert state('read')['pages'] == 'b'
    rings.click(); expect(bars).to_be_enabled()
    page.get_by_role('button', name='Move down: Usage bars', exact=True).click()
    expect(page.locator('#widget-order li').first).to_contain_text('Usage rings')
    fixed = page.locator('#widget-order li').last
    expect(fixed).to_have_text('SettingsAlways last · required')
    assert fixed.locator('button, input').count() == 0
    # Pending commands must keep old readback locked until the device acknowledges.
    pending = True
    bars.click()
    expect(page.locator('#widgets-state')).to_contain_text('Waiting for display confirmation')
    expect(bars).to_be_checked(); expect(bars).to_be_disabled(); expect(rings).to_be_disabled()
    pending = False
    page.reload(); expect(bars).not_to_be_checked(); expect(rings).to_be_disabled()
    rejected = True
    bars.click()
    expect(page.locator('#feedback')).to_contain_text('Request not accepted')
    expect(bars).not_to_be_checked()
    rejected = False
    bars.click(); expect(rings).to_be_enabled()
    offline = True
    page.reload(); expect(bars).to_be_disabled(); expect(rings).to_be_disabled()
    offline = False
    page.reload(); expect(bars).to_be_enabled()
    # An older poll completing after a command must not overwrite its readback.
    hold_next_read = True
    page.wait_for_timeout(2700)
    assert len(held_reads) == 1
    bars.click(); expect(bars).not_to_be_checked()
    stale_route, stale_devices = held_reads.pop()
    stale_route.fulfill(json={'devices':stale_devices})
    page.wait_for_timeout(100)
    expect(bars).not_to_be_checked()
    bars.click(); expect(rings).to_be_enabled()
    page.evaluate('scrollTo(0, 0)')
    if screenshot: page.screenshot(path=screenshot,full_page=True)
    if widgets_screenshot: page.locator('#widgets').screenshot(path=widgets_screenshot)
    # Desktop uses the same controls. Switching displays must not carry an edit.
    extra_devices = True
    page.goto(BASE+'/settings'); page.set_viewport_size({'width':1100, 'height':900})
    expect(page.locator('#panel')).to_be_visible()
    page.locator('#panel').select_option('legacy')
    expect(page.locator('#widgets-state')).to_contain_text('unavailable')
    expect(rings).not_to_be_checked(); expect(bars).not_to_be_checked()
    expect(rings).to_be_disabled(); expect(bars).to_be_disabled()
    assert page.locator('#widget-order button').count() == 0
    before = len(widget_commands)
    page.reload(); expect(rings).to_be_checked()
    page.locator('#panel').select_option('legacy')
    expect(bars).to_be_disabled()
    assert len(widget_commands) == before
    page.locator('#panel').select_option('local')
    expect(rings).to_be_checked(); expect(bars).to_be_checked()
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
    parser=argparse.ArgumentParser(description=__doc__); parser.add_argument('simulator'); parser.add_argument('--screenshot', help='Full actual mobile settings page'); parser.add_argument('--widgets-screenshot', help='Configured Widget pages section'); args=parser.parse_args()
    with subprocess.Popen([args.simulator,'--settings-stdin'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,env={**os.environ,'SDL_VIDEODRIVER':'dummy'}) as sim:
        try:
            with sync_playwright() as p:
                browser=p.chromium.launch(); run(browser,sim,args.screenshot,args.widgets_screenshot); browser.close()
        finally:
            assert sim.stdin is not None
            sim.stdin.close()
    print('PASS: default-off remember device, opt-in, PIN-free return, remember failure continuation, no external traffic or JS storage, four-digit PIN validation, generic 403 retry, immediate Chromium handoff, shared mobile/desktop widget selection and ordering, fixed required Settings, pending/ack/rejection/offline readback, refresh persistence, old-device isolation, shared dashboard, brightness and night mode via production SDL controller, session end (HTTP transport fixture).')
