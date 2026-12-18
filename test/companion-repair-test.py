"""Synthetic repair fixtures only: no services, sockets, accounts or git writes."""
import contextlib
import importlib.util
import io
from pathlib import Path
from types import SimpleNamespace
import unittest
from unittest.mock import Mock, patch

spec = importlib.util.spec_from_file_location('repair_installer', Path(__file__).resolve().parents[1] / 'scripts/release-install.py')
i = importlib.util.module_from_spec(spec)
spec.loader.exec_module(i)
NATIVE_PROOF = i.windows_listener_proof
STATE = dict(anchor='slot-anchor', slot='slot-current', tag='v1.2.3')
HOME = Path('/synthetic-owner')


class RepairTest(unittest.TestCase):
    def setUp(self):
        self.stack = contextlib.ExitStack()
        self.addCleanup(self.stack.close)
        self.worker = Mock(returncode=0)
        self.worker.communicate.return_value = ('stopped\n', None)
        self.statuses = ['standalone', 'managed']
        @contextlib.contextmanager
        def proof(*args):
            yield self.statuses.pop(0), self.worker
        self.stack.enter_context(patch.object(i, 'windows_listener_proof', side_effect=proof))
        self.identity = self.stack.enter_context(patch.object(i, 'external_companion', return_value='unversioned'))
        self.state = self.stack.enter_context(patch.object(i, 'read_state', return_value=STATE))
        self.choice = self.stack.enter_context(patch.object(i, 'terminal_choice', return_value=True))
        self.host = self.stack.enter_context(patch.object(i, 'check_new_host', return_value=False))
        self.restart = self.stack.enter_context(patch.object(i, 'restart'))
        self.health = self.stack.enter_context(patch.object(i, 'check_health'))
        self.stack.enter_context(contextlib.redirect_stdout(io.StringIO()))

    def repair(self):
        return i.inspect_or_repair_managed(HOME, STATE)

    def untouched(self):
        self.worker.communicate.assert_not_called()
        self.restart.assert_not_called()

    def test_explicit_consent_then_pinned_stop_then_verified_restart(self):
        self.assertTrue(self.repair())
        self.assertEqual(self.choice.call_args.args[1][0], (False, 'Cancel'))
        self.worker.communicate.assert_called_once_with('stop-verified-listener\n', timeout=25)
        self.restart.assert_called_once_with(None, HOME / STATE['anchor'])
        self.health.assert_called_once_with(STATE['tag'])
        self.assertEqual(self.identity.call_count, 3)

    def test_cancel_default_or_eof_never_stops(self):
        for choice in (False, None, ''):
            self.statuses[:] = ['standalone']
            self.choice.return_value = choice
            with self.assertRaisesRegex(ValueError, 'cancelled'):
                self.repair()
            self.untouched()

    def test_foreign_or_unverifiable_legacy_identity_never_prompts(self):
        self.identity.return_value = None
        with self.assertRaisesRegex(ValueError, 'matching pairing identity'):
            self.repair()
        self.choice.assert_not_called()
        self.untouched()

    def test_pairing_changes_during_prompt(self):
        self.identity.side_effect = ['unversioned', None]
        with self.assertRaisesRegex(ValueError, 'changed before recovery'):
            self.repair()
        self.untouched()

    def test_installation_changes_during_prompt(self):
        self.state.return_value = dict(STATE, tag='v1.2.4')
        with self.assertRaisesRegex(ValueError, 'changed before recovery'):
            self.repair()
        self.untouched()

    def test_pid_reuse_command_change_or_service_race_helper_refuses(self):
        self.worker.returncode = 2
        self.worker.communicate.return_value = ('unverified\n', None)
        with self.assertRaisesRegex(ValueError, 'changed or could not be stopped'):
            self.repair()
        self.restart.assert_not_called()

    def test_replacement_listener_after_stop_never_restarted_or_killed(self):
        self.host.return_value = True
        with self.assertRaisesRegex(ValueError, 'Another listener appeared'):
            self.repair()
        self.restart.assert_not_called()
        self.assertEqual(self.worker.communicate.call_count, 1)

    def test_loopback_failure_does_not_claim_success(self):
        self.health.side_effect = ValueError('wrong release')
        with self.assertRaisesRegex(ValueError, 'wrong release'):
            self.repair()

    def test_post_restart_standalone_is_not_adopted(self):
        self.statuses[:] = ['standalone', 'standalone']
        with self.assertRaisesRegex(ValueError, 'Managed worker or pairing'):
            self.repair()

    def test_post_restart_pairing_mismatch(self):
        self.identity.side_effect = ['unversioned', 'unversioned', None]
        with self.assertRaisesRegex(ValueError, 'Managed worker or pairing'):
            self.repair()

    def test_managed_listener_is_read_only(self):
        self.statuses[:] = ['managed']
        self.host.return_value = True
        self.assertTrue(self.repair())
        self.choice.assert_not_called()
        self.untouched()

    def test_unmanaged_only_keeps_existing_read_only_path(self):
        with patch.object(i, 'WINDOWS', True):
            self.host.return_value = 'unversioned'
            self.assertEqual(i.interactive_host_check(HOME, None), 'unversioned')
        self.untouched()

    def test_posix_insufficient_proof_guides_manual_stop(self):
        with patch.object(i, 'WINDOWS', False):
            self.host.return_value = True
            self.assertTrue(i.interactive_host_check(HOME, STATE))
            self.host.side_effect = ValueError('listener mismatch')
            with self.assertRaisesRegex(ValueError, 'listener mismatch.*original service manager'):
                i.interactive_host_check(HOME, STATE)
        self.untouched()

    def test_stopped_windows_service_keeps_start_menu_path(self):
        with (patch.object(i, 'WINDOWS', True),
              patch.object(i.socket, 'create_connection', side_effect=ConnectionRefusedError)):
            self.assertFalse(i.interactive_host_check(HOME, STATE))
        self.untouched()

    def test_different_matching_identity_after_consent_is_refused(self):
        self.identity.side_effect = [b'first-synthetic-digest', b'second-synthetic-digest']
        with self.assertRaisesRegex(ValueError, 'changed before recovery'):
            self.repair()
        self.untouched()

    def test_inspection_helper_cancel_closes_only_its_own_process(self):
        helper = Mock()
        helper.stdout = io.StringIO('standalone\n')
        helper.stdin = io.StringIO()
        helper.poll.return_value = None
        with (patch.object(Path, 'is_file', return_value=True),
              patch.dict(i.os.environ, SystemRoot='C:\\Windows'),
              patch.object(i.subprocess, 'Popen', return_value=helper) as spawn):
            with NATIVE_PROOF(HOME, STATE) as (status, process):
                self.assertEqual(status, 'standalone')
                self.assertIs(process, helper)
            helper.kill.assert_called_once_with()
            helper.communicate.assert_called_once_with(timeout=5)
            self.assertEqual(spawn.call_args.kwargs['env']['METER_REPAIR_ANCHOR'], str(HOME / STATE['anchor']))
        self.untouched()

    def test_unverified_native_metadata_fails_without_sending_stop(self):
        helper = Mock()
        helper.stdout = io.StringIO('unverified\n')
        helper.stdin = io.StringIO()
        helper.poll.return_value = 2
        with (patch.object(Path, 'is_file', return_value=True),
              patch.dict(i.os.environ, SystemRoot='C:\\Windows'),
              patch.object(i.subprocess, 'Popen', return_value=helper)):
            with self.assertRaisesRegex(ValueError, 'could not be verified'):
                with NATIVE_PROOF(HOME, STATE):
                    self.fail('unverified helper yielded proof')
            helper.kill.assert_not_called()
            helper.communicate.assert_called_once_with(timeout=5)
        self.untouched()

    def test_only_offer_missing_native_policy(self):
        with (patch.object(Path,'is_file',return_value=True),
              patch.object(Path,'read_bytes',return_value=b'RecoveryStatus'),
              patch.dict(i.os.environ, SystemRoot='C:\\Windows'),
              patch.object(i.subprocess,'run') as probe):
            for code, output, offered in [(0,b'missing\r\n',True),(0,b'configured',False),(1,b'missing',False)]:
                probe.return_value=SimpleNamespace(returncode=code, stdout=output)
                self.assertEqual(i.needs_windows_recovery(HOME,STATE),offered)
                self.assertIn('RecoveryStatus',probe.call_args.args[0])

    def test_native_script_safety_contract(self):
        script = i.WINDOWS_MANAGED_LISTENER
        for required in ('GetOwnerSid', 'WindowsIdentity', 'ImagePath', 'ObjectName', 'Win32_Service',
                         '$process.Handle', '$process.StartTime', '$record.CreationDate',
                         '$r.CommandLine -cne $command', '$r.ExecutablePath -ine $node',
                         '(Listener) -ne $listenerId', '$service.State -ne \'Stopped\'',
                         '$record.ParentProcessId -eq $service.ProcessId'):
            self.assertIn(required, script)
        self.assertLess(script.index("[Console]::ReadLine()"), script.index('$process.Kill()'))
        self.assertIn('$service = Revalidate\n    if', script)
        self.assertNotIn('Stop-Process', script)
        self.assertNotIn('Stop-Service', script)


if __name__ == '__main__':
    unittest.main()
