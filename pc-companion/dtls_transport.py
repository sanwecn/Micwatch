"""DTLS 1.2 PSK transport, Windows DPAPI PSK storage, and HMAC-SHA256 discovery auth."""

from __future__ import annotations

import ctypes
import ctypes.util
import hashlib
import hmac
import os
import secrets
import socket
import ssl
import sys
import threading
import time
from typing import Optional, Tuple

import protocol as P


# ==================== PSK STORAGE (WINDOWS DPAPI) ====================


def _psk_file_path() -> str:
    base = os.environ.get("APPDATA") or os.path.expanduser("~")
    d = os.path.join(base, "NomiWatchMic")
    os.makedirs(d, exist_ok=True)
    return os.path.join(d, "wifi_psk.dpapi")


if sys.platform == "win32":
    class _DATA_BLOB(ctypes.Structure):
        _fields_ = [
            ("cbData", ctypes.c_uint32),
            ("pbData", ctypes.POINTER(ctypes.c_char)),
        ]

    _CRYPTPROTECT_UI_FORBIDDEN = 0x01
    _crypt32 = ctypes.windll.crypt32
    _kernel32 = ctypes.windll.kernel32
    _kernel32.LocalFree.argtypes = [ctypes.c_void_p]
    _kernel32.LocalFree.restype = ctypes.c_void_p

    def _dpapi_protect(data: bytes) -> bytes:
        buf = ctypes.create_string_buffer(data, len(data))
        in_blob = _DATA_BLOB(len(data), buf)
        out_blob = _DATA_BLOB()
        ok = _crypt32.CryptProtectData(
            ctypes.byref(in_blob),
            "NomiWatchMic Wi-Fi PSK",
            None,
            None,
            None,
            _CRYPTPROTECT_UI_FORBIDDEN,
            ctypes.byref(out_blob),
        )
        if not ok:
            raise OSError("CryptProtectData failed")
        try:
            return ctypes.string_at(out_blob.pbData, out_blob.cbData)
        finally:
            _kernel32.LocalFree(out_blob.pbData)

    def _dpapi_unprotect(data: bytes) -> bytes:
        buf = ctypes.create_string_buffer(data, len(data))
        in_blob = _DATA_BLOB(len(data), buf)
        out_blob = _DATA_BLOB()
        ok = _crypt32.CryptUnprotectData(
            ctypes.byref(in_blob),
            None,
            None,
            None,
            None,
            _CRYPTPROTECT_UI_FORBIDDEN,
            ctypes.byref(out_blob),
        )
        if not ok:
            raise OSError("CryptUnprotectData failed")
        try:
            return ctypes.string_at(out_blob.pbData, out_blob.cbData)
        finally:
            _kernel32.LocalFree(out_blob.pbData)
else:
    def _dpapi_protect(data: bytes) -> bytes:
        return data

    def _dpapi_unprotect(data: bytes) -> bytes:
        return data


def load_wifi_psk(path: Optional[str] = None) -> Optional[bytes]:
    """Load the persisted 256-bit Wi-Fi PSK (DPAPI-protected on Windows)."""
    target = path or _psk_file_path()
    if not os.path.isfile(target):
        return None
    try:
        with open(target, "rb") as f:
            raw = f.read()
        if not raw:
            return None
        psk = _dpapi_unprotect(raw)
        return psk if len(psk) == P.PSK_LENGTH else None
    except Exception:
        return None


def save_wifi_psk(psk: bytes, path: Optional[str] = None) -> None:
    """Persist a 256-bit Wi-Fi PSK (DPAPI-protected on Windows)."""
    if len(psk) != P.PSK_LENGTH:
        raise ValueError(f"PSK must be {P.PSK_LENGTH} bytes")
    target = path or _psk_file_path()
    os.makedirs(os.path.dirname(target) or ".", exist_ok=True)
    protected = _dpapi_protect(psk)
    tmp = target + ".tmp"
    with open(tmp, "wb") as f:
        f.write(protected)
    if sys.platform != "win32":
        try:
            os.chmod(tmp, 0o600)
        except OSError:
            pass
    os.replace(tmp, target)


def ensure_wifi_psk(path: Optional[str] = None) -> bytes:
    """Load existing PSK or generate and persist a fresh 256-bit random PSK."""
    existing = load_wifi_psk(path)
    if existing is not None:
        return existing
    fresh = secrets.token_bytes(P.PSK_LENGTH)
    save_wifi_psk(fresh, path)
    return fresh


# ==================== HMAC-SHA256 DISCOVERY AUTHENTICATION ====================


def build_signed_beacon(prefix: str, payload: str, psk: bytes) -> bytes:
    """Build an HMAC-SHA256 authenticated discovery beacon: <prefix><payload>:<nonce>:<mac_hex>."""
    if not psk or len(psk) != P.PSK_LENGTH:
        raise ValueError("Valid 256-bit PSK required for discovery beacons")
    nonce_hex = secrets.token_hex(8)
    body = f"{prefix}{payload}:{nonce_hex}"
    mac_hex = hmac.new(psk, body.encode("utf-8"), hashlib.sha256).hexdigest()
    return f"{body}:{mac_hex}".encode("utf-8")


def verify_signed_beacon(data: bytes, expected_prefix: str, psk: Optional[bytes]) -> Optional[str]:
    """
    Verify an HMAC-SHA256 signed discovery beacon in constant time.
    Returns the authenticated body (without trailing :<mac_hex>) on success, or None.
    """
    if not psk or len(psk) != P.PSK_LENGTH or not data:
        return None
    try:
        text = data.decode("utf-8")
    except UnicodeDecodeError:
        return None
    sep = text.rfind(":")
    if sep <= 0:
        return None
    body = text[:sep]
    mac_hex = text[sep + 1 :]
    if len(mac_hex) != 64 or not body.startswith(expected_prefix):
        return None
    try:
        provided_mac = bytes.fromhex(mac_hex)
    except ValueError:
        return None
    expected_mac = hmac.new(psk, body.encode("utf-8"), hashlib.sha256).digest()
    if not hmac.compare_digest(provided_mac, expected_mac):
        return None
    return body


# ==================== OPENSSL DTLS 1.2 PSK BINDINGS ====================


_SSL_ERROR_NONE = 0
_SSL_ERROR_SSL = 1
_SSL_ERROR_WANT_READ = 2
_SSL_ERROR_WANT_WRITE = 3
_SSL_ERROR_ZERO_RETURN = 6

_DTLS1_2_VERSION = 0xFEFD
_SSL_CTRL_SET_MIN_PROTO_VERSION = 123
_SSL_CTRL_SET_MAX_PROTO_VERSION = 124
_SSL_CTRL_OPTIONS = 32
_SSL_OP_NO_QUERY_MTU = 0x00001000
_SSL_CTRL_SET_MTU = 17  # DTLS_CTRL_SET_LINK_MTU / SSL_CTRL_SET_MTU

_PSK_SERVER_CB = ctypes.CFUNCTYPE(
    ctypes.c_uint,
    ctypes.c_void_p,
    ctypes.c_char_p,
    ctypes.POINTER(ctypes.c_ubyte),
    ctypes.c_uint,
)

_PSK_CLIENT_CB = ctypes.CFUNCTYPE(
    ctypes.c_uint,
    ctypes.c_void_p,
    ctypes.c_char_p,
    ctypes.c_void_p,
    ctypes.c_uint,
    ctypes.c_void_p,
    ctypes.c_uint,
)


def _load_libssl() -> ctypes.CDLL:
    candidates = []
    if sys.platform == "win32":
        ssl_dir = os.path.dirname(getattr(ssl._ssl, "__file__", "") or "")
        for name in ("libssl-3-x64.dll", "libssl-3.dll", "libssl-1_1-x64.dll", "libssl-1_1.dll"):
            if ssl_dir:
                candidates.append(os.path.join(ssl_dir, name))
            candidates.append(name)
    else:
        found = ctypes.util.find_library("ssl")
        if found:
            candidates.append(found)
        candidates.extend(("libssl.so.3", "libssl.so.1.1", "libssl.dylib"))

    last_err: Optional[Exception] = None
    for cand in candidates:
        try:
            lib = ctypes.CDLL(cand)
            if hasattr(lib, "DTLS_server_method") and hasattr(lib, "SSL_CTX_set_psk_server_callback"):
                _configure_libssl(lib)
                return lib
        except OSError as e:
            last_err = e
    raise RuntimeError(f"Unable to load OpenSSL libssl with DTLS-PSK support: {last_err}")


def _configure_libssl(lib: ctypes.CDLL) -> None:
    lib.DTLS_server_method.argtypes = []
    lib.DTLS_server_method.restype = ctypes.c_void_p

    lib.DTLS_client_method.argtypes = []
    lib.DTLS_client_method.restype = ctypes.c_void_p

    lib.SSL_CTX_new.argtypes = [ctypes.c_void_p]
    lib.SSL_CTX_new.restype = ctypes.c_void_p

    lib.SSL_CTX_free.argtypes = [ctypes.c_void_p]
    lib.SSL_CTX_free.restype = None

    lib.SSL_CTX_set_cipher_list.argtypes = [ctypes.c_void_p, ctypes.c_char_p]
    lib.SSL_CTX_set_cipher_list.restype = ctypes.c_int

    lib.SSL_CTX_ctrl.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_long, ctypes.c_void_p]
    lib.SSL_CTX_ctrl.restype = ctypes.c_long

    lib.SSL_CTX_set_psk_server_callback.argtypes = [ctypes.c_void_p, _PSK_SERVER_CB]
    lib.SSL_CTX_set_psk_server_callback.restype = None

    lib.SSL_CTX_set_psk_client_callback.argtypes = [ctypes.c_void_p, _PSK_CLIENT_CB]
    lib.SSL_CTX_set_psk_client_callback.restype = None

    lib.SSL_new.argtypes = [ctypes.c_void_p]
    lib.SSL_new.restype = ctypes.c_void_p

    lib.SSL_free.argtypes = [ctypes.c_void_p]
    lib.SSL_free.restype = None

    lib.SSL_set_accept_state.argtypes = [ctypes.c_void_p]
    lib.SSL_set_accept_state.restype = None

    lib.SSL_set_connect_state.argtypes = [ctypes.c_void_p]
    lib.SSL_set_connect_state.restype = None

    lib.SSL_set_bio.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_void_p]
    lib.SSL_set_bio.restype = None

    lib.SSL_ctrl.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_long, ctypes.c_void_p]
    lib.SSL_ctrl.restype = ctypes.c_long

    lib.SSL_do_handshake.argtypes = [ctypes.c_void_p]
    lib.SSL_do_handshake.restype = ctypes.c_int

    lib.SSL_is_init_finished.argtypes = [ctypes.c_void_p]
    lib.SSL_is_init_finished.restype = ctypes.c_int

    lib.SSL_read.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
    lib.SSL_read.restype = ctypes.c_int

    lib.SSL_write.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
    lib.SSL_write.restype = ctypes.c_int

    lib.SSL_shutdown.argtypes = [ctypes.c_void_p]
    lib.SSL_shutdown.restype = ctypes.c_int

    lib.SSL_get_error.argtypes = [ctypes.c_void_p, ctypes.c_int]
    lib.SSL_get_error.restype = ctypes.c_int

    lib.BIO_s_mem.argtypes = []
    lib.BIO_s_mem.restype = ctypes.c_void_p

    lib.BIO_new.argtypes = [ctypes.c_void_p]
    lib.BIO_new.restype = ctypes.c_void_p

    lib.BIO_write.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
    lib.BIO_write.restype = ctypes.c_int

    lib.BIO_read.argtypes = [ctypes.c_void_p, ctypes.c_void_p, ctypes.c_int]
    lib.BIO_read.restype = ctypes.c_int

    lib.BIO_ctrl_pending.argtypes = [ctypes.c_void_p]
    lib.BIO_ctrl_pending.restype = ctypes.c_size_t


_LIBSSL: Optional[ctypes.CDLL] = None
_LIBSSL_LOCK = threading.Lock()


def _get_libssl() -> ctypes.CDLL:
    global _LIBSSL
    with _LIBSSL_LOCK:
        if _LIBSSL is None:
            _LIBSSL = _load_libssl()
        return _LIBSSL


class DtlsPskServer:
    """Single-peer bidirectional DTLS 1.2 PSK server over one UDP socket (port 19679)."""

    CIPHER_LIST = b"PSK-AES256-GCM-SHA384:PSK-AES128-GCM-SHA256"

    def __init__(self, sock: socket.socket, psk: bytes, identity: bytes = P.DTLS_PSK_IDENTITY):
        if len(psk) != P.PSK_LENGTH:
            raise ValueError(f"PSK must be {P.PSK_LENGTH} bytes")
        self._lib = _get_libssl()
        self._sock = sock
        self._psk = bytes(psk)
        self._identity = bytes(identity)
        self._lock = threading.Lock()

        self._ctx = self._lib.SSL_CTX_new(self._lib.DTLS_server_method())
        if not self._ctx:
            raise RuntimeError("SSL_CTX_new(DTLS_server_method) failed")

        self._lib.SSL_CTX_ctrl(self._ctx, _SSL_CTRL_SET_MIN_PROTO_VERSION, _DTLS1_2_VERSION, None)
        self._lib.SSL_CTX_ctrl(self._ctx, _SSL_CTRL_SET_MAX_PROTO_VERSION, _DTLS1_2_VERSION, None)
        if self._lib.SSL_CTX_set_cipher_list(self._ctx, self.CIPHER_LIST) != 1:
            self._lib.SSL_CTX_free(self._ctx)
            self._ctx = None
            raise RuntimeError("SSL_CTX_set_cipher_list failed for DTLS-PSK")

        def _psk_cb(_ssl, client_id, psk_out, max_psk_len):
            if client_id is None or not hmac.compare_digest(client_id, self._identity):
                return 0
            if max_psk_len < len(self._psk):
                return 0
            ctypes.memmove(psk_out, self._psk, len(self._psk))
            return len(self._psk)

        self._psk_cb_ref = _PSK_SERVER_CB(_psk_cb)
        self._lib.SSL_CTX_set_psk_server_callback(self._ctx, self._psk_cb_ref)

        self._ssl = None
        self._rbio = None
        self._wbio = None
        self._peer_addr: Optional[Tuple[str, int]] = None
        self._handshake_done = False
        self._closed = False
        self._rx_buf = ctypes.create_string_buffer(4096)
        self._tx_buf = ctypes.create_string_buffer(4096)

    @property
    def is_established(self) -> bool:
        with self._lock:
            return self._handshake_done and self._peer_addr is not None and not self._closed

    @property
    def peer_addr(self) -> Optional[Tuple[str, int]]:
        with self._lock:
            return self._peer_addr if self._handshake_done else None

    def _reset_session_unlocked(self) -> None:
        if self._ssl:
            self._lib.SSL_free(self._ssl)
            self._ssl = None
        self._rbio = None
        self._wbio = None
        self._peer_addr = None
        self._handshake_done = False

    def _start_session_unlocked(self, addr: Tuple[str, int]) -> None:
        self._reset_session_unlocked()
        ssl_obj = self._lib.SSL_new(self._ctx)
        if not ssl_obj:
            raise RuntimeError("SSL_new failed")
        rbio = self._lib.BIO_new(self._lib.BIO_s_mem())
        wbio = self._lib.BIO_new(self._lib.BIO_s_mem())
        self._lib.SSL_set_bio(ssl_obj, rbio, wbio)
        self._lib.SSL_set_accept_state(ssl_obj)
        self._lib.SSL_ctrl(ssl_obj, _SSL_CTRL_OPTIONS, _SSL_OP_NO_QUERY_MTU, None)
        self._lib.SSL_ctrl(ssl_obj, _SSL_CTRL_SET_MTU, P.DTLS_MTU, None)
        self._ssl = ssl_obj
        self._rbio = rbio
        self._wbio = wbio
        self._peer_addr = addr
        self._handshake_done = False

    def _flush_wbio_unlocked(self, addr: Optional[Tuple[str, int]]) -> None:
        if not self._wbio or not addr:
            return
        while True:
            pending = self._lib.BIO_ctrl_pending(self._wbio)
            if pending <= 0:
                break
            n = self._lib.BIO_read(self._wbio, self._tx_buf, min(int(pending), len(self._tx_buf)))
            if n <= 0:
                break
            try:
                self._sock.sendto(self._tx_buf.raw[:n], addr)
            except OSError:
                break

    def reset_session(self) -> None:
        with self._lock:
            if self._ssl and self._peer_addr:
                try:
                    self._lib.SSL_shutdown(self._ssl)
                    self._flush_wbio_unlocked(self._peer_addr)
                except Exception:
                    pass
            self._reset_session_unlocked()

    def process_datagram(self, data: bytes, addr: Tuple[str, int]) -> Tuple[Optional[bytes], bool]:
        """
        Feed an incoming UDP datagram into the DTLS server state machine.
        Returns (plaintext_or_None, handshake_just_completed).
        Plaintext UDP packets or packets from unauthorized peers are dropped.
        """
        if not data:
            return None, False

        with self._lock:
            if self._closed or not self._ctx:
                return None, False

            if self._handshake_done:
                if addr != self._peer_addr:
                    # Strictly ignore packets from any non-authenticated peer while session is active
                    return None, False
            else:
                if self._ssl is None or self._peer_addr != addr:
                    # Only initiate a DTLS handshake on a plausible DTLS handshake record (ContentType=22)
                    if data[0] != 22:
                        return None, False
                    self._start_session_unlocked(addr)

            self._lib.BIO_write(self._rbio, data, len(data))

            if not self._handshake_done:
                rc = self._lib.SSL_do_handshake(self._ssl)
                self._flush_wbio_unlocked(self._peer_addr)
                if rc == 1 and self._lib.SSL_is_init_finished(self._ssl) == 1:
                    self._handshake_done = True
                    return None, True
                err = self._lib.SSL_get_error(self._ssl, rc)
                if err in (_SSL_ERROR_WANT_READ, _SSL_ERROR_WANT_WRITE):
                    return None, False
                # Handshake failed (e.g., mismatched PSK or invalid record): clean reset
                self._reset_session_unlocked()
                return None, False

            n = self._lib.SSL_read(self._ssl, self._rx_buf, len(self._rx_buf))
            self._flush_wbio_unlocked(self._peer_addr)
            if n > 0:
                return self._rx_buf.raw[:n], False
            err = self._lib.SSL_get_error(self._ssl, n)
            if err in (_SSL_ERROR_WANT_READ, _SSL_ERROR_WANT_WRITE):
                return None, False
            if err == _SSL_ERROR_ZERO_RETURN:
                self._reset_session_unlocked()
            return None, False

    def send(self, plaintext: bytes) -> bool:
        """Encrypt and send a single application frame over the established DTLS session."""
        if not plaintext:
            return False
        with self._lock:
            if self._closed or not self._handshake_done or not self._ssl or not self._peer_addr:
                return False
            rc = self._lib.SSL_write(self._ssl, plaintext, len(plaintext))
            self._flush_wbio_unlocked(self._peer_addr)
            if rc > 0:
                return True
            err = self._lib.SSL_get_error(self._ssl, rc)
            if err not in (_SSL_ERROR_WANT_READ, _SSL_ERROR_WANT_WRITE):
                self._reset_session_unlocked()
            return False

    def close(self) -> None:
        with self._lock:
            if self._closed:
                return
            self._closed = True
            if self._ssl and self._peer_addr:
                try:
                    self._lib.SSL_shutdown(self._ssl)
                    self._flush_wbio_unlocked(self._peer_addr)
                except Exception:
                    pass
            self._reset_session_unlocked()
            if self._ctx:
                self._lib.SSL_CTX_free(self._ctx)
                self._ctx = None


class DtlsPskClient:
    """Bidirectional DTLS 1.2 PSK client over a connected UDP socket (used for testing/interoperability)."""

    CIPHER_LIST = b"PSK-AES256-GCM-SHA384:PSK-AES128-GCM-SHA256"

    def __init__(self, sock: socket.socket, server_addr: Tuple[str, int], psk: bytes, identity: bytes = P.DTLS_PSK_IDENTITY):
        if len(psk) != P.PSK_LENGTH:
            raise ValueError(f"PSK must be {P.PSK_LENGTH} bytes")
        self._lib = _get_libssl()
        self._sock = sock
        self._server_addr = server_addr
        self._psk = bytes(psk)
        self._identity = bytes(identity)
        self._lock = threading.Lock()
        self._closed = False
        self._handshake_done = False

        self._ctx = self._lib.SSL_CTX_new(self._lib.DTLS_client_method())
        if not self._ctx:
            raise RuntimeError("SSL_CTX_new(DTLS_client_method) failed")
        self._lib.SSL_CTX_ctrl(self._ctx, _SSL_CTRL_SET_MIN_PROTO_VERSION, _DTLS1_2_VERSION, None)
        self._lib.SSL_CTX_ctrl(self._ctx, _SSL_CTRL_SET_MAX_PROTO_VERSION, _DTLS1_2_VERSION, None)
        if self._lib.SSL_CTX_set_cipher_list(self._ctx, self.CIPHER_LIST) != 1:
            self._lib.SSL_CTX_free(self._ctx)
            raise RuntimeError("SSL_CTX_set_cipher_list failed")

        def _psk_cb(_ssl, _hint, id_out, max_id_len, psk_out, max_psk_len):
            if max_id_len <= len(self._identity) or max_psk_len < len(self._psk):
                return 0
            ctypes.memmove(id_out, self._identity + b"\x00", len(self._identity) + 1)
            ctypes.memmove(psk_out, self._psk, len(self._psk))
            return len(self._psk)

        self._psk_cb_ref = _PSK_CLIENT_CB(_psk_cb)
        self._lib.SSL_CTX_set_psk_client_callback(self._ctx, self._psk_cb_ref)

        self._ssl = self._lib.SSL_new(self._ctx)
        self._rbio = self._lib.BIO_new(self._lib.BIO_s_mem())
        self._wbio = self._lib.BIO_new(self._lib.BIO_s_mem())
        self._lib.SSL_set_bio(self._ssl, self._rbio, self._wbio)
        self._lib.SSL_set_connect_state(self._ssl)
        self._lib.SSL_ctrl(self._ssl, _SSL_CTRL_OPTIONS, _SSL_OP_NO_QUERY_MTU, None)
        self._lib.SSL_ctrl(self._ssl, _SSL_CTRL_SET_MTU, P.DTLS_MTU, None)
        self._rx_buf = ctypes.create_string_buffer(4096)
        self._tx_buf = ctypes.create_string_buffer(4096)

    def _flush_wbio_unlocked(self) -> None:
        while True:
            pending = self._lib.BIO_ctrl_pending(self._wbio)
            if pending <= 0:
                break
            n = self._lib.BIO_read(self._wbio, self._tx_buf, min(int(pending), len(self._tx_buf)))
            if n <= 0:
                break
            self._sock.sendto(self._tx_buf.raw[:n], self._server_addr)

    def handshake(self, timeout_s: float = 3.0) -> bool:
        deadline = time.monotonic() + timeout_s
        self._sock.settimeout(0.2)
        while time.monotonic() < deadline:
            with self._lock:
                if self._closed:
                    return False
                rc = self._lib.SSL_do_handshake(self._ssl)
                self._flush_wbio_unlocked()
                if rc == 1 and self._lib.SSL_is_init_finished(self._ssl) == 1:
                    self._handshake_done = True
                    return True
                err = self._lib.SSL_get_error(self._ssl, rc)
                if err not in (_SSL_ERROR_WANT_READ, _SSL_ERROR_WANT_WRITE):
                    return False
            try:
                data, addr = self._sock.recvfrom(4096)
                if addr != self._server_addr:
                    continue
                with self._lock:
                    self._lib.BIO_write(self._rbio, data, len(data))
            except socket.timeout:
                continue
            except OSError:
                return False
        return False

    def send(self, plaintext: bytes) -> bool:
        with self._lock:
            if self._closed or not self._handshake_done:
                return False
            rc = self._lib.SSL_write(self._ssl, plaintext, len(plaintext))
            self._flush_wbio_unlocked()
            return rc > 0

    def recv(self, timeout_s: float = 1.0) -> Optional[bytes]:
        self._sock.settimeout(timeout_s)
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            with self._lock:
                if self._closed or not self._handshake_done:
                    return None
                n = self._lib.SSL_read(self._ssl, self._rx_buf, len(self._rx_buf))
                if n > 0:
                    return self._rx_buf.raw[:n]
            try:
                data, addr = self._sock.recvfrom(4096)
                if addr != self._server_addr:
                    continue
                with self._lock:
                    self._lib.BIO_write(self._rbio, data, len(data))
            except socket.timeout:
                return None
            except OSError:
                return None
        return None

    def close(self) -> None:
        with self._lock:
            if self._closed:
                return
            self._closed = True
            if self._ssl:
                try:
                    self._lib.SSL_shutdown(self._ssl)
                    self._flush_wbio_unlocked()
                except Exception:
                    pass
                self._lib.SSL_free(self._ssl)
                self._ssl = None
            if self._ctx:
                self._lib.SSL_CTX_free(self._ctx)
                self._ctx = None
