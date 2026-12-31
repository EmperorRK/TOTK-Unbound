"""Who hosts when connections end (runtime/coop_session.c, join), with real sessions and no game.

  python tests/coop_session_test.py <coop_session_player.exe>
"""
import os, random, re, socket, subprocess, sys, threading, time
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools/coop'))
from bad_link import BadLink


def port():
    # Windows can reserve long runs of ephemeral UDP ports. Sample independent candidates.
    for p in random.sample(range(20000, 48000), 100):
        with socket.socket() as t, socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as u:
            try:
                for sock in t, u:
                    sock.bind(('127.0.0.1', p))
                return p
            except OSError:
                pass
    raise OSError('no free port')


games_started = []


class Game:
    def __init__(self, name, what, env=None):
        self.name, self.log = name, []
        self.p = subprocess.Popen([sys.argv[1], name, what], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        games_started.append(self)
        threading.Thread(target=self.read, daemon=True).start()

    def read(self):
        for l in self.p.stdout: self.log.append((time.monotonic(), l.rstrip()))

    def since(self, t, pattern): return [l for at, l in list(self.log) if at >= t and re.search(pattern, l)]

    def wait(self, pattern, secs, t=0):
        end = time.monotonic() + secs
        while time.monotonic() < end:
            if self.since(t, pattern): return
            time.sleep(.05)
        raise AssertionError(f'{self.name}: no "{pattern}" in {secs} s\n    ' + '\n    '.join(l for _, l in self.log if 'heard' not in l))

    def tell(self, line): self.p.stdin.write(line + '\n'); self.p.stdin.flush()

    def enemies(self, health, damage):
        t = time.monotonic(); self.tell('?')
        self.wait('^enemies: ', 2, t)
        got = self.since(t, '^enemies: ')[-1]
        assert got == f'enemies: health x{health:.2f}, damage x{damage:.2f}', f'{self.name}: {got}, not x{health}, x{damage}'

    def kill(self): self.p.kill(); self.p.wait()


def room(n, hub=None):
    p = port(); games = [Game('A', f'host:{p}')]
    games[0].wait('hosting', 5)
    for i in range(1, n):
        games.append(Game('ABCD'[i], f'join:127.0.0.1:{hub(p) if hub else p}'))
        games[i].wait(f'this game is player {i}', 5)
    games[0].wait('heard E 1 B', 5)
    return p, games


def heir_takes_over():
    p, (a, b, c, d) = room(4); a.kill(); t = time.monotonic()
    b.wait('this game hosts now', 40, t); b.wait('heard E 1 C', 20, t); b.wait('heard E 1 D', 20, t); c.wait('heard E 1 D', 20, t); d.wait('heard E 1 B', 20, t)
    took = time.monotonic() - t
    assert not c.since(t, 'hosts now') and not d.since(t, 'hosts now')
    # And once more. The heir is the guest that came into B's room first (coop_relay.c announce_backup: the lowest turn), not
    # player 1: C and D rejoined at the same moment, and the one numbered first can finish its introduction second.
    b.kill(); t = time.monotonic()
    while not (c.since(t, 'this game hosts now') or d.since(t, 'this game hosts now')):
        assert time.monotonic() - t < 40, 'C, D: neither hosts 40 s after B left'
        time.sleep(.05)
    first, second = (c, d) if c.since(t, 'this game hosts now') else (d, c)
    first.wait(f'heard E 1 {second.name}', 20, t)
    assert not second.since(t, 'hosts now')
    return [a, b, c, d], f'{took:.0f} s'


def host_starts_again():
    p, (a, b, c) = room(3); a.kill(); time.sleep(4); t = time.monotonic(); a = Game('A', f'host:{p}')
    a.wait('heard E 1 B', 15, t); a.wait('heard E 1 C', 15, t)
    assert not b.since(t, 'hosts now')
    return [a, b, c], ''


def alone_nobody_takes_over():
    """The only guest waits however long, and joins the host when it is back."""
    links = []
    def hub(p): links.append(BadLink('good', p)); return links[-1].port
    p, (a, b) = room(2, hub); links[0].to = ('127.0.0.1', port()); a.kill(); t = time.monotonic()   # its own door is at the old port of this computer
    b.wait('waiting for the others', 25, t); time.sleep(4)
    with socket.create_connection(('127.0.0.1', p)) as s: s.sendall(b'GET / HTTP/1.1\r\nHost: somebody.else.at.the.door\r\n\r\n' + b'x' * 80)
    time.sleep(2); assert not b.since(t, 'hosts now')
    q = port(); t = time.monotonic(); a = Game('A', f'host:{q}'); links[0].to = ('127.0.0.1', q)
    b.wait('this game is player', 30, t); a.wait('heard E 1 B', 5, t); assert not b.since(0, 'hosts now')
    return [a, b], ''


def one_loses_its_connection():
    """The first guest is cut off for 20 s; the room goes on, and it comes back to it."""
    links = []
    def hub(p): links.append(BadLink(dict(delay=5, cut=(4, 20)) if not links else 'good', p)); return links[-1].port
    p, (a, b, c) = room(3, hub); t = time.monotonic()
    b.wait('connection is lost', 10, t); lost = time.monotonic(); b.wait('this game is player', 40, lost); back = time.monotonic()
    a.wait('heard E 1 B', 5, back)
    assert back - lost > 15 and not b.since(0, 'hosts now') and not c.since(0, 'connection is lost')
    return [a, b, c], f'{back - lost:.0f} s away'


def rules_follow_the_host():
    """Everyone has the host's rules, at once when they change; whoever takes over keeps them until its player changes a setting."""
    p, (a, b, c) = room(3)
    b.tell('200 200'); a.tell('50 20'); time.sleep(1.2)
    for g in a, b, c: g.enemies(2, 1.4)
    c.kill(); time.sleep(1)
    for g in a, b: g.enemies(1.5, 1.2)
    c = Game('C', f'join:127.0.0.1:{p}'); c.wait('this game is player', 5); time.sleep(.5)
    for g in a, b, c: g.enemies(2, 1.4)
    a.kill(); t = time.monotonic(); time.sleep(2)
    for g in b, c: g.enemies(1, 1)      # nobody to play with
    end = time.monotonic() + 40
    while not (heir := next((g for g in (b, c) if g.since(t, 'this game hosts now')), None)): assert time.monotonic() < end; time.sleep(.05)
    other = c if heir is b else b
    heir.wait(f'heard E 1 {other.name}', 20, t); time.sleep(.5)
    for g in b, c: g.enemies(1.5, 1.2)
    heir.tell('0 100'); time.sleep(1.2)
    for g in b, c: g.enemies(1, 2)
    return [a, b, c], ''


def one_game_version():
    """A room is for one version of the game, whichever its host has; the other is told why."""
    games = []
    for ours, other in ('143', '121'), ('121', '143'):
        p = port(); a = Game('A', f'host:{p}', dict(os.environ, GAME_VERSION=ours)); a.wait('hosting', 5)
        b = Game('B', f'join:127.0.0.1:{p}', dict(os.environ, GAME_VERSION=ours)); c = Game('C', f'join:127.0.0.1:{p}', dict(os.environ, GAME_VERSION=other))
        games += a, b, c
        a.wait('heard E 1 B', 10); c.wait('another game version', 10)
        assert not a.since(0, 'heard E 1 C')
    return games, ''


def main():
    tests = [f for f in (heir_takes_over, host_starts_again, alone_nobody_takes_over, one_loses_its_connection, one_game_version, rules_follow_the_host) if len(sys.argv) < 3 or f.__name__ in sys.argv[2:]]
    bad = 0
    def one(f):
        try: games, note = f(); [g.kill() for g in games]; return f'ok     {f.__name__} {note}'
        except Exception as e: return f'FAILED {f.__name__}: {type(e).__name__} {e}'
    with ThreadPoolExecutor(5) as ex:
        for r in ex.map(one, tests): print(r, flush=True); bad += r.startswith('FAILED')
    print(f'{bad} FAILED' if bad else 'passed'); sys.stdout.flush()
    for game in games_started:
        if game.p.poll() is None: game.kill()
    return bad


if __name__ == '__main__': sys.exit(main())
