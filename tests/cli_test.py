"""Tests for installer/cli.py (headless CLI with --json output)."""
import io
import json
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer import cli  # noqa: E402


def _run_cli(argv: list[str]) -> tuple[int, str]:
    buf = io.StringIO()
    with redirect_stdout(buf):
        rc = cli.main(argv)
    return rc, buf.getvalue()


class CliTests(unittest.TestCase):
    def test_status_settings_channel_and_completions_json(self):
        with tempfile.TemporaryDirectory() as tmp:
            install = Path(tmp)
            exe = install / ('totk.exe' if os.name == 'nt' else 'totk')
            exe.write_bytes(b'MZ')
            (install / 'VERSION').write_text('2.0.1\n', encoding='utf-8')

            rc, out = _run_cli(['--json', '--dir', str(install), 'status'])
            self.assertEqual(rc, 0)
            st = json.loads(out)
            self.assertTrue(st['ready'])
            self.assertEqual(st['version'], '2.0.1')
            self.assertEqual(st['update_channel'], 'stable')

            rc, out = _run_cli(['--json', '--dir', str(install), 'settings', 'set', 'fps_limit', '120'])
            self.assertEqual(rc, 0)
            rc, out = _run_cli(['--json', '--dir', str(install), 'settings', 'get', 'fps_limit'])
            self.assertEqual(rc, 0)
            self.assertEqual(json.loads(out)['value'], '120')

            rc, out = _run_cli(['--json', '--dir', str(install), 'update', 'channel', 'nightly'])
            self.assertEqual(rc, 0)
            self.assertEqual(json.loads(out)['channel'], 'nightly')

            for sh in ('bash', 'zsh', 'fish', 'powershell'):
                rc, out = _run_cli(['--json', 'completions', sh])
                self.assertEqual(rc, 0)
                data = json.loads(out)
                self.assertEqual(data['shell'], sh)
                self.assertIn('add-to-steam', data['script'])

    def test_archive_verify_and_steam_via_cli(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            install = root / 'game'
            install.mkdir()
            exe = install / ('totk.exe' if os.name == 'nt' else 'totk')
            exe.write_bytes(b'MZ')
            src = root / 'extracted'
            (src / 'System').mkdir(parents=True)
            (src / 'System' / 'Test.txt').write_bytes(b'hello-romfs')
            img = install / 'romfs' / 'romfs.bin'

            rc, out = _run_cli(['--json', 'archive', 'pack', str(src), str(img), '--manifest'])
            self.assertEqual(rc, 0)
            last = json.loads(out.strip().splitlines()[-1])
            self.assertEqual(last['file_count'], 1)

            rc, out = _run_cli(['--json', 'verify', '--target', str(img), '--manifest', str(img.with_name('romfs-manifest.json'))])
            self.assertEqual(rc, 0)
            last = json.loads(out.strip().splitlines()[-1])
            self.assertTrue(last['ok'])

            vdf = root / 'shortcuts.vdf'
            rc, out = _run_cli(['--json', '--dir', str(install), 'add-to-steam', '--shortcuts-file', str(vdf)])
            self.assertEqual(rc, 0)
            self.assertTrue(json.loads(out)['ok'])
            self.assertTrue(vdf.is_file())

    def test_shaders_export_pipelines_and_log(self):
        with tempfile.TemporaryDirectory() as tmp:
            install = Path(tmp)
            (install / 'build-cache').mkdir()
            (install / 'build-cache' / 'known-pipelines.tsv').write_text(
                'V\t0123456789abcdef0123456789abcdef\t{"tex":{"0":"2d"}}\n'
                'not a valid row with /secret/path\n',
                encoding='utf-8',
            )
            (install / 'logs').mkdir()
            (install / 'logs' / 'totk.log').write_text('line 1\nline 2\nline 3\n', encoding='utf-8')

            rc, out = _run_cli(['--json', '--dir', str(install), 'shaders', 'export-pipelines'])
            self.assertEqual(rc, 0)
            data = json.loads(out)
            self.assertEqual(data['rows'], 1)
            self.assertNotIn('/secret/path', data['tsv'])

            rc, out = _run_cli(['--json', '--dir', str(install), 'log', '--lines', '2'])
            self.assertEqual(rc, 0)
            self.assertEqual(json.loads(out)['lines'], ['line 2', 'line 3'])


if __name__ == '__main__':
    unittest.main()
