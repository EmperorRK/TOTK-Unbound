"""Tests for installer/core/archive.py and installer/core/verify.py."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from installer.core import archive, verify  # noqa: E402


class ArchiveAndVerifyTests(unittest.TestCase):
    def _make_tree(self, root: Path) -> dict[str, bytes]:
        files = {
            'Actor/Link.pack.zs': b'ZSTD-FAKE-LINK-DATA' * 32,
            'Actor/Zelda.pack.zs': b'ZSTD-FAKE-ZELDA-DATA' * 17,
            'Shader/Main.sharcfb': bytes(range(256)) * 4,
            'System/Version.txt': b'1.2.1\n',
        }
        for rel, data in files.items():
            p = root / Path(*rel.split('/'))
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_bytes(data)
        return files

    def test_pack_verify_corrupt_and_unpack_roundtrip(self):
        with tempfile.TemporaryDirectory() as tmp:
            tmp_path = Path(tmp)
            src = tmp_path / 'extracted'
            expected_files = self._make_tree(src)
            img = tmp_path / 'romfs' / 'romfs.bin'

            packed = archive.pack_directory(src, img, write_index=True, write_manifest=True)
            self.assertEqual(packed['file_count'], len(expected_files))
            self.assertTrue(img.is_file())
            self.assertTrue((img.parent / 'index.json').is_file())
            self.assertTrue((img.parent / 'romfs-manifest.json').is_file())

            info = archive.archive_info(img)
            self.assertEqual(info['file_count'], len(expected_files))

            # Clean verification against manifest passes
            res = verify.verify_manifest(img, img.parent / 'romfs-manifest.json')
            self.assertTrue(res['ok'], res)
            self.assertEqual(res['checked'], len(expected_files))

            # Unpack back to disk and compare every byte
            unpacked_dir = tmp_path / 'unpacked'
            unpacked = archive.unpack_archive(img, unpacked_dir)
            self.assertEqual(unpacked['file_count'], len(expected_files))
            for rel, data in expected_files.items():
                self.assertEqual((unpacked_dir / Path(*rel.split('/'))).read_bytes(), data)

            # Verify extracted directory against the same manifest
            dir_res = verify.verify_manifest(unpacked_dir, img.parent / 'romfs-manifest.json')
            self.assertTrue(dir_res['ok'], dir_res)

            # Flip a byte inside romfs.bin data region and confirm CRC-32 mismatch is caught
            raw = bytearray(img.read_bytes())
            raw[0x200] ^= 0xFF
            img.write_bytes(raw)
            bad = verify.verify_manifest(img, img.parent / 'romfs-manifest.json')
            self.assertFalse(bad['ok'])
            self.assertEqual(len(bad['crc_mismatch']), 1)

    def test_resolve_external_romfs_path_from_ini(self):
        with tempfile.TemporaryDirectory() as tmp:
            install = Path(tmp) / 'game'
            ext = Path(tmp) / 'external_drive' / 'totk_romfs'
            install.mkdir()
            ext.mkdir(parents=True)
            (install / 'totk.ini').write_text(f'[paths]\nromfs = {ext}\n', encoding='utf-8')
            self.assertEqual(verify.resolve_romfs_dir(install), ext.resolve())


if __name__ == '__main__':
    unittest.main()
