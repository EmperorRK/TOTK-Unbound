"""Independent co-op v14 client for server and link tests. Requires Python cryptography."""
import hashlib
import hmac
import struct

from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.hkdf import HKDF


class Wire:
    def __init__(self, sock, hello=b'~proto 14 m=73bcb694', password=b''):
        self.sock, self.buf, self.sent, self.received = sock, bytearray(), 0, 0
        greeting = b''
        while not greeting.endswith(b'\n'):
            b = sock.recv(1)
            if not b or len(greeting) > 160:
                raise ConnectionError('missing greeting')
            greeting += b
        self.id = int(greeting.split()[1])
        assert greeting.startswith(b'I %d - v14 e=x25519:' % self.id)
        server = bytes.fromhex(greeting.split(b':')[1].decode())
        sk = X25519PrivateKey.generate()
        client = sk.public_key().public_bytes_raw()
        shared = sk.exchange(X25519PublicKey.from_public_bytes(server))
        info = b'totk-coop-v13' + server + client + bytes([self.id])
        keys = HKDF(hashes.SHA256(), 128, b'totk-coop-v13-kdf', info).derive(shared)
        self.tx, self.rx, self.utx, self.urx = [ChaCha20Poly1305(keys[i:i+32]) for i in range(0, 128, 32)]

        def proof(role):
            if not password:
                return b'0'
            key = hashlib.sha256(b'totk-coop-pw-v13:' + password).digest()
            return hmac.digest(key, b'totk-coop-auth-v13' + server + client + bytes([role]), 'sha256')[:16].hex().encode()

        self.ready = b'~ready ' + proof(self.id + 128)
        sock.sendall(b'~kx x25519:' + client.hex().encode() + b'\n' +
                     self.record(hello.rstrip() + b' p=' + proof(self.id) + b'\n'))

    def __getattr__(self, name):
        return getattr(self.sock, name)

    def record(self, data):
        hdr = struct.pack('<H', len(data))
        nonce = struct.pack('<IQ', 0, self.sent)
        self.sent += 1
        return hdr + self.tx.encrypt(nonce, data, hdr)

    def sendall(self, data):
        for i in range(0, len(data), 16384):
            self.sock.sendall(self.record(data[i:i+16384]))

    def send(self, data):
        self.sendall(data)
        return len(data)

    def recv(self, size):
        while True:
            if len(self.buf) >= 2:
                n = int.from_bytes(self.buf[:2], 'little') + 18
                assert 18 < n <= 16402
                if len(self.buf) >= n:
                    data = self.rx.decrypt(struct.pack('<IQ', 0, self.received), bytes(self.buf[2:n]), bytes(self.buf[:2]))
                    del self.buf[:n]
                    if not self.received and not data.startswith(b'X '):
                        assert data.split(b'\n')[0] == self.ready
                    self.received += 1
                    return data
            b = self.sock.recv(size)
            if not b:
                return b''
            self.buf.extend(b)
