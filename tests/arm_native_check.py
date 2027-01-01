"""Lifted instructions against the processor itself, on an Arm Mac (tests/arm_native_check.c).

Usage: arm_native_check.py [--cc CLANG] [--encodings N] [--cases K] [--seed S] [--parts P]

tests/diff/simd.py asks Unicorn, which calculates in software. This one runs the instruction word. Words of every kind that
recomp/lifter.py takes, FP, SIMD, crypto, CRC, integer, atomic, loads and stores, run from random registers under random
FPCR modes; registers, flags and memory have to be the same. Two builds: every result exact, and as the game is built
(RT_FPNATIVE). Needs numpy, and no game files. Branches, system instructions and words with X18, X30 or SP are left out.
"""
import sys
import tempfile
from pathlib import Path

import numpy as np

from c_programs import ROOT, arguments, build_and_run, for_arm

sys.path[:0] = [str(ROOT / 'recomp'), str(ROOT / 'tools'), str(ROOT / 'tests' / 'diff')]
from arm64 import Unsupported  # noqa: E402
from lifter import lift  # noqa: E402
import values  # noqa: E402

PC = 0x7210000000
SIGNATURE = 0xFFE0FC00   # everything but Rd, Rn and Rm
RET = 0xD65F03C0


def is_memory(w):
    return w & 0x0A000000 == 0x08000000


def left_out(w):
    """Literals, addresses, prefetches and system instructions; what the manual leaves open: a base that is also loaded, a
    pair into one register, a status register that is also an operand; and words without a meaning that the lifter takes for
    their neighbours: LDNP of signed words, and CAS with a register in the unused field."""
    d, n, a, m = w & 31, w >> 5 & 31, w >> 10 & 31, w >> 16 & 31
    if w & 0x3B000000 == 0x18000000 or w & 0x1C000000 == 0x14000000 or w & 0x1F000000 == 0x10000000:
        return True
    if w & 0x3B200C00 == 0x38200800 and n == m:   # the address would be the base twice, outside the test's memory
        return True
    if w & 0xFEC00000 == 0xF8800000 or w & 0xFEC00000 == 0xF8C00000 or w & 0xFFC00000 == 0x68400000:
        return True
    if w & 0xFF200000 == 0xD9200000:   # tags of memory, which a program gets from the system only if it asks
        return True
    if w & 0x3FA00000 == 0x08A00000 and a != 31 or w & 0xBFA00000 == 0x08200000 and a != 31:
        return True
    if not is_memory(w):
        return False
    vector = w >> 26 & 1
    if w & 0x3A000000 == 0x28000000:   # pairs
        return not vector and n in (d, a) or d == a
    if w & 0x3F000000 == 0x08000000:   # exclusive, and compare and swap
        return d == a or m in (d, a, n) or n in (d, a)
    return not vector and n in (d, m)


def body(w):
    """The C for a word that can be compared, or None."""
    if left_out(w):
        return None
    try:
        ins = lift(w, PC)
    except (Unsupported, ValueError):
        return None
    if ins.kind != 'op' or any(t in ins.code for t in ('x[18]', 'x[30]', 'c->sp', 'x[31]', 'rt_')):
        return None
    return ins.code


def words(rng, count):
    """One of each kind that there is among many random words, then others."""
    any_of = rng.integers(0, 1 << 32, 1 << 21, dtype=np.uint64).astype(np.uint32)
    opcode = np.arange(1 << 19, dtype=np.uint32)
    fp = (opcode >> 15) << 28 | (opcode & 0x7FFF) << 10 | rng.integers(0, 1 << 10, 1 << 19, dtype=np.uint32)
    crc = np.array([0x1AC04000 | wide << 31 | kind << 10 for wide in (0, 1) for kind in range(8)], dtype=np.uint32).repeat(8)
    crc |= rng.integers(0, 1 << 10, len(crc), dtype=np.uint32) | rng.integers(0, 18, len(crc), dtype=np.uint32) << 16
    integer = np.concatenate([any_of & 0xF1FFFFFF | 0x0A000000, any_of & 0xF3FFFFFF | 0x10000000])
    groups = [crc, fp | 7 << 25, fp | 6 << 25, integer, any_of & 0xF5FFFFFF | 0x08000000]
    picks = {}
    for group in groups:
        group = group[rng.permutation(len(group))]
        _, first = np.unique(group & np.uint32(SIGNATURE), return_index=True)
        rest = np.ones(len(group), dtype=bool)
        rest[first] = False
        taken, most = 0, count // len(groups)
        for w in np.concatenate([group[np.sort(first)], group[rest]]).tolist():
            if taken >= most:
                break
            if w not in picks and (c := body(w)):
                picks[w] = c
                taken += 1
    return picks


def text(picks):
    """The table of tests as C."""
    out = ['#include "cpu.h"\ntypedef struct { uint32_t word; int memory; LiftedFn lifted; const char *body; } Test;\n']
    for k, c in enumerate(picks.values()):
        out.append(f'static void RT_LIFTED t{k}(CpuB *cb) {{ Cpu *const c = rt_cpu(cb); {c} }}\n')
    out.append('const Test tests[] = {\n')
    for k, (w, c) in enumerate(picks.items()):
        quoted = c.replace('\\', '\\\\').replace('"', '\\"').replace('\n', ' ')
        out.append(f'{{{w:#x}, {int(is_memory(w))}, t{k}, "{quoted}"}},\n')
    out.append(f'}};\nconst unsigned test_count = {len(picks)};\n')
    code = ''.join(f'".long {w:#x}, {RET:#x}\\n"\n' for w in picks)
    out.append('__asm__(".text\\n.p2align 4\\n.globl _instructions\\n_instructions:\\n"\n' + code + ');\n')
    return ''.join(out)


def main():
    parser = arguments(__doc__)
    parser.add_argument('--encodings', type=int, default=20000)
    parser.add_argument('--cases', type=int, default=200, help='per instruction and build')
    parser.add_argument('--seed', type=int, default=1)
    parser.add_argument('--parts', type=int, default=4, help='programs the instructions are divided among')
    a = parser.parse_args()
    if sys.platform != 'darwin' or not for_arm(a.cc):
        print('arm_native_check: needs an Arm Mac')
        return 0
    rng = np.random.default_rng(a.seed)
    picks = list(words(rng, a.encodings).items())
    pool = values.Pool(rng)
    flags = ['-O1', '-mcpu=apple-m1', '-fdenormal-fp-math=dynamic', '-Wno-return-type']
    ways = {'exact': flags, 'native': [*flags, '-DRT_FPNATIVE', '-DNATIVE']}
    failed = 0
    with tempfile.TemporaryDirectory() as folder:
        operands = Path(folder) / 'operands.bin'
        with operands.open('wb') as f:
            np.array([len(pool.v), len(pool.x)], dtype='<u8').tofile(f)
            pool.v.astype('<u8').tofile(f)
            pool.x.astype('<u8').tofile(f)
        for part in range(a.parts):
            share = dict(picks[part::a.parts])
            failed += build_and_run(a.cc, ways, [ROOT / 'tests/arm_native_check.c', ROOT / 'runtime/simd_lib.c', text(share)],
                                    [operands, a.cases, a.seed + part], limit=1200)
    return 1 if failed else 0


if __name__ == '__main__':
    sys.exit(main())
