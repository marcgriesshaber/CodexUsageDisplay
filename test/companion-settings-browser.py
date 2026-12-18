"""Exercise the shared settings UI with synthetic companion reports only."""
import argparse
from pathlib import Path
from urllib.parse import urlsplit
from playwright.sync_api import sync_playwright, expect

PUBLIC = Path(__file__).resolve().parents[1] / 'public'
BASE = 'http://127.0.0.1:8787'


def run(browser, out, baseline):
    page = browser.new_page(viewport={'width': 1200, 'height': 980})
    errors, posts = [], []
    page.on('pageerror', lambda e: errors.append(str(e)))
    report: dict = dict(installation='windows-service', release='1.3.6', autoUpdate=True,
                  updateState='current', displayRelease='1.3.6', issues=[], managed=True,
                  lastUpdate='2026-12-18T07:20:00Z', lastCheck='2026-12-18T07:21:00Z')
    device = dict(id='test', address='192.0.2.10', widgets=5, pages='rb', online=True,
                  flags=127, brightness=70, bindings='np0', count=1, index=1, release='1.3.6')

    def route(r):
        u = urlsplit(r.request.url)
        if u.netloc != '127.0.0.1:8787':
            errors.append('external request')
            return r.abort()
        if u.path == '/api/display-settings':
            return r.fulfill(json={'devices':[device], 'companion':report})
        if u.path == '/api/companion/check':
            assert r.request.method == 'POST' and r.request.headers.get('x-meter-dashboard') == '1'
            posts.append(u.path)
            report.update(updateState='updating', release='1.3.5')
            return r.fulfill(status=202,json={'accepted':True})
        name = 'settings.html' if u.path in ('/settings','/phone/settings') else u.path[1:]
        if name not in ('settings.html','settings.js','styles.css','tiles.webp'):
            return r.fulfill(status=404)
        return r.fulfill(path=PUBLIC/name, headers={'Content-Security-Policy':"default-src 'self'; script-src 'self'; style-src 'self'; img-src 'self'"})

    page.route('**/*', route)
    def load(phone=False):
        page.goto(BASE + ('/phone/settings' if phone else '/settings') + '#system')
        expect(page.locator('#version')).to_contain_text('1.3.6')
        assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')

    def shot(name):
        if out:
            out.mkdir(parents=True,exist_ok=True)
            page.screenshot(path=str(out / (name+'.png')),full_page=True)

    load()
    if baseline:
        shot('before')
        return
    card = page.locator('#companion')
    check = page.locator('#companion-check')
    expect(card).to_contain_text('In sync')
    expect(card).to_contain_text('Windows service')
    shot('in-sync')
    check.click()
    expect(card).to_contain_text('Updating')
    expect(check).to_be_disabled()
    assert len(posts)==1
    report.update(updateState='failed')
    expect(card).to_contain_text('Update failed')
    shot('failed')
    report.update(installation='standalone', managed=False, release=None, autoUpdate=False, registeredRelease='1.2.17',
                  issues=['UNMANAGED_INSTANCE','MANAGED_SERVICE_STOPPED'], updateState='disabled', lastUpdate=None)
    load()
    expect(card).to_contain_text('Service stopped')
    expect(check).to_be_hidden()
    shot('repair')
    device.update(flags=95)
    page.set_viewport_size({'width':390,'height':844})
    load()
    shot('narrow')
    load(True)
    expect(card).to_be_hidden()
    assert not errors, errors
    print('PASS: sync, update request, failure, repair, narrow layout, phone isolation')


if __name__ == '__main__':
    parser=argparse.ArgumentParser()
    parser.add_argument('--screenshots',type=Path)
    parser.add_argument('--baseline', action='store_true')
    args=parser.parse_args()
    with sync_playwright() as pw:
        browser=pw.chromium.launch()
        run(browser,args.screenshots,args.baseline)
        browser.close()
