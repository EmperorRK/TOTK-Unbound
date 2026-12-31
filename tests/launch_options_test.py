"""What the Companion starts the game with, and the game's place in Steam. Made-up files; no Steam is touched.

    python tests/launch_options_test.py
"""
import os
import sys
import tempfile
import unittest
from pathlib import Path
from unittest import mock

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer import steam  # noqa: E402
from installer.companion import launch_opts, manager, play  # noqa: E402

EXE = 'totk.exe' if os.name == 'nt' else 'totk'


class Case(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = Path(tmp.name).resolve()
        self.game = self.tmp / 'my game'
        (self.game / 'profile').mkdir(parents=True)
        (self.game / EXE).write_bytes(b'')


class LaunchOptionsTest(Case):
    def test_split(self):
        for text, words in (('', []), ('-dev  --seconds 5', ['-dev', '--seconds', '5']),
                            (r'"C:\Program Files\a.exe" -x', [r'C:\Program Files\a.exe', '-x']),
                            ("--shot='a b.png' \"\"", ['--shot=a b.png', ''])):
            self.assertEqual(launch_opts.split(text), words)
        for text in ('"open', "a 'b"):
            with self.assertRaises(manager.Refused):
                launch_opts.split(text)

    def test_nothing_stored_changes_nothing(self):
        self.assertEqual(launch_opts.apply(self.game, ['x'], {'A': '1'}), (['x'], {'A': '1'}))
        for damaged in ('{', '[]', '{"env": [1, {"key": "1X"}, {"value": "x"}], "flags": 3}'):
            (self.game / launch_opts.FILE_NAME).write_text(damaged)
            self.assertEqual(launch_opts.apply(self.game, ['x'], {'A': '1'}), (['x'], {'A': '1'}))

    def test_apply(self):
        launch_opts.save(self.game, {'env': [{'key': 'A', 'value': '2', 'enabled': True}, {'key': 'B', 'value': '1', 'enabled': False},
                                             {'key': '', 'value': ''}], 'flags': '-dev', 'wrapper': 'nice "%command%" --end'})
        self.assertEqual(launch_opts.apply(self.game, ['x y'], {'A': '1'}), (['nice', 'x y', '-dev', '--end'], {'A': '2'}))
        launch_opts.save(self.game, {'wrapper': 'nice'})
        self.assertEqual(launch_opts.apply(self.game, ['x'], {}), (['nice', 'x'], {}))

    def test_refusals_leave_the_file(self):
        launch_opts.save(self.game, {'flags': '-dev'})
        for bad in ({'env': [{'key': '1BAD', 'value': '1'}]}, {'env': [{'key': '', 'value': '1'}]}, {'wrapper': '"x'},
                    {'env': [{'key': 'A', 'value': '1'}, {'key': 'a', 'value': '1'}]}):
            with self.assertRaises(manager.Refused):
                launch_opts.save(self.game, bad)
        self.assertEqual(launch_opts.load(self.game)['flags'], '-dev')

    def test_the_starts(self):
        launch_opts.save(self.game, {'env': [{'key': 'X_TEST', 'value': '7', 'enabled': True}], 'flags': '-dev', 'wrapper': 'nice'})
        started, exe = mock.Mock(), str(self.game / EXE)
        play.start(self.game, started)
        self.assertEqual(started.call_args.args[0], ['nice', exe, '-dev'])
        self.assertEqual(started.call_args.kwargs['env']['X_TEST'], '7')
        play.start(self.game, started, no_launch_flags=True, extra_args=['--seconds', '1'])
        self.assertEqual(started.call_args.args[0], [exe, '--seconds', '1'])
        self.assertIsNone(started.call_args.kwargs['env'])
        play.safe_start(self.game, started)
        self.assertEqual(started.call_args.args[0], [exe])
        self.assertNotIn('X_TEST', started.call_args.kwargs['env'])

    def test_put_setting(self):
        path = self.game / 'totk.ini'
        path.write_bytes(b'\xef\xbb\xbf[display]\nvsync = 1\n; mine\n')
        play.put_setting(self.game, 'discord_app_id', '12345678901234567', 'discord')
        self.assertEqual(play.setting(self.game, 'discord_app_id'), '12345678901234567')
        play.put_setting(self.game, 'discord_app_id', '', 'discord')
        self.assertEqual(play.setting(self.game, 'discord_app_id'), '')
        self.assertTrue(path.read_bytes().startswith(b'\xef\xbb\xbf[display]\nvsync = 1\n; mine\n'))


class SteamTest(Case):
    def setUp(self):
        super().setUp()
        self.file = self.tmp / 'userdata/5/config/shortcuts.vdf'
        self.file.parent.mkdir(parents=True)
        # another game, with a name that is not UTF-8, a key this program does not know and artwork of its own
        self.other = b'\x000\0\x02appid\0\x07\0\0\x80\x01AppName\0Caf\xe9\0\x01exe\0"other.exe"\0\x02New\0\x01\0\0\0\x00tags\0\x010\0fun\0\x08\x08'
        self.before = b'\0shortcuts\0' + self.other + b'\x08\x08'
        self.file.write_bytes(self.before)

    def shortcuts(self):
        return steam.loads(self.file.read_bytes())['shortcuts']

    def test_add_and_again(self):
        self.assertFalse(steam.add_shortcut(self.game, shortcuts_file=self.file)['was_there'])
        self.assertTrue(self.file.read_bytes().startswith(b'\0shortcuts\0' + self.other))
        mine = self.shortcuts()['1']
        self.assertEqual((mine['AppName'], mine['Exe'], mine['LaunchOptions']), (steam.NAME, f'"{self.game / EXE}"', ''))
        self.assertGreaterEqual(mine['appid'], 1 << 31)
        # what the player and Steam set since then stays
        values = steam.loads(self.file.read_bytes())
        values['shortcuts']['1'].update(AppName='Zelda', LastPlayTime=99, LaunchOptions='-x', tags={'0': 'mine'})
        self.file.write_bytes(steam.dumps(values))
        self.assertTrue(steam.add_shortcut(self.game, shortcuts_file=self.file)['was_there'])
        self.assertEqual(self.shortcuts(), values['shortcuts'])
        steam.add_shortcut(self.game, '-dev', self.file)
        self.assertEqual(self.shortcuts()['1']['LaunchOptions'], '-dev')
        self.assertEqual(len(self.shortcuts()), 2)
        self.assertEqual(self.file.with_name('shortcuts.vdf.before-totk').read_bytes(), self.before)

    def test_no_file_yet_and_dry_run(self):
        self.file.unlink()
        steam.add_shortcut(self.game, shortcuts_file=self.file, dry_run=True)
        self.assertFalse(self.file.exists())
        steam.add_shortcut(self.game, shortcuts_file=self.file)
        self.assertEqual(list(self.shortcuts()), ['0'])

    def test_a_file_it_does_not_know_is_left_alone(self):
        for data in (self.before[:-1], self.before[:40], self.before + b'x', b'\0other\0\x08\x08', b'text',
                     self.before.replace(b'\x02New', b'\x07New'), b'\x01shortcuts\0x\0\x08'):
            self.file.write_bytes(data)
            with self.assertRaises(steam.VdfError):
                steam.add_shortcut(self.game, shortcuts_file=self.file)
            self.assertEqual(self.file.read_bytes(), data)
        self.assertEqual([p.name for p in self.file.parent.iterdir()], ['shortcuts.vdf'])

    def test_the_account_used_last(self):
        for number, when in ((5, 100), (6, 300), (7, 200)):
            config = self.tmp / f'userdata/{number}/config'
            config.mkdir(parents=True, exist_ok=True)
            (config / 'localconfig.vdf').write_text('')
            os.utime(config / 'localconfig.vdf', (when, when))
        with mock.patch.object(steam, 'steam_folders', lambda: [self.tmp / 'none', self.tmp]):
            self.assertEqual(steam.find_shortcuts(), self.tmp / 'userdata/6/config/shortcuts.vdf')
        with mock.patch.object(steam, 'steam_folders', lambda: []), self.assertRaises(steam.VdfError):
            steam.add_shortcut(self.game)


if __name__ == '__main__':
    unittest.main()
