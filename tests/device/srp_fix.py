"""Fixes pairing in aiohomekit, import it before pairing.

Shared secret and public keys start with a zero byte once in 256 times. Apple's
implementation leaves such bytes out when it makes the session key and the
proof, and when it sends the public key. aiohomekit does not expect that and
pairing fails. Run this file to check it.
"""
import hashlib

from aiohomekit.crypto.srp import HK_KEY_LENGTH, Srp, SrpClient, SrpServer

set_server_public_key = SrpClient.set_server_public_key


def strip(key):
    return bytes(key).lstrip(b"\0")


def session_key(self):
    return hashlib.sha512(strip(self.get_shared_secret().to_bytes(HK_KEY_LENGTH, "big"))).digest()


def proof(self):
    return self.digest(self.hGroup, self.hu, self.salt_b, strip(self.A_b), strip(self.B_b), self.get_session_key_bytes())


def zero_extend(self, key):
    set_server_public_key(self, bytes(key).rjust(HK_KEY_LENGTH, b"\0"))


Srp.get_session_key_bytes = session_key
SrpClient.get_proof_bytes = proof
SrpClient.set_server_public_key = zero_extend


def check(zero_a, zero_b, zero_s):
    limit = 1 << (HK_KEY_LENGTH * 8 - 8)
    while True:
        server = SrpServer("Pair-Setup", "111-22-333")
        if (server.B_b[0] == 0) == zero_b:
            break
    while True:
        client = SrpClient("Pair-Setup", "111-22-333")
        client.set_salt(bytearray(server.salt_b))
        client.set_server_public_key(strip(server.B_b))
        if (client.A < limit) == zero_a and (client.get_shared_secret() < limit) == zero_s:
            break
    server.set_client_public_key(bytes(client.A_b))
    return client.get_proof_bytes() == proof(server)


if __name__ == "__main__":
    for case in ((0, 0, 0), (1, 0, 0), (0, 1, 0), (0, 0, 1)):
        assert check(*case), case
    print("PASS SRP with zero bytes")
