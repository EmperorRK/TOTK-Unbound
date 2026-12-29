"""Scriptable headless CLI for TOTK: Unbound with machine-readable --json output.

    python -m installer.cli [--json] [--dir INSTALL] <command> [options]

Commands:
    setup               Run headless setup (--dest / --to, --game-files-dir, --base, --update, --keys, ...)
    run                 Launch the game (--profile, --safe, --no-launch-flags, --dev, --wait)
    status              Show installation, profile, shader cache, and channel status
    verify              Verify ExeFS SHA-256 and RomFS files (size + CRC-32 manifest)
    settings            Get, set, unset, or list totk.ini settings
    saves               List saves/profiles or create a save backup
    shaders             Inspect shader cache, clear it, or export known-pipelines.tsv
    precompile-shaders  Run ahead-of-time shader & known-pipelines precompilation
    archive             Convert between extracted RomFS directories and single-file romfs.bin
    update              Check/prepare/apply updates or get/set update channel (stable|nightly)
    log                 Show recent totk.log lines (or run --faults with fault_detector)
    add-to-steam        Add or update a non-Steam shortcut in Steam's shortcuts.vdf
    completions         Print shell completion script (bash, zsh, fish, powershell)
"""
from __future__ import annotations

import argparse
import json
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from . import ini, selfupdate, steam, updatecheck
from .companion import launch_opts, paths, play, profiles, report, saves
from .core import archive, command as setup_command, verify as romfs_verify
from .core.engine import read_json

SUBCOMMANDS = (
    'setup', 'run', 'status', 'verify', 'settings', 'saves', 'shaders',
    'precompile-shaders', 'archive', 'update', 'log', 'add-to-steam', 'completions',
)


def _emit(as_json: bool, payload: dict, human: str | None = None) -> None:
    if as_json:
        print(json.dumps(payload, ensure_ascii=True), flush=True)
    elif human is not None:
        print(human, flush=True)


def _resolve_install(args) -> Path:
    explicit = getattr(args, 'dir', None)
    if explicit:
        return Path(explicit).resolve()
    env_dir = os.environ.get('TOTK_INSTALL_DIR')
    if env_dir:
        return Path(env_dir).resolve()
    return Path.cwd().resolve()


# ---- subcommand handlers

def cmd_setup(args) -> int:
    dest = (args.dest or args.to or Path.cwd()).resolve()
    ns = argparse.Namespace(
        dest=dest,
        to=None,
        launcher_prepare=False,
        game_files_dir=args.game_files_dir,
        base=args.base,
        update=args.update,
        keys=args.keys,
        firmware=args.firmware,
        lang=args.lang,
        dlss=args.dlss,
        fsr=args.fsr,
        jobs=args.jobs,
        skip_shaders=args.skip_shaders,
        json=args.json,
    )
    return setup_command.run(ns, dest, lambda line: print(line, flush=True))


def cmd_run(args) -> int:
    install = _resolve_install(args)
    if args.profile:
        entries = play.load(install)
        match = next((e for e in entries if e['id'] == args.profile), None) \
            or next((e for e in entries if e['name'].casefold() == args.profile.casefold()), None)
        if not match:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': f'Profile not found: {args.profile}'},
                  f'error: profile not found: {args.profile}')
            return 1
        if match is not play.current(install, entries):
            play.select(install, match['id'])

    extra = list(args.extra or [])
    if args.dev and '-dev' not in extra:
        extra.append('-dev')
    if args.no_launch_flags and '--no-launch-flags' not in extra:
        extra.append('--no-launch-flags')

    try:
        proc = play.safe_start(install) if args.safe else play.start(
            install, no_launch_flags=args.no_launch_flags, extra_args=extra or None)
    except Exception as e:
        _emit(args.json, {'event': 'error', 'ok': False, 'error': str(e)}, f'error: {e}')
        return 1

    _emit(args.json, {'event': 'status', 'ok': True, 'pid': proc.pid, 'install': str(install),
                      'safe': bool(args.safe), 'no_launch_flags': bool(args.no_launch_flags)},
          f'Started game (pid {proc.pid}) in {install}')
    if args.wait:
        rc = proc.wait()
        _emit(args.json, {'event': 'result', 'ok': rc == 0, 'exit_code': rc}, f'Game exited with code {rc}')
        return rc
    return 0


def cmd_status(args) -> int:
    install = _resolve_install(args)
    exe = play.exe_of(install)
    state = read_json(install / 'totk-install.json') or {}
    romfs_dir = romfs_verify.resolve_romfs_dir(install)
    romfs_bin = romfs_dir / 'romfs.bin'
    lo = launch_opts.load(install)
    shader_cache = install / 'shader-cache'
    cache_files = sum(1 for p in shader_cache.rglob('*') if p.is_file()) if shader_cache.is_dir() else 0
    stamp_path = install / 'build-cache' / 'shader-precompile.stamp'
    ver = ''
    for vp in (install / 'VERSION', install / 'build-kit' / 'VERSION'):
        if vp.is_file():
            ver = vp.read_text(encoding='utf-8').strip()
            break
    try:
        entries = play.load(install)
        cur = play.current(install, entries)
        profile_name = cur['name'] if cur else None
    except Exception:
        entries, profile_name = [], None

    payload = {
        'event': 'result',
        'ok': True,
        'install': str(install),
        'ready': exe.is_file(),
        'exe': str(exe),
        'version': ver,
        'game_version': state.get('version') or '',
        'romfs_dir': str(romfs_dir),
        'romfs_present': romfs_bin.is_file(),
        'romfs_size': romfs_bin.stat().st_size if romfs_bin.is_file() else 0,
        'active_profile': profile_name,
        'profile_count': len(entries),
        'running': play.running(install),
        'building': play.building(install),
        'update_channel': lo['update_channel'],
        'discord_app_id': lo['discord_app_id'] or launch_opts.DEFAULT_DISCORD_APP_ID,
        'wrapper': lo['wrapper'],
        'launch_env_count': sum(1 for e in lo['env'] if e['enabled']),
        'shader_cache_files': cache_files,
        'shaders_precompiled': stamp_path.is_file(),
    }
    human = '\n'.join([
        f'Install: {install} ({"ready" if payload["ready"] else "not built"})',
        f'Version: {ver or "unknown"} | Game: {payload["game_version"] or "unknown"} | Channel: {lo["update_channel"]}',
        f'RomFS: {romfs_dir} ({"present" if payload["romfs_present"] else "missing"})',
        f'Profile: {profile_name or "custom"} ({len(entries)} total) | Running: {payload["running"]}',
        f'Shaders: {cache_files} cache file(s), precompiled={payload["shaders_precompiled"]}',
    ])
    _emit(args.json, payload, human)
    return 0


def cmd_verify(args) -> int:
    install = _resolve_install(args)
    romfs_dir = romfs_verify.resolve_romfs_dir(install)

    def _progress(done, total, unit):
        if args.json:
            pct = round(done / total, 3) if total else 1.0
            print(json.dumps({'event': 'progress', 'part': 'verify', 'progress': pct, 'done': done, 'total': total}),
                  flush=True)

    if args.build_manifest:
        target = Path(args.target).resolve() if args.target else (romfs_dir / 'romfs.bin')
        out = Path(args.manifest).resolve() if args.manifest else (romfs_dir / romfs_verify.MANIFEST_NAME)
        manifest = romfs_verify.build_manifest(target, out_path=out, progress=_progress if args.json else None)
        _emit(args.json, {'event': 'result', 'ok': True, 'manifest': str(out), 'file_count': manifest['file_count'],
                          'romfs_size': manifest['romfs_size'], 'romfs_sha256': manifest['romfs_sha256']},
              f'Wrote manifest {out} ({manifest["file_count"]} files)')
        return 0

    if args.target and args.manifest:
        res = romfs_verify.verify_manifest(Path(args.target), Path(args.manifest), progress=_progress if args.json else None)
        _emit(args.json, {'event': 'result', **res},
              f'Verify {"OK" if res["ok"] else "FAILED"}: {res["checked"]}/{res["total"]} files matched')
        return 0 if res['ok'] else 1

    res = romfs_verify.verify_install(install, manifest=Path(args.manifest) if args.manifest else None,
                                      progress=_progress if args.json else None)
    _emit(args.json, {'event': 'result', **res},
          f'Verify {"OK" if res["ok"] else "FAILED"}: ExeFS ok={res["exefs"]["ok"]}, '
          f'RomFS {res["romfs"]["checked"]}/{res["romfs"]["total"]} files ok={res["romfs"]["ok"]}')
    return 0 if res['ok'] else 1


def _read_all_ini(ini_path: Path) -> dict[str, str]:
    out: dict[str, str] = {}
    if not ini_path.is_file():
        return out
    for line in ini_path.read_text(encoding='utf-8-sig', errors='replace').splitlines():
        m = re.match(r'^\s*(?:totk_)?([A-Za-z][A-Za-z0-9_]*)\s*=\s*(.*?)\s*$', line)
        if m:
            out[m.group(1).lower()] = m.group(2).strip().strip('"')
    return out


def cmd_settings(args) -> int:
    install = _resolve_install(args)
    ini_path = install / 'totk.ini'
    action = args.action
    if action == 'list':
        vals = _read_all_ini(ini_path)
        _emit(args.json, {'event': 'result', 'ok': True, 'settings': vals},
              '\n'.join(f'{k} = {v}' for k, v in sorted(vals.items())) or '(no settings)')
        return 0
    if action == 'get':
        if not args.key:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': 'key required'}, 'error: key required')
            return 2
        vals = _read_all_ini(ini_path)
        key = args.key.lower().removeprefix('totk_')
        val = vals.get(key)
        _emit(args.json, {'event': 'result', 'ok': val is not None, 'key': key, 'value': val},
              '' if val is None else val)
        return 0 if val is not None else 1
    if action == 'set':
        if not args.key or args.value is None:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': 'key and value required'},
                  'error: key and value required')
            return 2
        key = args.key.lower().removeprefix('totk_')
        old = ini_path.read_text(encoding='utf-8-sig') if ini_path.is_file() else ''
        new_text = ini.set_key(old, key, args.value)
        ini_path.parent.mkdir(parents=True, exist_ok=True)
        ini_path.write_text(new_text, encoding='utf-8')
        _emit(args.json, {'event': 'result', 'ok': True, 'key': key, 'value': args.value}, f'{key} = {args.value}')
        return 0
    if action == 'unset':
        if not args.key:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': 'key required'}, 'error: key required')
            return 2
        key = args.key.lower().removeprefix('totk_')
        if ini_path.is_file():
            pat = re.compile(rf'^\s*(?:totk_)?{re.escape(key)}\s*=', re.I)
            lines = [ln for ln in ini_path.read_text(encoding='utf-8-sig').splitlines() if not pat.match(ln)]
            ini_path.write_text('\n'.join(lines) + ('\n' if lines else ''), encoding='utf-8')
        _emit(args.json, {'event': 'result', 'ok': True, 'key': key, 'unset': True}, f'Unset {key}')
        return 0
    return 2


def cmd_saves(args) -> int:
    install = _resolve_install(args)
    action = args.action
    if action == 'list':
        view = play.view(install)
        _emit(args.json, {'event': 'result', 'ok': True, 'profiles': view['profiles']},
              '\n'.join(f'{"*" if p["current"] else " "} {p["id"]}  {p["name"]}  ({p["path"]})'
                        for p in view['profiles']))
        return 0
    if action == 'backup':
        prof = profiles.profile_of(install)
        users = profiles.users_in(prof)
        if not users:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': 'No save found to back up'},
                  'error: no save found to back up')
            return 1
        user = profiles.active_user(prof)
        name = play.manager.snapshot(prof, user if user in users else users[0])
        _emit(args.json, {'event': 'result', 'ok': True, 'backup': name}, f'Created backup: {name}')
        return 0
    if action == 'select':
        if not args.name:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': 'profile name or id required'},
                  'error: profile name or id required')
            return 2
        entries = play.load(install)
        match = next((e for e in entries if e['id'] == args.name), None) \
            or next((e for e in entries if e['name'].casefold() == args.name.casefold()), None)
        if not match:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': f'Profile not found: {args.name}'},
                  f'error: profile not found: {args.name}')
            return 1
        play.select(install, match['id'])
        _emit(args.json, {'event': 'result', 'ok': True, 'selected': match['id'], 'name': match['name']},
              f'Selected profile {match["name"]} ({match["id"]})')
        return 0
    return 2


def cmd_shaders(args) -> int:
    install = _resolve_install(args)
    cache = install / 'shader-cache'
    stamp = install / 'build-cache' / 'shader-precompile.stamp'
    if args.action == 'status':
        files = [p for p in cache.rglob('*') if p.is_file()] if cache.is_dir() else []
        total_bytes = sum(p.stat().st_size for p in files)
        kp = report.collect_known_pipelines(install)
        kp_count = len(kp.splitlines()) if kp else 0
        payload = {
            'event': 'result',
            'ok': True,
            'cache_dir': str(cache),
            'files': len(files),
            'bytes': total_bytes,
            'precompiled': stamp.is_file(),
            'known_pipeline_rows': kp_count,
        }
        _emit(args.json, payload,
              f'Shader cache: {len(files)} file(s), {total_bytes / (1 << 20):.1f} MiB, '
              f'precompiled={stamp.is_file()}, known-pipelines={kp_count} row(s)')
        return 0
    if args.action == 'clear':
        if cache.is_dir():
            shutil.rmtree(cache)
        stamp.unlink(missing_ok=True)
        _emit(args.json, {'event': 'result', 'ok': True, 'cleared': True}, 'Shader cache cleared.')
        return 0
    if args.action == 'export-pipelines':
        kp = report.collect_known_pipelines(install)
        if args.out:
            out_path = Path(args.out).resolve()
            out_path.parent.mkdir(parents=True, exist_ok=True)
            out_path.write_text(kp, encoding='utf-8')
            _emit(args.json, {'event': 'result', 'ok': True, 'out': str(out_path), 'rows': len(kp.splitlines())},
                  f'Exported {len(kp.splitlines())} pipeline row(s) to {out_path}')
        else:
            _emit(args.json, {'event': 'result', 'ok': True, 'rows': len(kp.splitlines()), 'tsv': kp}, kp.rstrip('\n'))
        return 0
    return 2


def cmd_precompile_shaders(args) -> int:
    install = _resolve_install(args)
    script = Path(__file__).resolve().parents[1] / 'tools' / 'prepare_shaders.py'
    cmd = [sys.executable, str(script), str(install), '--version', args.version]
    if args.romfs:
        cmd += ['--romfs', str(args.romfs)]
    if args.exefs:
        cmd += ['--exefs', str(args.exefs)]
    if args.list:
        cmd += ['--list', str(args.list)]
    for kp in args.known_pipelines or []:
        cmd += ['--known-pipelines', str(kp)]
    if args.if_needed:
        cmd.append('--if-needed')
    if args.no_run:
        cmd.append('--no-run')

    if args.json:
        proc = subprocess.run(cmd, capture_output=True, text=True)
        _emit(True, {'event': 'result', 'ok': proc.returncode == 0, 'exit_code': proc.returncode,
                     'stdout': proc.stdout.strip(), 'stderr': proc.stderr.strip()})
        return proc.returncode
    return subprocess.run(cmd).returncode


def cmd_archive(args) -> int:
    def _prog(done, total, unit):
        if args.json:
            print(json.dumps({'event': 'progress', 'part': f'archive-{args.action}',
                              'progress': round(done / total, 3) if total else 1.0,
                              'done': done, 'total': total}), flush=True)

    try:
        if args.action == 'pack':
            res = archive.pack_directory(
                Path(args.src), Path(args.dst),
                write_index=True, write_manifest=args.manifest,
                delete_source=args.delete_source, progress=_prog if args.json else None,
            )
            _emit(args.json, {'event': 'result', 'ok': True, **res},
                  f'Packed {res["file_count"]} files into {res["image"]} ({res["size"]} bytes)')
            return 0
        if args.action == 'unpack':
            res = archive.unpack_archive(
                Path(args.src), Path(args.dst),
                delete_source=args.delete_source, progress=_prog if args.json else None,
            )
            _emit(args.json, {'event': 'result', 'ok': True, **res},
                  f'Unpacked {res["file_count"]} files to {res["dest"]}')
            return 0
        if args.action == 'info':
            res = archive.archive_info(Path(args.src))
            _emit(args.json, {'event': 'result', 'ok': True, **res},
                  f'{res["image"]}: {res["file_count"]} files, {res["size"]} bytes')
            return 0
    except Exception as e:
        _emit(args.json, {'event': 'error', 'ok': False, 'error': str(e)}, f'error: {e}')
        return 1
    return 2


def cmd_update(args) -> int:
    install = _resolve_install(args)
    if args.action == 'channel':
        lo = launch_opts.load(install)
        if args.value:
            lo['update_channel'] = args.value
            saved = launch_opts.save(install, lo)
            _emit(args.json, {'event': 'result', 'ok': True, 'channel': saved['update_channel']},
                  f'Update channel set to {saved["update_channel"]}')
            return 0
        _emit(args.json, {'event': 'result', 'ok': True, 'channel': lo['update_channel']}, lo['update_channel'])
        return 0
    channel = selfupdate.configured_channel(install)
    if args.action == 'check':
        local = ''
        for vp in (install / 'VERSION', install / 'build-kit' / 'VERSION'):
            if vp.is_file():
                local = vp.read_text(encoding='utf-8').strip()
                break
        try:
            rel = updatecheck.latest_release(channel=channel)
        except Exception as e:
            _emit(args.json, {'event': 'error', 'ok': False, 'error': str(e)}, f'error: {e}')
            return 1
        is_new = updatecheck.newer(local, rel['version']) if local else False
        payload = {'event': 'result', 'ok': True, 'local': local, 'latest': rel['version'],
                   'channel': channel, 'update_available': is_new, 'url': rel['url']}
        _emit(args.json, payload,
              f'Channel: {channel} | Installed: {local or "unknown"} | Latest: {rel["version"]} '
              f'({"update available" if is_new else "up to date"})')
        return 0
    # Delegate prepare / apply to installer.selfupdate
    cmd = [sys.executable, '-m', 'installer.selfupdate', args.action, '--dest', str(install)]
    proc = subprocess.run(cmd, capture_output=args.json, text=True)
    if args.json:
        _emit(True, {'event': 'result', 'ok': proc.returncode == 0, 'exit_code': proc.returncode,
                     'stdout': proc.stdout.strip(), 'stderr': proc.stderr.strip()})
    return proc.returncode


def cmd_log(args) -> int:
    install = _resolve_install(args)
    if args.faults:
        detector = Path(__file__).resolve().parents[1] / 'tools' / 'fault_detector.py'
        cmd = [sys.executable, str(detector), '--dir', str(install)]
        if args.json:
            cmd.append('--json')
        return subprocess.run(cmd).returncode

    log_path = install / 'logs' / 'totk.log'
    if not log_path.is_file():
        _emit(args.json, {'event': 'error', 'ok': False, 'error': f'Log not found: {log_path}'},
              f'Log not found: {log_path}')
        return 1
    all_lines = log_path.read_text(encoding='utf-8', errors='replace').splitlines()
    tail = all_lines[-args.lines:] if args.lines > 0 else all_lines
    _emit(args.json, {'event': 'result', 'ok': True, 'path': str(log_path), 'lines': tail}, '\n'.join(tail))
    return 0


def cmd_add_to_steam(args) -> int:
    install = _resolve_install(args)
    try:
        res = steam.add_shortcut(
            install,
            app_name=args.name,
            launch_options=args.launch_options,
            shortcuts_file=args.shortcuts_file,
            steam_root=args.steam_root,
            user_id=args.user,
            dry_run=args.dry_run,
        )
    except Exception as e:
        _emit(args.json, {'event': 'error', 'ok': False, 'error': str(e)}, f'error: {e}')
        return 1
    _emit(args.json, {'event': 'result', **res},
          f'{"[dry-run] " if args.dry_run else ""}Steam shortcut "{res["app_name"]}" (AppID {res["appid"]}) -> '
          + ', '.join(res['files']))
    return 0


def cmd_completions(args) -> int:
    cmds = ' '.join(SUBCOMMANDS)
    shell = args.shell
    if shell == 'bash':
        script = (
            '_totk_cli_completions() {\n'
            '  local cur="${COMP_WORDS[COMP_CWORD]}"\n'
            f'  if [[ $COMP_CWORD -eq 1 ]]; then COMPREPLY=($(compgen -W "{cmds}" -- "$cur")); return; fi\n'
            '  COMPREPLY=($(compgen -W "--json --dir --help" -- "$cur"))\n'
            '}\n'
            'complete -F _totk_cli_completions totk-cli\n'
        )
    elif shell == 'zsh':
        script = (
            '#compdef totk-cli\n'
            f'_arguments "1:command:({cmds})" "*::arg:->args"\n'
        )
    elif shell == 'fish':
        lines = [f'complete -c totk-cli -n "__fish_use_subcommand" -a "{c}"' for c in SUBCOMMANDS]
        lines.append('complete -c totk-cli -l json -d "Emit machine-readable JSON"')
        lines.append('complete -c totk-cli -l dir -r -d "Game install directory"')
        script = '\n'.join(lines) + '\n'
    else:  # powershell
        joined = ', '.join(f"'{c}'" for c in SUBCOMMANDS)
        script = (
            'Register-ArgumentCompleter -Native -CommandName totk-cli -ScriptBlock {\n'
            '  param($wordToComplete, $commandAst, $cursorPosition)\n'
            f'  @({joined}) | Where-Object {{ $_ -like "$wordToComplete*" }} | '
            'ForEach-Object { [System.Management.Automation.CompletionResult]::new($_, $_, "ParameterValue", $_) }\n'
            '}\n'
        )
    _emit(args.json, {'event': 'result', 'ok': True, 'shell': shell, 'script': script}, script.rstrip('\n'))
    return 0


# ---- argument parser

def build_parser() -> argparse.ArgumentParser:
    common = argparse.ArgumentParser(add_help=False)
    common.add_argument('--json', action='store_true', default=argparse.SUPPRESS,
                        help='emit machine-readable newline-delimited JSON')
    common.add_argument('--dir', type=Path, default=argparse.SUPPRESS,
                        help='game install directory (default: current directory or TOTK_INSTALL_DIR)')

    ap = argparse.ArgumentParser(prog='python -m installer.cli', description=__doc__.splitlines()[0])
    ap.add_argument('--json', action='store_true', default=False,
                    help='emit machine-readable newline-delimited JSON')
    ap.add_argument('--dir', type=Path, default=None,
                    help='game install directory (default: current directory or TOTK_INSTALL_DIR)')
    sub = ap.add_subparsers(dest='command', required=True)

    p_setup = sub.add_parser('setup', parents=[common], help='headless setup')
    p_setup.add_argument('--dest', type=Path, help='install directory')
    p_setup.add_argument('--to', type=Path, help='install directory (alias for --dest)')
    p_setup.add_argument('--game-files-dir', type=Path, help='store romfs/ on another drive')
    p_setup.add_argument('--base', help='base game .xci/.nsp/.xcz/.nsz')
    p_setup.add_argument('--update', help='update package')
    p_setup.add_argument('--keys', help='prod.keys path')
    p_setup.add_argument('--firmware', help='firmware folder')
    p_setup.add_argument('--lang', help='language code')
    p_setup.add_argument('--dlss', action='store_true')
    p_setup.add_argument('--fsr', action='store_true')
    p_setup.add_argument('--jobs', type=int)
    p_setup.add_argument('--skip-shaders', action='store_true')
    p_setup.set_defaults(func=cmd_setup)

    p_run = sub.add_parser('run', parents=[common], help='launch the game')
    p_run.add_argument('--profile', help='profile id or name to select before launch')
    p_run.add_argument('--safe', action='store_true', help='safe start (no mods, plain settings, temp save copy)')
    p_run.add_argument('--no-launch-flags', action='store_true', help='bypass saved launch options and wrapper command')
    p_run.add_argument('--dev', action='store_true', help='pass -dev to enable the in-game developer console')
    p_run.add_argument('--wait', action='store_true', help='wait for the game process to exit')
    p_run.add_argument('extra', nargs='*', help='extra arguments passed to totk')
    p_run.set_defaults(func=cmd_run)

    p_status = sub.add_parser('status', parents=[common], help='show install status')
    p_status.set_defaults(func=cmd_status)

    p_verify = sub.add_parser('verify', parents=[common], help='verify ExeFS and RomFS files')
    p_verify.add_argument('--manifest', type=Path, help='path to romfs-manifest.json')
    p_verify.add_argument('--target', type=Path, help='romfs.bin file or extracted RomFS directory')
    p_verify.add_argument('--build-manifest', action='store_true', help='generate a size/CRC-32 manifest instead of verifying')
    p_verify.set_defaults(func=cmd_verify)

    p_set = sub.add_parser('settings', parents=[common], help='read or edit totk.ini')
    p_set.add_argument('action', choices=('list', 'get', 'set', 'unset'))
    p_set.add_argument('key', nargs='?')
    p_set.add_argument('value', nargs='?')
    p_set.set_defaults(func=cmd_settings)

    p_saves = sub.add_parser('saves', parents=[common], help='manage save profiles and backups')
    p_saves.add_argument('action', choices=('list', 'backup', 'select'))
    p_saves.add_argument('name', nargs='?')
    p_saves.set_defaults(func=cmd_saves)

    p_shaders = sub.add_parser('shaders', parents=[common], help='inspect or manage shader cache')
    p_shaders.add_argument('action', choices=('status', 'clear', 'export-pipelines'))
    p_shaders.add_argument('--out', type=Path, help='output path for export-pipelines')
    p_shaders.set_defaults(func=cmd_shaders)

    p_pre = sub.add_parser('precompile-shaders', parents=[common], help='AOT shader and known-pipelines precompilation')
    p_pre.add_argument('--version', default='v121')
    p_pre.add_argument('--romfs', type=Path)
    p_pre.add_argument('--exefs', type=Path)
    p_pre.add_argument('--list', type=Path)
    p_pre.add_argument('--known-pipelines', action='append', type=Path, default=[])
    p_pre.add_argument('--if-needed', action='store_true')
    p_pre.add_argument('--no-run', action='store_true')
    p_pre.set_defaults(func=cmd_precompile_shaders)

    p_arch = sub.add_parser('archive', parents=[common], help='pack/unpack single-file romfs.bin')
    p_arch.add_argument('action', choices=('pack', 'unpack', 'info'))
    p_arch.add_argument('src', help='source directory (pack) or romfs.bin (unpack/info)')
    p_arch.add_argument('dst', nargs='?', help='destination romfs.bin (pack) or directory (unpack)')
    p_arch.add_argument('--manifest', action='store_true', help='also write romfs-manifest.json when packing')
    p_arch.add_argument('--delete-source', action='store_true', help='delete source after verified conversion')
    p_arch.set_defaults(func=cmd_archive)

    p_upd = sub.add_parser('update', parents=[common], help='check/apply updates or set update channel')
    p_upd.add_argument('action', choices=('check', 'prepare', 'apply', 'channel'))
    p_upd.add_argument('value', nargs='?', choices=('stable', 'nightly'))
    p_upd.set_defaults(func=cmd_update)

    p_log = sub.add_parser('log', parents=[common], help='show recent totk.log lines or scan for faults')
    p_log.add_argument('--lines', type=int, default=80, help='number of trailing lines to show (0 for all)')
    p_log.add_argument('--faults', action='store_true', help='run tools/fault_detector.py on logs and perf CSVs')
    p_log.set_defaults(func=cmd_log)

    p_steam = sub.add_parser('add-to-steam', parents=[common], help='add non-Steam shortcut to Steam')
    p_steam.add_argument('--name', default='TOTK: Unbound')
    p_steam.add_argument('--launch-options', default='')
    p_steam.add_argument('--shortcuts-file', type=Path)
    p_steam.add_argument('--steam-root', type=Path)
    p_steam.add_argument('--user', help='Steam userdata account ID')
    p_steam.add_argument('--dry-run', action='store_true')
    p_steam.set_defaults(func=cmd_add_to_steam)

    p_comp = sub.add_parser('completions', parents=[common], help='generate shell completions')
    p_comp.add_argument('shell', choices=('bash', 'zsh', 'fish', 'powershell'))
    p_comp.set_defaults(func=cmd_completions)

    return ap


def main(argv: list[str] | None = None) -> int:
    parser = build_parser()
    args = parser.parse_args(argv)
    return int(args.func(args))


if __name__ == '__main__':
    sys.exit(main())
