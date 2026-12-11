"""Run with playwright + Chromium; synthetic endpoint, production web assets and SDL controls."""
import argparse
import os
from pathlib import Path
import subprocess
from urllib.parse import parse_qs, urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://display.invalid'


def run(browser, sim, screenshot):
    page = browser.new_page(viewport={'width': 390, 'height': 844}, is_mobile=True, has_touch=True)
    active = False
    ended = False
    claims = []
    remembered = False
    remember_requests = 0
    remember_failure = False
    resumes = 0
    def state(action):
        sim.stdin.write(action+'\n'); sim.stdin.flush()
        report = sim.stdout.readline().strip().split(':', 8)
        assert len(report) == 9, report
        b, night, dim, flags, index, count, _, ok, ota = report
        assert ok == '1', report
        return dict(id='local', online=True, address='192.0.2.10', brightness=int(b), night=night=='1', autoDim=dim=='1', flags=int(flags), index=int(index), count=int(count), ota=ota, release='Preview')
    def route(r):
        nonlocal ended, active, remembered, remember_requests, resumes
        u = urlsplit(r.request.url)
        if u.netloc != 'display.invalid': raise AssertionError('external resource')
        assets = {'/phone':'phone.html','/phone.js':'phone.js','/phone/settings':'settings.html','/settings.js':'settings.js','/styles.css':'styles.css'}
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
                fields=parse_qs(u.query); assert fields['id']==['local']; state(fields['action'][0]); return r.fulfill(json={})
            return r.fulfill(json={'devices':[state('read')]})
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
    if screenshot: page.screenshot(path=screenshot,full_page=True)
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
    active = False
    page.goto(BASE+'/phone')
    expect(page).to_have_url(BASE+'/phone/settings')
    assert len(claims) == claim_count and active
    # Failed remembering must retain the PIN session and offer an explicit link.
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
    parser=argparse.ArgumentParser(description=__doc__); parser.add_argument('simulator'); parser.add_argument('--screenshot'); args=parser.parse_args()
    with subprocess.Popen([args.simulator,'--settings-stdin'],stdin=subprocess.PIPE,stdout=subprocess.PIPE,text=True,env={**os.environ,'SDL_VIDEODRIVER':'dummy'}) as sim:
        try:
            with sync_playwright() as p:
                browser=p.chromium.launch(); run(browser,sim,args.screenshot); browser.close()
        finally:
            assert sim.stdin is not None
            sim.stdin.close()
    print('PASS: default-off remember device, opt-in, PIN-free return, remember failure continuation, no external traffic or JS storage, four-digit PIN validation, generic 403 retry, immediate Chromium handoff, shared dashboard, brightness and night mode via production SDL controller, session end (HTTP transport fixture).')
