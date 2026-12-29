"""Tests for installer/steam.py, installer/companion/launch_opts.py, and nightly update channels."""
import io
import json
import os
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer import steam, updatecheck  # noqa: E402
from installer.companion import launch_opts  # noqa: E402
from installer.companion.manager import Refused  # noqa: E402


class SteamShortcutTests(unittest.TestCase):
    def test_vdf_roundtrip_and_add_update_shortcut(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            install = root / 'game'
            install.mkdir()
            exe = install / ('totk.exe' if os.name == 'nt' else 'totk')
            exe.write_bytes(b'MZ')
            vdf = root / 'userdata' / '12345' / 'config' / 'shortcuts.vdf'
            vdf.parent.mkdir(parents=True)

            # Seed an existing unrelated shortcut
            initial = {'shortcuts': {'0': {'appid': 123, 'AppName': 'Other Game', 'Exe': '"other.exe"'}}}
            vdf.write_bytes(steam.dumps_vdf(initial))

            res = steam.add_shortcut(install, shortcuts_file=vdf, launch_options='-dev')
            self.assertTrue(res['ok'])
            self.assertEqual(res['actions'], ['added'])
            self.assertTrue(vdf.with_suffix('.vdf.bak').is_file())

            parsed = steam.loads_vdf(vdf.read_bytes())
            self.assertEqual(len(parsed['shortcuts']), 2)
            self.assertEqual(parsed['shortcuts']['0']['AppName'], 'Other Game')
            self.assertEqual(parsed['shortcuts']['1']['AppName'], 'TOTK: Unbound')
            self.assertEqual(parsed['shortcuts']['1']['LaunchOptions'], '-dev')

            # Second call updates in place instead of duplicating
            res2 = steam.add_shortcut(install, shortcuts_file=vdf, launch_options='--no-launch-flags')
            self.assertEqual(res2['actions'], ['updated'])
            parsed2 = steam.loads_vdf(vdf.read_bytes())
            self.assertEqual(len(parsed2['shortcuts']), 2)
            self.assertEqual(parsed2['shortcuts']['1']['LaunchOptions'], '--no-launch-flags')


class LaunchOptionsTests(unittest.TestCase):
    def test_save_build_wrapper_and_no_launch_flags(self):
        with tempfile.TemporaryDirectory() as tmp:
            install = Path(tmp)
            exe = install / ('totk.exe' if os.name == 'nt' else 'totk')
            exe.write_bytes(b'MZ')

            saved = launch_opts.save(install, {
                'env': [
                    {'key': 'TOTK_DEV_CONSOLE', 'value': '1', 'enabled': True},
                    {'key': 'DISABLED_VAR', 'value': 'x', 'enabled': False},
                ],
                'flags': ['-dev'],
                'wrapper': 'gamemoderun mangohud %command%',
                'update_channel': 'nightly',
                'discord_app_id': '123456789012345678',
            })
            self.assertEqual(saved['update_channel'], 'nightly')
            self.assertEqual(saved['discord_app_id'], '123456789012345678')

            ini_text = (install / 'totk.ini').read_text(encoding='utf-8')
            self.assertIn('update_channel = nightly', ini_text)
            self.assertIn('discord_app_id = 123456789012345678', ini_text)

            cmd, env = launch_opts.build_launch(install, exe, base_env={})
            self.assertEqual(cmd, ['gamemoderun', 'mangohud', str(exe), '-dev'])
            self.assertEqual(env['TOTK_DEV_CONSOLE'], '1')
            self.assertEqual(env['TOTK_DISCORD_APP_ID'], '123456789012345678')
            self.assertNotIn('DISABLED_VAR', env)

            # Safe recovery bypasses everything
            cmd_safe, env_safe = launch_opts.build_launch(install, exe, base_env={}, no_launch_flags=True)
            self.assertEqual(cmd_safe, [str(exe)])
            self.assertEqual(env_safe, {})

    def test_validation_rejects_bad_inputs(self):
        with tempfile.TemporaryDirectory() as tmp:
            install = Path(tmp)
            with self.assertRaises(Refused):
                launch_opts.save(install, {'discord_app_id': 'not-digits'})
            with self.assertRaises(Refused):
                launch_opts.save(install, {'update_channel': 'beta'})
            with self.assertRaises(Refused):
                launch_opts.save(install, {'env': [{'key': '1BAD', 'value': '1'}]})


class UpdateChannelTests(unittest.TestCase):
    def test_stable_vs_nightly_selection(self):
        releases = [
            {'tag_name': 'v2.1.0-nightly.1', 'draft': False, 'prerelease': True,
             'html_url': 'https://example.com/nightly', 'published_at': '2026-12-28T00:00:00Z',
             'body': '# 2.1.0-nightly.1\n- Nightly change\n'},
            {'tag_name': 'v2.0.1', 'draft': False, 'prerelease': False,
             'html_url': 'https://example.com/stable', 'published_at': '2026-12-20T00:00:00Z',
             'body': '# 2.0.1\n- Stable change\n'},
        ]

        def fake_open(req, timeout=4.0):
            url = req.full_url if hasattr(req, 'full_url') else str(req)
            payload = releases[1] if url.endswith('/latest') else releases
            return io.BytesIO(json.dumps(payload).encode('utf-8'))

        stable = updatecheck.latest_release(opener=fake_open, channel='stable')
        nightly = updatecheck.latest_release(opener=fake_open, channel='nightly')
        self.assertEqual(stable['version'], '2.0.1')
        self.assertEqual(nightly['version'], '2.1.0-nightly.1')
        self.assertTrue(nightly['prerelease'])

        notes_stable = updatecheck.notes_since(releases, '2.0.0', '2.1.0', include_prereleases=False)
        notes_nightly = updatecheck.notes_since(releases, '2.0.0', '2.1.0', include_prereleases=True)
        self.assertEqual([n[0] for n in notes_stable], ['2.0.1'])
        self.assertEqual([n[0] for n in notes_nightly], ['2.1.0', '2.0.1'])


if __name__ == '__main__':
    unittest.main()
