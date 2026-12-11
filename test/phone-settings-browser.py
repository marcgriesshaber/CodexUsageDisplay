"""Run with playwright + Chromium; synthetic endpoint, production web assets and SDL controls."""
import argparse
import os
from pathlib import Path
import subprocess
from urllib.parse import parse_qs, urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'https://display.invalid'


def run(browser, sim, screenshot):
    page = browser.new_page(viewport={'width': 390, 'height': 844}, is_mobile=True, has_touch=True)
    active = False
    ended = False
    def state(action):
        sim.stdin.write(action+'\n'); sim.stdin.flush()
        report = sim.stdout.readline().strip().split(':', 8)
        assert len(report) == 9, report
        b, night, dim, flags, index, count, _, ok, ota = report
        assert ok == '1', report
        return dict(id='local', online=True, address='192.0.2.10', brightness=int(b), night=night=='1', autoDim=dim=='1', flags=int(flags), index=int(index), count=int(count), ota=ota, release='Preview')
    def route(r):
        nonlocal ended
        u = urlsplit(r.request.url)
        if u.netloc != 'display.invalid': raise AssertionError('external resource')
        assets = {'/phone':'phone.html','/phone.js':'phone.js','/phone/settings':'settings.html','/settings.js':'settings.js','/styles.css':'styles.css'}
        if u.path in assets:
            return r.fulfill(path=PUBLIC / assets[u.path], headers={'Content-Security-Policy':"default-src 'self'; base-uri 'none'; frame-ancestors 'none'", 'Cache-Control':'no-store'})
        if u.path == '/phone/claim':
            assert r.request.method=='POST' and r.request.post_data == 'a'*64
            return r.fulfill(json={'code':'135790'})
        if u.path == '/phone/status': return r.fulfill(json={'active':active})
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
    page.goto(BASE+'/phone#'+'a'*64)
    expect(page).to_have_url(BASE+'/phone'); page.get_by_role('button',name='Connect to display').click()
    expect(page.locator('#code')).to_have_text('135790'); active = True
    expect(page).to_have_url(BASE+'/phone/settings'); expect(page.locator('#link')).to_have_text('Connected')
    page.locator('#brightness').fill('55'); page.get_by_role('button',name='Apply').click()
    expect(page.locator('#level')).to_have_text('55%'); assert state('read')['brightness']==55
    old=state('read')['night']; page.get_by_role('switch',name='Night mode').click(); expect(page.locator('#night-switch')).to_have_attribute('aria-checked',str(not old).lower()); assert state('read')['night']!=old
    for name in ['Display','Wi-Fi','Account','Software update','System']: expect(page.get_by_role('heading',name=name,exact=True)).to_be_visible()
    assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
    if screenshot: page.screenshot(path=screenshot,full_page=True)
    page.locator('#phone-end').click(); expect(page.locator('#link')).to_have_text('Disconnected'); assert ended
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
    print('PASS: phone-width Chromium handoff, shared dashboard, brightness and night mode via production SDL controller, session end (HTTP transport fixture).')
