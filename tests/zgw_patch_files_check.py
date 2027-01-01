"""The files in tools/zgw/patch are the ones the ZGW converter for Windows asks for: it refuses a copy with another hash.

They belong to old releases and never change, not even in a comment. No game files and no Windows.

    python tests/zgw_patch_files_check.py
"""
import hashlib
from pathlib import Path
import re
import sys

ZGW = Path(__file__).resolve().parents[1] / 'tools/zgw'


def main():
    core = (ZGW / 'ZGW-Core.ps1').read_text(encoding='utf-8')
    spec = core[core.index('$script:ZgwPatchFiles = @('):]
    want = {rel.replace('\\', '/'): new for rel, new in re.findall(r"Rel\s*=\s*'([^']+)'.*?New\s*=\s*'([0-9a-f]{64})'", spec, re.S)}
    have = {p.relative_to(ZGW / 'patch').as_posix(): hashlib.sha256(p.read_bytes()).hexdigest() for p in (ZGW / 'patch').rglob('*') if p.is_file()}
    wrong = [f'tools/zgw/patch/{rel}: {"missing" if rel not in have else "changed"}' for rel, new in want.items() if have.get(rel) != new]
    if len(want) != 4:
        wrong.append(f'ZGW-Core.ps1 names {len(want)} files with a hash, not 4')
    print('\n'.join(wrong) or f'{len(want)} files as the converter wants them')
    sys.exit(bool(wrong))


if __name__ == '__main__':
    main()
