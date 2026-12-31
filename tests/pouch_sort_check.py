"""Sorting more than 32 weapons, bows and shields: the game's own sorts with the patch set pouch_slots.

usage: pouch_sort_check.py <clang> <main> [<main> ...]     (needs unicorn; main of 1.2.1 or 1.4.3, read only)

Runs each sort in Unicorn with the sites of recomp/patches-v*.txt; a site's host call runs runtime/pouch_slots.c. Reading
the save is modelled, and in place of the write-back stands a look at the order it gets, since the game blanks every place
that is not in it. Without the set the sort must lose items past 32 (or the set is not needed), with it none, and up to 32
items the order must be the same either way.
"""
import ctypes
import random
import re
import struct
import subprocess
import sys
import tempfile
from concurrent.futures import ProcessPoolExecutor
from pathlib import Path

from unicorn import UC_ARCH_ARM64, UC_HOOK_CODE, UC_MODE_ARM, Uc, UcError
from unicorn.arm64_const import (UC_ARM64_REG_CPACR_EL1, UC_ARM64_REG_PC, UC_ARM64_REG_SP, UC_ARM64_REG_X0,
                                 UC_ARM64_REG_X29, UC_ARM64_REG_X30)

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'recomp'))
from nso import Nso   # noqa: E402

BUILDS = {'9b4e43650501a4d4': 121, '277178b7dba1b6d4': 143}
PAGES = {121: 0x472b000, 143: 0x3adf000}
BASE, STACK, HEAP, STOP = 0x10000000, 0x40000000, 0x50000000, 0x60000000
X = [UC_ARM64_REG_X0 + i for i in range(29)] + [UC_ARM64_REG_X29, UC_ARM64_REG_X30]
M64 = (1 << 64) - 1
# The functions that read the save (count .. it), copy (cpy) and write back (wb), those that run for real, and the sorts
VER = {
    121: dict(count=0xd44a08, struct=0x942fe8, name=0xd44600, int=0x882864, enum=0xbad788, sub=0x80e6c4, it=0xea42ec,
              cpy=0x2b17290, wb=0x1a7450c, sorts=(0x1a71920, 0x1a72078, 0x1a72688),
              real=(0x1a74180, 0x1a7584c, 0x1a75e60, 0x1a74404, 0x1a74468, 0x1a759b4, 0x1a75fc8, 0x1a742f4, 0x1a75a38,
                    0x1a7604c, 0x1a75710, 0x1a744cc, 0x114f210, 0x114f2f4, 0xcf0ce8, 0x1a48704, 0xb51c14, 0x1a7a484)),
    143: dict(count=0xd61d6c, struct=0x282ed8, name=0x6e8e88, int=0x19f9d4, enum=0x735698, sub=0x16fac0, it=0x885504,
              cpy=0x2bb7bd0, wb=0x20bc308, sorts=(0x20b7ba0, 0x20b8878, 0x20b93c4),
              real=(0x20bd8ec, 0x1bb84c0, 0x1bb8458, 0x20c1504, 0x18be028, 0x20c1788))}
STUBS = '''
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#define RT_PATCH_PAGE 0x700472b000ull
#include "layout.h"
#include "pouch_slots.c"
const int rt_game_version = GAME_VERSION;
void rt_log(const char *f, ...) { (void)f; }
void rt_fatal(const char *f, ...) { va_list v; va_start(v, f); vfprintf(stderr, f, v); abort(); }
static GuestFn hosts[0x1000];
void rt_register_host(uint64_t a, GuestFn fn) { hosts[a & 0xfff] = fn; }
int cfg_bool(const char *n) { (void)n; return 0; }
int rt_patch_set(const char *n) { (void)n; return -1; }
int rt_patch_enabled(int s) { return s; }
void rt_patch_switch(int s, int on) { (void)s, (void)on; }
const RtConfig *rt_config(void) { return NULL; }
int zs_rewrite(const char *w, const void *i, size_t n, const void *z, size_t zn, void **o, size_t *on, int (*p)(uint8_t **, size_t *, void *), void *c)
{ (void)w, (void)i, (void)n, (void)z, (void)zn, (void)o, (void)on, (void)p, (void)c; return 0; }
int tree_list(const char *f, TreeList *o) { (void)f, (void)o; return 1; }
void tree_list_free(TreeList *l) { (void)l; }
char *tree_join(const char *f, const char *n) { (void)f, (void)n; return NULL; }
int plat_fs_kind(const char *p) { (void)p; return -1; }
PlatFile *plat_fs_open(const char *p, int w, int *e) { (void)p, (void)w, (void)e; return NULL; }
int plat_file_id(PlatFile *f, PlatFileId *o) { (void)f, (void)o; return 0; }
int64_t plat_file_pread(PlatFile *f, void *b, uint32_t n, uint64_t o) { (void)f, (void)b, (void)n, (void)o; return -1; }
void plat_file_close(PlatFile *f) { (void)f; }
// The site's function on a copy of the stack; *mem gets where its memory is
__declspec(dllexport) int host_run(uint32_t at, uint64_t sp, uint64_t *mem) {
    static Cpu c;
    if (!hosts[at]) return -1;
    c.sp = sp;
    hosts[at](&c);
    *mem = (uint64_t)(uintptr_t)sorting;
    return sorting ? (int)sizeof *sorting : 0;
}
'''


def value(slot, key):
    return random.Random(slot * 1000003 + key).randrange(1, 60)


def sites(version, image):
    out = {}
    for line in (ROOT / f'recomp/patches-v{version}.txt').read_text(encoding='utf-8').splitlines():
        w = line.split('#')[0].split()
        if w[:3] == ['site', 'pouch_slots', 'main']:
            at, first = int(w[3], 16), int(w[4], 16)
            assert struct.unpack_from('<I', image, at)[0] == first, f'{version}: main+{at:#x} is not {first:08x}'
            if w[5].startswith('@call:main+'):
                assert int(w[6], 16) == first
                out[at] = int(w[5].split('+')[1], 16) - PAGES[version]
            else:
                out[at] = struct.pack('<I', int(w[5], 16))
    return out


def run(dll, v, image, fn, n, patches):
    u = Uc(UC_ARCH_ARM64, UC_MODE_ARM)
    u.mem_map(0, 0x100000)
    u.mem_map(BASE, 0x6000000)
    u.mem_write(BASE, image)
    if v is VER[143]:
        u.mem_write(BASE + 0x395dff0, bytes(8))   # the game data's manager: what is read through it is modelled
    for at, size in ((STACK, 0x200000), (HEAP, 0x200000), (STOP, 0x1000)):
        u.mem_map(at, size)
    u.reg_write(UC_ARM64_REG_CPACR_EL1, 3 << 20)
    w64 = lambda a, x: u.mem_write(a, struct.pack('<Q', x & M64))
    r64 = lambda a: struct.unpack('<Q', u.mem_read(a, 8))[0]
    names, got, mapped = HEAP + 0x100000, [], []
    w64(HEAP + 0x1fc18, HEAP + 0x40000)
    u.mem_write(HEAP + 0x1fc18 + 0x120, struct.pack('<i', -1))
    for i in range(n):
        u.mem_write(names + 64 * i, b'Item_%03d\0' % value(i, 7))

    def model(t, x):
        if t == v['count']:
            return n
        if t == v['struct']:
            w64(x[1], (x[4] & 0xffffffff) + 1)
        elif t == v['sub']:
            w64(x[1], r64(x[2]))
        elif t == v['name']:
            w64(x[1], names + 64 * (r64(x[2]) - 1))
        elif t in (v['int'], v['enum']):
            u.mem_write(x[1], struct.pack('<I', value(r64(x[2]) - 1, x[3] & 0xffffffff)))
        elif t == v['it'] and v is VER[121]:
            u.mem_write(x[8], bytes(0x18))
            return 0
        elif t == v['cpy']:
            if x[2]:
                u.mem_write(x[0], bytes(u.mem_read(x[1], x[2])))
            return x[0]
        elif t == v['wb']:
            p = r64(x[3] + 8)
            while p != x[3] and len(got) < 2000:
                got.append(struct.unpack('<i', u.mem_read(p - 8, 4))[0])
                p = r64(p + 8)
            return 0
        else:
            return 0
        return 1

    def host(at):
        sp = u.reg_read(UC_ARM64_REG_SP)
        frame = ctypes.create_string_buffer(bytes(u.mem_read(sp, 0x7000)), 0x7000)
        mem = ctypes.c_uint64()
        size = dll.host_run(at, ctypes.c_uint64(ctypes.addressof(frame)), ctypes.byref(mem))
        assert size > 0, f'no host function at +{at:#x}'
        if not mapped:
            first, end = mem.value & ~0xfff, mem.value + size + 0xfff & ~0xfff
            u.mem_map(first, end - first)
            mapped.append(1)
        if at in (0x670, 0x690):   # the items' list; the order's comes later and must leave the items alone
            u.mem_write(mem.value, ctypes.string_at(mem.value, size))
        else:
            nodes = 128 * 0x178
            u.mem_write(mem.value + nodes, ctypes.string_at(mem.value + nodes, 128 * 0x18))
        u.mem_write(sp, frame.raw)

    def call(uc, pc, _size, _user):
        word = struct.unpack('<I', uc.mem_read(pc, 4))[0]
        if word >> 26 == 0x25:
            d = word & 0x3ffffff
            t = pc - BASE + 4 * (d - (1 << 26) if d >> 25 else d)
            if t not in v['real']:
                uc.reg_write(X[0], model(t, [uc.reg_read(r) for r in X[:9]]) & M64)
                uc.reg_write(UC_ARM64_REG_PC, pc + 4)
        else:
            uc.reg_write(X[0], 0)
            uc.reg_write(UC_ARM64_REG_PC, pc + 4)

    # Only the calls are looked at: a hook on every instruction is a hundred times slower
    calls = set()
    for a in (fn, *v['real']):
        for p in range(a, a + (0x1000 if a == fn else 0x800), 4):
            word = struct.unpack_from('<I', image, p)[0]
            if word >> 26 == 0x25 or word & 0xfffffc1f == 0xd63f0000:
                calls.add(p)
    for p in calls:
        u.hook_add(UC_HOOK_CODE, call, begin=BASE + p, end=BASE + p)
    for at, what in patches.items():
        if isinstance(what, bytes):
            u.mem_write(BASE + at, what)
        else:
            u.hook_add(UC_HOOK_CODE, lambda uc, pc, size, where: host(where), what, begin=BASE + at, end=BASE + at)
    sp = STACK + 0x180000
    for r, x in ((UC_ARM64_REG_SP, sp), (X[0], HEAP), (X[1], 0), (X[30], STOP)):
        u.reg_write(r, x)
    for i in range(19, 30):
        u.reg_write(X[i], 0x1111 * i)
    try:
        u.emu_start(BASE + fn, STOP, timeout=8_000_000)
    except UcError as e:
        raise AssertionError(f'{e} at main+{u.reg_read(UC_ARM64_REG_PC) - BASE:#x}') from None
    assert u.reg_read(UC_ARM64_REG_PC) == STOP and u.reg_read(UC_ARM64_REG_SP) == sp, 'the sort did not return'
    assert all(u.reg_read(X[i]) == 0x1111 * i for i in range(19, 30)), 'a saved register changed'
    return got


def job(args):
    lib, main, which = args
    image = Nso(main)
    version = BUILDS[image.build_id[:16]]
    v, raw = VER[version], bytes(image.image)
    dll, patches, fn = ctypes.CDLL(lib[version]), sites(version, raw), v['sorts'][which]
    everything = lambda n: list(range(n))
    for n in (0, 1, 20, 32):
        a, b = (run(dll, v, raw, fn, n, p) for p in ({}, patches))
        assert a == b and sorted(b) == everything(n), f'{version} {which}: {n} items'
    assert len(run(dll, v, raw, fn, 100, {})) == 32
    for n in (33, 64, 65, 100, 128):
        assert sorted(run(dll, v, raw, fn, n, patches)) == everything(n), f'{version} {which}: {n} items'
    return f"{version} {('weapons', 'bows', 'shields')[which]}: the game keeps 32 of 100, with pouch_slots all of 33, 64, 65, 100 and 128"


def main():
    if len(sys.argv) < 3:
        raise SystemExit(__doc__)
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as tmp:
        (Path(tmp) / 'layout.h').write_text('#define MOD_MAIN_BASE 0x7000000000ull\n')   # a lift writes the real one
        (Path(tmp) / 'sort.c').write_text(STUBS)
        lib = {}
        for version in PAGES:
            lib[version] = str(Path(tmp) / f'sort{version}.dll')
            subprocess.run([sys.argv[1], '-O1', '-Wall', '-Wextra', '-shared', f'-DGAME_VERSION={version}', '-I', tmp, '-I', str(ROOT / 'runtime'),
                            '-I', str(ROOT / 'runtime/platform'), str(Path(tmp) / 'sort.c'), '-o', lib[version]] +
                           [str(ROOT / 'runtime' / f) for f in ('pouch_save.c', 'pouch_schema.c', 'list_grow.c')], check=True)
        with ProcessPoolExecutor(6) as pool:
            for line in pool.map(job, [(lib, m, which) for m in sys.argv[2:] for which in range(3)]):
                print(line)


if __name__ == '__main__':
    main()
