"""A bad connection between two co-op programs, the same one every time.

  python tools/coop/bad_link.py <listen port> <host>:<port> <profile> [seed]

Listens on 127.0.0.1 and passes everything on, each way on its own, the way a TCP connection over such a line would: a
lost packet comes again a round trip later and holds up all that follows it, and a sender that is faster than the line has
to wait. Datagrams on the same port number go the same way: there what is lost is lost, and one may overtake another. Used by tests/coop_bad_link_test.py, or in front of a real game: join 127.0.0.1:<listen port>.

What gets lost is decided by the seed and the number of the packet, so a run repeats as far as the programs send alike.
"""
import collections, heapq, random, socket, sys, threading, time

PACKET = 1400
# bad's 90 KB/s is about what TCP reaches with 3 % loss and 140 ms there and back.
# delay and jitter: ms one way. loss: of every packet. kbs: KB/s each way, 0: no limit. stall: (every s, for s) nothing
# comes through. dark: (at s, for s), once, after the first bytes; the connection stays up. cut: at s it is closed, and for
# that many seconds no new one is taken.
PROFILES = {
    'good': dict(delay=12, jitter=2),
    'wifi': dict(delay=20, jitter=12, loss=.01, stall=(5, .3)),
    'bad': dict(delay=70, jitter=35, loss=.03, kbs=90),
    'dark': dict(delay=20, jitter=5, dark=(12, 10)),
    'cut': dict(delay=20, jitter=5, cut=(12, 3)),
}


class _Way:
    """One direction: read, hold until its time, write."""
    def __init__(self, link, src, dst, name):
        self.link, self.src, self.dst, self.p = link, src, dst, link.p
        self.rng = random.Random(f'{link.seed}:{name}')
        self.queue, self.cv, self.waiting = collections.deque(), threading.Condition(), 0
        self.last, self.line = 0.0, link.lines[name]
        for f in (self.read, self.write): threading.Thread(target=f, daemon=True).start()

    def due(self, now, size):
        p = self.p
        if p.get('kbs'):
            now = self.line[0] = max(self.line[0], now) + size / (p['kbs'] * 1024)
        at = now + max(0, p['delay'] + self.rng.uniform(-1, 1) * p.get('jitter', 0)) / 1000
        while p.get('loss') and self.rng.random() < p['loss']:
            self.link.lost += 1
            at += max(.03, 2 * p['delay'] / 1000)       # the sender notices by what comes back after it
        t = at - self.link.t0
        if p.get('stall') and t % p['stall'][0] < p['stall'][1] and t > p['stall'][0]: at += p['stall'][1] - t % p['stall'][0]
        if p.get('dark') and p['dark'][0] <= t < sum(p['dark']): at += sum(p['dark']) - t
        self.last = max(self.last, at)                  # TCP hands nothing over out of turn
        return self.last

    def read(self):
        try:
            while data := self.src.recv(PACKET):
                with self.cv:
                    # what is on the way at most: the more a slow line may hold, the later all of it comes
                    self.cv.wait_for(lambda: self.waiting < (16 if self.p.get('kbs') else 256) * 1024 or self.link.closed)
                    self.queue.append((self.due(time.perf_counter(), len(data)), data))
                    self.waiting += len(data)
                    self.cv.notify_all()
        except OSError: pass
        self.link.close()

    def write(self):
        while not self.link.closed:
            with self.cv:
                if not self.cv.wait_for(lambda: self.queue or self.link.closed, 1) or not self.queue: continue
                at, data = self.queue[0]
            if (left := at - time.perf_counter()) > 0: time.sleep(min(left, .2)); continue
            try: self.dst.sendall(data)
            except OSError: self.link.close(); return
            self.link.passed += len(data)
            with self.cv:
                self.queue.popleft()
                self.waiting -= len(data)
                self.cv.notify_all()


class _Link:
    def __init__(self, profile, seed, a, b, t0, lines):
        self.lines = lines
        self.p, self.seed, self.t0, self.closed, self.lost, self.passed, self.socks = profile, seed, t0, False, 0, 0, (a, b)
        for s in self.socks: s.setsockopt(socket.IPPROTO_TCP, socket.TCP_NODELAY, 1)
        self.ways = _Way(self, a, b, 'up'), _Way(self, b, a, 'down')

    def close(self):
        self.closed = True
        for s in self.socks:
            try: s.shutdown(socket.SHUT_RDWR)
            except OSError: pass
            s.close()


class _Datagrams:
    """Between whoever sends to the link's port and the room's; each sender has a socket of its own towards the room."""
    def __init__(self, link):
        self.link, self.p, self.rng, self.out, self.senders = link, link.p, random.Random(f'{link.seed}:datagrams'), [], {}
        self.cv, self.n = threading.Condition(), 0
        self.s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.s.bind(('127.0.0.1', link.port))
        for f in (self.near, self.write): threading.Thread(target=f, daemon=True).start()

    def pass_on(self, way, data, sock, to):
        p, now = self.p, time.perf_counter()
        start = now
        if p.get('kbs'):
            line = self.link.lines[way]
            if line[0] - now > .25: self.link.dropped += 1; return      # the line's queue is full
            now = line[0] = max(line[0], now) + (len(data) + 28) / (p['kbs'] * 1024)
        t = start - (self.link.t0 or start)
        if self.rng.random() < p.get('loss', 0) or any(p.get(k) and p[k][0] <= t < sum(p[k]) for k in ('dark', 'cut')): self.link.dropped += 1; return
        at = now + max(0, p['delay'] + self.rng.uniform(-1, 1) * p.get('jitter', 0)) / 1000
        if p.get('stall') and t % p['stall'][0] < p['stall'][1] and t > p['stall'][0]: at += p['stall'][1] - t % p['stall'][0]
        with self.cv:
            self.n += 1
            heapq.heappush(self.out, (at, self.n, data, sock, to))
            self.cv.notify()

    def near(self):
        while not self.link.done:
            try: data, who = self.s.recvfrom(2048)
            except ConnectionResetError: continue
            except OSError: return
            if who not in self.senders:
                far = self.senders[who] = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
                far.bind(('127.0.0.1', 0))
                threading.Thread(target=self.far, args=(far, who), daemon=True).start()
            self.pass_on('up', data, self.senders[who], self.link.to)

    def far(self, sock, who):
        while not self.link.done:
            try: data = sock.recv(2048)
            except ConnectionResetError: continue
            except OSError: return
            self.pass_on('down', data, self.s, who)

    def write(self):
        while not self.link.done:
            with self.cv:
                if not self.out: self.cv.wait(.2); continue
                left = self.out[0][0] - time.perf_counter()
                if left > 0: self.cv.wait(left); continue
                _, _, data, sock, to = heapq.heappop(self.out)
            try: sock.sendto(data, to)
            except OSError: pass

    def close(self):
        for s in (self.s, *self.senders.values()): s.close()


class BadLink:
    """with BadLink('wifi', server_port) as link: connect to 127.0.0.1:link.port"""
    def __init__(self, profile, port, host='127.0.0.1', listen=0, seed=1):
        self.p = PROFILES[profile] if isinstance(profile, str) else profile
        self.to, self.seed, self.links, self.t0, self.shut_until, self.done = (host, port), seed, [], None, 0, False
        self.lines, self.dropped = {'up': [0.0], 'down': [0.0]}, 0
        # On Windows, ephemeral TCP ports may fall in a UDP excluded port range (WinError 10013); retry until both bind.
        tried = []
        try:
            for _ in range(1 if listen else 64):
                s = socket.create_server(('127.0.0.1', listen))
                self.s, self.port = s, s.getsockname()[1]
                try:
                    self.datagrams = _Datagrams(self)
                    break
                except OSError:
                    if listen: s.close(); raise
                    tried.append(s)
            else:
                raise OSError('could not bind a matching TCP and UDP port on 127.0.0.1')
        finally:
            for s in tried: s.close()
        self.s.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8192)
        threading.Thread(target=self._accept, daemon=True).start()

    def _accept(self):
        while not self.done:
            try: a, _ = self.s.accept()
            except OSError: return
            if time.perf_counter() < self.shut_until: a.close(); continue
            b = socket.socket()
            b.setsockopt(socket.SOL_SOCKET, socket.SO_RCVBUF, 8192)     # before connecting, or Windows takes in megabytes
            b.settimeout(5)
            try: b.connect(self.to)
            except OSError: a.close(); b.close(); continue
            b.settimeout(None)
            first, self.t0 = self.t0 is None, self.t0 or time.perf_counter()
            self.links.append(_Link(self.p, f'{self.seed}:{len(self.links)}', a, b, self.t0, self.lines))
            if first and self.p.get('cut'): threading.Timer(self.p['cut'][0], self._cut).start()

    def _cut(self):
        self.shut_until = time.perf_counter() + self.p['cut'][1]
        for l in self.links: l.close()

    @property
    def lost(self): return sum(l.lost for l in self.links)
    def __enter__(self): return self
    def __exit__(self, *a):
        self.done = True
        self.s.close()
        self.datagrams.close()
        for l in self.links: l.close()


if __name__ == '__main__':
    if len(sys.argv) not in (4, 5) or sys.argv[3] not in PROFILES: sys.exit(__doc__ + '\nprofiles: ' + ' '.join(PROFILES))
    host, port = sys.argv[2].rsplit(':', 1)
    with BadLink(sys.argv[3], int(port), host, int(sys.argv[1]), sys.argv[4] if len(sys.argv) > 4 else 1) as link:
        print(f'127.0.0.1:{link.port} -> {sys.argv[2]}: {sys.argv[3]} {link.p}', flush=True)
        try:
            while True: time.sleep(1)
        except KeyboardInterrupt: print(f'{link.lost} packets lost, {link.dropped} datagrams')
