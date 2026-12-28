"""Unit tests for pc-companion AES-256-GCM framing, HKDF handshake, and replay protection."""

import os
import struct
import sys

sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))

import crypto as C
import protocol as P

# Shared deterministic test vectors matching PacketCryptoTest.java and crypto_test.cpp
VEC_PAIRED_KEY = bytes.fromhex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f")
VEC_SESSION_ID = 0x11223344
VEC_WATCH_NONCE = bytes.fromhex("a0a1a2a3a4a5a6a7a8a9aaabacadaeaf")
VEC_PC_NONCE = bytes.fromhex("b0b1b2b3b4b5b6b7b8b9babbbcbdbebf")
VEC_INIT_PKT = bytes.fromhex(
    "011011223344a0a1a2a3a4a5a6a7a8a9aaabacadaeaf56d220466b3b73ff909367c0cb68d284f4a3516c79b0bebd2732635265908409"
)
VEC_RESP_PKT = bytes.fromhex(
    "011111223344b0b1b2b3b4b5b6b7b8b9babbbcbdbebf6b419d4db6e7a31e70102aeb657ce61902da2806f85018150d997a72f677fa27"
)
VEC_UPLINK_KEY = bytes.fromhex("362525e38383e38b73580da62cc787fa758501b50d5e78c1785f07d527b5bbaf")
VEC_DOWNLINK_KEY = bytes.fromhex("0efbfda4a4b928353259e80b796b2cf79535355640d69ed21e887dbcbd6191a7")
VEC_PLAINTEXT = bytes.fromhex("0102030405060708090a0b0c0d0e0f10")
VEC_ENC_PKT = bytes.fromhex(
    "0101025510001122334400000000000000014f89563ecff875e135e34f6801bc16c30d97745053401b763bf6de2ce90c3215"
)


def test_shared_vectors():
    init_pkt = C.build_handshake_init(VEC_PAIRED_KEY, VEC_SESSION_ID, VEC_WATCH_NONCE)
    assert init_pkt == VEC_INIT_PKT

    accepted = C.accept_handshake_init(VEC_PAIRED_KEY, init_pkt, VEC_PC_NONCE)
    assert accepted is not None
    resp_pkt, pc_keys = accepted
    assert resp_pkt == VEC_RESP_PKT
    assert pc_keys.uplink_key == VEC_UPLINK_KEY
    assert pc_keys.downlink_key == VEC_DOWNLINK_KEY

    watch_keys = C.verify_handshake_resp(VEC_PAIRED_KEY, VEC_SESSION_ID, VEC_WATCH_NONCE, resp_pkt)
    assert watch_keys == pc_keys

    wrong_key = bytes([VEC_PAIRED_KEY[0] ^ 1]) + VEC_PAIRED_KEY[1:]
    assert C.accept_handshake_init(wrong_key, init_pkt, VEC_PC_NONCE) is None
    assert C.verify_handshake_resp(wrong_key, VEC_SESSION_ID, VEC_WATCH_NONCE, resp_pkt) is None

    tx = C.DirectionalCipher(watch_keys.uplink_key, VEC_SESSION_ID, P.DIR_UPLINK)
    pkt = tx.encrypt_with_counter(P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 85, 16, 1, VEC_PLAINTEXT)
    assert pkt == VEC_ENC_PKT

    rx = C.DirectionalCipher(pc_keys.uplink_key, VEC_SESSION_ID, P.DIR_UPLINK)
    res = rx.decrypt(pkt)
    assert res == (P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 85, 16, 1, VEC_PLAINTEXT)


def test_roundtrip_and_empty_control():
    tx = C.DirectionalCipher(VEC_UPLINK_KEY, 0xCAFEBABE, P.DIR_UPLINK)
    rx = C.DirectionalCipher(VEC_UPLINK_KEY, 0xCAFEBABE, P.DIR_UPLINK)

    pcm = bytes((i * 37) & 0xFF for i in range(640))
    wire = tx.encrypt(P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 92, 16, pcm)
    assert wire is not None
    assert len(wire) == P.UDP_ENC_HEADER_LEN + 640 + P.GCM_TAG_LEN
    assert wire[P.UDP_ENC_HEADER_LEN : P.UDP_ENC_HEADER_LEN + 640] != pcm

    dec = rx.decrypt(wire)
    assert dec == (P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 92, 16, 1, pcm)

    ctrl = tx.encrypt(P.TYPE_CTRL, P.FLAG_MUTED, 0, 16, b"")
    assert ctrl is not None and len(ctrl) == P.UDP_ENC_HEADER_LEN + P.GCM_TAG_LEN
    assert rx.decrypt(ctrl) == (P.TYPE_CTRL, P.FLAG_MUTED, 0, 16, 2, b"")


def test_tamper_rejection():
    pcm = bytes([0x5A] * 640)
    tx = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_UPLINK)
    valid = tx.encrypt(P.TYPE_MIC_AUDIO, P.FLAG_DUPLEX, 77, 16, pcm)
    assert valid is not None

    for i in range(P.UDP_ENC_HEADER_LEN):
        rx = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_UPLINK)
        tampered = bytearray(valid)
        tampered[i] ^= 0x01
        assert rx.decrypt(bytes(tampered)) is None

    # Ciphertext tamper
    rx = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_UPLINK)
    tampered = bytearray(valid)
    tampered[P.UDP_ENC_HEADER_LEN + 10] ^= 0x80
    assert rx.decrypt(bytes(tampered)) is None

    # Tag tamper
    rx = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_UPLINK)
    tampered = bytearray(valid)
    tampered[-1] ^= 0x01
    assert rx.decrypt(bytes(tampered)) is None

    # Legacy cleartext packet rejected
    rx = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_UPLINK)
    assert rx.decrypt(struct.pack("!BBBBH", P.TYPE_MIC_AUDIO, 0, 80, 16, 1) + pcm) is None

    # Wrong direction rejected
    rx_wrong = C.DirectionalCipher(VEC_UPLINK_KEY, 0x01020304, P.DIR_DOWNLINK)
    assert rx_wrong.decrypt(valid) is None


def test_replay_protection():
    pcm = bytes(32)
    tx = C.DirectionalCipher(VEC_DOWNLINK_KEY, 0x55667788, P.DIR_DOWNLINK)
    rx = C.DirectionalCipher(VEC_DOWNLINK_KEY, 0x55667788, P.DIR_DOWNLINK)

    pkts = {
        c: tx.encrypt_with_counter(P.TYPE_SPK_AUDIO, 0, 0, 16, c, pcm)
        for c in (1, 2, 3, 4, 70)
    }

    assert rx.decrypt(pkts[3]) is not None
    assert rx.decrypt(pkts[2]) is not None
    assert rx.decrypt(pkts[2]) is None
    assert rx.decrypt(pkts[3]) is None

    # Forged high counter must not poison window
    forged = bytearray(pkts[4])
    struct.pack_into("!Q", forged, 10, 100000)
    assert rx.decrypt(bytes(forged)) is None

    assert rx.decrypt(pkts[1]) is not None
    assert rx.decrypt(pkts[70]) is not None
    assert rx.decrypt(pkts[4]) is None
