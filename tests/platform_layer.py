"""The platform layer (runtime/platform) as other tests need it: its sources of this system, and a build of a C test with
them."""
import os
from pathlib import Path
import platform
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
LAYER = ROOT / 'runtime/platform'
WIN, MAC = os.name == 'nt', sys.platform == 'darwin'
ARM = platform.machine().lower() in ('arm64', 'aarch64')
LIBS = (['-lbcrypt', '-lpsapi', '-luser32', '-lwinmm', '-lole32', '-lshell32', '-luuid', '-ladvapi32'] if WIN
        else ['-framework', 'ApplicationServices', '-framework', 'IOKit'] if MAC else ['-lpthread', '-ldl', '-lm'])
# What the files for Linux and macOS call outside the layer: SDL's clipboard and the settings.
STUB = "int SDL_SetClipboardText(const char *t) { return t != 0; }\n__attribute__((weak)) int cfg_bool(const char *n) { return n != 0; }\n"   # weak: a test may have its own
STUB_H = 'int SDL_SetClipboardText(const char *text);\n'


def sources(folder=LAYER, without=()):
    """The layer's sources of this system in folder; without: subjects that a test includes itself ('file': plat_file_win.c)."""
    ours = ('_win',) if WIN else ('_posix', '_darwin' if MAC else '_linux')
    other = tuple({'_win', '_posix', '_linux', '_darwin'} - {*ours})
    left_out = {f'plat_{subject}{system}' for subject in without for system in ours}
    return sorted(p for p in folder.glob('*.c') if not p.stem.endswith(other) and p.stem not in left_out)


def flags(folder, layer=LAYER):
    """Compiler arguments; folder is a private one that gets the stand-ins for what lies outside the layer."""
    (folder / 'SDL3').mkdir(parents=True, exist_ok=True)
    (folder / 'SDL3/SDL_clipboard.h').write_text(STUB_H, encoding='utf-8')
    (folder / 'stub.c').write_text('' if WIN else STUB, encoding='utf-8')
    return ['-O2', '-march=armv8.4-a' if ARM else '-march=x86-64-v3', '-I', str(layer.parent), '-I', str(layer), '-I', str(ROOT / 'runtime'), '-I', str(folder),
            *(['-D_WIN32_WINNT=0x0A00'] if WIN else []), *(['-fms-volatile'] if MAC else [])]   # as tools/build_kit.py


# For a test that includes a part of the runtime whose other parts are missing: what nothing calls is dropped, and with it
# what it would need.
PARTIAL = ['-Wl,-dead_strip'] if MAC else ['-flto', '-ffunction-sections', '-fdata-sections', '-Wl,--gc-sections', *(['-Wl,--exclude-all-symbols'] if WIN else [])]


def build(cc, test, folder, extra=(), without=()):
    """Builds the C file test with the layer into folder and returns the program."""
    exe = folder / ('check.exe' if WIN else 'check')
    subprocess.run([cc, *flags(folder), *PARTIAL, *map(str, extra), str(test), *map(str, sources(without=without)),
                    str(folder / 'stub.c'), '-o', str(exe), *LIBS], check=True)
    return exe
