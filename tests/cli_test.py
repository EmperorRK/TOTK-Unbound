"""installer/cli.py on a made-up game folder. No game data, no Steam, no network.

    python tests/cli_test.py
"""
import contextlib
import hashlib
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer import cli  # noqa: E402

EXE = 'totk.exe' if os.name == 'nt' else 'totk'


class CliTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.game = Path(tmp.name).resolve() / 'game'
        (self.game / 'profile').mkdir(parents=True)
        (self.game / 'logs').mkdir()
        (self.game / EXE).write_bytes(b'')
        (self.game / 'totk-install.json').write_text('{"version": "1.4.3"}')

    def cli(self, *arguments, code=0):
        """What the command said: the objects of its lines."""
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            self.assertEqual(cli.main(['--dir', str(self.game), '--json', *arguments]), code, out.getvalue())
        return [json.loads(line) for line in out.getvalue().splitlines()]

    def test_status(self):
        said = self.cli('status')[-1]
        self.assertEqual((said['ready'], said['game_version'], said['running'], said['profile']), (True, '1.4.3', False, 'Main'))
        (self.game / EXE).unlink()
        self.assertFalse(self.cli('status')[-1]['ready'])
        self.assertIn('There is no game in', self.cli('settings', 'list', code=1)[-1]['message'])

    def test_settings(self):
        ini = self.game / 'totk.ini'
        ini.write_bytes(b'\xef\xbb\xbf[display]\n# mine\nvsync = 1\n')
        self.cli('settings', 'set', 'TOTK_FPS_LIMIT', '60')
        self.assertEqual(self.cli('settings', 'get', 'fps_limit')[-1]['value'], '60')
        self.assertEqual(self.cli('settings', 'list')[-1]['settings'], {'vsync': '1', 'fps_limit': '60'})
        self.cli('settings', 'unset', 'fps_limit')
        self.assertIsNone(self.cli('settings', 'get', 'fps_limit')[-1]['value'])
        self.assertTrue(ini.read_bytes().startswith(b'\xef\xbb\xbf[display]\n'))
        self.assertIn(b'# mine\nvsync = 1\n', ini.read_bytes())
        for wrong in (('set', 'fps_limit'), ('set', 'a b', '1'), ('get',), ('set', 'x', 'a\nb')):
            self.cli('settings', *wrong, code=1)

    def test_not_while_the_game_runs(self):
        with cli.play.locked(self.game):
            self.cli('settings', 'set', 'vsync', '0', code=1)
            self.cli('shaders', 'clear', code=1)
        self.assertFalse((self.game / 'totk.ini').exists())

    def test_verify(self):
        parts = {'exefs/main': b'code', 'romfs/romfs.bin': b'data' * 9}
        for name, data in parts.items():
            (self.game / name).parent.mkdir()
            (self.game / name).write_bytes(data)
        sha = {name: hashlib.sha256(data).hexdigest() for name, data in parts.items()}
        want = {'exefs_sha256': {'main': sha['exefs/main'], 'main.npdm': 'x'}, 'romfs': {'sha256': sha['romfs/romfs.bin']}}
        with mock.patch.object(cli.find, 'expected', lambda version: want):
            said = self.cli('verify')
            self.assertEqual((said[-1]['ok'], said[-2]['progress']), (True, 1))
            (self.game / 'romfs/romfs.bin').write_bytes(b'dat_' * 9)
            (self.game / 'exefs/main').unlink()
            self.assertEqual([b['file'] for b in self.cli('verify', code=1)[-1]['bad']], ['exefs/main', 'romfs/romfs.bin'])

    def test_shaders(self):
        self.assertFalse(self.cli('shaders', 'status')[-1]['prepared'])
        (self.game / 'shader-cache').mkdir()
        for name in cli.buildparts.Shaders.outputs:
            (self.game / name).write_bytes(b'12')
        self.assertTrue(self.cli('shaders', 'status')[-1]['prepared'])
        self.cli('shaders', 'clear')
        self.assertFalse((self.game / 'shader-cache').exists())
        with mock.patch.object(cli.command, 'run', return_value=0) as setup:
            self.cli('shaders', 'prepare')
        options, folder, _ = setup.call_args.args
        self.assertEqual((folder, options.json, getattr(options, 'skip_shaders', False)), (self.game, True, False))

    def test_setup(self):
        with mock.patch.object(cli.command, 'run', return_value=3) as setup:
            self.cli('setup', '--skip-shaders', '--base', 'b', code=3)
        options = setup.call_args.args[0]
        self.assertEqual((options.skip_shaders, options.base, options.json, options.dlss), (True, 'b', True, False))
        with self.assertRaises(SystemExit), mock.patch('sys.stderr'):
            cli.main(['setup', '--lang', 'klingon'])

    def test_run(self):
        game = mock.Mock(pid=5)
        game.wait.return_value = 9
        with mock.patch.object(cli.play, 'start', return_value=game) as start:
            self.assertEqual(self.cli('run', '--dev', '--', '--seconds', '3')[-1]['pid'], 5)
            self.assertEqual(start.call_args.kwargs, {'no_launch_flags': False, 'extra_args': ['-dev', '--seconds', '3']})
            self.assertEqual(self.cli('run', '--wait', code=9)[-1]['exit_code'], 9)
        self.cli('run', '--safe', '--dev', code=1)
        self.cli('run', '--profile', 'nobody', code=1)

    def test_saves_and_log(self):
        self.assertEqual([p['name'] for p in self.cli('saves', 'list')[-1]['profiles']], ['Main'])
        self.cli('saves', 'select', 'main')
        self.cli('saves', 'backup', code=1)
        (self.game / 'logs/totk.log').write_text('a\nb\nc\n')
        self.assertEqual(self.cli('log', '--lines', '2')[-1]['lines'], ['b', 'c'])
        self.assertEqual(self.cli('log', '--lines', '0')[-1]['lines'], ['a', 'b', 'c'])

    def test_update(self):
        for there, new in (('2.0.0', True), ('2.1.0', False)):
            (self.game / 'build-kit').mkdir(exist_ok=True)
            (self.game / 'build-kit/VERSION').write_text(there + '-custom+abc')
            with mock.patch.object(cli.updatecheck, 'latest_release', lambda: {'version': '2.1.0', 'tag': 'v2.1.0', 'url': 'u'}):
                said = self.cli('update')[-1]
            self.assertEqual((said['installed'], said['available']), (there, new))


if __name__ == '__main__':
    unittest.main()
