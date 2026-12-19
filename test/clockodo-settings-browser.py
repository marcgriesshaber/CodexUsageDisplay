"""Exercise the shared editor with a synthetic device, never provider credentials."""
from pathlib import Path
from urllib.parse import urlsplit, parse_qs
import sys
from playwright.sync_api import sync_playwright, expect

public = Path(__file__).resolve().parents[1] / 'public'
out = Path(sys.argv[1]) if len(sys.argv)>1 else None
if out: out.mkdir(parents=True,exist_ok=True)

def run(browser,phone):
    device: dict=dict(id='fixture',address='192.0.2.10',widgets=6,pages='rp',online=True,pending=False,
                flags=65,brightness=75,bindings='np0',count=1,index=1,github=dict(state='off'))
    state='off'
    page=browser.new_page(viewport=dict(width=390 if phone else 1280,height=844 if phone else 960))
    errors=[]
    page.on('pageerror',lambda e: errors.append(str(e)))
    def route(r):
        nonlocal state
        u=urlsplit(r.request.url)
        assert u.netloc=='meter.invalid'
        if u.path=='/api/github':
            assert not phone and r.request.method=='POST' and r.request.headers['x-meter-dashboard']=='1'
            assert parse_qs(u.query)['action']==['gh-connect']
            device['github']=dict(state='connected',login='octocat',authenticated=True)
            return r.fulfill(json={},status=202)
        if u.path=='/api/display-settings':
            if r.request.method=='POST':
                action=parse_qs(u.query)['action'][0]
                if action=='gh-connect':
                    device['github']=dict(state='connected',login='octocat',authenticated=True)
                    return r.fulfill(json={})
                assert action.startswith('pages-')
                device['pages']=action[6:]
                return r.fulfill(json={})
            return r.fulfill(json={'devices':[device],**({} if phone else {'clockodo':state,'github':device['github']})})
        if u.path=='/api/clockodo':
            assert not phone and not u.query and r.request.headers['x-meter-dashboard']=='1'
            data=r.request.post_data_json
            if data.get('disconnect'): state='off'
            elif data['apiKey']=='invalid': return r.fulfill(status=422,json={})
            else:
                assert data==dict(email='demo@example.com',apiKey='fixture-only')
                state='connected'
            return r.fulfill(json={'clockodo':state})
        if u.path in ('/settings','/phone/settings'): return r.fulfill(path=public/'settings.html')
        if u.path in ('/tiles.webp','/styles.css','/settings.js'): return r.fulfill(path=public/u.path[1:])
        return r.fulfill(status=404)
    def shot(name):
        assert page.evaluate('document.documentElement.scrollWidth <= innerWidth')
        if out: page.screenshot(path=out/(('phone-' if phone else 'desktop-')+name+'.png'),full_page=True)
    page.route('**/*',route)
    page.goto('http://meter.invalid'+('/phone' if phone else '')+'/settings#account')
    expect(page.locator('#add-toggle')).to_be_visible()
    expect(page.locator('#available-github')).to_be_visible()
    expect(page.locator('#github-settings')).to_be_hidden()
    expect(page.locator('#clockodo-form')).to_be_hidden()
    if not phone: expect(page.locator('#available-clockodo')).to_be_visible()
    shot('account')
    page.click('#add-toggle')
    shot('providers')
    page.click('#add-github')
    expect(page.locator('#github-dialog')).to_be_visible()
    shot('github')
    page.click('#github-connect')
    expect(page.locator('#github-dialog')).to_be_hidden()
    expect(page.locator('#available-github')).to_be_hidden()
    assert device['pages']=='rp'
    if phone: expect(page.locator('#clockodo-key')).to_be_hidden()
    else:
        expect(page.locator('#available-clockodo')).to_be_visible()
        shot('one-left')
        page.click('#add-toggle')
        expect(page.locator('#add-github')).to_be_hidden()
        page.click('#add-clockodo')
        shot('clockodo')
        page.fill('#clockodo-key','clear-on-close')
        page.keyboard.press('Escape')
        expect(page.locator('#clockodo-key')).to_have_value('')
        page.click('#add-clockodo')
        page.fill('#clockodo-email','demo@example.com')
        page.fill('#clockodo-key','invalid')
        page.click('#clockodo-connect')
        expect(page.locator('#clockodo-feedback')).to_contain_text('Check the email')
        expect(page.locator('#clockodo-key')).to_have_value('')
        shot('error')
        page.fill('#clockodo-key','fixture-only')
        page.click('#clockodo-connect')
        expect(page.locator('#clockodo-status')).to_have_text('Connected')
        expect(page.locator('#add-account')).to_be_hidden()
        expect(page.locator('#clockodo-dialog')).to_be_hidden()
        shot('connected')
    page.click('a[href="#widgets"]')
    for key in 'DWK':
        if page.is_hidden('#widget-hidden-wrap'): page.click('#widget-add')
        group=page.locator('.library-category').filter(has_text='Clockodo')
        if not group.evaluate('d=>d.open'): group.locator('summary').click()
        if key=='D': shot('library')
        group.locator(f'[data-key="{key}"] .tile-toggle').click()
        expect(page.locator('#widgets-state')).to_contain_text('Layout saved')
    if page.is_visible('#widget-hidden-wrap'): page.click('#widget-add')
    page.get_by_role('button',name='Reorder Today',exact=True).press('ArrowUp')
    expect(page.locator('#widgets-state')).to_contain_text('Layout saved')
    assert device['pages']=='rDpWK',device
    page.click('#preview-next')
    expect(page.locator('#preview-name')).to_have_text('Today')
    page.evaluate('scrollTo(0,0)')
    shot('lineup')
    if not phone:
        page.click('a[href="#account"]')
        page.click('#clockodo-off')
        expect(page.locator('#available-clockodo')).to_be_visible()
        page.click('#add-toggle'); page.click('#add-clockodo')
        expect(page.locator('#clockodo-form')).to_be_visible()
    assert not errors,errors
    page.close()

with sync_playwright() as p:
    browser=p.chromium.launch()
    for mobile in [False,True]: run(browser,mobile)
    browser.close()
    print('Clockodo account, library and mixed layout passed on desktop and phone')
