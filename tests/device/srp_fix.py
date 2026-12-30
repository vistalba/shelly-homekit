"""Fixes pairing in aiohomekit, import it before pairing.

Shared secret and public keys start with a zero byte once in 256 times. Apple's
implementation leaves such bytes out when it makes the session key and the
proof, aiohomekit does not and pairing fails.
"""
import hashlib

from aiohomekit.crypto.srp import Srp, SrpClient


def session_key(self):
    secret = self.get_shared_secret()
    return hashlib.sha512(secret.to_bytes((secret.bit_length() + 7) // 8, "big")).digest()


def proof(self):
    keys = [bytes(k).lstrip(b"\0") for k in (self.A_b, self.B_b)]
    return self.digest(self.hGroup, self.hu, self.salt_b, *keys, self.get_session_key_bytes())


Srp.get_session_key_bytes = session_key
SrpClient.get_proof_bytes = proof
