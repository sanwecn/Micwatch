"""AES-256-GCM packet framing, HKDF-SHA256 key derivation, handshake, and replay protection."""

from __future__ import annotations

import hashlib
import hmac
import os
import struct
from dataclasses import dataclass
from typing import Optional, Tuple

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import AESGCM

import protocol as P

_INFO_UPLINK = b"NOMI_AES256GCM_UPLINK_V1"
_INFO_DOWNLINK = b"NOMI_AES256GCM_DOWNLINK_V1"
_HS_INIT_LABEL = b"NOMI_HS_INIT"
_HS_RESP_LABEL = b"NOMI_HS_RESP"

_HEADER_STRUCT = struct.Struct("!BBBBBB I Q".replace(" ", ""))


def random_session_id() -> int:
    sid = struct.unpack("!I", os.urandom(4))[0]
    return sid if sid != 0 else 1


def hkdf_sha256(salt: bytes, ikm: bytes, info: bytes, length: int) -> bytes:
    """RFC 5869 HKDF-SHA256."""
    actual_salt = salt if salt else (b"\x00" * 32)
    prk = hmac.new(actual_salt, ikm, hashlib.sha256).digest()
    okm = bytearray()
    t = b""
    counter = 1
    while len(okm) < length:
        t = hmac.new(prk, t + info + bytes([counter]), hashlib.sha256).digest()
        okm.extend(t)
        counter += 1
    return bytes(okm[:length])


@dataclass(frozen=True)
class SessionKeys:
    session_id: int
    uplink_key: bytes
    downlink_key: bytes


def derive_session_keys(
    paired_key: bytes, session_id: int, watch_nonce: bytes, pc_nonce: bytes
) -> SessionKeys:
    if len(paired_key) != P.KEY_LEN:
        raise ValueError("paired_key must be 32 bytes")
    if len(watch_nonce) != P.NONCE_CHALLENGE_LEN or len(pc_nonce) != P.NONCE_CHALLENGE_LEN:
        raise ValueError("nonces must be 16 bytes")
    salt = watch_nonce + pc_nonce
    sid_bytes = struct.pack("!I", session_id)
    up_key = hkdf_sha256(salt, paired_key, _INFO_UPLINK + sid_bytes, P.KEY_LEN)
    down_key = hkdf_sha256(salt, paired_key, _INFO_DOWNLINK + sid_bytes, P.KEY_LEN)
    return SessionKeys(session_id=session_id, uplink_key=up_key, downlink_key=down_key)


def build_handshake_init(paired_key: bytes, session_id: int, watch_nonce: bytes) -> bytes:
    if len(paired_key) != P.KEY_LEN:
        raise ValueError("paired_key must be 32 bytes")
    if len(watch_nonce) != P.NONCE_CHALLENGE_LEN:
        raise ValueError("watch_nonce must be 16 bytes")
    prefix = struct.pack("!BBI", P.CRYPTO_VERSION_V1, P.TYPE_HANDSHAKE_INIT, session_id) + watch_nonce
    mac = hmac.new(paired_key, _HS_INIT_LABEL + prefix, hashlib.sha256).digest()
    return prefix + mac


def accept_handshake_init(
    paired_key: bytes, init_packet: bytes, pc_nonce: Optional[bytes] = None
) -> Optional[Tuple[bytes, SessionKeys]]:
    if len(paired_key) != P.KEY_LEN or len(init_packet) != P.HANDSHAKE_PACKET_LEN:
        return None
    if init_packet[0] != P.CRYPTO_VERSION_V1 or init_packet[1] != P.TYPE_HANDSHAKE_INIT:
        return None
    session_id = struct.unpack("!I", init_packet[2:6])[0]
    if session_id == 0:
        return None
    expected_mac = hmac.new(paired_key, _HS_INIT_LABEL + init_packet[:22], hashlib.sha256).digest()
    if not hmac.compare_digest(expected_mac, init_packet[22:54]):
        return None

    watch_nonce = init_packet[6:22]
    actual_pc_nonce = pc_nonce if pc_nonce is not None else os.urandom(P.NONCE_CHALLENGE_LEN)
    resp_prefix = struct.pack("!BBI", P.CRYPTO_VERSION_V1, P.TYPE_HANDSHAKE_RESP, session_id)
    resp_mac = hmac.new(
        paired_key, _HS_RESP_LABEL + resp_prefix + watch_nonce + actual_pc_nonce, hashlib.sha256
    ).digest()
    resp_pkt = resp_prefix + actual_pc_nonce + resp_mac
    keys = derive_session_keys(paired_key, session_id, watch_nonce, actual_pc_nonce)
    return resp_pkt, keys


def verify_handshake_resp(
    paired_key: bytes, expected_session_id: int, watch_nonce: bytes, resp_packet: bytes
) -> Optional[SessionKeys]:
    if len(paired_key) != P.KEY_LEN or len(resp_packet) != P.HANDSHAKE_PACKET_LEN:
        return None
    if resp_packet[0] != P.CRYPTO_VERSION_V1 or resp_packet[1] != P.TYPE_HANDSHAKE_RESP:
        return None
    session_id = struct.unpack("!I", resp_packet[2:6])[0]
    if session_id == 0 or session_id != expected_session_id:
        return None
    pc_nonce = resp_packet[6:22]
    expected_mac = hmac.new(
        paired_key, _HS_RESP_LABEL + resp_packet[:6] + watch_nonce + pc_nonce, hashlib.sha256
    ).digest()
    if not hmac.compare_digest(expected_mac, resp_packet[22:54]):
        return None
    return derive_session_keys(paired_key, session_id, watch_nonce, pc_nonce)


class ReplayWindow:
    """64-packet sliding-window replay detector."""

    def __init__(self) -> None:
        self._max_counter = 0
        self._window_bits = 0

    def reset(self) -> None:
        self._max_counter = 0
        self._window_bits = 0

    def is_acceptable(self, counter: int) -> bool:
        if counter <= 0 or counter >= P.MAX_PACKET_COUNTER:
            return False
        if counter > self._max_counter:
            return True
        delta = self._max_counter - counter
        if delta >= 64:
            return False
        return (self._window_bits & (1 << delta)) == 0

    def accept(self, counter: int) -> None:
        if counter <= 0 or counter >= P.MAX_PACKET_COUNTER:
            return
        if counter > self._max_counter:
            shift = counter - self._max_counter
            if shift >= 64:
                self._window_bits = 1
            else:
                self._window_bits = ((self._window_bits << shift) & ((1 << 64) - 1)) | 1
            self._max_counter = counter
        else:
            delta = self._max_counter - counter
            if delta < 64:
                self._window_bits |= 1 << delta


def _build_nonce(direction: int, session_id: int, counter: int) -> bytes:
    return (
        struct.pack("!BI", direction, session_id)
        + counter.to_bytes(8, "big")[1:]  # low 56 bits big-endian
    )


class DirectionalCipher:
    """Single-direction AES-256-GCM packet cipher using cryptography.hazmat AESGCM."""

    def __init__(self, key: bytes, session_id: int, direction: int) -> None:
        if len(key) != P.KEY_LEN:
            raise ValueError("AES-256 key must be 32 bytes")
        if session_id == 0:
            raise ValueError("session_id must be non-zero")
        self._aead = AESGCM(key)
        self._session_id = session_id
        self._direction = direction
        self._tx_counter = 0
        self._replay = ReplayWindow()

    @property
    def session_id(self) -> int:
        return self._session_id

    @property
    def needs_rekey(self) -> bool:
        return self._tx_counter >= P.MAX_PACKET_COUNTER - 1

    def encrypt(
        self, pkt_type: int, flags: int, battery: int, sr_khz: int, plaintext: bytes = b""
    ) -> Optional[bytes]:
        if self._tx_counter >= P.MAX_PACKET_COUNTER - 1:
            return None
        self._tx_counter += 1
        return self.encrypt_with_counter(pkt_type, flags, battery, sr_khz, self._tx_counter, plaintext)

    def encrypt_with_counter(
        self,
        pkt_type: int,
        flags: int,
        battery: int,
        sr_khz: int,
        counter: int,
        plaintext: bytes = b"",
    ) -> Optional[bytes]:
        if counter <= 0 or counter >= P.MAX_PACKET_COUNTER:
            return None
        header = _HEADER_STRUCT.pack(
            P.CRYPTO_VERSION_V1, pkt_type, flags, battery, sr_khz, 0, self._session_id, counter
        )
        nonce = _build_nonce(self._direction, self._session_id, counter)
        ct_and_tag = self._aead.encrypt(nonce, plaintext, header)
        return header + ct_and_tag

    def decrypt(self, packet: bytes) -> Optional[Tuple[int, int, int, int, int, bytes]]:
        """Verify header, replay window, and GCM tag; return (type, flags, battery, sr_khz, counter, plaintext)."""
        if len(packet) < P.UDP_ENC_HEADER_LEN + P.GCM_TAG_LEN:
            return None
        version, pkt_type, flags, battery, sr_khz, reserved, sid, counter = _HEADER_STRUCT.unpack_from(
            packet, 0
        )
        if version != P.CRYPTO_VERSION_V1 or reserved != 0 or sid != self._session_id:
            return None
        if not self._replay.is_acceptable(counter):
            return None

        aad = packet[: P.UDP_ENC_HEADER_LEN]
        nonce = _build_nonce(self._direction, self._session_id, counter)
        try:
            plaintext = self._aead.decrypt(nonce, packet[P.UDP_ENC_HEADER_LEN :], aad)
        except InvalidTag:
            return None

        self._replay.accept(counter)
        return pkt_type, flags, battery, sr_khz, counter, plaintext


def load_or_create_paired_key(path: str) -> bytes:
    """Load 32-byte paired key from hex file, or generate and save a fresh one."""
    try:
        with open(path, "r", encoding="utf-8") as f:
            raw = bytes.fromhex(f.read().strip())
            if len(raw) == P.KEY_LEN:
                return raw
    except Exception:
        pass
    key = os.urandom(P.KEY_LEN)
    try:
        os.makedirs(os.path.dirname(path), exist_ok=True)
        with open(path, "w", encoding="utf-8") as f:
            f.write(key.hex())
    except Exception:
        pass
    return key
