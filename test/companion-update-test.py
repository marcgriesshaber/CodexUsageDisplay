"""Signed public-release fixtures, real Node crypto/processes and ephemeral loopback only."""
import contextlib
import hashlib
import importlib.util
import io
import json
import os
from pathlib import Path
import shutil
import socket
from threading import Event, Thread
import time
import subprocess
import sys
import tempfile
import unittest
from unittest.mock import patch
import zipfile

ROOT = Path(__file__).resolve().parents[1]
spec = importlib.util.spec_from_file_location('installer', ROOT / 'scripts/release-install.py')
assert spec is not None and spec.loader is not None
i = importlib.util.module_from_spec(spec)
spec.loader.exec_module(i)
NODE = shutil.which('node')
assert NODE is not None
DAEMON = '''import http from 'node:http';
const server=http.createServer((req,res)=>{res.statusCode=503;res.end(JSON.stringify({v:1,status:'error',release:RELEASE,transport:{mode:'wifi',wifi:'listening',ble:'disabled'}}))});
server.listen(0,'127.0.0.1',()=>console.log(server.address().port));'''


def bundle(tag, reported='process.env.METER_COMPANION_RELEASE', setup_exit=0):
    buf = io.BytesIO()
    with zipfile.ZipFile(buf,'w') as archive:
        # setup_exit simulates a wizard that fails after registering the service (e.g. while pairing).
        archive.writestr('scripts/setup.mjs', "import {activateInstall} from './activate-install.mjs'; activateInstall();"
                         + (f" process.exitCode={setup_exit};" if setup_exit else ''))
        archive.write(ROOT / 'scripts/activate-install.mjs', 'scripts/activate-install.mjs')
        archive.write(ROOT / 'scripts/companion-entry.mjs', 'scripts/companion-entry.mjs')
        archive.writestr('scripts/claude-statusline.mjs', "import fs from 'node:fs';process.stdout.write('" + tag + ":'+fs.readFileSync(0,'utf8'));")
        archive.writestr('src/daemon.mjs', DAEMON.replace('RELEASE', reported))
    return buf.getvalue()


class CompanionTest(unittest.TestCase):
    def setUp(self):
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        self.home = Path(self.stack.enter_context(tempfile.TemporaryDirectory()))
        self.port = None
        self.proc = None
        self.addCleanup(self.stop)
        self.stack.enter_context(patch.object(i, 'owner_directory', return_value=self.home))
        self.stack.enter_context(patch.object(sys.stdin, 'isatty', return_value=True))
        self.stack.enter_context(patch.object(sys.stdout, 'isatty', return_value=True))
        if os.name != 'nt':
            self.stack.enter_context(patch.object(os, 'getuid', return_value=1000))
        self.stack.enter_context(patch.object(i, 'restart', side_effect=self.restart))
        self.real_health = health = i.check_health
        self.new_host = i.check_new_host
        self.stack.enter_context(patch.object(i, 'check_new_host', side_effect=lambda home: self.new_host(home, self.port) if self.port else None))
        def verify(tag, **_):
            if self.port is None:  # the fixture wizard installs no host service; start its daemon in this harness
                self.restart(NODE,next(self.home.glob('slot-*/.starting-install.json')).parent)
            health(tag,.05,self.port)
        self.stack.enter_context(patch.object(i, 'check_health', side_effect=verify))

    def stop(self):
        if self.proc:
            self.proc.terminate()
            self.proc.wait(timeout=5)
            assert self.proc.stdout is not None
            self.proc.stdout.close()
            self.proc = None

    def restart(self, node, anchor):
        self.stop()
        self.proc = subprocess.Popen([NODE, anchor/'scripts/companion-entry.mjs'], stdin=subprocess.DEVNULL,
                                     stdout=subprocess.PIPE, text=True, cwd=self.home)
        assert self.proc.stdout is not None
        self.port = int(self.proc.stdout.readline())

    def run_release(self, tag, data, *args, bad=None, latest=False, wrong_epoch=False):
        archive = self.home / 'build' / i.RUNTIME
        archive.parent.mkdir(exist_ok=True)
        archive.write_bytes(data)
        doc = archive.parent/i.MANIFEST
        doc.unlink(missing_ok=True)
        subprocess.run([sys.executable, ROOT/'scripts/companion-manifest.py', '0.1.0' if bad=='tag' else tag, archive, doc], check=True)
        manifest = doc.read_bytes()
        sign = "const c=require('node:crypto'),k=c.generateKeyPairSync('ec',{namedCurve:'prime256v1'});console.log(JSON.stringify([k.publicKey.export({format:'pem',type:'spki'}),c.sign('sha256',require('node:fs').readFileSync(0),k.privateKey).toString('hex')]))"
        key, signature = json.loads(subprocess.check_output([NODE,'-e',sign], input=manifest))
        payloads = {i.RUNTIME:data, i.MANIFEST:manifest, i.SIGNATURE:bytes.fromhex(signature)}
        if bad=='missing': del payloads[i.MANIFEST]
        if bad=='signature': payloads[i.SIGNATURE] = bytes(70)
        if bad=='substitute': payloads[i.RUNTIME] += b'changed signed content'
        metadata = dict(tag_name=tag, prerelease=False, draft=False, published_at='fixture', assets=[dict(name=n,state='uploaded',size=len(v),digest='sha256:'+hashlib.sha256(v).hexdigest()) for n,v in payloads.items()])
        if bad=='bytes': payloads[i.RUNTIME] += b'changed in transit'
        def fetch(url, **kwargs):
            prefix=f'{i.DOWNLOAD}/{tag}/'
            self.assertTrue(url.startswith(prefix))
            return io.BytesIO(payloads[url[len(prefix):]])
        # Use the real other-epoch key for rejection, never the fixture signer
        # on both branches. Test fixtures never need either private release key.
        old_epoch = i.semver(tag)[:3] < (1, 2, 4)
        pinned = 'LEGACY_PUBLIC_KEY' if old_epoch != wrong_epoch else 'PUBLIC_KEY'
        with (patch.object(i,'api_json',return_value=(metadata,False)) as api, patch.object(i,'urlopen',side_effect=fetch),
              patch.object(i,pinned,key), contextlib.redirect_stderr(io.StringIO()) as err,
              patch.object(err, 'isatty', return_value=True)):
            code = i.main(list(args))
            api.assert_called_once_with('/latest' if latest or '--update-companion' in args else f'/tags/{tag}')
            return code,err.getvalue()

    def test_release_signing_epochs_have_no_signature_fallback(self):
        for tag in ('1.2.3', '1.2.4', '1.2.5'):
            data = bundle(tag)
            with self.subTest(tag=tag):
                code, msg = self.run_release(tag, data, '--update-companion', '--dry-run', wrong_epoch=True)
                self.assertEqual(code, 1, msg)
                self.assertIn('Invalid companion release signature', msg)
                code, msg = self.run_release(tag, data, '--update-companion', '--dry-run')
                self.assertEqual(code, 0, msg)
                self.assertFalse((self.home/'current.json').exists())

    def test_supply_chain_failures_never_install(self):
        data=bundle('1.1.1')
        for bad, hint in [('missing','missing companion-manifest'),('tag','does not match'),('signature','Invalid companion release signature'),('substitute','does not match'),('bytes','exceeds GitHub asset size')]:
            with self.subTest(bad=bad):
                code,msg=self.run_release('1.1.1',data,'--update-companion','--dry-run',bad=bad)
                self.assertEqual(code,1)
                self.assertIn(hint,msg)
                self.assertFalse((self.home/'current.json').exists())
        self.assertEqual(self.run_release('2.0.0',bundle('2.0.0'),'--dry-run','--update-companion')[0],0)
        self.assertFalse((self.home/'installer.lock').exists())

    def test_switch_rollback_and_stable_hook(self):
        flags=('--update-companion',)
        tag='2.0.0'
        self.assertEqual(self.run_release(tag,bundle(tag),'--version',tag,'--skip-flash'),(0,''))
        anchor=self.home/i.read_state(self.home)['anchor']
        self.restart(NODE,anchor)
        hook=[NODE,str(self.home/'statusline.cjs')]
        self.assertEqual(subprocess.check_output(hook,input=b'event'),b'2.0.0:event')
        (self.home/'pairing-fixture').write_bytes(b'owner-state')
        self.assertEqual(self.run_release('2.0.1',bundle('2.0.1'),*flags),(0,''))
        self.assertEqual(subprocess.check_output(hook,input=b'event'),b'2.0.1:event')
        for reported, hint in [('null','legacy daemon without release identity'),("'9.9.9'",'wrong release')]:
            code,msg=self.run_release('2.1.0',bundle('2.1.0',reported),*flags)
            self.assertEqual(code,1)
            self.assertIn(hint,msg)
            self.assertIn('Rollback verified: 2.0.1',msg)
            self.assertEqual(subprocess.check_output(hook,input=b'event'),b'2.0.1:event')
            self.assertEqual(i.read_state(self.home)['tag'],'2.0.1')
        self.assertIn('strictly newer',self.run_release('2.0.0',bundle('2.0.0'),*flags)[1])
        self.assertEqual((self.home/'pairing-fixture').read_bytes(),b'owner-state')

    def test_first_install_is_recorded_when_wizard_fails_after_service_start(self):
        tag='2.0.0'
        self.assertEqual(self.run_release(tag,bundle(tag,setup_exit=1),'--version',tag,'--skip-flash')[0],1)
        state=i.read_state(self.home)
        self.assertEqual(state['tag'],tag)
        self.assertFalse(list(self.home.glob('slot-*/.starting-install.json')))
        hook=[NODE,str(self.home/'statusline.cjs')]
        self.assertEqual(subprocess.check_output(hook,input=b'event'),b'2.0.0:event')
        self.assertEqual(self.run_release('2.0.1',bundle('2.0.1'),'--update-companion'),(0,''))
        self.assertEqual(i.read_state(self.home)['tag'],'2.0.1')

    def test_update_recovers_running_install_that_was_never_recorded(self):
        tag='2.0.0'
        self.assertEqual(self.run_release(tag,bundle(tag),'--version',tag,'--skip-flash'),(0,''))
        state=i.read_state(self.home)
        anchor=self.home/state['anchor']
        self.restart(NODE,anchor)
        # Reproduce installs from releases that dropped the record when the wizard failed late.
        (anchor/'.starting-install.json').write_bytes((self.home/'current.json').read_bytes())
        (self.home/'current.json').unlink(); (self.home/'statusline.cjs').unlink()
        self.restart(NODE,anchor)  # companion-entry falls back to .starting-install.json
        code,msg=self.run_release('2.0.1',bundle('2.0.1'),'--update-companion')
        self.assertEqual(code,0,msg)
        self.assertEqual(i.read_state(self.home)['tag'],'2.0.1')
        self.assertFalse((anchor/'.starting-install.json').exists())
        hook=[NODE,str(self.home/'statusline.cjs')]
        self.assertEqual(subprocess.check_output(hook,input=b'event'),b'2.0.1:event')

    def test_update_does_not_adopt_an_unhealthy_unrecorded_slot(self):
        tag='2.0.0'
        self.assertEqual(self.run_release(tag,bundle(tag),'--version',tag,'--skip-flash'),(0,''))
        anchor=self.home/i.read_state(self.home)['anchor']
        (anchor/'.starting-install.json').write_bytes((self.home/'current.json').read_bytes())
        (self.home/'current.json').unlink()
        self.stop(); self.port=None
        with patch.object(i,'check_health',side_effect=ValueError('not listening')):
            code,msg=self.run_release('2.0.1',bundle('2.0.1'),'--update-companion')
        self.assertEqual(code,1)
        self.assertIn('No signed managed installation',msg)
        self.assertFalse((self.home/'current.json').exists())
        self.assertTrue((anchor/'.starting-install.json').exists())

    def test_service_only_starts_stopped_signed_installation_without_selecting_a_release(self):
        tag = '2.0.0'
        self.assertEqual(self.run_release(tag,bundle(tag),'--version',tag,'--skip-flash'),(0,''))
        self.stop()
        state = self.home/'current.json'
        before = state.read_bytes()
        hook = (self.home/'statusline.cjs').read_bytes()
        identity = self.home/'pairing-fixture'
        identity.write_bytes(b'owner-state')
        slots = set(self.home.glob('slot-*'))
        def choose(question, options):
            self.assertIn(f'Companion {tag} is installed but not listening', question)
            self.assertIn('existing local network settings', question)
            self.assertEqual(options, [(None, 'Cancel'), ('start', 'Start the installed service')])
            return action
        def still_installed():
            self.assertEqual(state.read_bytes(), before)
            self.assertEqual(identity.read_bytes(), b'owner-state')
            self.assertEqual((self.home/'statusline.cjs').read_bytes(), hook)
            self.assertEqual(set(self.home.glob('slot-*')), slots)
        with (patch.object(i,'api_json',side_effect=OSError('offline')) as api, patch.object(i,'terminal_choice',side_effect=choose),
              contextlib.redirect_stderr(io.StringIO()) as err, patch.object(err,'isatty',return_value=True)):
            action = None
            self.assertEqual(i.main(['--service-only']),1)
            self.assertIsNone(self.proc)
            still_installed()
            action = 'start'
            with patch.object(i,'restart',side_effect=ValueError('Owner service restart failed')):
                self.assertEqual(i.main(['--service-only']),1)
                self.assertIn(f'--service-only --version {tag}',err.getvalue())
                still_installed()
            # A different process can claim the port while the consent prompt is open.
            with (patch.object(i,'check_new_host',side_effect=[False,ValueError('Port already in use')]),
                  patch.object(i,'restart') as restart):
                self.assertEqual(i.main(['--service-only']),1)
                restart.assert_not_called()
                still_installed()
            self.assertEqual(i.main(['--service-only']),0)
            self.assertTrue(all(c.args == ('/latest',) for c in api.call_args_list))
        self.real_health(tag,1,self.port)
        still_installed()

    def test_running_service_offers_only_newer_without_downloading_on_decline(self):
        tag = '2.0.9'
        self.assertEqual(self.run_release(tag,bundle(tag),'--version',tag,'--skip-flash'),(0,''))
        before = (self.home/'current.json').read_bytes()
        for latest, newer in [('2.0.10', True), (tag, False), ('2.0.8', False)]:
            with self.subTest(latest=latest), patch.object(i,'terminal_choice',side_effect=['service','keep']) as menu, patch.object(i,'verify_runtime') as download:
                self.assertEqual(self.run_release(latest,bundle(latest),latest=True),(0,''))
                self.assertEqual(menu.call_count, 2 if newer else 1)
                if newer:
                    self.assertIn(('update', f'Update {tag} to {latest}'), menu.call_args.args[1])
                download.assert_not_called()
                self.assertEqual((self.home/'current.json').read_bytes(), before)
                self.real_health(tag,1,self.port)

    def test_service_menu_updates_stopped_installation_and_preserves_pairing(self):
        old, new = '1.2.3', '1.2.4'
        self.assertEqual(self.run_release(old,bundle(old),'--version',old,'--skip-flash'),(0,''))
        self.stop()
        old_state = i.read_state(self.home)
        hook = (self.home/'statusline.cjs').read_bytes()
        identity = self.home/'pairing-fixture'
        identity.write_bytes(b'owner-state')
        with patch.object(i,'terminal_choice',side_effect=['service','update']) as menu:
            self.assertEqual(self.run_release(new,bundle(new),latest=True),(0,''))
            self.assertIn(('update',f'Update {old} to {new}'),menu.call_args.args[1])
            self.assertEqual(menu.call_count,2)
        state = i.read_state(self.home)
        self.assertEqual(state['anchor'],old_state['anchor'])
        self.assertEqual(state['tag'],new)
        self.assertEqual((self.home/'statusline.cjs').read_bytes(),hook)
        self.assertEqual(identity.read_bytes(),b'owner-state')
        self.real_health(new,1,self.port)

    def retry_install(self, target, first):
        # Real signed ZIP, wizard gates, entry point and daemon; only the manager and input are doubled.
        buf=io.BytesIO()
        with zipfile.ZipFile(buf,'w') as archive:
            if artifact := os.environ.get('METER_TEST_SETUP_ZIP'):
                with zipfile.ZipFile(artifact) as package:
                    for entry in package.namelist():
                        archive.writestr('scripts/wizard.mjs' if entry=='scripts/setup.mjs' else entry,package.read(entry))
            else:
                for f in [*ROOT.glob('src/*.mjs'), *ROOT.glob('scripts/*.mjs')]:
                    archive.write(f,'scripts/wizard.mjs' if f.name=='setup.mjs' else f.relative_to(ROOT).as_posix())
            archive.writestr('scripts/setup.mjs', '''
import {setup} from './wizard.mjs'; import fs from 'node:fs'; import path from 'node:path';
const home=process.env.FIXTURE_HOME, mode=process.env.FIXTURE_MODE;
process.exitCode=await setup(process.argv.slice(2),{platform:'linux',uid:1000,tty:true,
  resolveCodex:async()=>null,resolveClaude:()=>'/fixture/claude',local:async()=>null,pause:async()=>{},
  select:async()=>{throw Error('unexpected wizard question');},
  execute:(cmd,args)=>{if(!args[0].endsWith('host-service.mjs'))throw Error('unexpected command');
    if(args[1]==='install'){if(mode==='manager-error')return {status:1};
      fs.writeFileSync(path.join(home,'registration'),process.cwd(),{flag:'wx'});}
    return {status:0};}
});''')
        data=buf.getvalue()
        registration=self.home/'registration'
        identity=self.home/'host.json'; original=json.dumps(dict(v=1,hostId='paired-fixture',pairingToken='fixture_'*6)).encode()
        identity.write_bytes(original)
        gates = []
        def install(tag,mode):
            def choose(question, options):
                self.assertIn('TCP 8787', question)
                self.assertFalse(options[0][0])
                gates.append('LAN')
                return mode != 'decline'
            with (patch.dict(os.environ,FIXTURE_HOME=str(self.home),FIXTURE_MODE=mode),
                  patch.object(i,'terminal_choice',side_effect=choose)):
                return self.run_release(tag,data,'--service-only','--version',tag)
        with socket.socket() as sock:
            sock.bind(('127.0.0.1',0)); port=sock.getsockname()[1]
        stop=Event()
        def manager():
            while not registration.exists():
                if stop.wait(.01): return
            anchor=Path(registration.read_text()); missing=str(self.home/'absent')
            assert NODE is not None
            self.proc=subprocess.Popen([NODE,anchor/'scripts/companion-entry.mjs',f'--port={port}','--bind=127.0.0.1','--owner-auth-only'],
                env=dict(HOME=str(self.home),USERPROFILE=str(self.home),PATH=str(self.home),METER_STATE_DIR=str(self.home),
                         SYSTEMROOT=os.environ.get('SYSTEMROOT',''),CLAUDE_EXECUTABLE=missing,CODEX_EXECUTABLE=missing),
                cwd=self.home,stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
        worker=Thread(target=manager); worker.start()
        self.addCleanup(worker.join); self.addCleanup(stop.set)
        real_health=self.real_health
        with patch.object(i,'check_health',side_effect=lambda tag,**_:real_health(tag,3,port)):
            self.assertEqual(install('2.0.0',first)[0],1)
            self.assertFalse(registration.exists()); self.assertIsNone(self.proc)
            self.assertFalse((self.home/'current.json').exists()); self.assertFalse((self.home/'statusline.cjs').exists())
            if first=='decline':
                self.assertFalse(list(self.home.glob('slot-*')))
                self.assertFalse((self.home/'installer.lock').exists())
            self.assertEqual(identity.read_bytes(),original)
            self.assertEqual(install(target,'accept'),(2,''))  # no private account or device
            self.assertEqual(gates,['LAN','LAN'])
            state=i.read_state(self.home); self.assertEqual(state['tag'],target)
            self.assertTrue(Path(registration.read_text()).samefile(self.home/state['anchor']))
            assert self.proc is not None
            self.assertIsNone(self.proc.poll()); real_health(target,1,port)
            before=(self.home/'current.json').read_bytes(); pid=self.proc.pid
            self.port = port
            with patch.object(i,'api_json',side_effect=OSError('offline')) as api, patch.object(i,'terminal_choice') as prompt, patch.object(sys.stderr,'isatty',return_value=True):
                self.assertEqual(i.main(['--service-only']),0)
                api.assert_called_once_with('/latest'); prompt.assert_not_called()
            self.assertEqual(install(target,'decline'),(0,''))  # exact tag also works, after signature verification
            self.assertEqual(gates,['LAN','LAN'])
            self.assertEqual((self.home/'current.json').read_bytes(),before); self.assertEqual(self.proc.pid,pid)
            self.assertEqual(identity.read_bytes(),original); real_health(target,1,port)

    def test_decline_then_same_signed_install(self): self.retry_install('2.0.0','decline')
    def test_decline_then_newer_signed_install(self): self.retry_install('2.1.0','decline')
    def test_manager_error_then_newer_signed_install(self): self.retry_install('2.1.0','manager-error')

    def test_windows_legacy_task_migration_commits_only_after_health(self):
        for fail in (True, False):
            with self.subTest(fail=fail), tempfile.TemporaryDirectory() as temp:
                home = Path(temp)
                anchor, candidate = home/'slot-legacy', home/'slot-native'
                anchor.mkdir(); (candidate/'scripts').mkdir(parents=True)
                (candidate/'scripts/windows-service.ps1').touch()
                (candidate/'scripts/companion-supervisor.mjs').touch()
                state = dict(tag='2.0.0', slot=anchor.name, anchor=anchor.name, digest='old')
                i.save_state(home, state)
                hook = home/'statusline.cjs'
                hook.write_text('fixture hook still points to slot-legacy')
                events = []
                def health(tag):
                    events.append('health:' + tag)
                    if tag == '2.0.1':
                        self.assertEqual(i.read_state(home)['tag'], '2.0.0')
                        self.assertTrue((candidate/'.managed').exists())
                        if fail: raise ValueError('bad candidate health')
                with (patch.object(i, 'WINDOWS', True), patch.object(i, 'check_new_host', return_value=True),
                      patch.object(i, 'check_health', side_effect=health),
                      patch.object(i, 'suspend_windows_legacy', side_effect=lambda *_: events.append('SuspendLegacy')),
                      patch.object(i, 'windows_service', side_effect=lambda _, action, *args: events.append(action)),
                      patch.object(i, 'restart', side_effect=lambda *_: events.append('restart:legacy'))):
                    if fail:
                        with self.assertRaisesRegex(ValueError, 'bad candidate health'):
                            i.update(home, state, candidate, NODE, '2.0.1', 'new')
                        self.assertEqual(i.read_state(home), state)
                        after = ['Uninstall', 'RestoreLegacy', 'restart:legacy', 'health:2.0.0']
                    else:
                        self.assertEqual(i.update(home, state, candidate, NODE, '2.0.1', 'new'), 0)
                        self.assertEqual(i.read_state(home)['anchor'], candidate.name)
                        self.assertEqual(i.read_state(home)['tag'], '2.0.1')
                        after = ['RemoveLegacy']
                self.assertEqual(events, ['CheckLegacy', 'SuspendLegacy', 'Install', 'health:2.0.1', *after])
                self.assertTrue(anchor.is_dir())
                self.assertEqual(hook.read_text(), 'fixture hook still points to slot-legacy')

    def test_host_lock_and_pinned_key(self):
        with i.owner_lock(self.home), self.assertRaisesRegex(ValueError,'Another companion'):
            with i.owner_lock(self.home): self.fail('unexpected concurrent ownership')
        self.assertEqual(i.PUBLIC_KEY.strip(), (ROOT/'firmware/ota-release-public.pem').read_text().strip())

    def test_running_legacy_is_not_adopted_or_restarted(self):
        anchor = self.home/'legacy-1.1.1'
        (anchor/'scripts').mkdir(parents=True)
        shutil.copyfile(ROOT/'scripts/companion-entry.mjs',anchor/'scripts/companion-entry.mjs')
        (anchor/'src').mkdir()
        (anchor/'src/daemon.mjs').write_text(DAEMON.replace('RELEASE','null'))
        (anchor/'paired-owner').write_text('fixture')
        self.restart(NODE,anchor)
        assert self.proc is not None
        pid=self.proc.pid
        for bad,hint in [(None,'existing service and pairing are untouched'),('signature','Invalid companion release signature')]:
            code,msg=self.run_release('2.0.0',bundle('2.0.0'),'--skip-flash','--version','2.0.0',bad=bad)
            self.assertEqual(code,1)
            self.assertIn(hint,msg)
            self.assertFalse((self.home/'current.json').exists())
            self.assertFalse((self.home/'installer.lock').exists())
            self.assertEqual(self.proc.pid,pid)
            self.assertIsNone(self.proc.poll())
            self.assertEqual((anchor/'paired-owner').read_text(),'fixture')
            with self.assertRaisesRegex(ValueError,'legacy daemon'):
                i.check_health('1.1.1')

    @unittest.skipIf(os.name=='nt','Old Windows daemon claims an owner-wide named pipe; never probe a real owner session')
    def test_exact_legacy_daemon_with_existing_pairing_identity(self):
        revision='5c2fa40f3b933e29a8d1ad27a866cb5d5c97378f'  # 1.1.1
        if subprocess.run(['git','-C',ROOT,'cat-file','-e',revision],stderr=subprocess.DEVNULL).returncode:
            self.skipTest('Fetch tag 1.1.1 for the historical runtime check')
        archive=subprocess.check_output(['git','-C',ROOT,'archive','--format=zip',revision,'src'])
        with zipfile.ZipFile(io.BytesIO(archive)) as package:
            package.extractall(self.home/'legacy')
        with socket.socket() as sock:
            sock.bind(('127.0.0.1',0)); self.port=sock.getsockname()[1]
        identity=self.home/'state/host.json'; identity.parent.mkdir()
        original=json.dumps(dict(v=1,hostId='paired-fixture',pairingToken='fixture_'*6)).encode()
        identity.write_bytes(original)
        assert NODE is not None
        self.proc=subprocess.Popen([NODE,self.home/'legacy/src/daemon.mjs','--transport=wifi','--bind=127.0.0.1',f'--port={self.port}','--owner-auth-only'],
            env=dict(HOME=str(self.home),PATH='/usr/bin:/bin',CODEX_EXECUTABLE='/bin/false',CODEX_HOME=str(self.home/'codex'),METER_STATE_DIR=str(identity.parent)),
            stdin=subprocess.DEVNULL,stdout=subprocess.PIPE,stderr=subprocess.DEVNULL)
        deadline=time.monotonic()+5
        while True:
            try: self.new_host(self.home,self.port)
            except ValueError: break
            self.assertIsNone(self.proc.poll()); self.assertLess(time.monotonic(),deadline); time.sleep(.025)
        for bad in [None,'signature']:
            self.assertEqual(self.run_release('2.0.0',bundle('2.0.0'),'--skip-flash','--version','2.0.0',bad=bad)[0],1)
            self.assertEqual(identity.read_bytes(),original)
            self.assertFalse((self.home/'current.json').exists())
            with self.assertRaisesRegex(ValueError,'legacy daemon'):
                i.check_health('1.1.1')

if __name__ == '__main__':
    unittest.main()
