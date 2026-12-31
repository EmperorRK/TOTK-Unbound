"""The longer pouches' save layout (runtime/pouch_schema.c) against a player's RomFS.

usage: pouch_schema_check.py <clang> <romfs> [<romfs> ...]     (Python 3.14, or one with compression.zstd)

Grows GameData/GameDataList of each RomFS and compares the whole decoded list with the original one: only what stands
under Pouch.Weapon, Pouch.Bow and Pouch.Shield .Content and the save's sizes may differ. The columns are found here by
walking those tables, not from the list in pouch_schema.c, so a forgotten column shows. Reads the RomFS only.
"""
import ctypes
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from house_schema_check import ROOT, Romfs, byml, swapped   # noqa: E402

PLACES = 100
POUCHES = {0x11fbdcca: 20, 0x6270aaa3: 14, 0x0e96c599: 20}
VALID = {0xd7a3f6ba: (8, 80), 0xc61785c2: (5, 86), 0x05271e7d: (4, 80)}   # open places at first, and those added
VALUE = {'IntArray': 4, 'EnumArray': 4, 'String64Array': 64}
size_of = lambda kind, n: (n + 31) // 32 * 4 if kind == 'BoolArray' else n * VALUE[kind]


def expected(raw):
    doc = byml(raw)
    entries = {row['Hash']: (kind, row) for kind, rows in doc['Data'].items() for row in rows}
    sizes, columns = doc['MetaData']['SaveDataSize'], 0

    def grow(h, places):
        nonlocal columns
        kind, row = entries[h]
        if kind == 'Struct':
            for member in row['DefaultValue']:
                grow(member['Value'], places)
            return
        old = row['Size'] if kind == 'EnumArray' else len(row['DefaultValue'])
        assert old == 2 * places, (kind, hex(h), old)
        if kind == 'EnumArray':
            row['Size'] = 2 * PLACES
        else:
            assert len(set(row['DefaultValue'])) == 1
            row['DefaultValue'] = row['DefaultValue'][:1] * (2 * PLACES)
        extra = size_of(kind, 2 * PLACES) - size_of(kind, old)
        sizes[row['SaveFileIndex']] += extra
        doc['MetaData']['AllDataSaveSize'] += extra
        columns += 1

    for h, places in POUCHES.items():
        assert entries[h][1]['Size'] == places
        entries[h][1]['Size'] = PLACES
        grow(h, places)
    assert columns == 23, columns
    return doc


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    with tempfile.TemporaryDirectory() as tmp:
        lib = Path(tmp) / ('schema.dll' if sys.platform == 'win32' else 'schema.so')
        subprocess.run([sys.argv[1], '-O1', '-Wall', '-Wextra', '-Werror', '-shared', '-o', str(lib)] +
                       [str(ROOT / 'runtime' / f) for f in ('pouch_schema.c', 'house_schema.c', 'list_grow.c')], check=True)
        dll = ctypes.CDLL(str(lib))
        for folder in sys.argv[2:]:
            check(dll, folder)
        if sys.platform == 'win32':
            ctypes.windll.kernel32.FreeLibrary(ctypes.c_void_p(dll._handle))


def check(dll, folder):
    def run(name, raw, open_=0):
        out, n, why = ctypes.c_void_p(), ctypes.c_size_t(), ctypes.c_char_p()
        ok = getattr(dll, name)(raw, ctypes.c_size_t(len(raw)), *([open_] if 'pouch' in name else []), ctypes.byref(out), ctypes.byref(n), ctypes.byref(why))
        return (ctypes.string_at(out, n.value) if ok else None), why.value.decode()

    with Romfs(folder) as rom:
        path, = rom.find('GameData/GameDataList.', '.byml.zs')
        raw = rom.read(path)
    want = expected(raw)
    got, why = run('pouch_schema_expand', raw)
    assert got, why
    assert byml(got) == want, 'the list differs elsewhere'
    other, why = run('pouch_schema_expand', swapped(raw))
    assert other and byml(other) == want, why
    opened, why = run('pouch_schema_expand', raw, 1)
    assert opened, why
    more = expected(raw)
    for row in more['Data']['IntArray']:
        if row['Hash'] in VALID:
            first, extra = VALID[row['Hash']]
            assert row['DefaultValue'] == [first, first]
            row['DefaultValue'] = [first + extra, first]
    assert byml(opened) == more, 'open places'
    again, why = run('pouch_schema_expand', got)
    assert not again and 'length' in why, why
    # with the larger Dream Home, in either order
    home, why = run('house_schema_expand', raw)
    assert home, why
    a, why = run('pouch_schema_expand', home)
    assert a, why
    b, why = run('house_schema_expand', got)
    assert b and byml(a) == byml(b), why
    for cut in range(0, len(raw), len(raw) // 40):
        run('pouch_schema_expand', raw[:cut])   # must return, whatever it says
    print(f'{path}: 23 columns grown to {PLACES} places, nothing else changed')


if __name__ == '__main__':
    main()
