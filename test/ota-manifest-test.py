import json
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest

SCRIPT = Path(__file__).resolve().parents[1] / 'scripts/ota-manifest.py'


class ManifestTest(unittest.TestCase):
    def test_signature_and_rejection(self):
        with tempfile.TemporaryDirectory() as directory:
            root = Path(directory)
            bundle = root / 'bundle'
            bundle.mkdir()
            key, public = root / 'test-private.pem', root / 'test-public.pem'
            subprocess.run(['openssl', 'genpkey', '-algorithm', 'EC', '-pkeyopt', 'ec_paramgen_curve:P-256', '-out', key], check=True)
            subprocess.run(['openssl', 'pkey', '-in', key, '-pubout', '-out', public], check=True)
            image = bundle / 'codex_usage_meter.bin'
            fixture = bytearray(150)
            fixture[0] = 0xe9
            fixture[12] = 9
            fixture[32:36] = b'\x32\x54\xcd\xab'
            fixture[48:53] = b'1.2.3'
            fixture[80:96] = b'codex_usage_meter'
            image.write_bytes(fixture)

            def invoke(mode, signing_key, version='1.2.3', layout='ota'):
                return subprocess.run([sys.executable, SCRIPT, mode, '--directory', bundle,
                                       '--version', version, '--layout', layout, '--key', signing_key], capture_output=True)

            self.assertNotEqual(invoke('sign', key, '1.2.4').returncode, 0)
            self.assertNotEqual(invoke('sign', key, '1.2.3-beta.1').returncode, 0)
            result = invoke('sign', key)
            self.assertEqual(result.returncode, 0, result.stderr)
            result = invoke('verify', public)
            self.assertEqual(result.returncode, 0, result.stderr)
            self.assertNotEqual(invoke('verify', public, layout='protected').returncode, 0)
            meta = bundle / 'ota-manifest.json'
            self.assertEqual(json.loads(meta.read_bytes())['version'], '1.2.3')
            sig = bundle / 'ota-manifest.sig'
            original = sig.read_bytes()
            sig.write_bytes(original[:-1] + bytes([original[-1] ^ 1]))
            self.assertNotEqual(invoke('verify', public).returncode, 0)
            sig.write_bytes(original)
            image.write_bytes(image.read_bytes() + b'corrupted')
            self.assertNotEqual(invoke('verify', public).returncode, 0)


if __name__ == '__main__':
    unittest.main()
