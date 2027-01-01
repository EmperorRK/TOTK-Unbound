"""The achievements (runtime/achievements*.c): the list itself, what unlocks and what does not, the file and the chime; and
the lines for RecompLauncher (runtime/launcher_report.c) over a real pipe or socket. No game data.

python tests/achievements_check.py [--cc <clang>]
"""
import sys
import subprocess
import tempfile
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path

import platform_layer
from c_programs import ROOT, arguments

RUNTIME = ROOT / 'runtime'
TESTS = {
    'achievements_check.c': ['achievements.c', 'achievements_defs.c', 'achievements_rewards.c', 'achievements_sound.c', 'game_flags.c'],
    'launcher_report_check.c': ['launcher_report.c', 'achievements_defs.c'],
}


def main():
    args = arguments(__doc__).parse_args()
    parent = Path(tempfile.gettempdir()) / 'totk-tests'   # as in c_programs.py
    parent.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(dir=parent, ignore_cleanup_errors=True) as folder, ThreadPoolExecutor(6) as pool:
        folder = Path(folder)
        flags = [*platform_layer.flags(folder), '-DACH_TEST', '-Wall', '-Wextra', '-Wno-unused-parameter',
                 '-Wno-missing-field-initializers', '-Wno-sign-compare', '-fno-strict-aliasing']

        def compiled(source):
            made = folder / f'{source.stem}.o'
            subprocess.run([args.cc, *flags, '-c', str(source), '-o', str(made)], check=True)
            return str(made)

        layer = [*platform_layer.sources(), folder / 'stub.c']
        ours = {test: [ROOT / 'tests' / test, *(RUNTIME / s for s in sources)] for test, sources in TESTS.items()}
        files = dict.fromkeys([*layer, *(s for sources in ours.values() for s in sources)])
        objects = dict(zip(files, pool.map(compiled, files)))

        def one(test):
            exe = folder / f'{Path(test).stem}.exe'
            subprocess.run([args.cc, *(objects[s] for s in (*ours[test], *layer)), '-o', str(exe), *platform_layer.LIBS], check=True)
            return subprocess.run([str(exe), str(folder / 'achievements.txt')], timeout=60).returncode

        return int(any(list(pool.map(one, TESTS))))


if __name__ == '__main__':
    sys.exit(main())
