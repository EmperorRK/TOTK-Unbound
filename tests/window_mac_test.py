"""The window's hand-over on macOS (runtime/gfx_window_sdl.c gfx_window_sdl_main) with the real SDL, AppKit and every Vulkan
driver that VK_DRIVER_FILES lists. Opens small silent windows for some 20 seconds per driver, so nothing runs it by itself.

    python tests/window_mac_test.py --deps FOLDER [way ...]       deps: with include/ and lib/, as for build_game.py
"""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parent))
import platform_layer  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
# The way, the exit code, and what its output must have
WAYS = {'run': (0, 'uncovered'), 'quit': (0, 'closed on the second'), 'early': (0, 'exiting'), 'fail': (3, ''), 'return': (5, 'open')}


def build(deps, folder):
    exe = folder / 'window'
    sources = [ROOT / 'tests/window_mac_test.c', ROOT / 'runtime/window_ask.c', *platform_layer.sources()]
    subprocess.run([os.environ.get('CC', 'clang'), '-g', '-O1', '-w', '-I', ROOT / 'runtime', '-I', deps / 'include', '-I', deps / 'include/vma', *sources,
                    '-o', exe, '-L', deps / 'lib', f'-Wl,-rpath,{deps / "lib"}', '-lSDL3', '-lvulkan', '-lobjc', *platform_layer.LIBS], check=True)
    return exe


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--deps', type=Path, required=True)
    p.add_argument('ways', nargs='*', help=' '.join(WAYS))
    a = p.parse_args()
    if sys.platform != 'darwin':
        sys.exit('macOS only')
    bad = 0
    with tempfile.TemporaryDirectory() as t:
        exe = build(a.deps.resolve(), Path(t))
        for driver in os.environ.get('VK_DRIVER_FILES', '').split(':'):
            env = dict(os.environ, **({'VK_DRIVER_FILES': driver} if driver else {}), SDL_MAC_BACKGROUND_APP='1')     # without the focus
            for way in a.ways or WAYS:
                code, text = WAYS[way]
                done = subprocess.run([exe, way], capture_output=True, text=True, env=env)
                ok = done.returncode == code and text in done.stdout
                bad += not ok
                print(f'== {Path(driver).stem or "driver"} {way}: {"ok" if ok else "FAILED"}, exit code {done.returncode}\n{done.stdout}{done.stderr}', flush=True)
    return bad


if __name__ == '__main__':
    sys.exit(main())
