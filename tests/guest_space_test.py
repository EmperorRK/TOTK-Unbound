"""macOS: does the guest's whole memory layout (runtime/memory.c mem_init) fit at every start? Without game files.

Usage: guest_space_test.py [--cc CLANG] [--starts N] [--old FOLDER] [LINKER ARGUMENT ...]
Builds a small program twice, as it was before (no segments; --old: with the runtime/ of an older checkout) and as the game is linked
(tools/build_kit.py GUEST_SEGMENTS), starts each N times without a second attempt, and counts. Then something lies in the way: the log
has to name it, and a new start has to help. Further arguments, such as -lvulkan, go to the linker of both.
"""
import argparse
import collections
import os
import subprocess
import sys
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import platform_layer

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / 'tools'))
import build_kit  # noqa: E402

LAYOUT = '#pragma once\n#define MOD_MAIN_BASE 0x7000000000ull\n'
LAST_START = {'TOTK_REEXEC': '20'}      # memory.c start_again: no further attempt


def main():
    if not platform_layer.MAC:
        print('only for macOS')
        return 0
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument('--cc', default=os.environ.get('CC', 'clang'))
    ap.add_argument('--starts', type=int, default=50)
    ap.add_argument('--old', type=Path)
    a, more = ap.parse_known_args()
    parent = Path(tempfile.gettempdir()) / 'totk-tests'
    parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent) as folder, ThreadPoolExecutor(4) as pool:
        work = Path(folder)
        (work / 'layout.h').write_text(LAYOUT)
        flags = platform_layer.flags(work)

        def cc(source, name, *options, runtime=ROOT / 'runtime'):
            out = work / name
            subprocess.run([a.cc, '-w', *options, '-I', str(runtime), *flags, '-c', str(source), '-o', str(out)], check=True)
            return str(out)

        def link(name, *words):
            exe = work / name
            subprocess.run([a.cc, *words, '-o', str(exe), *platform_layer.LIBS, *more], check=True)
            return exe

        def start(exe, **settings):
            env = {k: v for k, v in os.environ.items() if not k.startswith('TOTK_')} | settings
            r = subprocess.run([str(exe)], capture_output=True, text=True, timeout=60, env=env)
            return r.returncode, r.stdout + r.stderr

        rest = [pool.submit(cc, s, f'{Path(s).stem}.o') for s in (*platform_layer.sources(), work / 'stub.c',
                *(ROOT / 'runtime' / f for f in ('mem_map.c', 'mem_pages.c', 'mem_kernel.c')), ROOT / 'tests/guest_space_test.c')]
        fixture = (ROOT / 'tests/memory_check.c').read_text('utf-8').replace('static int verbose;', 'static int verbose = 1;')
        (work / 'fixture.c').write_text(fixture, 'utf-8')
        rest.append(pool.submit(cc, work / 'fixture.c', 'fixture.o', '-Dmain=page_model_main'))
        old = pool.submit(cc, (a.old or ROOT / 'runtime') / 'memory.c', 'old.o', runtime=a.old or ROOT / 'runtime')
        new = pool.submit(cc, ROOT / 'runtime/memory.c', 'new.o', '-DRT_GUEST_SEGMENTS')
        unclaim = work / 'unclaim.c'        # an older memory.c has none
        unclaim.write_text('int mem_unclaim(unsigned long long a, unsigned long long n) { return 1; }\n' if a.old else '')
        none = cc(unclaim, 'unclaim.o')
        rest = [o.result() for o in rest]
        before, after = link('before', *rest, old.result(), none), link('after', *rest, new.result(), *build_kit.GUEST_SEGMENTS)

        got = {}
        for exe in (before, after):
            ends = collections.Counter(pool.map(lambda _: start(exe, **LAST_START), range(a.starts)))
            got[exe] = sum(n for (code, _), n in ends.items() if not code)
            print(f'{exe.name}: {got[exe]} of {a.starts} starts got the whole layout')
            for (_, text), n in ends.most_common(3):
                print(f'  {n} x {text.strip()}')
        wrong = [] if got[after] == a.starts else ['not every start got the whole layout']
        code, text = start(after, HOLD='always', **LAST_START)
        print('held:', text.strip())
        if not code or 'the alias region, 0x' not in text or 'is malloc (tag 3)' not in text:
            wrong.append('the log does not name who holds the alias region')
        code, text = start(after, HOLD='once')
        print('held once:', text.strip())
        if code or 'started again 1 times' not in text:
            wrong.append('a new start does not help')
        print(*(wrong or ['passed']), sep='\n')
        return int(bool(wrong))


if __name__ == '__main__':
    sys.exit(main())
