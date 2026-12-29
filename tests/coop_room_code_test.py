"""Run with the session player and server executables, in that order. No game or external broker required."""
import contextlib
import os
import re
import socket
import subprocess
import sys
import threading
import time

from coop_session_test import Game, games_started, port


@contextlib.contextmanager
def server(*args):
    with subprocess.Popen([sys.argv[2], '--stdin-control', *args], stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True) as proc:
        log = []
        def read():
            for line in proc.stdout:
                log.append(line)
        threading.Thread(target=read, daemon=True).start()

        def wait(pattern):
            end = time.monotonic() + 8
            while time.monotonic() < end and proc.poll() is None:
                for line in list(log):
                    if match := re.search(pattern, line):
                        return match
                time.sleep(.05)
            raise AssertionError((pattern, log))

        try:
            yield wait
        finally:
            if proc.poll() is None:
                proc.stdin.write('stop\n')
                proc.stdin.flush()
                try:
                    assert proc.wait(5) == 0
                except subprocess.TimeoutExpired:
                    proc.kill()
                    raise


def run():
    service = port()
    env = dict(os.environ, TOTK_COOP_BROKER=f'127.0.0.1:{service}', TOTK_COOP_ROOM_CODE='hyrule 4829',
               TOTK_COOP_PASSWORD='test', TOTK_COOP_LOCAL_ONLY='0')
    with server('--broker-server', '--port', str(service), '--local-only') as broker:
        broker('listening')
        host = Game('A', f'host:{port()}', env)
        host.wait('room code HYRULE-4829', 8)
        bad = Game('missing', 'join:unused:1', dict(env, TOTK_COOP_ROOM_CODE='missing1111'))
        bad.wait('Room code not found', 5)
        wrong = Game('wrong', 'join:unused:1', dict(env, TOTK_COOP_PASSWORD='wrong'))
        wrong.wait('Room password rejected', 5)
        a = Game('B', 'join:unused:1', env)
        a.wait('room code .direct', 5)
        a.wait('heard E 1 A', 6)
        host.wait('heard E 1 B', 6)
        relay = dict(env, TOTK_COOP_FORCE_RELAY='1')
        b = Game('C', 'join:unused:1', relay)
        b.wait('room code .relayed', 8)
        b.wait('heard E 1 B', 6)
        b.wait('movement and voice have their own way', 6)
        a.wait('heard E 1 C', 6)
        with server('--port', str(port()), '--status-port', '0', '--broker', env['TOTK_COOP_BROKER'],
                    '--password', 'test', '--room-code', 'HYRULE-4829') as other:
            code = other(r'room code ([A-Z]+-\d{4})')[1]
            assert code != 'HYRULE-4829'
            c = Game('D', 'join:unused:1', dict(relay, TOTK_COOP_ROOM_CODE=code, TOTK_COOP_TCP_ONLY='1'))
            c.wait('room code .relayed', 8)
            c.wait('this game is player 1', 6)
            other('first: its clock')
        assert not host.since(0, 'heard E 1 wrong')
    with socket.create_server(('127.0.0.1', 0)) as legacy:
        legacy.settimeout(4)
        game = Game('old', f'join:127.0.0.1:{legacy.getsockname()[1]}')
        with legacy.accept()[0] as s:
            s.sendall(b'I 1 - v12\n')
            s.settimeout(3)
            assert s.recv(64) == b''
        game.wait('older unencrypted', 4)
    print('Room codes, collision, password, direct, relay, UDP traversal, TCP-only and old server passed')


if __name__ == '__main__':
    try:
        run()
    finally:
        for game in games_started:
            game.kill()
