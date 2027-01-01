"""Turns a finished build folder into "TOTK Unbound.app" on macOS.

    python tools/make_app_macos.py --build build/v121 --deps FOLDER --out build/release [--sign IDENTITY]

deps: the folder with lib/ that build_game.py was given. From there come the libraries the game is linked with, the two Vulkan
drivers (KosmicKrisp and MoltenVK) and all that these need in turn.

    Contents/MacOS/totk                     the game
    Contents/Frameworks/*.dylib             found by @rpath, which leads here and nowhere else
    Contents/Resources/vulkan/icd.d/*.json  where the Vulkan loader looks for an application's own drivers
    Contents/Resources/totk.icns            the pictures of runtime/totk.ico

Nothing else of the build folder goes in, and no game files, settings or saves: a signed application must not change, and may lie
where the player cannot write. The program itself is made from the player's own game, so an application is for that player alone.

Standard library only; otool, install_name_tool and codesign from Apple's command line tools.
"""
from __future__ import annotations

import argparse
import json
import plistlib
import re
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
NAME, PROGRAM = 'TOTK Unbound', 'totk'          # a colon is no character for a file name there
TITLE = 'TOTK: Unbound'
IDENTIFIER = 'totk-recomp.unbound'
DRIVERS = {'kosmickrisp': 'libvulkan_kosmickrisp.dylib', 'moltenvk': 'libMoltenVK.dylib'}
OLDEST = (14, 4)                                # os_sync_wait_on_address, runtime/platform/plat_sync_darwin.c
RPATH = '@executable_path/../Frameworks'
# The pictures of an .icns by their side in pixels; PNG files as they are. The same picture serves two uses: 32 pixels are
# also 16 points on a Retina display.
ICON_TYPES = {32: ('ic11',), 64: ('ic12',), 128: ('ic07',), 256: ('ic08', 'ic13')}


def tool(*command):
    done = subprocess.run([str(c) for c in command], capture_output=True, text=True)
    if done.returncode:
        sys.exit(f'{" ".join(map(str, command))} failed:\n{done.stderr.strip()}')
    return done.stdout


# ---- what a program or library says of itself
def needs(file):
    """The names of the libraries it is linked with, without its own."""
    own = tool('otool', '-D', file).splitlines()[1:]
    return [n for n in (line.split(' (')[0].strip() for line in tool('otool', '-L', file).splitlines()[1:]) if n not in own]


def rpaths(file):
    return re.findall(r'cmd LC_RPATH\n.*\n\s+path (.*) \(offset', tool('otool', '-l', file))


def minimum(file):
    found = re.search(r'minos (\d+)\.(\d+)', tool('otool', '-l', file))
    return (int(found[1]), int(found[2])) if found else (0, 0)


def is_system(name):
    return name.startswith(('/usr/lib/', '/System/'))


def libraries(program, lib):
    """{name in Frameworks: file} for the program, both drivers, and what any of them needs."""
    wanted, got = [(program.name, n) for n in needs(program)], {}
    for driver in DRIVERS.values():
        if not (lib / driver).is_file():
            sys.exit(f'{lib / driver} is missing')
        wanted.append(('the Vulkan loader', f'@rpath/{driver}'))
    while wanted:
        by, name = wanted.pop()
        short = Path(name).name
        if is_system(name) or short in got:
            continue
        file = lib / short
        if not file.is_file():
            sys.exit(f'{by} needs {name}, which is neither part of macOS nor in {lib}')
        got[short] = file.resolve()
        wanted += [(short, n) for n in needs(file)]
    return got


# ---- the parts
def icns(ico):
    """The bytes of an .icns with the PNG pictures of an .ico."""
    data, parts = ico.read_bytes(), b''
    for i in range(struct.unpack_from('<H', data, 4)[0]):
        side, _, _, _, _, _, size, at = struct.unpack_from('<BBBBHHII', data, 6 + 16 * i)
        picture = data[at:at + size]
        if picture.startswith(b'\x89PNG'):
            for kind in ICON_TYPES.get(side or 256, ()):
                parts += kind.encode() + struct.pack('>I', size + 8) + picture
    if not parts:
        sys.exit(f'{ico} has no picture for an application')
    return b'icns' + struct.pack('>I', len(parts) + 8) + parts


def version_of(build):
    """The bare number, as players see it."""
    header = build / 'totk_version.h'
    found = re.search(r'TOTK_VERSION_TEXT "(\d+(?:\.\d+)*)', header.read_text(encoding='utf-8')) if header.is_file() else None
    return found[1] if found else sys.exit(f'{header} names no version: is {build} a build folder?')


def info(version, oldest):
    return {
        'CFBundleInfoDictionaryVersion': '6.0', 'CFBundlePackageType': 'APPL', 'CFBundleDevelopmentRegion': 'en',
        'CFBundleName': TITLE, 'CFBundleDisplayName': TITLE, 'CFBundleIdentifier': IDENTIFIER, 'CFBundleExecutable': PROGRAM,
        'CFBundleShortVersionString': version, 'CFBundleVersion': version, 'CFBundleIconFile': 'totk',
        'LSMinimumSystemVersion': '.'.join(map(str, oldest)), 'LSArchitecturePriority': ['arm64'], 'LSRequiresNativeExecution': True,
        'LSApplicationCategoryType': 'public.app-category.adventure-games', 'LSSupportsGameMode': True, 'GCSupportsGameMode': True,
        'NSHighResolutionCapable': True, 'NSPrincipalClass': 'NSApplication', 'NSSupportsAutomaticGraphicsSwitching': False,
        'LSAppNapIsDisabled': True,
        # Without its sentence macOS ends a program that opens the microphone, or refuses the local network
        'NSMicrophoneUsageDescription': 'Voice chat with the other players in online co-op.',
        'NSLocalNetworkUsageDescription': 'Online co-op with players on your own network.',
    }


def write_drivers(folder):
    folder.mkdir(parents=True)
    for name, library in DRIVERS.items():
        about = {'library_path': f'../../../Frameworks/{library}', 'api_version': '1.4.0'}
        if name == 'moltenvk':
            about['is_portability_driver'] = True
        (folder / f'{name}.json').write_text(json.dumps({'file_format_version': '1.0.1', 'ICD': about}, indent=4) + '\n', encoding='utf-8')


def relink(file, program):
    """Names every library by @rpath, and leaves one rpath: none of the machine that built it."""
    change = []
    for name in needs(file):
        if not is_system(name) and name != f'@rpath/{Path(name).name}':
            change += ['-change', name, f'@rpath/{Path(name).name}']
    for path in rpaths(file):
        change += ['-delete_rpath', path]
    if program:
        change += ['-add_rpath', RPATH]
    else:
        change += ['-id', f'@rpath/{file.name}']
    tool('install_name_tool', *change, file)


def sign(app, identity):
    """From the inside out: the signature of the application covers those of its libraries. The program is signed with it."""
    for library in sorted((app / 'Contents/Frameworks').iterdir()):
        tool('codesign', '--force', '--sign', identity, library)
    tool('codesign', '--force', '--sign', identity, app)
    tool('codesign', '--verify', '--deep', '--strict', app)


def make(build, deps, out, identity='-'):
    program, lib = build / PROGRAM, deps / 'lib'
    if not program.is_file():
        sys.exit(f'{program} is missing: build the game first (tools/build_game.py)')
    version, files = version_of(build), libraries(program, lib)
    out.mkdir(parents=True, exist_ok=True)
    target = out / f'{NAME}.app'
    with tempfile.TemporaryDirectory(dir=out, prefix='.app-') as unfinished:      # the old one stays until the new one is whole
        app = Path(unfinished) / target.name
        contents = app / 'Contents'
        for folder in ('MacOS', 'Frameworks', 'Resources'):
            (contents / folder).mkdir(parents=True)
        shutil.copyfile(program, contents / 'MacOS' / PROGRAM)
        (contents / 'MacOS' / PROGRAM).chmod(0o755)
        relink(contents / 'MacOS' / PROGRAM, program=True)
        for name, file in files.items():
            shutil.copyfile(file, contents / 'Frameworks' / name)
            (contents / 'Frameworks' / name).chmod(0o755)
            relink(contents / 'Frameworks' / name, program=False)
        machine_code = [contents / 'MacOS' / PROGRAM, *(contents / 'Frameworks').iterdir()]
        oldest = max(OLDEST, *(minimum(f) for f in machine_code))
        write_drivers(contents / 'Resources/vulkan/icd.d')
        (contents / 'Resources/totk.icns').write_bytes(icns(ROOT / 'runtime/totk.ico'))
        for text in ('LICENSE', 'THIRD_PARTY_NOTICES.md'):
            shutil.copyfile(ROOT / text, contents / 'Resources' / text)
        (contents / 'Info.plist').write_bytes(plistlib.dumps(info(version, oldest)))
        sign(app, identity)
        if target.exists():
            if not (target / 'Contents/MacOS' / PROGRAM).is_file():
                sys.exit(f'{target} is there and not ours')
            shutil.rmtree(target)
        app.rename(target)
    return target


def main():
    p = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    p.add_argument('--build', type=Path, required=True)
    p.add_argument('--deps', type=Path, required=True)
    p.add_argument('--out', type=Path, default=ROOT / 'build/release')
    p.add_argument('--sign', default='-', metavar='IDENTITY', help='of a certificate in the keychain; without one, signed for no one (ad hoc)')
    a = p.parse_args()
    if sys.platform != 'darwin':
        sys.exit('an application for macOS is made on macOS')
    app = make(a.build.resolve(), a.deps.resolve(), a.out.resolve(), a.sign)
    size = sum(f.stat().st_size for f in app.rglob('*') if f.is_file())
    print(f'{app}: {size / 2 ** 20:.0f} MiB, {len(list((app / "Contents/Frameworks").iterdir()))} libraries')


if __name__ == '__main__':
    main()
