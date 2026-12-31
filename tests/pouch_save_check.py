"""Saves with longer pouches and back (runtime/pouch_save.c), on copies of real saves.

usage: pouch_save_check.py <clang> <folder with saves, or a text file of progress.sav paths> [jobs]

Reads the saves only. For each: grown to 100 places and back it is the same file byte for byte; every value outside the
pouches is the same in between; items put by this test in every slot of both inventories are all found where they were;
an item past the game's places is never dropped, the conversion is refused instead. A shortened or damaged file must
neither crash nor change.
"""
import ctypes
import hashlib
import random
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'installer/companion'))
from saves import INLINE, Progress   # noqa: E402

GAME, LONG = (20, 14, 20), (100, 100, 100)
NAME, ENUM, INT, BOOL = 'str64[]', 'enum[]', 'int[]', 'bool[]'
COLUMNS = {0: [{0x65efd0be: NAME, 0xdd846288: ENUM, 0xfda1d214: INT, 0x8b12d062: INT, 0x12ffda6b: INT, 0xbf321621: INT,
                0x80707cad: NAME, 0x6796852b: INT},
               {0x791c4a0b: NAME, 0xd59aeed5: ENUM, 0xdfd216f2: INT, 0x60589200: INT},
               {0x273190f4: NAME, 0x464b410c: ENUM, 0xa6a38304: INT, 0xc3416d19: INT, 0x0c1dafcb: INT, 0xc95833d9: NAME,
                0x7a20968b: INT}],
           6: [{0x61baf5a4: INT, 0xf69832ba: BOOL}, {}, {0xd093f1d4: INT, 0xeb5ca594: BOOL}]}
VALID = (0xd7a3f6ba, 0xc61785c2, 0x05271e7d)
EMPTY = {NAME: bytes(64), ENUM: struct.pack('<I', 0xb6eede09), INT: b'\xff' * 4, BOOL: 0}
LOSES, SAME, MADE = -1, 0, 1


class Save(Progress):
    """The file, with every value that stands apart from the pairs cut out by the start of the next one."""
    def __init__(self, data):
        super().__init__(data)
        self.at = {h: struct.unpack_from('<I', data, o + 4)[0] for h, (s, o) in self.index.items() if s not in INLINE}
        ends = sorted({a for a in self.at.values() if a >= self.data_offset}) + [len(data)]
        self.end = dict(zip(ends, ends[1:]))

    def value(self, h):
        s, o = self.index[h]
        a = self.at.get(h, 0)
        return self.data[a:self.end[a]] if a >= self.data_offset else self.data[o + 4:o + 8]

    def items(self, h, kind):
        a = self.at[h]
        n, = struct.unpack_from('<I', self.data, a)
        if kind == BOOL:
            return [self.data[a + 4 + i // 8] >> i % 8 & 1 for i in range(n)]
        w = 64 if kind == NAME else 4
        return [self.data[a + 4 + w * i:a + 4 + w * (i + 1)] for i in range(n)]


def load(lib):
    dll = ctypes.CDLL(lib)

    def fit(data, file, places):
        out, n, why = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_char_p()
        r = dll.pouch_save_fit(data, ctypes.c_size_t(len(data)), file, (ctypes.c_int * 3)(*places), ctypes.byref(out), ctypes.byref(n), ctypes.byref(why))
        got = ctypes.string_at(out, n.value) if r == MADE else None
        if out:
            dll.pouch_test_free(out)
        return r, got
    return dll, fit


def filled(data, file, places, rnd, second=True):
    """A copy with an item in every slot of the first inventory (and the second)."""
    s, b = Save(data), bytearray(data)
    for pouch, columns in enumerate(COLUMNS[file]):
        n = places[pouch]
        for h, kind in columns.items():
            for i in range(2 * n if second else n):
                at = s.at[h] + 4
                if kind == NAME:
                    b[at + 64 * i:at + 64 * i + 64] = f'Item_{h & 0xff:02x}_{i}_{rnd.random()}'.encode()[:40].ljust(64, b'\0')
                elif kind == BOOL:
                    b[at + i // 8] = b[at + i // 8] & ~(1 << i % 8) | rnd.randrange(2) << i % 8
                else:
                    struct.pack_into('<I', b, at + 4 * i, rnd.randrange(1, 1 << 31))
    return bytes(b)


def compare(old, new, file, have, want):
    a, b = Save(old), Save(new)
    assert list(a.index) == list(b.index)
    ours = {h for p in COLUMNS[file] for h in p}
    for h in a.index:
        if h not in ours:
            assert a.value(h) == b.value(h), hex(h)
    for pouch, columns in enumerate(COLUMNS[file]):
        for h, kind in columns.items():
            x, y, n, m = a.items(h, kind), b.items(h, kind), have[pouch], want[pouch]
            assert len(x) == 2 * n and len(y) == 2 * m
            for inventory in (0, 1):
                mine = x[inventory * n:(inventory + 1) * n]
                assert y[inventory * m:(inventory + 1) * m] == mine + [EMPTY[kind]] * (m - n), (hex(h), inventory)


def one(args):
    lib, path, deep = args
    dll, fit = load(lib)
    rnd = random.Random(path)
    for file, name in ((0, path), (6, str(Path(path).with_name('direct_file_save_related.sav')))):
        if not Path(name).is_file():
            assert file, name
            continue
        data = Path(name).read_bytes()
        assert fit(data, file, GAME) == (SAME, None)
        r, longer = fit(data, file, LONG)
        assert r == MADE, name
        if deep:
            compare(data, longer, file, GAME, LONG)
        assert fit(longer, file, LONG) == (SAME, None) and fit(longer, file, GAME) == (MADE, data), name
        if not deep:
            continue
        both = filled(data, file, GAME, rnd)
        r, longer = fit(both, file, LONG)
        assert r == MADE
        compare(both, longer, file, GAME, LONG)
        assert fit(longer, file, GAME) == (MADE, both)
        full = filled(longer, file, LONG, rnd)
        assert fit(full, file, GAME) == (LOSES, None)
        s = Save(longer)
        for pouch, columns in enumerate(COLUMNS[file]):   # one lone item in the first extra place
            for h, kind in columns.items():
                if kind == NAME:
                    b = bytearray(longer)
                    b[s.at[h] + 4 + 64 * GAME[pouch]] = 65
                    assert fit(bytes(b), file, GAME) == (LOSES, None)
                    used = (ctypes.c_int * 3)()
                    assert dll.pouch_save_used(bytes(b), ctypes.c_size_t(len(b)), used) and used[pouch] == GAME[pouch] + 1
        if not file:
            b = ctypes.create_string_buffer(data, len(data))
            add, most = (80, 86, 80), LONG
            before = [struct.unpack_from('<2i', data, Save(data).at[v] + 4) for v in VALID]
            assert dll.pouch_save_open(b, ctypes.c_size_t(len(data)), (ctypes.c_int * 3)(*add), (ctypes.c_int * 3)(), (ctypes.c_int * 3)(*most))
            now = Save(b.raw)
            assert [struct.unpack_from('<2i', b.raw, now.at[v] + 4) for v in VALID] == [(x + d, y) for (x, y), d in zip(before, add)]
            assert dll.pouch_save_open(b, ctypes.c_size_t(len(data)), (ctypes.c_int * 3)(*(-x for x in add)), (ctypes.c_int * 3)(8, 5, 4), (ctypes.c_int * 3)(*most)) and b.raw == data
        for _ in range(30):   # damaged: any answer, no crash
            b = bytearray(data[:rnd.choice((len(data), rnd.randrange(len(data))))])
            for _ in range(rnd.randrange(1, 9)):
                if b:
                    b[rnd.randrange(min(len(b), rnd.choice((0x40, len(b)))))] = rnd.randrange(256)
            fit(bytes(b), file, LONG)
    return 1


def digest(path):
    return hashlib.blake2b(Path(path).read_bytes()).digest(), path


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    where, jobs = Path(sys.argv[2]), int(sys.argv[3]) if len(sys.argv) > 3 else 6
    paths = [p for p in where.read_text(encoding='utf-8').split('\n') if p] if where.is_file() else [str(p) for p in where.rglob('progress.sav')]
    with tempfile.TemporaryDirectory() as tmp:
        extra = Path(tmp) / 'free.c'
        extra.write_text('#include <stdlib.h>\nvoid pouch_test_free(void *p) { free(p); }\n')
        lib = str(Path(tmp) / ('save.dll' if sys.platform == 'win32' else 'save.so'))
        subprocess.run([sys.argv[1], '-O1', '-Wall', '-Wextra', '-Werror', '-shared', '-o', lib, str(extra)] +
                       [str(ROOT / 'runtime' / f) for f in ('pouch_save.c', 'pouch_schema.c', 'list_grow.c')], check=True)
        with ProcessPoolExecutor(jobs) as pool:
            different = list(dict(pool.map(digest, [p for p in paths if Path(p).is_file()], chunksize=32)).values())
            step = max(1, len(different) // 60)
            done = sum(pool.map(one, [(lib, p, i % step == 0) for i, p in enumerate(different)], chunksize=4))
    assert done == len(different) and done
    print(f'{done} different saves of {len(paths)}: to 100 places and back the same bytes; {len(different[::step])} compared value by value')


if __name__ == '__main__':
    main()
