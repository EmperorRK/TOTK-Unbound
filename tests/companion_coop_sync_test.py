"""Co-op mod synchronization & isolated co-op mod profiles tests (coop_sync.py and api_coop_sync.py).

Covers:
- manifest export, untrusted manifest validation, empty/vanilla manifests, backwards compatibility with .totkmods
- version compatibility checks (game 1.4.3, TOTK: Unbound 2.0.1, ZGW match/mismatch/missing/disabled_for_coop)
- texture-only mod detection (TexToGo + optional System/HeapSize|Resource) & coop_mods_hash parity
- load-order diffing & exact load-order arrangement (including options, no_code, and keeping local texture packs)
- isolated co-op profile creation, multi-room switching preserving single-player, and safe restore
- explicit approval enforcement, mocked GameBanana downloads kept OFF in single-player, and manual-only mod flagging
- live HTTP API endpoints (/api/coop/sync/status, manifest, check, apply, restore)

Run: python tests/companion_coop_sync_test.py
"""
import json
import sys
import threading
import time
import unittest
import zipfile
from pathlib import Path
from unittest import mock

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
sys.path.insert(0, str(ROOT / 'tests'))

from companion_play_test import Base  # noqa: E402
from companion_test import request  # noqa: E402
from installer.companion import coop_mod_sync, coop_sync, gamebanana, modlist, mods, play, profiles, saves, server  # noqa: E402


def _make_zip(dest, files):
    with zipfile.ZipFile(dest, 'w') as z:
        for rel, data in files.items():
            z.writestr(rel, data)
    return dest


class CoopSyncBase(Base):
    def setUp(self):
        super().setUp()
        # Write totk-install.json with 1.4.3 game version
        (self.inst / 'totk-install.json').write_text(json.dumps({'version': '1.4.3'}), encoding='utf-8')
        self.put('A', 'romfs/Actor/a.bin', b'alpha')
        self.put('B', 'romfs/Actor/b.bin', b'beta')
        p_ver = mock.patch.object(coop_sync, 'unbound_version', return_value='2.0.1')
        p_ver.start()
        self.addCleanup(p_ver.stop)

    def put(self, mod, rel, data):
        f = self.inst / 'mods' / mod / rel
        f.parent.mkdir(parents=True, exist_ok=True)
        f.write_bytes(data)


class TextureAndHashTest(CoopSyncBase):
    def test_textures_only_matches_runtime_rules(self):
        self.put('TexOnly', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexWithHeap', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexWithHeap', 'romfs/System/HeapSize/heap.byml', b'h')
        self.put('TexWithRes', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexWithRes', 'romfs/System/Resource/r.rsizetable', b'r')
        self.put('TexPlusActor', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexPlusActor', 'romfs/Actor/x.bin', b'x')
        self.put('TexPlusBadSys', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexPlusBadSys', 'romfs/System/Other/o.bin', b'o')
        self.put('TexPlusExefs', 'romfs/TexToGo/hero.txtg', b'tex')
        self.put('TexPlusExefs', 'exefs/01234567.ips', b'PATCH')
        self.put('NoTexToGo', 'romfs/System/HeapSize/heap.byml', b'h')

        self.assertTrue(coop_sync.is_textures_only(self.inst / 'mods' / 'TexOnly'))
        self.assertTrue(coop_sync.is_textures_only(self.inst / 'mods' / 'TexWithHeap'))
        self.assertTrue(coop_sync.is_textures_only(self.inst / 'mods' / 'TexWithRes'))
        self.assertFalse(coop_sync.is_textures_only(self.inst / 'mods' / 'TexPlusActor'))
        self.assertFalse(coop_sync.is_textures_only(self.inst / 'mods' / 'TexPlusBadSys'))
        self.assertFalse(coop_sync.is_textures_only(self.inst / 'mods' / 'TexPlusExefs'))
        self.assertFalse(coop_sync.is_textures_only(self.inst / 'mods' / 'NoTexToGo'))

    def test_coop_mods_hash_matches_fnv1a_spec(self):
        self.assertEqual(coop_sync.coop_mods_hash([]), '00000000')
        # Independent FNV-1a 32-bit calculation for "B|A"
        h = 2166136261
        for ch in b'B|A':
            h = ((h ^ ch) * 16777619) & 0xFFFFFFFF
        self.assertEqual(coop_sync.coop_mods_hash(['B', 'A']), f'{h:08x}')
        # Order matters
        self.assertNotEqual(coop_sync.coop_mods_hash(['A', 'B']), coop_sync.coop_mods_hash(['B', 'A']))


class DiffAndCompatibilityTest(CoopSyncBase):
    def test_version_checks_game_unbound_and_zgw(self):
        # Set up a ZGW mod locally (detected via marker file + version in name)
        self.put('ZGW 2.4.0', 'romfs/TexToGo/ZeldaV3_RaulSkin_Alb.0.txtg', b'marker')
        self.put('ZGW 2.4.0', 'romfs/Actor/zelda.bin', b'zgw-v240')
        self.ini.write_text('[mods]\nmods_order = ZGW 2.4.0|B|A\nmods_disabled = A\n', encoding='utf-8')

        host = coop_sync.export_manifest(self.inst, room_name='Hyrule')
        self.assertEqual(host['game'], '1.4.3')
        self.assertEqual(host['unbound'], '2.0.1')
        self.assertTrue(host['zgw']['present'])
        self.assertEqual(host['zgw']['version'], '2.4.0')
        # ZGW must never carry an auto-download source and must be flagged manual_only
        zgw_entry = next(m for m in host['mods'] if m['name'] == 'ZGW 2.4.0')
        self.assertTrue(zgw_entry['zgw'])
        self.assertTrue(zgw_entry['manual_only'])
        self.assertNotIn('source', zgw_entry)

        # Matching everything -> ready_now
        diff = coop_sync.compare(self.inst, host)
        self.assertTrue(diff['compatible'])
        self.assertTrue(diff['ready_now'])
        self.assertEqual(diff['versions']['game']['status'], 'match')
        self.assertEqual(diff['versions']['unbound']['status'], 'match')
        self.assertEqual(diff['versions']['zgw']['status'], 'match')

        # Game version mismatch (1.2.1 vs 1.4.3) -> blocking
        bad_game = dict(host, game='1.2.1')
        diff_g = coop_sync.compare(self.inst, bad_game)
        self.assertFalse(diff_g['compatible'])
        self.assertEqual(diff_g['versions']['game']['status'], 'mismatch')
        self.assertTrue(diff_g['versions']['game']['blocking'])
        for host_game, local_game, status in (('1.2.1', '1.2.1', 'match'), ('1.4.3', '1.2.1', 'mismatch'), ('1.1.0', '1.1.0', 'mismatch')):
            versions = coop_sync._compare_versions(host_game, local_game, '', '', {}, {})
            self.assertEqual((versions['game']['status'], versions['game']['blocking']), (status, status != 'match'))

        # TOTK: Unbound version mismatch (2.0.0 vs 2.0.1) -> blocking
        bad_unbound = dict(host, unbound='2.0.0')
        diff_u = coop_sync.compare(self.inst, bad_unbound)
        self.assertFalse(diff_u['compatible'])
        self.assertEqual(diff_u['versions']['unbound']['status'], 'mismatch')

        # ZGW mismatch (host has different ZGW fingerprint) -> manual_required
        host_other_zgw = json.loads(json.dumps(host))
        host_other_zgw['zgw']['fingerprint'] = 'deadbeef' * 4
        host_other_zgw['zgw']['version'] = '2.5.0'
        host_other_zgw['mods'][0]['fingerprint'] = 'deadbeef' * 4
        diff_z = coop_sync.compare(self.inst, host_other_zgw)
        self.assertEqual(diff_z['versions']['zgw']['status'], 'mismatch')
        self.assertFalse(diff_z['can_auto_sync'])
        self.assertTrue(any(m['zgw'] for m in diff_z['approval_plan']['manual_required']))

        # Host does NOT use ZGW while local has ZGW enabled -> disabled_for_coop (non-blocking!)
        vanilla_host = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Vanilla Room',
            'game': '1.4.3', 'unbound': '2.0.1', 'mods': [],
        }
        diff_v = coop_sync.compare(self.inst, vanilla_host)
        self.assertTrue(diff_v['compatible'])
        self.assertTrue(diff_v['can_auto_sync'])
        self.assertEqual(diff_v['versions']['zgw']['status'], 'disabled_for_coop')
        self.assertIn('ZGW 2.4.0', diff_v['order']['extra_enabled'])

    def test_manual_vs_downloadable_and_texture_only_diff(self):
        # Local has B enabled, A disabled, plus a local texture pack enabled
        self.put('MyHDTex', 'romfs/TexToGo/link.txtg', b'hd')
        self.ini.write_text('[mods]\nmods_order = B|MyHDTex|A\nmods_disabled = A\n', encoding='utf-8')

        manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Squad', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [
                {'name': 'A', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'A')},
                {'name': 'B', 'fingerprint': '0' * 32, 'source': {'mod': 100, 'file': 200}},
                {'name': 'CoolGBMod', 'fingerprint': '1' * 32, 'source': {'mod': 300, 'file': 400}},
                {'name': 'PrivateMod', 'fingerprint': '2' * 32},
                {'name': 'ZGW 2.4.0', 'fingerprint': '3' * 32, 'source': {'mod': 999, 'file': 888}},
                {'name': 'HostTexPack', 'fingerprint': '4' * 32, 'textures_only': True},
            ],
        }
        diff = coop_sync.compare(self.inst, manifest)
        by_name = {m['name']: m for m in diff['mods']}

        self.assertEqual(by_name['A']['state'], 'match')
        self.assertEqual(by_name['A']['resolution'], 'ok')
        self.assertIn('A', diff['order']['currently_disabled'])

        self.assertEqual(by_name['B']['state'], 'version_mismatch')
        self.assertEqual(by_name['B']['resolution'], 'manual')

        self.assertEqual(by_name['CoolGBMod']['state'], 'missing')
        self.assertEqual(by_name['CoolGBMod']['resolution'], 'download')
        self.assertEqual(by_name['CoolGBMod']['url'], 'https://gamebanana.com/mods/300')

        # PrivateMod has no source -> manual
        self.assertEqual(by_name['PrivateMod']['resolution'], 'manual')
        self.assertIn('local-only', by_name['PrivateMod']['guidance'])

        # ZGW is ALWAYS forced manual even if a manifest supplies a bogus source!
        self.assertTrue(by_name['ZGW 2.4.0']['zgw'])
        self.assertEqual(by_name['ZGW 2.4.0']['resolution'], 'manual')
        self.assertIsNone(by_name['ZGW 2.4.0']['source'])

        # Texture-only mod from host is optional and never blocks
        self.assertTrue(by_name['HostTexPack']['optional'])
        self.assertEqual(by_name['HostTexPack']['resolution'], 'optional_texture')

        # Local texture pack is preserved and NOT listed in extra_enabled
        self.assertEqual(diff['order']['local_texture_mods'], ['MyHDTex'])
        self.assertNotIn('MyHDTex', diff['order']['extra_enabled'])
        self.assertEqual(diff['approval_plan']['keep_textures'], ['MyHDTex'])

        # Manual mods block auto-sync
        self.assertFalse(diff['can_auto_sync'])
        manual_names = [m['name'] for m in diff['approval_plan']['manual_required']]
        self.assertEqual(manual_names, ['B', 'PrivateMod', 'ZGW 2.4.0'])

    def test_play_together_invites_require_complete_order(self):
        invite = dict(name='Friends', game_version='1.4.3', unbound_version='2.0.1',
                      mods=['B', 'A'], mods_count=2, mods_hash=coop_sync.coop_mods_hash(['B', 'A']))
        provider = coop_mod_sync.analyze(self.inst, invite)
        self.assertEqual(provider['action_route'], '/api/coop/sync/apply')
        result = coop_sync.apply_sync(self.inst, provider['manifest'], approved=True)
        self.assertTrue(result['ok'])
        self.assertEqual(self.state(), (['B', 'A'], set()))
        self.assertIsNone(coop_mod_sync.analyze(self.inst, dict(invite, mods_count=33))['manifest'])
        self.assertIsNone(coop_mod_sync.analyze(self.inst, dict(mods=None))['manifest'])

    def test_legacy_list_texture_and_disabled_options(self):
        self.put('Pack', 'romfs/TexToGo/sky.txtg', b'tex')
        self.ini.write_text('[mods]\nmods_order = Pack|B|A\nmods_options = A=custom\n', encoding='utf-8')
        shared = modlist.share(self.inst, play.MAIN)
        diff = coop_sync.compare(self.inst, shared)
        self.assertTrue(diff['ready_now'])
        self.assertEqual(diff['order']['target_order'], ['B', 'A'])
        self.assertEqual(diff['versions']['unbound']['status'], 'unknown')
        shared['mods'].reverse()
        del shared['mods'][0]['options']
        before = self.state()
        report = coop_sync.compare(self.inst, shared)
        self.assertEqual(report['order']['reordered'], ['A', 'B'])
        self.assertTrue(report['mods'][0]['options_changed'])
        synced = coop_sync.apply_sync(self.inst, shared, approved=True, keep_textures=False)
        self.assertTrue(synced['ok'])
        self.assertEqual(self.state(), (['A', 'B', 'Pack'], {'Pack'}))
        self.assertEqual(play.mod_list(self.inst)['mods_options'], '')
        coop_sync.restore_profile(self.inst)
        self.assertEqual(self.state(), before)
        self.assertEqual(play.mod_list(self.inst)['mods_options'], 'A=custom')

    def test_inconsistent_hash_and_wrong_version_never_switch(self):
        host = coop_sync.export_manifest(self.inst)
        before = self.text()
        with self.assertRaisesRegex(mods.Refused, 'hash'):
            coop_sync.apply_sync(self.inst, dict(host, coop_mods_hash='00000000'), approved=True)
        self.put('B', 'version.txt', b'2.0')
        host = coop_sync.export_manifest(self.inst)
        host['mods'][0].update(version='3.0', source={'mod': 44, 'file': 55})
        with mock.patch.object(gamebanana, 'mod') as lookup:
            result = coop_sync.apply_sync(self.inst, host, approved=True, download_approved=True)
            lookup.assert_not_called()
        self.assertFalse(result['switched'])
        self.assertTrue(result['needs_manual'])
        self.assertEqual(self.text(), before)
        self.assertEqual((self.inst / 'mods/B/version.txt').read_bytes(), b'2.0')

    def test_hostile_manifests_refused(self):
        for bad in (
            None, [], {}, {'format': 'wrong', 'version': 1, 'mods': []},
            {'format': modlist.FORMAT, 'version': 99, 'mods': []},
            {'format': modlist.FORMAT, 'version': 1, 'mods': [{'name': '../escape', 'fingerprint': 'a'}]},
            {'format': modlist.FORMAT, 'version': 1, 'mods': [{'name': 'a|b', 'fingerprint': 'a'}]},
            {'format': modlist.FORMAT, 'version': 1, 'mods': [{'name': 'A', 'options': ['bad|opt']}]},
        ):
            with self.subTest(bad=repr(bad)[:60]), self.assertRaises(mods.Refused):
                coop_sync.parse_manifest(bad)


class LoadOrderAndIsolatedProfileTest(CoopSyncBase):
    def test_room_identity_reuse_and_repeat_leave(self):
        solo = play.create(self.inst, 'Solo', with_mods=False)
        play.select(self.inst, solo)
        host = coop_sync.export_manifest(self.inst)
        self.assertEqual(host['mods'], [])
        def join(room):
            res = coop_sync.apply_sync(self.inst, host, approved=True, room_id=room, room_name='Friends')
            self.assertTrue(res['ok'])
            self.assertEqual(res['coop_session']['previous_profile_id'], solo)
            return res['coop_session']['coop_profile_id']
        first = join('1')
        self.assertEqual(join('1'), first)
        other = join('2')
        self.assertNotEqual(first, other)
        self.assertEqual(join('1'), first)
        self.ini.write_text(self.text() + '\n[online]\ncoop_mode = join\n', encoding='utf-8')
        self.assertEqual(coop_sync.restore_profile(self.inst)['restored_profile_id'], solo)
        self.assertNotIn('coop_mode = join', self.text())
        self.assertEqual(self.state(), (['B', 'A'], {'A', 'B'}))
        play.select(self.inst, play.MAIN)
        self.assertFalse(coop_sync.restore_profile(self.inst)['switched'])
        self.assertEqual(profiles.profile_of(self.inst), self.main)
        play.select(self.inst, other)
        self.assertEqual(coop_sync.restore_profile(self.inst)['restored_profile_id'], play.MAIN)

    def test_game_lock_blocks_switch_and_restore(self):
        host = coop_sync.export_manifest(self.inst)
        with saves.lock(self.main), self.assertRaises(mods.Refused):
            coop_sync.apply_sync(self.inst, host, approved=True)
        self.assertFalse(coop_sync.status(self.inst)['active'])
        coop_sync.apply_sync(self.inst, host, approved=True)
        with saves.lock(profiles.profile_of(self.inst)), self.assertRaises(play.Refused):
            coop_sync.restore_profile(self.inst)
        self.assertTrue(coop_sync.status(self.inst)['active'])

    def test_exact_load_order_and_isolated_profile_restore(self):
        self.put('C', 'romfs/Actor/c.bin', b'gamma')
        self.put('SP_Only', 'romfs/Actor/sp.bin', b'sp')
        self.put('MyTex', 'romfs/TexToGo/sky.txtg', b'tex')
        self.put('Opt.tkcl', 'x', b'tkcl')  # folder acting as archive for options check
        # Single-player order: SP_Only > B > A > MyTex (C and Opt.tkcl off)
        self.ini.write_text(
            '[graphics]\nfullscreen = 0\n\n[mods]\n'
            'mods_order = SP_Only|B|A|MyTex|C|Opt.tkcl\n'
            'mods_disabled = C|Opt.tkcl\n'
            'mods_options = Opt.tkcl=sp_opt\n',
            encoding='utf-8',
        )
        sp_before_order, sp_before_off = self.state()

        # Host wants C > A > Opt.tkcl (with host_opt) > B (no_code), NO SP_Only
        manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Squad Room', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [
                {'name': 'C', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'C')},
                {'name': 'A', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'A')},
                {'name': 'Opt.tkcl', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'Opt.tkcl'),
                 'options': ['host_opt_1', 'host_opt_2']},
                {'name': 'B', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'B'), 'no_code': True},
            ],
        }
        diff = coop_sync.compare(self.inst, manifest, room_id='room-1', room_name='Squad Room')
        self.assertTrue(diff['compatible'])
        self.assertTrue(diff['can_auto_sync'])
        self.assertFalse(diff['ready_now'])
        self.assertFalse(diff['order']['matches'])
        self.assertEqual(diff['order']['extra_enabled'], ['SP_Only'])
        self.assertTrue(diff['coop_hash']['matches_after_sync'])

        # Approval is enforced
        with self.assertRaises(mods.Refused):
            coop_sync.apply_sync(self.inst, manifest, approved=False)

        # Apply sync -> creates isolated co-op profile and switches to it
        res = coop_sync.apply_sync(self.inst, manifest, approved=True, room_id='room-1', room_name='Squad Room')
        self.assertTrue(res['ok'])
        self.assertTrue(res['switched'])
        self.assertTrue(res['coop_session']['in_coop_profile'])
        self.assertEqual(res['coop_session']['previous_profile_id'], play.MAIN)
        self.assertTrue(res['diff']['ready_now'])

        # Verify exact co-op load order, disabled SP_Only, preserved MyTex, options, and no_code
        coop_order, coop_off = self.state()
        self.assertEqual(coop_order, ['C', 'A', 'Opt.tkcl', 'B', 'MyTex', 'SP_Only'])
        self.assertEqual(coop_off, {'SP_Only'})
        self.assertIn('mods_options = Opt.tkcl=host_opt_1,host_opt_2\n', self.text())
        self.assertIn('mods_no_code = B\n', self.text())
        self.assertEqual(res['coop_session']['coop_mods_hash'], manifest_hash := coop_sync.coop_mods_hash(['C', 'A', 'Opt.tkcl', 'B']))
        self.assertEqual(res['diff']['coop_hash']['current'], manifest_hash)

        # Switching to a SECOND co-op room while already in co-op must STILL remember Main as single-player!
        vanilla_manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Vanilla Night', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [],
        }
        res2 = coop_sync.apply_sync(self.inst, vanilla_manifest, approved=True, room_id='room-2', room_name='Vanilla Night')
        self.assertTrue(res2['switched'])
        self.assertEqual(res2['coop_session']['previous_profile_id'], play.MAIN)
        v_order, v_off = self.state()
        # Only MyTex stays on (texture-only), all gameplay mods off
        self.assertEqual(set(v_order) - v_off, {'MyTex'})

        # Restore single-player profile -> exact original SP mod list, load order, and options come back!
        restored = coop_sync.restore_profile(self.inst, remove_coop_profile=True)
        self.assertTrue(restored['ok'])
        self.assertTrue(restored['switched'])
        self.assertEqual(restored['restored_profile_id'], play.MAIN)
        self.assertFalse(restored['coop_session']['in_coop_profile'])
        self.assertIsNotNone(restored['removed_coop_profile'])
        self.assertEqual(self.state(), (sp_before_order, sp_before_off))
        self.assertIn('mods_options = Opt.tkcl=sp_opt\n', self.text())
        self.assertNotIn('mods_no_code = B', self.text())
        self.assertEqual(profiles.profile_of(self.inst), self.main)


class DownloadAndApprovalTest(CoopSyncBase):
    def test_approved_gamebanana_download_keeps_single_player_untouched(self):
        # Create a real zip archive representing the missing GameBanana mod
        pack = _make_zip(Path(self.tmp.name) / 'gb_mod.zip', {
            'CoolMod/romfs/Actor/cool.bin': b'cool-data',
        })
        # Pre-compute the exact fingerprint the unpacked mod will have
        probe_dir = Path(self.tmp.name) / 'probe'
        (probe_dir / 'romfs' / 'Actor').mkdir(parents=True)
        (probe_dir / 'romfs' / 'Actor' / 'cool.bin').write_bytes(b'cool-data')
        cool_fp = modlist.fingerprint(probe_dir)

        manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Modded Co-op', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [
                {'name': 'CoolMod', 'fingerprint': cool_fp, 'source': {'mod': 1234, 'file': 5678}},
                {'name': 'B', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'B')},
            ],
        }

        # Without download_approved=True, apply_sync refuses to download!
        with self.assertRaisesRegex(mods.Refused, 'download'):
            coop_sync.apply_sync(self.inst, manifest, approved=True, download_approved=False)

        fake_info = {'id': 1234, 'name': 'CoolMod', 'files': [{'id': 5678}]}

        def fake_download(info, file_id, dest_dir, progress):
            progress(50, 100)
            target = Path(dest_dir) / 'gb_mod.zip'
            target.write_bytes(pack.read_bytes())
            progress(100, 100)
            return target

        progress_ticks = []
        res = coop_sync.apply_sync(
            self.inst, manifest,
            approved=True, download_approved=True,
            room_id='gb-room', room_name='Modded Co-op',
            progress=lambda d, t: progress_ticks.append((d, t)),
            gb_mod=lambda mid: fake_info,
            gb_download=fake_download,
        )
        self.assertTrue(res['ok'])
        self.assertTrue(res['switched'])
        self.assertEqual([d['name'] for d in res['downloaded']], ['CoolMod'])
        self.assertTrue(progress_ticks)
        # In the co-op profile: CoolMod > B enabled, A disabled
        self.assertEqual(self.state(), (['CoolMod', 'B', 'A'], {'A'}))
        # Source remembered in mod-sources.json
        self.assertEqual(modlist._sources(self.inst)['CoolMod']['mod'], 1234)

        # Restore single-player: CoolMod MUST be OFF in Main, and Main's original enabled set (only B) intact!
        coop_sync.restore_profile(self.inst)
        sp_order, sp_off = self.state()
        self.assertEqual(sp_order, ['B', 'A', 'CoolMod'])
        self.assertIn('CoolMod', sp_off)
        self.assertEqual(set(sp_order) - sp_off, {'B'})

    def test_stale_approval_and_wrong_file_are_refused_before_install(self):
        host = dict(format=modlist.FORMAT, version=1, name='Friends', mods=[
            dict(name='Missing', fingerprint='a' * 32, source=dict(mod=1, file=2))])
        before = self.text()
        with mock.patch.object(gamebanana, 'mod') as lookup, self.assertRaisesRegex(mods.Refused, 'changed'):
            coop_sync.apply_sync(self.inst, host, approved=True, download_approved=True, download_names=[])
        lookup.assert_not_called()
        def wrong_file(info, file_id, dest, tick):
            return _make_zip(Path(dest) / 'mod.zip', {'romfs/Actor/other.bin': b'other'})
        result = coop_sync.apply_sync(self.inst, host, approved=True, download_approved=True,
                                      gb_mod=lambda mid: {'name': 'Missing'}, gb_download=wrong_file)
        self.assertFalse(result['switched'])
        self.assertTrue(result['failed_downloads'])
        self.assertFalse((self.inst / 'mods/Missing').exists())
        self.assertEqual(self.text(), before)

    def test_multi_variant_download_falls_back_to_manual_guidance(self):
        pack = _make_zip(Path(self.tmp.name) / 'multi.zip', {
            'VariantOne/romfs/Actor/x.bin': b'v1',
            'VariantTwo/romfs/Actor/x.bin': b'v2',
        })
        manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Multi Room', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [
                {'name': 'SomeMod', 'fingerprint': 'f' * 32, 'source': {'mod': 77, 'file': 88}},
            ],
        }
        fake_info = {'id': 77, 'name': 'SomeMod', 'files': [{'id': 88}]}

        def fake_download(info, file_id, dest_dir, progress):
            target = Path(dest_dir) / 'multi.zip'
            target.write_bytes(pack.read_bytes())
            return target

        res = coop_sync.apply_sync(
            self.inst, manifest,
            approved=True, download_approved=True,
            gb_mod=lambda mid: fake_info,
            gb_download=fake_download,
        )
        self.assertFalse(res['ok'])
        self.assertFalse(res['switched'])
        self.assertTrue(res['needs_manual'])
        self.assertEqual(len(res['failed_downloads']), 1)
        self.assertIn('variants', res['failed_downloads'][0]['error'])


class CoopSyncApiTest(CoopSyncBase):
    def setUp(self):
        super().setUp()
        self.app = server.App(Path(self.tmp.name) / 'state', install=self.inst)
        self.app.serve()
        threading.Thread(target=self.app.httpd.serve_forever, kwargs={'poll_interval': 0.05}, daemon=True).start()
        self.addCleanup(self.app.httpd.server_close)
        self.addCleanup(self.app.httpd.shutdown)

    def call(self, method, path, body=None):
        return request(self.app, method, path, self.app.token, body)

    def test_http_endpoints_status_manifest_check_apply_restore(self):
        # 1. Status
        st, info = self.call('GET', '/api/coop/sync/status')
        self.assertEqual(st, 200)
        self.assertFalse(info['in_coop_profile'])
        self.assertEqual(info['game'], '1.4.3')
        self.assertEqual(info['unbound'], '2.0.1')

        # 2. Export manifest
        st, host_manifest = self.call('GET', '/api/coop/sync/manifest?room=Friends')
        self.assertEqual(st, 200)
        self.assertEqual(host_manifest['name'], 'Friends')
        self.assertEqual([m['name'] for m in host_manifest['mods']], ['B'])

        # 3. Build a target manifest flipping order to A > B
        target_manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'Host Squad', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [
                {'name': 'A', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'A')},
                {'name': 'B', 'fingerprint': modlist.fingerprint(self.inst / 'mods' / 'B')},
            ],
        }
        st, diff = self.call('POST', '/api/coop/sync/check', {'manifest': target_manifest, 'room_id': 'r1', 'room_name': 'Host Squad'})
        self.assertEqual(st, 200)
        self.assertTrue(diff['compatible'])
        self.assertTrue(diff['can_auto_sync'])
        self.assertFalse(diff['ready_now'])

        # 4. Refused without approved=True
        st, err = self.call('POST', '/api/coop/sync/apply', {'manifest': target_manifest, 'approved': False})
        self.assertEqual(st, 409)
        self.assertIn('approval', err['error'].lower())

        # 5. Approved apply switches synchronously when no downloads are needed
        st, applied = self.call('POST', '/api/coop/sync/apply', {
            'manifest': target_manifest, 'approved': True, 'room_id': 'r1', 'room_name': 'Host Squad',
        })
        self.assertEqual(st, 200)
        self.assertTrue(applied['ok'])
        self.assertTrue(applied['switched'])
        self.assertEqual(self.state(), (['A', 'B'], set()))

        # 6. Status now shows active isolated co-op profile
        st, info2 = self.call('GET', '/api/coop/sync/status')
        self.assertEqual(st, 200)
        self.assertTrue(info2['in_coop_profile'])
        self.assertEqual(info2['previous_profile_id'], play.MAIN)

        # 7. Restore switches right back to Main
        st, restored = self.call('POST', '/api/coop/sync/restore', {})
        self.assertEqual(st, 200)
        self.assertTrue(restored['switched'])
        self.assertEqual(restored['restored_profile_id'], play.MAIN)
        self.assertEqual(self.state(), (['B', 'A'], {'A'}))

    def test_http_apply_runs_background_job_for_downloads(self):
        pack = _make_zip(Path(self.tmp.name) / 'dl.zip', {'NetMod/romfs/Actor/n.bin': b'net'})
        probe = Path(self.tmp.name) / 'probe_net'
        (probe / 'romfs' / 'Actor').mkdir(parents=True)
        (probe / 'romfs' / 'Actor' / 'n.bin').write_bytes(b'net')
        fp = modlist.fingerprint(probe)
        manifest = {
            'format': modlist.FORMAT, 'version': 1, 'name': 'DL Room', 'game': '1.4.3', 'unbound': '2.0.1',
            'mods': [{'name': 'NetMod', 'fingerprint': fp, 'source': {'mod': 55, 'file': 66}}],
        }

        def fake_dl(info, file_id, dest_dir, progress):
            dst = Path(dest_dir) / 'dl.zip'
            dst.write_bytes(pack.read_bytes())
            progress(100, 100)
            return dst

        with mock.patch.object(gamebanana, 'mod', return_value={'id': 55, 'name': 'NetMod', 'files': [{'id': 66}]}), \
                mock.patch.object(gamebanana, 'download', side_effect=fake_dl):
            st, resp = self.call('POST', '/api/coop/sync/apply', {
                'manifest': manifest, 'approved': True, 'download_approved': True,
                'room_id': 'dl-1', 'room_name': 'DL Room',
            })
            self.assertEqual(st, 200)
            self.assertIn('job', resp)
            jid = resp['job']
            deadline = time.time() + 10
            job_state = None
            while time.time() < deadline:
                _, job_state = self.call('GET', f'/api/jobs?id={jid}')
                if job_state['state'] != 'running':
                    break
                time.sleep(0.05)
            self.assertEqual(job_state['state'], 'done', job_state)
            self.assertTrue(job_state['result']['ok'])
            self.assertTrue(job_state['result']['switched'])
            self.assertEqual(self.state(), (['NetMod', 'B', 'A'], {'A', 'B'}))


if __name__ == '__main__':
    unittest.main()
