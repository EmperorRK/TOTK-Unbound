"""python -m installer.companion [--page NAME] [--install DIR] [--profile DIR] [--play [PROFILE]] [--new]
                                 [--selftest]

--page      the page to show: home, start, saves, report, mods, map, editor, wiki, builds, servers, benchmarks (default home)
--install   the game install folder; default: the install this kit sits in (<install>/build-kit), else the last
            install the setup made (installer/recent.py)
--profile   the save profile folder; default: found from the install (installer/companion/profiles.py)
--play      start the game without a window, with this profile (its name) or the one in use, and stay until the game
            closes, so Steam or Playnite sees it running (quickstart.py). A refused start opens the Play page.
--new       start a new companion even when one runs (tests)
--selftest  start the server without a window, call it once and stop; exit code 0 when it answered

A running companion gets the page instead (instance.py) and this process exits at once.
"""
import argparse
import os
import sys
from pathlib import Path

from . import browser, instance, paths, placement, play, quickstart, save_profiles, server


def default_install():
    here = paths.install_of(Path(__file__).resolve().parent)
    if here:
        return here
    try:
        from .. import recent
        dest = recent.load().get('dest')
    except Exception:
        dest = None
    return Path(dest) if dest and paths.is_install(dest) else None


def main(argv=None):
    ap = argparse.ArgumentParser(prog='python -m installer.companion')
    ap.add_argument('--page', default='home')
    ap.add_argument('--install')
    ap.add_argument('--profile')
    ap.add_argument('--play', nargs='?', const='', metavar='PROFILE')
    ap.add_argument('--profile-list', action='store_true', help='list isolated save profiles and exit')
    ap.add_argument('--profile-create', metavar='NAME', help='create an empty isolated save profile')
    ap.add_argument('--profile-copy', nargs=2, metavar=('SOURCE', 'DEST'), help='copy a save profile to a new name')
    ap.add_argument('--profile-rename', nargs=2, metavar=('OLD', 'NEW'), help='rename an inactive save profile')
    ap.add_argument('--profile-delete', metavar='NAME', help='delete an inactive save profile')
    ap.add_argument('--profile-switch', metavar='NAME', help='switch the active save profile')
    ap.add_argument('--new', action='store_true')
    ap.add_argument('--selftest', action='store_true')
    a = ap.parse_args(argv)
    if os.environ.get('TOTK_SAFE_START'):   # opened from a safe start's game: its settings are not the player's
        for name in ['PROFILE_DIR', 'MODS_DISABLED', 'SAFE_START', *play.SAFE_SETTINGS]:
            os.environ.pop('TOTK_' + name, None)
    state = paths.state_dir()
    state.mkdir(parents=True, exist_ok=True)
    if a.selftest:
        return selftest(state)
    install = Path(a.install).resolve() if a.install else default_install()
    if any((a.profile_list, a.profile_create, a.profile_copy, a.profile_rename, a.profile_delete, a.profile_switch)):
        return _profile_cli(a, install)
    if a.play is not None:
        game = quickstart.run(install, a.play, state)
        if game:
            return game.wait()
        a.page = 'home'
    if not a.new and instance.hand_over(state, a.page) is not None:
        return 0
    app = server.App(state, install=install, profile=a.profile)
    app.serve()
    instance.write(state, app.port, app.token, os.getpid())

    def opener(page):
        rect = placement.resolve(placement.load(state), placement.monitors())
        return browser.open_window(app.url(page), state / 'browser', rect)

    app.opener = opener
    try:
        opener(a.page)
        app.run_until_idle()
    finally:
        instance.clear(state, app.token)
    return 0


def _profile_cli(a, install):
    if not install:
        print('No game install folder found. Pass --install DIR.', file=sys.stderr)
        return 1
    try:
        if a.profile_create:
            r = save_profiles.create_profile(install, a.profile_create)
            print(f"Created save profile '{r['name']}' at {r['path']}")
        if a.profile_copy:
            r = save_profiles.copy_profile(install, a.profile_copy[0], a.profile_copy[1])
            from . import api_map
            api_map.copy_marks(paths.state_dir(), save_profiles.profile_path(install, r['source']), r['path'])
            print(f"Copied save profile '{r['source']}' to '{r['name']}' at {r['path']}")
        if a.profile_rename:
            r = save_profiles.rename_profile(install, a.profile_rename[0], a.profile_rename[1])
            print(f"Renamed save profile to '{r['name']}' at {r['path']}")
        if a.profile_delete:
            r = save_profiles.delete_profile(install, a.profile_delete)
            print(f"Deleted save profile '{r['deleted']}'")
        if a.profile_switch:
            r = save_profiles.switch_profile(install, a.profile_switch)
            print(f"Active save profile is now '{r['active']}' ({r['path']})")
        if a.profile_list:
            info = save_profiles.list_profiles(install)
            if info['overridden']:
                print(f"Note: {info['override_reason']}")
            for p in info['profiles']:
                mark = '*' if p['active'] else ' '
                busy = ' [in use]' if p['in_use'] else ''
                print(f"{mark} {p['name']} ({p['slots']} slot(s)){busy}  {p['path']}")
        return 0
    except save_profiles.ProfileError as e:
        print(f'Error: {e}', file=sys.stderr)
        return 1


def selftest(state):
    app = server.App(state, idle_exit=0, first_window=0)
    app.serve()
    import threading
    threading.Thread(target=app.httpd.serve_forever, daemon=True).start()
    status, answer = instance.call(app.port, app.token, 'GET', '/api/ping')
    bad, _ = instance.call(app.port, 'wrong', 'GET', '/api/ping')
    app.httpd.shutdown()
    ok = status == 200 and answer.get('app') == 'totk-companion' and bad == 403
    if sys.stdout:
        print('companion selftest:', 'ok' if ok else f'failed ({status}, {bad})')
    return 0 if ok else 1


if __name__ == '__main__':
    sys.exit(main())
