# Meatloaf - A Commodore 64/128 multi-device emulator
# https://github.com/idolpx/meatloaf
# Copyright(C) 2026 James Johnston
#
# Meatloaf is free software : you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Meatloaf is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Meatloaf. If not, see <http://www.gnu.org/licenses/>.

# Writes fixtures/hap_transcript.h: a full HAP pair-setup and pair-verify
# exchange. The CONTROLLER messages are the bodies pyatv's own AirPlay pairing
# code posts (AirPlayHapPairSetupProcedure, AirPlayHapPairVerifyProcedure and
# HAPSession, over a fake HTTP connection) with its randomness fixed, so the C++ client is
# compared against pyatv byte for byte; only the ACCESSORY side (the Apple TV)
# is implemented here, from the HAP specification, on srptools + cryptography.
#
# Requirements: pyatv==0.18.0, srptools==1.0.1 (2.0 breaks pyatv), cryptography.
#   python -I make_hap_transcript.py
import asyncio
import hashlib
import os
import binascii
from types import SimpleNamespace
from unittest import mock

from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PrivateKey
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey, X25519PublicKey
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
from cryptography.hazmat.primitives.kdf.hkdf import HKDF
from srptools import SRPContext, SRPServerSession, constants
from srptools.utils import int_from_hex

from pyatv.auth.hap_pairing import HapCredentials
from pyatv.auth.hap_session import HAPSession
from pyatv.auth.hap_srp import SRPAuthHandler
from pyatv.auth.hap_tlv8 import TlvValue, read_tlv, write_tlv
from pyatv.protocols.airplay.auth.hap import (
    AirPlayHapPairSetupProcedure, AirPlayHapPairVerifyProcedure)

PIN = "2598"
SALT = bytes(range(0x10, 0x20))
ME_ID = b"4A5BE5D4-A16B-4B1C-9A4E-0C1D2E3F4A5B"
TV_ID = b"7C:2F:80:11:22:33"
ME_SEED = hashlib.sha256(b"meatloaf-hap-me").digest()
TV_SEED = hashlib.sha256(b"meatloaf-hap-tv").digest()
ME_EPH = hashlib.sha256(b"meatloaf-hap-me-eph").digest()
TV_EPH = hashlib.sha256(b"meatloaf-hap-tv-eph").digest()
PLAIN = bytes((i * 7 + 3) & 0xFF for i in range(2500))
CTRL = ("Control-Salt", "Control-Write-Encryption-Key", "Control-Read-Encryption-Key")


class FakeHttp:
    """Hands every posted body to the accessory and returns what it answers."""

    def __init__(self, answer):
        self.answer, self.sent = answer, []

    async def post(self, path, headers=None, body=b""):
        if body:
            self.sent.append(body)
        return SimpleNamespace(body=self.answer(path, body))


def raw_pub(sk):
    return sk.public_key().public_bytes(serialization.Encoding.Raw, serialization.PublicFormat.Raw)


def hkdf(salt, info, ikm):
    return HKDF(algorithm=hashes.SHA512(), length=32, salt=salt.encode(),
                info=info.encode(), backend=None).derive(ikm)


def nonce(label):
    return b"\x00" * 4 + label.encode()


def seal(key, label, data):
    return ChaCha20Poly1305(key).encrypt(nonce(label), data, None)


def unseal(key, label, data):
    return ChaCha20Poly1305(key).decrypt(nonce(label), data, None)


def ctx():
    return SRPContext("Pair-Setup", PIN, prime=constants.PRIME_3072,
                      generator=constants.PRIME_3072_GEN, hash_func=hashlib.sha512)


def srp_secrets():
    c = ctx()
    v = c.get_common_password_verifier(c.get_common_password_hash(SALT))
    from srptools import SRPClientSession
    i = 0
    while True:  # full 384-byte A and B
        a_hex = hashlib.sha512(("meatloaf-hap-a-%d" % i).encode()).hexdigest()[:64]
        b_hex = hashlib.sha512(("meatloaf-hap-b-%d" % i).encode()).hexdigest()[:64]
        s = SRPServerSession(ctx(), "%x" % v, b_hex)
        cl = SRPClientSession(ctx(), a_hex)
        if len(s.public) == 768 and len(cl.public) == 768:
            return v, a_hex, b_hex
        i += 1


def pair_setup(out):
    v, a_hex, b_hex = srp_secrets()
    a = bytes.fromhex(a_hex)
    me_pk = raw_pub(Ed25519PrivateKey.from_private_bytes(ME_SEED))
    tv_key = Ed25519PrivateKey.from_private_bytes(TV_SEED)
    tv_pk = raw_pub(tv_key)

    # ---- controller, pyatv. It uses _auth_private as the SRP `a`, and
    # _signing_key/_auth_public/pairing_id as the long-term identity, so set
    # them separately.
    h = SRPAuthHandler()
    h.pairing_id = ME_ID
    server = SRPServerSession(ctx(), "%x" % v, b_hex)
    B = binascii.unhexlify(server.public)
    got = {}

    # ---- accessory
    def tv(path, body):
        if path == "/pair-pin-start":  # initialize() has just drawn random keys: fix them
            h._signing_key = Ed25519PrivateKey.from_private_bytes(ME_SEED)
            h._auth_public = me_pk
            h._auth_private = a
            return b""
        t = read_tlv(body)
        step = t[TlvValue.SeqNo][0]
        if step == 1:
            got["m2"] = write_tlv({TlvValue.SeqNo: b"\x02", TlvValue.PublicKey: B, TlvValue.Salt: SALT})
            return got["m2"]
        if step == 3:
            server.process(bytes(t[TlvValue.PublicKey]).hex(), SALT.hex())
            assert binascii.unhexlify(server.key_proof) == bytes(t[TlvValue.Proof])  # the TV checks M1
            got["m4"] = write_tlv({TlvValue.SeqNo: b"\x04",
                                   TlvValue.Proof: binascii.unhexlify(server.key_proof_hash)})
            return got["m4"]
        assert step == 5
        K = binascii.unhexlify(server.key)
        skey = hkdf("Pair-Setup-Encrypt-Salt", "Pair-Setup-Encrypt-Info", K)
        inner = read_tlv(unseal(skey, "PS-Msg05", bytes(t[TlvValue.EncryptedData])))
        ios_x = hkdf("Pair-Setup-Controller-Sign-Salt", "Pair-Setup-Controller-Sign-Info", K)
        me_pk_got = bytes(inner[TlvValue.PublicKey])
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
        Ed25519PublicKey.from_public_bytes(me_pk_got).verify(
            bytes(inner[TlvValue.Signature]), ios_x + bytes(inner[TlvValue.Identifier]) + me_pk_got)
        acc_x = hkdf("Pair-Setup-Accessory-Sign-Salt", "Pair-Setup-Accessory-Sign-Info", K)
        sig = tv_key.sign(acc_x + TV_ID + tv_pk)

        def m6_for(signature):
            inner6 = write_tlv({TlvValue.Identifier: TV_ID, TlvValue.PublicKey: tv_pk,
                                TlvValue.Signature: signature})
            return write_tlv({TlvValue.SeqNo: b"\x06",
                              TlvValue.EncryptedData: seal(skey, "PS-Msg06", inner6)})
        bad = bytearray(sig); bad[5] ^= 1
        got["m6"], got["bad"] = m6_for(sig), m6_for(bytes(bad))
        return got["m6"]

    http = FakeHttp(tv)
    proc = AirPlayHapPairSetupProcedure(http, h)

    async def run():
        await proc.start_pairing()
        return await proc.finish_pairing("", PIN, "Meatloaf")
    cred = asyncio.run(run())
    assert bytes(cred.ltpk) == tv_pk
    m1, m3, m5 = http.sent
    m2, m4, m6, m6_bad = got["m2"], got["m4"], got["m6"], got["bad"]

    for n, d in (("PS_PIN", PIN.encode()), ("PS_ME_ID", ME_ID), ("PS_ME_SEED", ME_SEED),
                 ("PS_ME_PK", me_pk), ("PS_A", a), ("PS_TV_ID", TV_ID), ("PS_TV_PK", tv_pk),
                 ("PS_M1", m1), ("PS_M2", m2), ("PS_M3", m3), ("PS_M4", m4),
                 ("PS_M5", m5), ("PS_M6", m6), ("PS_M6_BADSIG", m6_bad)):
        out.append(arr(n, d))
    return tv_pk


def pair_verify(out, tv_pk):
    me_seed_key = Ed25519PrivateKey.from_private_bytes(ME_SEED)
    me_pk = raw_pub(me_seed_key)
    tv_key = Ed25519PrivateKey.from_private_bytes(TV_SEED)
    tv_eph = X25519PrivateKey.from_private_bytes(TV_EPH)
    tv_eph_pub = raw_pub(tv_eph)

    got = {}

    # ---- accessory
    def tv(path, body):
        t = read_tlv(body)
        if t[TlvValue.SeqNo] == b"\x01":
            got["eph"] = bytes(t[TlvValue.PublicKey])
            got["shared"] = tv_eph.exchange(X25519PublicKey.from_public_bytes(got["eph"]))
            got["key"] = hkdf("Pair-Verify-Encrypt-Salt", "Pair-Verify-Encrypt-Info", got["shared"])
            sig = tv_key.sign(tv_eph_pub + TV_ID + got["eph"])
            enc2 = seal(got["key"], "PV-Msg02",
                        write_tlv({TlvValue.Identifier: TV_ID, TlvValue.Signature: sig}))
            got["m2"] = write_tlv({TlvValue.SeqNo: b"\x02", TlvValue.PublicKey: tv_eph_pub,
                                   TlvValue.EncryptedData: enc2})
            return got["m2"]
        inner = read_tlv(unseal(got["key"], "PV-Msg03", bytes(t[TlvValue.EncryptedData])))
        from cryptography.hazmat.primitives.asymmetric.ed25519 import Ed25519PublicKey
        Ed25519PublicKey.from_public_bytes(me_pk).verify(
            bytes(inner[TlvValue.Signature]), got["eph"] + ME_ID + tv_eph_pub)
        assert bytes(inner[TlvValue.Identifier]) == ME_ID
        got["m4"] = write_tlv({TlvValue.SeqNo: b"\x04"})
        return got["m4"]

    h = SRPAuthHandler()
    http = FakeHttp(tv)
    proc = AirPlayHapPairVerifyProcedure(http, h, HapCredentials(tv_pk, ME_SEED, TV_ID, ME_ID))
    # initialize() draws a signing seed and then the X25519 secret
    with mock.patch("pyatv.auth.hap_srp.os.urandom", side_effect=[b"\x01" * 32, ME_EPH]):
        assert _run(proc.verify_credentials())
    m1, m3 = http.sent
    m2, m4, shared = got["m2"], got["m4"], got["shared"]

    wkey, rkey = proc.encryption_keys(*CTRL)
    s = HAPSession()
    s.enable(wkey, rkey)
    sealed = s.encrypt(PLAIN)
    # the TV's view: what we read is what it wrote with the keys swapped
    peer = HAPSession(); peer.enable(rkey, wkey)
    tv_sealed = peer.encrypt(PLAIN)
    s2 = HAPSession(); s2.enable(wkey, rkey)
    assert s2.decrypt(tv_sealed) == PLAIN

    for n, d in (("PV_ME_EPH_SK", ME_EPH), ("PV_M1", m1), ("PV_M2", m2), ("PV_M3", m3),
                 ("PV_M4", m4), ("PV_SHARED", shared), ("PV_WRITE_KEY", wkey),
                 ("PV_READ_KEY", rkey), ("CIPHER_PLAIN", PLAIN), ("CIPHER_SEALED", sealed),
                 ("CIPHER_TV_SEALED", tv_sealed)):
        out.append(arr(n, d))


def _run(coro):
    """Runs a coroutine that never really waits, without an event loop (which would draw from
    the patched os.urandom)."""
    try:
        coro.send(None)
    except StopIteration as e:
        return e.value
    raise AssertionError("waited")


def arr(name, raw):
    lines = []
    for j in range(0, len(raw), 16):
        lines.append("    " + ", ".join("0x%02x" % b for b in raw[j:j + 16]) + ",")
    return "static const uint8_t %s[%d] = {\n%s\n};\n" % (name, len(raw), "\n".join(lines))


def main():
    out = ["// Generated by host/make_hap_transcript.py (pyatv 0.18.0 controller, srptools 1.0.1). Do not edit.\n"
           "#pragma once\n#include <cstdint>\n\n"]
    tv_pk = pair_setup(out)
    pair_verify(out, tv_pk)
    here = os.path.dirname(os.path.abspath(__file__))
    with open(os.path.join(here, "..", "fixtures", "hap_transcript.h"), "w") as f:
        f.write("\n".join(out))
    print("ok")


main()
