"""Checks for tools/zgw_face.py MCPK single-frame decoding and FMSH split-geometry handling."""
import struct
import sys
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))

import zgw_face  # noqa: E402


def make_bfres(split: bool = False, extra: bytes = b"") -> bytes:
    buf = bytearray(0x120)
    buf[0:4] = b"FRES"
    if split:
        buf[0xEE] = 8
    return bytes(buf) + extra


def make_mcpk_with_fmsh(body: bytes, fmsh_magic: bytes = b"FMSH", bad_pad: bool = False) -> bytes:
    base = zgw_face.mc_compress(body)
    pad_len = (-len(base)) % 4
    pad = (b"\x01" * pad_len) if (bad_pad and pad_len) else (b"\x00" * pad_len)
    if bad_pad and not pad_len:
        pad = b"\x01\x00\x00\x00"
    return base + pad + fmsh_magic + b"\x00" * 0x24


class ZgwFaceScannerTest(unittest.TestCase):
    def test_standalone_roundtrip(self):
        raw = make_bfres(split=False)
        packed = zgw_face.mc_compress(raw)
        self.assertEqual(zgw_face.mc_decompress(packed), raw)

    def test_standalone_rejects_trailing_garbage(self):
        raw = make_bfres(split=False)
        packed = zgw_face.mc_compress(raw) + b"\x00\x00\x00\x00JUNK"
        with self.assertRaisesRegex(ValueError, "unexpected bytes"):
            zgw_face.mc_decompress(packed)

    def test_split_fmsh_detected_and_rejected_for_direct_decompress(self):
        raw = make_bfres(split=True)
        packed = make_mcpk_with_fmsh(raw)
        body, tail = zgw_face._decode_model_frame(packed)
        self.assertEqual(body, raw)
        self.assertTrue(tail)
        self.assertTrue(zgw_face._has_split_geometry(packed, body, tail))
        with self.assertRaisesRegex(ValueError, "MeshCodec"):
            zgw_face.mc_decompress(packed)

    def test_split_fmsh_non_face_skipped_in_write_faces(self):
        raw = make_bfres(split=True)
        packed = make_mcpk_with_fmsh(raw)
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "src"
            out = Path(td) / "out"
            src.mkdir()
            (src / "Armor_Split_NonFace.bfres.mc").write_bytes(packed)
            count = zgw_face.write_faces(src, out, zgw_face.SHARE, log=lambda *_: None)
            self.assertEqual(count, 0)
            self.assertFalse(out.exists())

    def test_split_bad_fmsh_rejected_with_filename(self):
        raw = make_bfres(split=True, extra=b"ZGW_Face")
        packed = make_mcpk_with_fmsh(raw, fmsh_magic=b"NOPE")
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "src"
            out = Path(td) / "out"
            src.mkdir()
            (src / "BadFace.bfres.mc").write_bytes(packed)
            with self.assertRaisesRegex(ValueError, "BadFace.bfres.mc"):
                zgw_face.write_faces(src, out, zgw_face.SHARE, log=lambda *_: None)

    def test_split_face_is_never_rewritten(self):
        raw = bytearray(make_bfres(split=True))
        raw[0x20:0x24] = b"FSHP"
        struct.pack_into("<QQ", raw, 0x28, 0x100, 0x48)
        raw[0x48:0x4C] = b"FVTX"
        raw[0x100:0x10A] = b"\x08\x00ZGW_Face"
        with tempfile.TemporaryDirectory() as td:
            src, out = Path(td), Path(td) / "out"
            (src / "Split.bfres.mc").write_bytes(make_mcpk_with_fmsh(bytes(raw)))
            with self.assertRaisesRegex(ValueError, "Split.bfres.mc.*refusing"):
                zgw_face.write_faces(src, out, zgw_face.SHARE)
            self.assertFalse(out.exists())

    def test_nonzero_alignment_padding_rejected(self):
        packed = make_mcpk_with_fmsh(make_bfres(split=True), bad_pad=True)
        with self.assertRaisesRegex(ValueError, "missing or invalid"):
            zgw_face.mc_decompress(packed)

    def test_truncated_mcpk_rejected(self):
        raw = make_bfres(split=False)
        packed = zgw_face.mc_compress(raw)[:-4]
        with self.assertRaises(ValueError):
            zgw_face._decode_model_frame(packed)


if __name__ == "__main__":
    unittest.main()
