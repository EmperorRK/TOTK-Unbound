"""Two players of whom one has a bad connection (tools/coop/bad_link.py), against the server program: does everything that
happened arrive, once and in order, and how old is what is shown of the other player?

  python tests/coop_bad_link_test.py <totk-coop-server.exe> [profile ...]     (all at once, about 35 s)

Each profile runs twice: with the poses by datagrams (runtime/coop_fast.h) and, `tcp`, with players that only know TCP. Both send poses and enemies 60 times a second, as large as real ones, and lines that must not be lost. The measured player is
the one behind the bad line; `down` is what he sees, `up` what the other sees of him. Fails above LIMITS, which are the
measured values of 2026-12-23 (co-op v24) with room for a busy computer. A build that is worse for the player fails.
"""
import concurrent.futures, itertools, select, socket, struct, subprocess, sys, tempfile, threading, time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'tools' / 'coop'))
from bad_link import BadLink, PROFILES

SECONDS = 25
from coop_wire import Wire
from coop_session_test import port as free_port
POSE, ENEMIES, EVENTS = 2000, 5, 10      # bytes, how many, a second
# ms: a pose's age when it comes, typically and one in twenty; the longest time without one (not counting what the profile
# itself takes away); s until poses come again after `cut`
LIMITS = {'good': (40, 80, 150), 'wifi': (60, 150, 600), 'bad': (1300, 1700, 900), 'dark': (60, 150, 150), 'cut': (60, 150, 150)}
# the same by datagrams: what is lost holds nothing up. A stall or a full line does.
FAST = {'good': (40, 80, 150), 'wifi': (45, 150, 420), 'bad': (170, 450, 500), 'dark': (60, 150, 150), 'cut': (60, 150, 150)}
BACK_S = 3


class Player:
    """Sends like a game, writes down what it hears, and joins again when the connection ends."""
    def __init__(self, name, port, clock, fast):
        self.fast, self.udp, self.key, self.up, self.number, self.came, self.newest, self.theirs, self.by_datagram = fast, None, b'', 0, 0, 0, 0, (0, 0), 0
        self.rate, self.budget, self.least, self.told = 128e3, 32e3, 1e9, (0, 0)
        self.name, self.port, self.clock, self.stop, self.sock, self.id = name, port, clock, False, None, None
        self.poses, self.events, self.sent, self.joined, self.lost_at, self.waits = [], [], 0, [], [], b''
        self.lock = threading.Lock()
        threading.Thread(target=self.hear, daemon=True).start()
        threading.Thread(target=self.say, daemon=True).start()

    def hear(self):
        while not self.stop:
            try:
                s = socket.create_connection(('127.0.0.1', self.port), 5)
                s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
                s.setsockopt(socket.SOL_SOCKET, socket.SO_SNDBUF, 32768)     # coop_net.h coop_sock_session
                s.settimeout(None)
                self.waits = b''
                s = Wire(s)
                self.key = b''
                buf = b''
                while not self.stop:
                    data = s.recv(65536)
                    if not data: break
                    now = self.clock()
                    *full, buf = (buf + data).split(b'\n')
                    for l in full:
                        if l.startswith(b'~ready '): self.id = s.id; self.sock = s; self.joined.append(now)
                        elif l.startswith(b'u ') and self.fast: self.open(int(l[2:], 16))
                        elif l.startswith(b'P\t'): self.poses.append((now, now - int(l.split(b'\t')[2])))
                        elif l.startswith(b'F n'): self.events.append(int(l.split()[1][1:]))
                        elif l.startswith(b'?'):
                            with self.lock: s.sendall(b'=' + l[1:] + b'\n')
            except OSError: pass
            if not self.stop and self.sock: self.lost_at.append(self.clock())
            self.sock = None
            time.sleep(.5)

    def open(self, key):
        self.key, self.up, self.number, self.came, self.newest, self.theirs = struct.pack('<Q', key), 0, 0, 0, 0, (0, 0)
        self.utx = self.sock.utx
        self.udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.udp.bind(('127.0.0.1', 0))
        threading.Thread(target=self.hear_datagrams, args=(self.udp, self.sock.urx), daemon=True).start()

    def datagram(self, kind, part, body):
        self.number += 1
        hdr = b'tkf2' + bytes((kind, self.id, part, 0)) + struct.pack('<I', self.number) + self.key
        try: self.udp.sendto(hdr + self.utx.encrypt(self.key + hdr[8:12], body, hdr), ('127.0.0.1', self.port))
        except OSError: pass

    def beat(self):
        now, (ms, at) = self.clock(), self.theirs
        hears = at and now - at < 2000
        self.datagram(0, 1, struct.pack('<6I', now, ms, now - at if hears else 0, self.newest, self.came, bool(hears)))

    def hear_datagrams(self, udp, rx):
        parts, last = {}, 0
        while not self.stop and udp is self.udp:
            try: d = udp.recv(2048)
            except ConnectionResetError: continue
            except OSError: return
            d = d[:20] + rx.decrypt(d[12:20] + d[8:12], d[20:], d[:20])
            now, number = self.clock(), struct.unpack('<I', d[8:12])[0]
            self.came += 1; self.newest = max(self.newest, number)
            if d[4] == 0:
                b = struct.unpack('<6I', d[20:])
                self.theirs = (b[0], now)
                if b[5]:
                    self.up, rtt = now, now - b[1] - b[2]                # what the way carries: coop_fast_beaten_
                    self.least, of, got = min(self.least, rtt), b[3] - self.told[0], b[4] - self.told[1]
                    if of >= 20:
                        self.told, lost = b[3:5], 100 * (of - got) / of
                        if lost > 12 or rtt > self.least + 150: self.rate = max(16e3, self.rate * .7)
                        elif lost < 6: self.rate = min(512e3, self.rate * 1.1)
                continue
            first, of = number - (d[6] >> 4), d[6] & 15
            got = parts.setdefault(first, {}); got[d[6] >> 4] = d[20:]
            if len(got) == of and first > last:
                last, l = first, b''.join(got[k] for k in range(of))
                self.poses.append((now, now - int(l.split(b'\t')[2]))); self.by_datagram += 1
                parts = {k: v for k, v in parts.items() if k > first}

    def say(self):
        due = time.perf_counter()
        for i in itertools.count():
            if self.stop: return
            due += 1 / 60
            time.sleep(max(0, due - time.perf_counter()))
            if not self.sock: due = time.perf_counter(); continue
            ms = self.clock()
            out = b'P\t%d\t%d\t' % (self.id, ms) + b'x' * POSE + b'\n'
            if self.key:
                if i % 15 == 0: self.beat()
                self.budget = min(self.rate / 4, self.budget + self.rate / 60)
                if self.up and ms - self.up < 2000 and self.budget < len(out): out = b''
                elif self.up and ms - self.up < 2000:
                    self.budget -= len(out) + 96
                    for k in range(0, len(out), 1164): self.datagram(1, k // 1164 << 4 | -(-len(out) // 1164), out[k:k + 1164])
                    out = b''
            for e in range(ENEMIES if i % 2 else 0): out += b'E %x Enemy_Test %d ' % (0xe000 + 256 * self.id + e, ms) + b'z' * 150 + b'\n'
            event = b''
            if i % (60 // EVENTS) == 0 and 2000 < ms < SECONDS * 1000: event = b'F n%d ' % self.sent + b'y' * 60 + b'\n'; self.sent += 1
            out += event
            # as the game does: what happened waits its turn, poses and places only go when nothing waits
            self.waits = (self.waits or out) if not event else self.waits + (event if self.waits else out)
            try:
                with self.lock:
                    while self.waits:
                        if not select.select([], [self.sock], [], 0)[1]: break
                        self.waits = self.waits[self.sock.send(self.waits[:4096]):]
            except (OSError, AttributeError, ValueError, TypeError): self.waits = b''


def gaps(player, a, b, skip=None):
    t = [a] + [p[0] for p in player.poses if a <= p[0] <= b] + [b]
    return max((y - x for x, y in zip(t, t[1:]) if not (skip and x < skip[1] and y > skip[0])), default=b - a)


def run(exe, profile, port, fast):
    p, say, bad = PROFILES[profile], [], []
    with tempfile.TemporaryDirectory(ignore_cleanup_errors=True) as d:
        log = (Path(d) / 'log.txt').open('wb')
        srv = subprocess.Popen([exe, '--port', str(port), '--status-port', '0', '--local-only', '--state-dir', d], cwd=d, stdout=log, stderr=log)
        try:
            time.sleep(1)
            with BadLink(p, port) as link:
                t0 = time.perf_counter()
                clock = lambda: int((time.perf_counter() - t0) * 1000)
                other, me = Player('other', port, clock, fast), Player('me', link.port, clock, fast)
                time.sleep(SECONDS + 4)              # 4 s for what is still on its way
                other.stop = me.stop = True
                hole = p.get('dark') or p.get('cut')
                skip = (hole[0] * 1000 - 300, (sum(hole) + 2 + BACK_S) * 1000) if hole else None
                typical, high, silence = (FAST if fast else LIMITS)[profile]
                for way, hears, speaks in (('down', me, other), ('up', other, me)):
                    ages = sorted(a for t, a in hears.poses if 3000 < t < SECONDS * 1000 and not (skip and skip[0] < t < skip[1]))
                    if len(ages) < 100: bad.append(f'{way}: only {len(ages)} poses came'); continue
                    mid, late, gap = ages[len(ages) // 2], ages[len(ages) * 19 // 20], gaps(hears, 3000, SECONDS * 1000, skip)
                    missing, order = speaks.sent - len(set(hears.events)), hears.events == sorted(set(hears.events))
                    say.append(f'{way:4} {len(ages) / (SECONDS - 3):4.0f} poses/s, age {mid} ms, one in twenty over {late} ms, longest gap {gap} ms; '
                               f'{speaks.sent} events, {missing} missing' + ('' if order else ', OUT OF ORDER'))
                    if mid > typical or late > high or gap > silence: bad.append(f'{way}: above {typical}/{high}/{silence} ms')
                    if not order: bad.append(f'{way}: events twice or out of order')
                    # a cut takes what was on its way and said while he was away; the game says the state of things again when it joins (coop_*_connected)
                    if missing > (EVENTS * (p['cut'][1] + 2) if p.get('cut') else 0): bad.append(f'{way}: {missing} events missing')
                if p.get('cut'):
                    back = [next((t for t, a in w.poses if t > sum(p['cut']) * 1000), 1e9) - sum(p['cut']) * 1000 for w in (me, other)]
                    say.append(f'back after the cut in {back[0]:.0f} and {back[1]:.0f} ms')
                    if max(back) > BACK_S * 1000: bad.append('back too late')
                elif len(me.joined) != 1: bad.append(f'the connection ended {len(me.joined) - 1} times')
                if len(other.joined) != 1: bad.append('the other player lost his connection')
                say.append(f'{link.lost} packets and {link.dropped} datagrams lost on the way')
                if fast and min(me.by_datagram, other.by_datagram) < 200: bad.append(f'only {me.by_datagram} and {other.by_datagram} poses came by datagrams')
        finally:
            srv.terminate(); srv.wait(10); log.close()
    return profile + ('' if fast else ' tcp'), say, bad


def main():
    exe, names = str(Path(sys.argv[1]).resolve()), sys.argv[2:] or list(PROFILES)
    names = [(n, fast) for n in names for fast in (1, 0)]
    ports = set()      # free for TCP and datagrams (Windows reserves ranges of either), and no two profiles on one
    while len(ports) < len(names): ports.add(free_port())
    with concurrent.futures.ThreadPoolExecutor(len(names)) as ex: results = list(ex.map(lambda n, p: run(exe, n[0], p, n[1]), names, ports))
    for name, say, bad in results:
        print(f'{name}: {"FAILED" if bad else "ok"}')
        for l in say + ['! ' + b for b in bad]: print('  ', l)
    return any(bad for _, _, bad in results)


if __name__ == '__main__':
    sys.exit(main())
