"""Standard cryptography-based Wi-Fi UDP authentication and AEAD framing.

Matches watch-app WifiCrypto.java and pc-companion-native wifi_crypto.hpp byte-for-byte.
"""

from __future__ import annotations

import ctypes
from dataclasses import dataclass
import hashlib
import hmac
import os
import struct
from typing import Optional, Tuple

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.ciphers.aead import AESGCM
from cryptography.hazmat.primitives.kdf.hkdf import HKDF

import protocol as P

DISC_DOMAIN = "NOMI_DISC_V1|"
HS1_DOMAIN = b"NOMI_HS1_V1"
HS2_DOMAIN = b"NOMI_HS2_V1"
HS3_DOMAIN = b"NOMI_HS3_V1"
HKDF_INFO_PREFIX = b"NOMI_WIFI_AEAD_V1"


@dataclass
class WifiSessionKeys:
    watch_to_pc_key: bytes  # 16 bytes AES-128
    pc_to_watch_key: bytes  # 16 bytes AES-128
    hs_auth_key: bytes      # 32 bytes HMAC-SHA256


def hmac_sha256(key: bytes, data: bytes) -> bytes:
    return hmac.new(key, data, hashlib.sha256).digest()


def derive_session_keys(
    psk: bytes, session_id: int, watch_nonce: bytes, pc_nonce: bytes
) -> WifiSessionKeys:
    if (
        len(psk) != P.WIFI_PSK_LEN
        or len(watch_nonce) != P.WIFI_NONCE_LEN
        or len(pc_nonce) != P.WIFI_NONCE_LEN
    ):
        raise ValueError("Invalid HKDF input lengths")
    salt = watch_nonce + pc_nonce
    info = HKDF_INFO_PREFIX + struct.pack("!I", session_id & 0xFFFFFFFF)
    hkdf = HKDF(
        algorithm=hashes.SHA256(),
        length=64,
        salt=salt,
        info=info,
    )
    okm = hkdf.derive(psk)
    return WifiSessionKeys(
        watch_to_pc_key=okm[:16],
        pc_to_watch_key=okm[16:32],
        hs_auth_key=okm[32:64],
    )


# ==================== WINDOWS DPAPI PSK STORAGE ====================


class _DataBlob(ctypes.Structure):
    _fields_ = [("cbData", ctypes.c_uint32), ("pbData", ctypes.POINTER(ctypes.c_char))]


def _psk_file_path() -> str:
    base = os.environ.get("APPDATA") or os.path.expanduser("~")
    d = os.path.join(base, "NomiWatchMic")
    os.makedirs(d, exist_ok=True)
    return os.path.join(d, "wifi_psk.bin")


def save_wifi_psk_dpapi(psk: bytes, path: Optional[str] = None) -> bool:
    if len(psk) != P.WIFI_PSK_LEN or os.name != "nt":
        return False
    target = path or _psk_file_path()
    try:
        crypt32 = ctypes.windll.crypt32
        kernel32 = ctypes.windll.kernel32
        in_buf = ctypes.create_string_buffer(psk, len(psk))
        in_blob = _DataBlob(len(psk), in_buf)
        out_blob = _DataBlob()
        # CRYPTPROTECT_UI_FORBIDDEN = 0x1
        ok = crypt32.CryptProtectData(
            ctypes.byref(in_blob),
            "NomiWatchMicWifiPsk",
            None,
            None,
            None,
            0x1,
            ctypes.byref(out_blob),
        )
        if not ok:
            return False
        try:
            enc = ctypes.string_at(out_blob.pbData, out_blob.cbData)
            with open(target, "wb") as f:
                f.write(enc)
            return True
        finally:
            kernel32.LocalFree(out_blob.pbData)
    except Exception:
        return False


def load_wifi_psk_dpapi(path: Optional[str] = None) -> Optional[bytes]:
    if os.name != "nt":
        return None
    target = path or _psk_file_path()
    if not os.path.isfile(target):
        return None
    try:
        with open(target, "rb") as f:
            enc = f.read()
        if not enc or len(enc) > 8192:
            return None
        crypt32 = ctypes.windll.crypt32
        kernel32 = ctypes.windll.kernel32
        in_buf = ctypes.create_string_buffer(enc, len(enc))
        in_blob = _DataBlob(len(enc), in_buf)
        out_blob = _DataBlob()
        ok = crypt32.CryptUnprotectData(
            ctypes.byref(in_blob),
            None,
            None,
            None,
            None,
            0x1,
            ctypes.byref(out_blob),
        )
        if not ok:
            return None
        try:
            raw = ctypes.string_at(out_blob.pbData, out_blob.cbData)
            return raw if len(raw) == P.WIFI_PSK_LEN else None
        finally:
            kernel32.LocalFree(out_blob.pbData)
    except Exception:
        return None


# ==================== AUTHENTICATED DISCOVERY ====================


def build_authenticated_discovery(psk: bytes, body_without_nonce: str) -> bytes:
    nonce = os.urandom(P.WIFI_NONCE_LEN)
    msg = f"{body_without_nonce}:{nonce.hex()}"
    tag = hmac_sha256(psk, (DISC_DOMAIN + msg).encode("utf-8"))
    return f"{msg}:{tag.hex()}".encode("utf-8")


def verify_authenticated_discovery(
    psk: Optional[bytes], message: str, expected_prefix: str
) -> bool:
    if not psk or len(psk) != P.WIFI_PSK_LEN or not message.startswith(expected_prefix):
        return False
    last_colon = message.rfind(":")
    if last_colon <= len(expected_prefix):
        return False
    tag_hex = message[last_colon + 1 :]
    if len(tag_hex) != P.WIFI_MAC_LEN * 2:
        return False
    msg_without_tag = message[:last_colon]
    nonce_colon = msg_without_tag.rfind(":")
    if nonce_colon < len(expected_prefix) - 1:
        return False
    nonce_hex = msg_without_tag[nonce_colon + 1 :]
    if len(nonce_hex) != P.WIFI_NONCE_LEN * 2:
        return False
    try:
        bytes.fromhex(nonce_hex)
        provided_tag = bytes.fromhex(tag_hex)
    except ValueError:
        return False
    expected_tag = hmac_sha256(psk, (DISC_DOMAIN + msg_without_tag).encode("utf-8"))
    return hmac.compare_digest(expected_tag, provided_tag)


# ==================== 3-MESSAGE HANDSHAKE ====================


def verify_hs_init(psk: bytes, pkt: bytes) -> Optional[Tuple[int, bytes]]:
    if len(pkt) != P.WIFI_HS_INIT_LEN:
        return None
    if pkt[0] != P.TYPE_HS_INIT or pkt[1] != P.WIFI_PROTO_VERSION:
        return None
    session_id = struct.unpack("!I", pkt[2:6])[0]
    if session_id == 0:
        return None
    watch_nonce = pkt[6:22]
    provided_mac = pkt[22:54]
    expected_mac = hmac_sha256(psk, HS1_DOMAIN + pkt[1:22])
    if not hmac.compare_digest(expected_mac, provided_mac):
        return None
    return session_id, watch_nonce


def build_hs_resp(
    hs_auth_key: bytes, session_id: int, watch_nonce: bytes, pc_nonce: bytes
) -> bytes:
    header = struct.pack("!BBI", P.TYPE_HS_RESP, P.WIFI_PROTO_VERSION, session_id & 0xFFFFFFFF)
    body = header[1:] + watch_nonce + pc_nonce
    mac2 = hmac_sha256(hs_auth_key, HS2_DOMAIN + body)
    return header + watch_nonce + pc_nonce + mac2


def verify_hs_fin(
    hs_auth_key: bytes,
    expected_session_id: int,
    watch_nonce: bytes,
    pc_nonce: bytes,
    pkt: bytes,
) -> bool:
    if len(pkt) != P.WIFI_HS_FIN_LEN:
        return False
    if pkt[0] != P.TYPE_HS_FIN or pkt[1] != P.WIFI_PROTO_VERSION:
        return False
    session_id = struct.unpack("!I", pkt[2:6])[0]
    if session_id == 0 or session_id != expected_session_id:
        return False
    expected_mac = hmac_sha256(hs_auth_key, HS3_DOMAIN + pkt[1:6] + watch_nonce + pc_nonce)
    return hmac.compare_digest(expected_mac, pkt[6:38])


# ==================== AEAD PACKET SEAL / OPEN ====================


def seal_aead_packet(
    key: bytes,
    session_id: int,
    counter: int,
    pkt_type: int,
    flags: int,
    battery: int,
    sr_khz: int,
    plaintext: bytes = b"",
) -> bytes:
    if session_id == 0 or counter == 0:
        raise ValueError("session_id and counter must be non-zero")
    header = struct.pack(
        "!BBBBIQ",
        pkt_type & 0xFF,
        flags & 0xFF,
        battery & 0xFF,
        sr_khz & 0xFF,
        session_id & 0xFFFFFFFF,
        counter & 0xFFFFFFFFFFFFFFFF,
    )
    nonce = struct.pack("!IQ", session_id & 0xFFFFFFFF, counter & 0xFFFFFFFFFFFFFFFF)
    ct_and_tag = AESGCM(key).encrypt(nonce, plaintext, header)
    return header + ct_and_tag


def open_aead_packet(
    key: bytes, pkt: bytes
) -> Optional[Tuple[int, int, int, int, int, int, bytes]]:
    """Decrypts and verifies an AEAD packet.

    Returns (pkt_type, flags, battery, sr_khz, session_id, counter, plaintext)
    or None on authentication failure.
    """
    if len(pkt) < P.WIFI_AEAD_MIN_PACKET_LEN:
        return None
    header = pkt[: P.WIFI_AEAD_HEADER_LEN]
    pkt_type, flags, battery, sr_khz, session_id, counter = struct.unpack(
        "!BBBBIQ", header
    )
    if session_id == 0 or counter == 0:
        return None
    nonce = struct.pack("!IQ", session_id, counter)
    try:
        plaintext = AESGCM(key).decrypt(nonce, pkt[P.WIFI_AEAD_HEADER_LEN :], header)
    except InvalidTag:
        return None
    return pkt_type, flags, battery, sr_khz, session_id, counter, plaintext


# ==================== 64-PACKET SLIDING REPLAY WINDOW ====================


class ReplayWindow:
    def __init__(self, size: int = P.WIFI_REPLAY_WINDOW_SIZE):
        self._size = size
        self._mask = (1 << size) - 1
        self._max_counter = 0
        self._bitmap = 0

    def reset(self) -> None:
        self._max_counter = 0
        self._bitmap = 0

    def check(self, counter: int) -> bool:
        if counter <= 0:
            return False
        if self._max_counter == 0:
            return True
        if counter > self._max_counter:
            return True
        diff = self._max_counter - counter
        if diff >= self._size:
            return False
        return (self._bitmap & (1 << diff)) == 0

    def accept(self, counter: int) -> None:
        if self._max_counter == 0:
            self._max_counter = counter
            self._bitmap = 1
            return
        if counter > self._max_counter:
            shift = counter - self._max_counter
            if shift >= self._size:
                self._bitmap = 1
            else:
                self._bitmap = ((self._bitmap << shift) | 1) & self._mask
            self._max_counter = counter
        else:
            diff = self._max_counter - counter
            if diff < self._size:
                self._bitmap |= 1 << diff
