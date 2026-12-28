#pragma once

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <wincrypt.h>
#include <bcrypt.h>

#include <mbedtls/ctr_drbg.h>
#include <mbedtls/entropy.h>
#include <mbedtls/error.h>
#include <mbedtls/md.h>
#include <mbedtls/ssl.h>
#include <mbedtls/ssl_cookie.h>
#include <mbedtls/timing.h>
#include <mbedtls/version.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "protocol.hpp"

namespace nomi {

using WifiPsk = std::array<uint8_t, PSK_LENGTH>;

// Forward-declared helper from transports.hpp
inline std::wstring getConfigDir();

// ==================== CONSTANT-TIME & HEX HELPERS ====================

inline bool constantTimeEquals(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline std::string bytesToHexLower(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

inline bool hexToBytes(const std::string& hex, uint8_t* out, size_t outLen) {
    if (hex.size() != outLen * 2) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < outLen; ++i) {
        int hi = nib(hex[i * 2]);
        int lo = nib(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

inline bool generateRandomBytes(uint8_t* out, size_t len) {
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

// ==================== WINDOWS DPAPI PSK PERSISTENCE ====================

inline std::optional<WifiPsk> loadWifiPskFromDir(const std::wstring& dir) {
    std::wstring path = dir + L"\\wifi_psk.dpapi";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                           OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return std::nullopt;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8192) {
        CloseHandle(h);
        return std::nullopt;
    }

    std::vector<uint8_t> cipher(static_cast<size_t>(sz.QuadPart));
    DWORD rd = 0;
    BOOL ok = ReadFile(h, cipher.data(), static_cast<DWORD>(cipher.size()), &rd, nullptr);
    CloseHandle(h);
    if (!ok || rd != cipher.size()) return std::nullopt;

    DATA_BLOB inBlob{};
    inBlob.cbData = static_cast<DWORD>(cipher.size());
    inBlob.pbData = cipher.data();
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return std::nullopt;
    }

    std::optional<WifiPsk> result;
    if (outBlob.cbData == PSK_LENGTH && outBlob.pbData != nullptr) {
        WifiPsk psk{};
        std::memcpy(psk.data(), outBlob.pbData, PSK_LENGTH);
        result = psk;
    }
    if (outBlob.pbData) {
        SecureZeroMemory(outBlob.pbData, outBlob.cbData);
        LocalFree(outBlob.pbData);
    }
    return result;
}

inline bool saveWifiPskToDir(const std::wstring& dir, const WifiPsk& psk) {
    DATA_BLOB inBlob{};
    inBlob.cbData = static_cast<DWORD>(psk.size());
    inBlob.pbData = const_cast<BYTE*>(psk.data());
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"NomiWatchMic Wi-Fi PSK", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }

    std::wstring tmpPath = dir + L"\\wifi_psk.dpapi.tmp";
    std::wstring finalPath = dir + L"\\wifi_psk.dpapi";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr,
                           CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool written = false;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        written = WriteFile(h, outBlob.pbData, outBlob.cbData, &wr, nullptr) && (wr == outBlob.cbData);
        FlushFileBuffers(h);
        CloseHandle(h);
    }
    LocalFree(outBlob.pbData);
    if (!written) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    if (!MoveFileExW(tmpPath.c_str(), finalPath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    return true;
}

inline std::optional<WifiPsk> ensureWifiPskInDir(const std::wstring& dir) {
    auto existing = loadWifiPskFromDir(dir);
    if (existing.has_value()) return existing;
    WifiPsk fresh{};
    if (!generateRandomBytes(fresh.data(), fresh.size())) return std::nullopt;
    if (!saveWifiPskToDir(dir, fresh)) return std::nullopt;
    return fresh;
}

// ==================== HMAC-SHA256 DISCOVERY AUTHENTICATION ====================

inline bool computeHmacSha256(const WifiPsk& psk, const uint8_t* data, size_t len, uint8_t outMac[32]) {
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    if (!md) return false;
    return mbedtls_md_hmac(md, psk.data(), psk.size(), data, len, outMac) == 0;
}

inline std::string buildSignedDiscoveryBeacon(const char* prefix, const std::string& payload, const WifiPsk& psk) {
    uint8_t nonce[8]{};
    generateRandomBytes(nonce, sizeof(nonce));
    std::string body = std::string(prefix) + payload + ":" + bytesToHexLower(nonce, sizeof(nonce));
    uint8_t mac[32]{};
    if (!computeHmacSha256(psk, reinterpret_cast<const uint8_t*>(body.data()), body.size(), mac)) {
        return {};
    }
    return body + ":" + bytesToHexLower(mac, sizeof(mac));
}

inline bool verifySignedDiscoveryBeacon(const char* data, size_t len, const char* expectedPrefix, const WifiPsk& psk) {
    if (!data || len == 0 || !expectedPrefix) return false;
    std::string msg(data, len);
    size_t sep = msg.rfind(':');
    if (sep == std::string::npos || sep == 0) return false;
    std::string body = msg.substr(0, sep);
    std::string macHex = msg.substr(sep + 1);
    size_t prefixLen = std::strlen(expectedPrefix);
    if (body.size() <= prefixLen || body.compare(0, prefixLen, expectedPrefix) != 0) return false;

    uint8_t providedMac[32]{};
    if (!hexToBytes(macHex, providedMac, sizeof(providedMac))) return false;

    uint8_t expectedMac[32]{};
    if (!computeHmacSha256(psk, reinterpret_cast<const uint8_t*>(body.data()), body.size(), expectedMac)) {
        return false;
    }
    return constantTimeEquals(providedMac, expectedMac, sizeof(expectedMac));
}

// ==================== MBEDTLS DTLS 1.2 PSK SERVER ====================

class DtlsPskServer {
public:
    enum class ReadStatus {
        Data,
        HandshakeCompleted,
        WantRead,
        ClosedOrError
    };

    DtlsPskServer() = default;
    ~DtlsPskServer() { shutdown(); }

    DtlsPskServer(const DtlsPskServer&) = delete;
    DtlsPskServer& operator=(const DtlsPskServer&) = delete;

    bool init(SOCKET udpSock, const WifiPsk& psk) {
        std::lock_guard<std::mutex> lk(sslMtx_);
        shutdownUnlocked();

        sock_ = udpSock;
        psk_ = psk;

        mbedtls_ssl_init(&ssl_);
        mbedtls_ssl_config_init(&conf_);
        mbedtls_ssl_cookie_init(&cookieCtx_);
        mbedtls_ctr_drbg_init(&ctrDrbg_);
        mbedtls_entropy_init(&entropy_);
        initialized_ = true;

        const char* pers = "nomi_dtls_psk_server";
        if (mbedtls_ctr_drbg_seed(&ctrDrbg_, mbedtls_entropy_func, &entropy_,
                                  reinterpret_cast<const unsigned char*>(pers),
                                  std::strlen(pers)) != 0) {
            shutdownUnlocked();
            return false;
        }

        if (mbedtls_ssl_config_defaults(&conf_,
                                        MBEDTLS_SSL_IS_SERVER,
                                        MBEDTLS_SSL_TRANSPORT_DATAGRAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0) {
            shutdownUnlocked();
            return false;
        }

        mbedtls_ssl_conf_rng(&conf_, mbedtls_ctr_drbg_random, &ctrDrbg_);

#if MBEDTLS_VERSION_MAJOR >= 3
        mbedtls_ssl_conf_min_tls_version(&conf_, MBEDTLS_SSL_VERSION_TLS1_2);
        mbedtls_ssl_conf_max_tls_version(&conf_, MBEDTLS_SSL_VERSION_TLS1_2);
#else
        mbedtls_ssl_conf_min_version(&conf_, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
        mbedtls_ssl_conf_max_version(&conf_, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);
#endif

        static const int kPskCipherSuites[] = {
            MBEDTLS_TLS_PSK_WITH_AES_256_GCM_SHA384,
            MBEDTLS_TLS_PSK_WITH_AES_128_GCM_SHA256,
            0
        };
        mbedtls_ssl_conf_ciphersuites(&conf_, kPskCipherSuites);
        mbedtls_ssl_conf_handshake_timeout(&conf_, 300, 3000);

        if (mbedtls_ssl_conf_psk(&conf_,
                                 psk_.data(), psk_.size(),
                                 reinterpret_cast<const unsigned char*>(DTLS_PSK_IDENTITY),
                                 std::strlen(DTLS_PSK_IDENTITY)) != 0) {
            shutdownUnlocked();
            return false;
        }

        if (mbedtls_ssl_cookie_setup(&cookieCtx_, mbedtls_ctr_drbg_random, &ctrDrbg_) != 0) {
            shutdownUnlocked();
            return false;
        }
        mbedtls_ssl_conf_dtls_cookies(&conf_, mbedtls_ssl_cookie_write, mbedtls_ssl_cookie_check, &cookieCtx_);

        if (mbedtls_ssl_setup(&ssl_, &conf_) != 0) {
            shutdownUnlocked();
            return false;
        }

        mbedtls_ssl_set_timer_cb(&ssl_, &timer_, mbedtls_timing_set_delay, mbedtls_timing_get_delay);
        mbedtls_ssl_set_mtu(&ssl_, DTLS_MTU);
        mbedtls_ssl_set_bio(&ssl_, this, &DtlsPskServer::bioSend, &DtlsPskServer::bioRecv, &DtlsPskServer::bioRecvTimeout);
        return true;
    }

    void shutdown() {
        std::lock_guard<std::mutex> lk(sslMtx_);
        shutdownUnlocked();
    }

    void resetSession() {
        std::lock_guard<std::mutex> lk(sslMtx_);
        if (!initialized_) return;
        if (established_.load()) {
            mbedtls_ssl_close_notify(&ssl_);
        }
        resetSessionUnlocked();
    }

    bool isEstablished() const { return established_.load(std::memory_order_acquire); }

    std::string peerIp() const {
        std::lock_guard<std::mutex> lk(sslMtx_);
        return peerIpStr_;
    }

    /**
     * Poll the UDP socket for up to waitMs without holding sslMtx_, then drive either the
     * DTLS-PSK handshake or decrypt a single application record.
     * Drops all plaintext UDP frames and packets from non-peer addresses during an active session.
     */
    ReadStatus pollAndRead(uint8_t* outBuf, size_t outBufSize, size_t& outLen, int waitMs, std::string& outPeerIp) {
        outLen = 0;
        SOCKET s = sock_;
        if (s == INVALID_SOCKET) return ReadStatus::ClosedOrError;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s, &rfds);
        timeval tv{};
        tv.tv_sec = waitMs / 1000;
        tv.tv_usec = (waitMs % 1000) * 1000;
        int ready = select(0, &rfds, nullptr, nullptr, &tv);
        if (ready == 0) {
            return ReadStatus::WantRead;
        }
        if (ready < 0) {
            return ReadStatus::ClosedOrError;
        }

        uint8_t raw[2048];
        sockaddr_in from{};
        int fromLen = sizeof(from);
        int n = recvfrom(s, reinterpret_cast<char*>(raw), sizeof(raw), 0,
                         reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0) {
            return ReadStatus::WantRead;
        }

        std::lock_guard<std::mutex> lk(sslMtx_);
        if (!initialized_) return ReadStatus::ClosedOrError;

        if (established_.load()) {
            if (!sameEndpoint(from, peerAddr_)) {
                // Drop packets from any other LAN host while DTLS session is active
                return ReadStatus::WantRead;
            }
            stagedLen_ = static_cast<size_t>(n);
            std::memcpy(stagedBuf_, raw, stagedLen_);
            hasStaged_ = true;

            int rc = mbedtls_ssl_read(&ssl_, outBuf, outBufSize);
            hasStaged_ = false;
            if (rc > 0) {
                outLen = static_cast<size_t>(rc);
                outPeerIp = peerIpStr_;
                return ReadStatus::Data;
            }
            if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
                return ReadStatus::WantRead;
            }
            // Peer closed, bad MAC, or fatal alert -> tear down session cleanly
            resetSessionUnlocked();
            return ReadStatus::ClosedOrError;
        }

        // Not established yet: only accept DTLS Handshake records (ContentType == 22)
        if (raw[0] != 22) {
            return ReadStatus::WantRead;
        }

        if (!hasPeer_ || !sameEndpoint(from, peerAddr_)) {
            resetSessionUnlocked();
            peerAddr_ = from;
            hasPeer_ = true;
            char ipBuf[64]{};
            inet_ntop(AF_INET, &from.sin_addr, ipBuf, sizeof(ipBuf));
            peerIpStr_ = ipBuf;
            if (!bindClientTransportIdUnlocked(from)) {
                resetSessionUnlocked();
                return ReadStatus::WantRead;
            }
        }

        stagedLen_ = static_cast<size_t>(n);
        std::memcpy(stagedBuf_, raw, stagedLen_);
        hasStaged_ = true;

        int rc = mbedtls_ssl_handshake(&ssl_);
        hasStaged_ = false;

        if (rc == 0) {
            established_.store(true, std::memory_order_release);
            outPeerIp = peerIpStr_;
            return ReadStatus::HandshakeCompleted;
        }
        if (rc == MBEDTLS_ERR_SSL_HELLO_VERIFY_REQUIRED) {
            // Cookie sent to client; reset SSL state while keeping peerAddr_ for verified ClientHello
            mbedtls_ssl_session_reset(&ssl_);
            bindClientTransportIdUnlocked(peerAddr_);
            return ReadStatus::WantRead;
        }
        if (rc == MBEDTLS_ERR_SSL_WANT_READ || rc == MBEDTLS_ERR_SSL_WANT_WRITE) {
            return ReadStatus::WantRead;
        }

        // Handshake failed (e.g., mismatched PSK or invalid record): clean reset
        resetSessionUnlocked();
        return ReadStatus::ClosedOrError;
    }

    /**
     * Thread-safe DTLS record write over the established bidirectional session.
     */
    bool sendRecord(const uint8_t* data, size_t len) {
        if (!data || len == 0 || !established_.load(std::memory_order_acquire)) return false;
        std::lock_guard<std::mutex> lk(sslMtx_);
        if (!initialized_ || !established_.load() || !hasPeer_) return false;
        int rc = mbedtls_ssl_write(&ssl_, data, len);
        if (rc > 0) return true;
        if (rc != MBEDTLS_ERR_SSL_WANT_READ && rc != MBEDTLS_ERR_SSL_WANT_WRITE) {
            resetSessionUnlocked();
        }
        return false;
    }

private:
    static bool sameEndpoint(const sockaddr_in& a, const sockaddr_in& b) {
        return a.sin_addr.s_addr == b.sin_addr.s_addr && a.sin_port == b.sin_port;
    }

    bool bindClientTransportIdUnlocked(const sockaddr_in& addr) {
        uint8_t id[6];
        std::memcpy(id, &addr.sin_addr.s_addr, 4);
        std::memcpy(id + 4, &addr.sin_port, 2);
        return mbedtls_ssl_set_client_transport_id(&ssl_, id, sizeof(id)) == 0;
    }

    void resetSessionUnlocked() {
        established_.store(false, std::memory_order_release);
        hasPeer_ = false;
        hasStaged_ = false;
        stagedLen_ = 0;
        peerIpStr_.clear();
        std::memset(&peerAddr_, 0, sizeof(peerAddr_));
        if (initialized_) {
            mbedtls_ssl_session_reset(&ssl_);
        }
    }

    void shutdownUnlocked() {
        established_.store(false, std::memory_order_release);
        hasPeer_ = false;
        hasStaged_ = false;
        stagedLen_ = 0;
        peerIpStr_.clear();
        sock_ = INVALID_SOCKET;
        if (initialized_) {
            mbedtls_ssl_free(&ssl_);
            mbedtls_ssl_config_free(&conf_);
            mbedtls_ssl_cookie_free(&cookieCtx_);
            mbedtls_ctr_drbg_free(&ctrDrbg_);
            mbedtls_entropy_free(&entropy_);
            initialized_ = false;
        }
    }

    static int bioSend(void* ctx, const unsigned char* buf, size_t len) {
        auto* self = static_cast<DtlsPskServer*>(ctx);
        if (self->sock_ == INVALID_SOCKET || !self->hasPeer_) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
        int sent = sendto(self->sock_, reinterpret_cast<const char*>(buf), static_cast<int>(len), 0,
                          reinterpret_cast<const sockaddr*>(&self->peerAddr_), sizeof(self->peerAddr_));
        if (sent < 0) return MBEDTLS_ERR_SSL_WANT_WRITE;
        return sent;
    }

    static int bioRecv(void* ctx, unsigned char* buf, size_t len) {
        auto* self = static_cast<DtlsPskServer*>(ctx);
        if (!self->hasStaged_) return MBEDTLS_ERR_SSL_WANT_READ;
        size_t copyLen = std::min(len, self->stagedLen_);
        std::memcpy(buf, self->stagedBuf_, copyLen);
        self->hasStaged_ = false;
        self->stagedLen_ = 0;
        return static_cast<int>(copyLen);
    }

    static int bioRecvTimeout(void* ctx, unsigned char* buf, size_t len, uint32_t /*timeoutMs*/) {
        return bioRecv(ctx, buf, len);
    }

    mutable std::mutex sslMtx_;
    SOCKET sock_ = INVALID_SOCKET;
    WifiPsk psk_{};
    bool initialized_ = false;
    std::atomic<bool> established_{false};
    bool hasPeer_ = false;
    sockaddr_in peerAddr_{};
    std::string peerIpStr_;

    uint8_t stagedBuf_[2048]{};
    size_t stagedLen_ = 0;
    bool hasStaged_ = false;

    mbedtls_ssl_context ssl_{};
    mbedtls_ssl_config conf_{};
    mbedtls_ssl_cookie_ctx cookieCtx_{};
    mbedtls_ctr_drbg_context ctrDrbg_{};
    mbedtls_entropy_context entropy_{};
    mbedtls_timing_delay_context timer_{};
};

} // namespace nomi
