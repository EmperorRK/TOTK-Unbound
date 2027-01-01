"""Tests for isolated Save Profiles (backend, API, CLI) and Manual Save History (Companion).

Run: python tests/save_profiles_history_test.py
"""
import http.client
import json
import os
import struct
import sys
import tempfile
import threading
import unittest
from unittest import mock
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from installer.companion import __main__ as companion_cli  # noqa: E402
from installer.companion import manager, paths, profiles, save_profiles, saves, server  # noqa: E402


def _make_fake_progress():
    # Minimal valid progress.sav header (magic 0x01020304, 1.2.1 layout 0x47e0f4, 33 empty sections)
    data_off = 0x20 + 33 * 8
    hdr = struct.pack('<III', saves.MAGIC, 0x47e0f4, data_off) + b'\x00' * 0x14
    secs = b'\x00' * (33 * 8)
    return hdr + secs


def _make_slot(slot_dir, extra=b'v1'):
    slot_dir.mkdir(parents=True, exist_ok=True)
    (slot_dir / 'progress.sav').write_bytes(_make_fake_progress() + extra)
    # Minimal caption.sav with embedded tiny JPEG markers
    jpeg = b'\xff\xd8\xff\xe0test\xff\xd9'
    (slot_dir / 'caption.sav').write_bytes(b'\x00\x00\x00\x00' + struct.pack('<I', len(jpeg)) + jpeg)


def _request(app, method, path, body=None):
    conn = http.client.HTTPConnection('127.0.0.1', app.port, timeout=5)
    headers = {'Host': f'127.0.0.1:{app.port}', 'X-Companion-Token': app.token}
    data = None
    if body is not None:
        data = json.dumps(body).encode()
        headers['Content-Type'] = 'application/json'
    conn.request(method, path, body=data, headers=headers)
    r = conn.getresponse()
    raw = r.read()
    conn.close()
    try:
        return r.status, json.loads(raw)
    except ValueError:
        return r.status, raw


class SaveProfilesTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.install = Path(self.tmp.name) / 'game'
        self.install.mkdir()
        self.uid = '0123456789abcdef0123456789abcdef'
        default_prof = self.install / 'profile'
        _make_slot(default_prof / 'save' / self.uid / 'slot_00', b'default_manual')
        (default_prof / 'save-tx').mkdir(parents=True, exist_ok=True)
        (default_prof / 'save-tx' / 'junk.tmp').write_text('transient')
        home = mock.patch.dict(os.environ, {paths.ENV_HOME: str(Path(self.tmp.name) / 'state')})   # not this PC's own
        home.start()
        self.addCleanup(home.stop)

    def tearDown(self):
        self.tmp.cleanup()

    def test_name_validation(self):
        for good in ('Challenge Run', 'Test_1.0 (Master)', 'a', '123-456'):
            self.assertEqual(save_profiles.validate_name(good), good)
        for bad in ('', 'Default', 'default', 'DEFAULT', ' lead', 'trail ', '.dot', 'dot.',
                    'CON', 'nul', 'COM1', 'lpt9.txt', 'bad/slash', 'bad\\slash', 'a' * 33):
            with self.assertRaises(save_profiles.ProfileError, msg=f'should reject {bad!r}'):
                save_profiles.validate_name(bad)

    def test_lifecycle_create_copy_rename_switch_delete(self):
        info = save_profiles.list_profiles(self.install)
        self.assertEqual(info['active'], 'Default')
        self.assertEqual(len(info['profiles']), 1)
        self.assertEqual(info['profiles'][0]['slots'], 1)

        # Create empty
        save_profiles.create_profile(self.install, 'Empty Run')
        with self.assertRaises(save_profiles.ProfileError):
            save_profiles.create_profile(self.install, 'empty run')   # case-insensitive duplicate

        # Copy Default -> Sandbox (must exclude transient save-tx)
        save_profiles.copy_profile(self.install, 'Default', 'Sandbox')
        sb = self.install / 'save-profiles' / 'Sandbox'
        self.assertTrue((sb / 'save' / self.uid / 'slot_00' / 'progress.sav').is_file())
        self.assertFalse((sb / 'save-tx').exists())

        # Switch to Sandbox
        save_profiles.switch_profile(self.install, 'Sandbox')
        self.assertEqual(save_profiles.active_name(self.install), 'Sandbox')
        self.assertEqual(profiles.profile_of(self.install, environ={}), sb)

        # Cannot rename or delete active or Default
        with self.assertRaises(save_profiles.ProfileError):
            save_profiles.rename_profile(self.install, 'Sandbox', 'Other')
        with self.assertRaises(save_profiles.ProfileError):
            save_profiles.delete_profile(self.install, 'Sandbox')
        with self.assertRaises(save_profiles.ProfileError):
            save_profiles.delete_profile(self.install, 'Default')

        # Rename inactive profile
        save_profiles.rename_profile(self.install, 'Empty Run', 'Fresh Start')
        self.assertTrue((self.install / 'save-profiles' / 'Fresh Start').is_dir())
        self.assertFalse((self.install / 'save-profiles' / 'Empty Run').exists())

        # Switch back to Default and delete Sandbox
        save_profiles.switch_profile(self.install, 'Default')
        self.assertFalse((self.install / 'save_profile.txt').exists())
        save_profiles.delete_profile(self.install, 'Sandbox')
        self.assertFalse(sb.exists())

    def test_lock_blocks_switch_and_copy(self):
        save_profiles.create_profile(self.install, 'Alt')
        with saves.lock(self.install / 'profile'):
            with self.assertRaises(save_profiles.ProfileError):
                save_profiles.switch_profile(self.install, 'Alt')
            with self.assertRaises(save_profiles.ProfileError):
                save_profiles.copy_profile(self.install, 'Default', 'BlockedCopy')

    def test_copy_refuses_an_unfinished_save(self):
        tx = self.install / 'profile' / 'save-tx'
        for name in ('ready-0000000007', 'inplace'):
            (tx / name).mkdir()
            with self.assertRaises(save_profiles.ProfileError, msg=name):
                save_profiles.copy_profile(self.install, 'Default', 'Half')
            self.assertFalse((self.install / 'save-profiles' / 'Half').exists())
            (tx / name).rmdir()
        live = self.install / 'profile' / 'save' / self.uid
        live.rename(tx / 'old')
        with self.assertRaises(save_profiles.ProfileError):
            save_profiles.copy_profile(self.install, 'Default', 'Half')
        (tx / 'old').rename(live)
        save_profiles.copy_profile(self.install, 'Default', 'Whole')
        self.assertEqual(saves.tree_hash(live), saves.tree_hash(self.install / 'save-profiles' / 'Whole' / 'save' / self.uid))

    def test_copy_holds_the_lock_until_it_is_whole(self):
        seen, real = [], save_profiles.shutil.copytree
        def spy(*a, **k):
            seen.append(saves.in_use(self.install / 'profile'))
            return real(*a, **k)
        with mock.patch.object(save_profiles.shutil, 'copytree', spy):
            save_profiles.copy_profile(self.install, 'Default', 'Locked')
        self.assertTrue(seen and all(seen))
        self.assertFalse(saves.in_use(self.install / 'profile'))

    def test_cli_copy_keeps_the_map_marks(self):
        paths.write_json(Path(self.tmp.name) / 'state' / 'map-marks.json', {'marks': {'first': True}})
        self.assertEqual(companion_cli.main(['--install', str(self.install), '--profile-copy', 'Default', 'CLI']), 0)
        self.assertEqual(paths.read_json(self.install / 'save-profiles' / 'CLI' / 'map-marks.json')['marks'], {'first': True})

    def test_cli_flags(self):
        rc = companion_cli.main(['--install', str(self.install), '--profile-create', 'CLI Run'])
        self.assertEqual(rc, 0)
        rc = companion_cli.main(['--install', str(self.install), '--profile-copy', 'Default', 'CLI Copy'])
        self.assertEqual(rc, 0)
        rc = companion_cli.main(['--install', str(self.install), '--profile-switch', 'CLI Copy'])
        self.assertEqual(rc, 0)
        self.assertEqual(save_profiles.active_name(self.install), 'CLI Copy')
        rc = companion_cli.main(['--install', str(self.install), '--profile-rename', 'CLI Run', 'CLI Renamed'])
        self.assertEqual(rc, 0)
        rc = companion_cli.main(['--install', str(self.install), '--profile-delete', 'CLI Renamed'])
        self.assertEqual(rc, 0)
        rc = companion_cli.main(['--install', str(self.install), '--profile-list'])
        self.assertEqual(rc, 0)


class ManualSaveHistoryAndApiTest(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.state = Path(self.tmp.name) / 'state'
        self.state.mkdir()
        self.install = Path(self.tmp.name) / 'game'
        self.install.mkdir()
        self.uid = '0123456789abcdef0123456789abcdef'
        self.profile = self.install / 'profile'
        for number in (0, 4):
            slot = self.profile / 'save' / self.uid / f'slot_{number:02d}'
            _make_slot(slot, b'live_manual' if number else b'auto')
            caption = bytearray(512)
            struct.pack_into('<I', caption, 8, 48)
            struct.pack_into('<II', caption, 40, 0x25f03caa, int(number == 0))
            (slot / 'caption.sav').write_bytes(caption)
        # Seed two manual history checkpoints beside save/<uid>
        hroot = saves.history_dir(self.profile, self.uid)
        _make_slot(hroot / '20261229-100000-000-aaaaaaaa', b'older_cp')
        (hroot / '20261229-100000-000-aaaaaaaa' / 'history.json').write_text(
            json.dumps({'format': 1, 'id': '20261229-100000-000-aaaaaaaa', 'created_utc': '2026-12-29T10:00:00.000Z',
                        'game_version': '1.4.3', 'hash': saves.tree_hash(hroot / '20261229-100000-000-aaaaaaaa')[0]}), encoding='utf-8')
        _make_slot(hroot / '20261229-110000-000-bbbbbbbb', b'newer_cp')
        (hroot / '20261229-110000-000-bbbbbbbb' / 'history.json').write_text(
            json.dumps({'format': 1, 'id': '20261229-110000-000-bbbbbbbb', 'created_utc': '2026-12-29T11:00:00.000Z',
                        'game_version': '1.4.3', 'hash': 'b' * 64}), encoding='utf-8')

        self.app = server.App(self.state, install=self.install, idle_exit=5, first_window=5)
        self.app.serve()
        self.thread = threading.Thread(target=self.app.httpd.serve_forever, kwargs={'poll_interval': 0.05}, daemon=True)
        self.thread.start()

    def tearDown(self):
        self.app.httpd.shutdown()
        self.app.httpd.server_close()
        self.tmp.cleanup()

    def test_restore_leaves_a_save_that_is_unfinished_or_held(self):
        live, entry = saves.save_dir(self.profile, self.uid), '20261229-100000-000-aaaaaaaa'
        before = saves.tree_hash(live)
        for name in ('ready-0000000003', 'inplace'):
            (self.profile / 'save-tx' / name).mkdir(parents=True)
            with self.assertRaises(manager.Refused, msg=name):
                manager.restore_history(self.profile, self.uid, entry)
            (self.profile / 'save-tx' / name).rmdir()
            self.assertEqual(saves.tree_hash(live), before)
        with saves.lock(self.profile), self.assertRaises(manager.Refused):
            manager.restore_history(self.profile, self.uid, entry)
        with self.assertRaises(manager.Refused):   # its files do not match the hash of the archive
            manager.restore_history(self.profile, self.uid, '20261229-110000-000-bbbbbbbb')
        real = os.rename
        def held(a, b):
            if Path(a).name.startswith(manager.STAGE):
                raise PermissionError(13, 'held by a folder watcher')
            real(a, b)
        with mock.patch.object(manager.os, 'rename', held), self.assertRaises(OSError):
            manager.restore_history(self.profile, self.uid, entry)
        self.assertEqual(saves.tree_hash(live), before)
        manager.restore_history(self.profile, self.uid, entry)   # and works once the folder is free
        self.assertTrue((live / 'slot_04' / 'progress.sav').read_bytes().endswith(b'older_cp'))

    def test_history_list_picture_restore_delete_and_profile_api(self):
        st, data = _request(self.app, 'GET', f'/api/saves/history?user={self.uid}')
        self.assertEqual(st, 200)
        self.assertEqual([e['id'] for e in data['entries']], [
            '20261229-110000-000-bbbbbbbb',
            '20261229-100000-000-aaaaaaaa',
        ])

        st, pic = _request(self.app, 'GET', f'/api/saves/history/picture?user={self.uid}&id=20261229-110000-000-bbbbbbbb')
        self.assertEqual(st, 200)
        self.assertTrue(pic.startswith(b'\xff\xd8\xff'))

        st, _ = _request(self.app, 'POST', '/api/saves/history/delete', {
            'profile': 'another profile', 'user': self.uid, 'id': '20261229-110000-000-bbbbbbbb',
        })
        self.assertGreaterEqual(st, 400)
        self.assertEqual(len(saves.history_entries(self.profile, self.uid)), 2)

        # Restore older checkpoint into slot_04 (must back up first)
        st, res = _request(self.app, 'POST', '/api/saves/history/restore', {
            'profile': str(self.profile), 'user': self.uid, 'id': '20261229-100000-000-aaaaaaaa',
        })
        self.assertEqual(st, 200)
        self.assertTrue(res['backup'])
        self.assertTrue((self.profile / 'save' / self.uid / 'slot_00' / 'progress.sav').read_bytes().endswith(b'auto'))
        restored = (self.profile / 'save' / self.uid / 'slot_04' / 'progress.sav').read_bytes()
        self.assertTrue(restored.endswith(b'older_cp'))

        # Delete newer checkpoint
        st, res = _request(self.app, 'POST', '/api/saves/history/delete', {
            'profile': str(self.profile), 'user': self.uid, 'id': '20261229-110000-000-bbbbbbbb',
        })
        self.assertEqual(st, 200)
        self.assertEqual(len(saves.history_entries(self.profile, self.uid)), 1)

        # Save Profiles API round-trip
        st, p = _request(self.app, 'GET', '/api/saves/save-profiles')
        self.assertEqual(st, 200)
        self.assertEqual(p['active'], 'Default')
        st, _ = _request(self.app, 'POST', '/api/saves/save-profiles/create', {'name': 'API Profile'})
        self.assertEqual(st, 200)
        st, _ = _request(self.app, 'POST', '/api/saves/save-profiles/switch', {'name': 'API Profile'})
        self.assertEqual(st, 200)
        st, p = _request(self.app, 'GET', '/api/saves/save-profiles')
        self.assertEqual(p['active'], 'API Profile')

    def test_each_save_profile_has_its_own_map_marks(self):
        def call(path, body=None):
            st, data = _request(self.app, 'GET' if body is None else 'POST', path, body)
            self.assertEqual(st, 200, data)
            return data
        marks = lambda: call('/api/map/marks')['marks']
        switch = lambda name: call('/api/saves/save-profiles/switch', {'name': name})
        call('/api/map/marks', {'id': 'first', 'done': True})
        call('/api/saves/save-profiles/create', {'name': 'New'})
        call('/api/saves/save-profiles/copy', {'source': 'Default', 'name': 'Copy'})
        switch('New')
        self.assertEqual(marks(), {})
        call('/api/map/marks', {'id': 'second', 'done': True})
        switch('Copy')
        self.assertEqual(marks(), {'first': True})
        call('/api/saves/save-profiles/rename', {'old_name': 'New', 'new_name': 'Renamed'})
        call('/api/saves/save-profiles/copy', {'source': 'Renamed', 'name': 'Again'})
        for name in ('Renamed', 'Again'):
            switch(name)
            self.assertEqual(marks(), {'second': True})
        switch('Default')
        self.assertEqual(marks(), {'first': True})
        call('/api/saves/save-profiles/delete', {'name': 'Renamed'})
        call('/api/saves/save-profiles/create', {'name': 'Renamed'})   # a new game under an old name
        switch('Renamed')
        self.assertEqual(marks(), {})


if __name__ == '__main__':
    unittest.main()
