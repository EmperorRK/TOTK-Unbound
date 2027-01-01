"""runtime/deflate_fixed.c against Python's zlib: what it packs has to unpack to the same bytes within the promised size,
and its checksums have to be zlib's.

    python tests/deflate_test.py [--cc clang]

No game files, no build of the game.
"""
import argparse
import ctypes
import os
import random
import subprocess
import sys
import tempfile
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
HEAD_BYTES = 4 << 15   # DEFLATE_FIXED_HEAD_BYTES


# What these may take at most: a repeat that is missed or written the long way shows here
MOST = {bytes(70000): 460, b'0123456789' * 5000: 400, b'abcdefgh' * 3: 20}


def inputs(rng):
    yield from (b'', b'a', b'ab', b'abc', b'aaaa', bytes(range(256)) * 3)
    for length in range(3, 262):           # every length of a repeat, and the end right behind it
        once = rng.randbytes(length)
        yield once + b'-' + once
    for bits in range(16):                 # both ends of every doubling of the distance, and one too far
        for distance in {1 << bits, (1 << bits) + 1, (2 << bits) - 1, 2 << bits}:
            yield b'needle' + rng.randbytes(max(0, distance - 6)) + b'needle'
    yield b'needle' + bytes(40000) + b'needle'
    yield bytes(70000)
    yield bytes([200]) * 1000              # bytes with a code of 9 bits
    yield rng.randbytes(300000)            # nothing to gain: the promised size has to hold
    yield bytes(rng.randrange(144, 256) for _ in range(50000))
    for _ in range(300):
        letters = rng.randbytes(rng.choice((1, 2, 4, 20)))
        yield bytes(rng.choices(letters, k=rng.randrange(3000)))
    for name in ('README.md', 'runtime/vk_texture.c'):
        yield (ROOT / name).read_bytes()
    yield from MOST


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--cc', default=os.environ.get('CC', 'clang'))
    args = ap.parse_args()
    rng, failures, count = random.Random(1951), 0, 0
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        lib = Path(tmp) / ('deflate.dll' if os.name == 'nt' else 'deflate.so')
        exports = ['-Wl,--export-all-symbols'] if os.name == 'nt' else ['-fPIC']
        subprocess.run([args.cc, '-O2', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-shared', *exports,
                        str(ROOT / 'runtime/deflate_fixed.c'), '-o', str(lib)], check=True)
        c = ctypes.CDLL(str(lib))
        for f in (c.deflate_fixed, c.zlib_fixed):
            f.restype, f.argtypes = ctypes.c_size_t, (ctypes.c_char_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_void_p)
        c.crc32_update.restype = ctypes.c_uint32
        c.crc32_update.argtypes = ctypes.c_uint32, ctypes.c_char_p, ctypes.c_size_t
        head = ctypes.create_string_buffer(b'\xaa' * HEAD_BYTES, HEAD_BYTES)   # the caller's memory is not cleared
        for data in inputs(rng):
            bound = len(data) * 9 // 8 + 64
            for pack, window in ((c.deflate_fixed, -15), (c.zlib_fixed, 15)):   # the second with zlib's own Adler-32 check
                out = ctypes.create_string_buffer(b'\x55' * (bound + 16), bound + 16)
                size = pack(data, len(data), out, head)
                why = ''
                try:
                    back = zlib.decompressobj(window)
                    if back.decompress(out.raw[:size]) != data or not back.eof or back.unused_data:
                        why = 'other bytes'
                except zlib.error as e:
                    why = str(e)
                if size > bound or out.raw[size:] != b'\x55' * (bound + 16 - size):
                    why = f'{size} bytes, {bound} promised, or more written than said'
                if size > MOST.get(data, size):
                    why = f'packed to {size} bytes only'
                count += 1
                if why:
                    failures += 1
                    print(f'FAIL {len(data)} bytes {data[:12]!r}: {why}')
            cut = rng.randrange(len(data) + 1)
            if c.crc32_update(c.crc32_update(0, data[:cut], cut), data[cut:], len(data) - cut) != zlib.crc32(data):
                failures += 1
                print(f'FAIL crc of {len(data)} bytes, cut at {cut}')
        if os.name == 'nt':
            ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(c._handle))
    print(f'deflate_test.py: {count} streams, ' + (f'{failures} failures' if failures else 'ok'))
    return 1 if failures else 0


if __name__ == '__main__':
    sys.exit(main())
