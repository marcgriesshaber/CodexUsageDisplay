"""Disposable Windows CI only: prove handoff using a synthetic Node listener."""
import os, subprocess, sys, runpy, socket
from pathlib import Path

if os.name != 'nt' or os.environ.get('GITHUB_ACTIONS') != 'true':
    raise SystemExit('Only for the isolated Windows SCM fixture')
anchor = Path(sys.argv[1]).resolve()
if not anchor.is_relative_to(Path(os.environ['RUNNER_TEMP']).resolve()) or not anchor.name.startswith('service fixture '):
    raise SystemExit('Not a disposable SCM fixture')
installer = runpy.run_path(str(Path(__file__).resolve().parents[1]/'scripts/release-install.py'))
proof = installer['windows_listener_proof']
source = anchor/'src'
source.mkdir()
(source/'daemon.mjs').write_text("import net from 'node:net'; net.createServer(s=>s.end()).listen(8787,'127.0.0.1',()=>console.log('ready'));", encoding='ascii')
with socket.socket() as test:
    test.bind(('127.0.0.1',8787))
p = subprocess.Popen([sys.argv[2], 'src/daemon.mjs','--bind=0.0.0.0'],cwd=anchor,stdout=subprocess.PIPE,text=True)
try:
    assert p.stdout.readline().strip() == 'ready'
    for approve in (False, True):
        with proof(anchor.parent, {'anchor':anchor.name}) as (status, helper):
            assert status == 'standalone' and p.poll() is None
            if approve:
                output,_ = helper.communicate('stop-verified-listener\n',timeout=25)
                assert helper.returncode == 0 and output.strip() == 'stopped'
        if not approve: assert p.poll() is None
    p.wait(timeout=5)
    print('Verified Windows standalone listener cancellation and pinned stop.')
finally:
    if p.poll() is None: p.kill()
    p.wait(timeout=5)
