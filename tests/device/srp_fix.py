"""Fixes pairing in aiohomekit, import it before pairing.

Once in 256 times the shared secret starts with a zero byte. Apple's
implementation leaves such bytes out when it makes the key, aiohomekit does not
and pairing fails.
"""
import hashlib

from aiohomekit.crypto.srp import Srp


def session_key(self):
    secret = self.get_shared_secret()
    return hashlib.sha512(secret.to_bytes((secret.bit_length() + 7) // 8, "big")).digest()


Srp.get_session_key_bytes = session_key
