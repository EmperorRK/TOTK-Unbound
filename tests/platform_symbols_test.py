"""Every function the platform layer's headers (api_*.h) declare is defined for Windows, Linux and macOS.

A function only the Windows side had made the Setup of 1.9.0 stop on every Linux PC: the game is linked on the
player's machine, so nothing before that showed the gap. Reads the sources only; needs no compiler.
"""
import re
import sys
from pathlib import Path

PLATFORM = Path(__file__).resolve().parent.parent / 'runtime' / 'platform'
# a declaration or definition starts its line with the return type (after an attribute); indented lines are calls
FUNCTION = re.compile(r'^(?!static\b|#|/)(?:__attribute__\(\(\w+\)\) )?[A-Za-z_][\w \t*]*?\b(plat_\w+)\((?:[^;{}]|\n)*?\)\s*(;|\{)', re.M)
LABEL = re.compile(r'^\s*(?:"(?=plat_\w+:)|PLAT_ASM_START\(")(plat_\w+)', re.M)   # a function written in assembly


APPLE = re.compile(r'^#ifdef __APPLE__\b.*?^#(?:else|endif)\b', re.M | re.S)   # what only macOS has


def functions(files, end, apple=True):
    text = '\n'.join(re.sub(r'//[^\n]*', '', p.read_text(encoding='utf-8')) for p in files)
    if not apple:
        text = APPLE.sub('', text)
    return {m[1] for m in FUNCTION.finditer(text) if m[2] == end} | (set(LABEL.findall(text)) if end == '{' else set())


# which endings of a file's name each system compiles, and the header with its assembly
SYSTEMS = {'win': (('_win',), ()), 'linux': (('_linux', '_posix'), ('plat_fiber_x86.h',)),
           'darwin': (('_darwin', '_posix'), ('plat_fiber_arm64.h',))}
sources = sorted(PLATFORM.glob('plat_*.c'))
HEADERS = sorted(PLATFORM.glob('api_*.h'))
declared = functions(HEADERS, ';')
common = functions([p for p in sources if not p.stem.endswith(('_win', '_linux', '_posix', '_darwin'))], '{')
if len(declared) < 40:
    sys.exit(f'api_*.h: only {len(declared)} declarations found; the pattern no longer fits the files')
failed = False
for system, (endings, headers) in SYSTEMS.items():
    missing = sorted(functions(HEADERS, ';', system == 'darwin') - common - functions(
        [p for p in sources if p.stem.endswith(endings)] + [PLATFORM / h for h in headers], '{'))
    if missing:
        failed = True
        print(f'{system}: not defined: {", ".join(missing)}')
if failed:
    sys.exit(1)
print(f'{len(declared)} platform functions, all defined for Windows, Linux and macOS')
