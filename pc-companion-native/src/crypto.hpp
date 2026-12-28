#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "protocol.hpp"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <bcrypt.h>
#else
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#endif

namespace nomi {

namespace crypto {

inline void writeBe32(uint8_t* dst, uint32_t v) {
    dst[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    dst[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    dst[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    dst[3] = static_cast<uint8_t>(v & 0xFF);
}

inline uint32_t readBe32(const uint8_t* src) {
    return (static_cast<uint32_t>(src[0]) << 24)
         | (static_cast<uint32_t>(src[1]) << 16)
         | (static_cast<uint32_t>(src[2]) << 8)
         | static_cast<uint32_t>(src[3]);
}

inline void writeBe64(uint8_t* dst, uint64_t v) {
    dst[0] = static_cast<uint8_t>((v >> 56) & 0xFF);
    dst[1] = static_cast<uint8_t>((v >> 48) & 0xFF);
    dst[2] = static_cast<uint8_t>((v >> 40) & 0xFF);
    dst[3] = static_cast<uint8_t>((v >> 32) & 0xFF);
    dst[4] = static_cast<uint8_t>((v >> 24) & 0xFF);
    dst[5] = static_cast<uint8_t>((v >> 16) & 0xFF);
    dst[6] = static_cast<uint8_t>((v >> 8) & 0xFF);
    dst[7] = static_cast<uint8_t>(v & 0xFF);
}

inline uint64_t readBe64(const uint8_t* src) {
    return (static_cast<uint64_t>(src[0]) << 56)
         | (static_cast<uint64_t>(src[1]) << 48)
         | (static_cast<uint64_t>(src[2]) << 40)
         | (static_cast<uint64_t>(src[3]) << 32)
         | (static_cast<uint64_t>(src[4]) << 24)
         | (static_cast<uint64_t>(src[5]) << 16)
         | (static_cast<uint64_t>(src[6]) << 8)
         | static_cast<uint64_t>(src[7]);
}

inline void writeBe56(uint8_t* dst, uint64_t v) {
    dst[0] = static_cast<uint8_t>((v >> 48) & 0xFF);
    dst[1] = static_cast<uint8_t>((v >> 40) & 0xFF);
    dst[2] = static_cast<uint8_t>((v >> 32) & 0xFF);
    dst[3] = static_cast<uint8_t>((v >> 24) & 0xFF);
    dst[4] = static_cast<uint8_t>((v >> 16) & 0xFF);
    dst[5] = static_cast<uint8_t>((v >> 8) & 0xFF);
    dst[6] = static_cast<uint8_t>(v & 0xFF);
}

inline bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline std::string bytesToHex(const uint8_t* data, size_t len) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kDigits[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kDigits[data[i] & 0x0F];
    }
    return out;
}

inline bool hexToBytes(const std::string& hex, uint8_t* out, size_t expectedLen) {
    std::string s;
    s.reserve(hex.size());
    for (char c : hex) {
        if (c != ' ' && c != '\r' && c != '\n' && c != '\t') {
            s.push_back(c);
        }
    }
    if (s.size() != expectedLen * 2) return false;
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < expectedLen; ++i) {
        int hi = nib(s[i * 2]);
        int lo = nib(s[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

inline bool randomBytes(uint8_t* out, size_t len) {
#ifdef _WIN32
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    return RAND_bytes(out, static_cast<int>(len)) == 1;
#endif
}

inline bool hmacSha256(
    const uint8_t* key, size_t keyLen,
    const uint8_t* data, size_t dataLen,
    uint8_t outMac[HMAC_LEN]) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return false;
    }
    DWORD objLen = 0, cbData = 0;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) != 0) {
        BCryptCloseAlgorithmProvider(hAlg, 0);
        return false;
    }
    std::vector<uint8_t> hashObj(objLen);
    BCRYPT_HASH_HANDLE hHash = nullptr;
    NTSTATUS st = BCryptCreateHash(
        hAlg, &hHash, hashObj.data(), objLen,
        const_cast<PUCHAR>(key), static_cast<ULONG>(keyLen), 0);
    if (st == 0 && dataLen > 0) {
        st = BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(dataLen), 0);
    }
    if (st == 0) {
        st = BCryptFinishHash(hHash, outMac, HMAC_LEN, 0);
    }
    if (hHash) BCryptDestroyHash(hHash);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return st == 0;
#else
    unsigned int outLen = 0;
    uint8_t* res = HMAC(EVP_sha256(), key, static_cast<int>(keyLen), data, dataLen, outMac, &outLen);
    return res != nullptr && outLen == HMAC_LEN;
#endif
}

inline bool hkdfSha256(
    const uint8_t* salt, size_t saltLen,
    const uint8_t* ikm, size_t ikmLen,
    const uint8_t* info, size_t infoLen,
    uint8_t* out, size_t outLen) {
    uint8_t zeroSalt[32]{};
    const uint8_t* s = (salt && saltLen > 0) ? salt : zeroSalt;
    size_t sLen = (salt && saltLen > 0) ? saltLen : sizeof(zeroSalt);

    uint8_t prk[HMAC_LEN]{};
    if (!hmacSha256(s, sLen, ikm, ikmLen, prk)) return false;

    std::vector<uint8_t> t;
    std::vector<uint8_t> buf;
    size_t offset = 0;
    uint8_t counter = 1;
    while (offset < outLen) {
        buf.clear();
        buf.insert(buf.end(), t.begin(), t.end());
        if (info && infoLen > 0) {
            buf.insert(buf.end(), info, info + infoLen);
        }
        buf.push_back(counter++);
        uint8_t block[HMAC_LEN]{};
        if (!hmacSha256(prk, sizeof(prk), buf.data(), buf.size(), block)) return false;
        t.assign(block, block + HMAC_LEN);
        size_t copy = (outLen - offset < HMAC_LEN) ? (outLen - offset) : HMAC_LEN;
        std::memcpy(out + offset, block, copy);
        offset += copy;
    }
    return true;
}

struct SessionKeys {
    uint32_t sessionId = 0;
    std::array<uint8_t, KEY_LEN> uplinkKey{};
    std::array<uint8_t, KEY_LEN> downlinkKey{};
};

inline bool deriveSessionKeys(
    const std::array<uint8_t, KEY_LEN>& pairedKey,
    uint32_t sessionId,
    const uint8_t watchNonce[NONCE_CHALLENGE_LEN],
    const uint8_t pcNonce[NONCE_CHALLENGE_LEN],
    SessionKeys& outKeys) {
    uint8_t salt[NONCE_CHALLENGE_LEN * 2];
    std::memcpy(salt, watchNonce, NONCE_CHALLENGE_LEN);
    std::memcpy(salt + NONCE_CHALLENGE_LEN, pcNonce, NONCE_CHALLENGE_LEN);

    static constexpr char kUpLabel[] = "NOMI_AES256GCM_UPLINK_V1";
    static constexpr char kDownLabel[] = "NOMI_AES256GCM_DOWNLINK_V1";

    uint8_t upInfo[sizeof(kUpLabel) - 1 + 4];
    std::memcpy(upInfo, kUpLabel, sizeof(kUpLabel) - 1);
    writeBe32(upInfo + sizeof(kUpLabel) - 1, sessionId);

    uint8_t downInfo[sizeof(kDownLabel) - 1 + 4];
    std::memcpy(downInfo, kDownLabel, sizeof(kDownLabel) - 1);
    writeBe32(downInfo + sizeof(kDownLabel) - 1, sessionId);

    outKeys.sessionId = sessionId;
    if (!hkdfSha256(salt, sizeof(salt), pairedKey.data(), pairedKey.size(),
                    upInfo, sizeof(upInfo), outKeys.uplinkKey.data(), outKeys.uplinkKey.size())) {
        return false;
    }
    if (!hkdfSha256(salt, sizeof(salt), pairedKey.data(), pairedKey.size(),
                    downInfo, sizeof(downInfo), outKeys.downlinkKey.data(), outKeys.downlinkKey.size())) {
        return false;
    }
    return true;
}

inline bool buildHandshakeInit(
    const std::array<uint8_t, KEY_LEN>& pairedKey,
    uint32_t sessionId,
    const uint8_t watchNonce[NONCE_CHALLENGE_LEN],
    uint8_t outPkt[HANDSHAKE_PACKET_LEN]) {
    if (sessionId == 0) return false;
    outPkt[0] = CRYPTO_VERSION_V1;
    outPkt[1] = TYPE_HANDSHAKE_INIT;
    writeBe32(outPkt + 2, sessionId);
    std::memcpy(outPkt + 6, watchNonce, NONCE_CHALLENGE_LEN);

    static constexpr char kInitLabel[] = "NOMI_HS_INIT";
    uint8_t macInput[sizeof(kInitLabel) - 1 + 22];
    std::memcpy(macInput, kInitLabel, sizeof(kInitLabel) - 1);
    std::memcpy(macInput + sizeof(kInitLabel) - 1, outPkt, 22);
    return hmacSha256(pairedKey.data(), pairedKey.size(), macInput, sizeof(macInput), outPkt + 22);
}

inline bool acceptHandshakeInit(
    const std::array<uint8_t, KEY_LEN>& pairedKey,
    const uint8_t* initPkt,
    size_t initLen,
    const uint8_t pcNonce[NONCE_CHALLENGE_LEN],
    uint8_t outRespPkt[HANDSHAKE_PACKET_LEN],
    SessionKeys& outKeys) {
    if (!initPkt || initLen != HANDSHAKE_PACKET_LEN) return false;
    if (initPkt[0] != CRYPTO_VERSION_V1 || initPkt[1] != TYPE_HANDSHAKE_INIT) return false;

    uint32_t sid = readBe32(initPkt + 2);
    if (sid == 0) return false;

    static constexpr char kInitLabel[] = "NOMI_HS_INIT";
    uint8_t initMacInput[sizeof(kInitLabel) - 1 + 22];
    std::memcpy(initMacInput, kInitLabel, sizeof(kInitLabel) - 1);
    std::memcpy(initMacInput + sizeof(kInitLabel) - 1, initPkt, 22);

    uint8_t expectedMac[HMAC_LEN]{};
    if (!hmacSha256(pairedKey.data(), pairedKey.size(), initMacInput, sizeof(initMacInput), expectedMac)) {
        return false;
    }
    if (!constantTimeEqual(expectedMac, initPkt + 22, HMAC_LEN)) {
        return false;
    }

    const uint8_t* watchNonce = initPkt + 6;
    outRespPkt[0] = CRYPTO_VERSION_V1;
    outRespPkt[1] = TYPE_HANDSHAKE_RESP;
    writeBe32(outRespPkt + 2, sid);
    std::memcpy(outRespPkt + 6, pcNonce, NONCE_CHALLENGE_LEN);

    static constexpr char kRespLabel[] = "NOMI_HS_RESP";
    uint8_t respMacInput[sizeof(kRespLabel) - 1 + 6 + NONCE_CHALLENGE_LEN + NONCE_CHALLENGE_LEN];
    size_t off = 0;
    std::memcpy(respMacInput + off, kRespLabel, sizeof(kRespLabel) - 1); off += sizeof(kRespLabel) - 1;
    std::memcpy(respMacInput + off, outRespPkt, 6); off += 6;
    std::memcpy(respMacInput + off, watchNonce, NONCE_CHALLENGE_LEN); off += NONCE_CHALLENGE_LEN;
    std::memcpy(respMacInput + off, pcNonce, NONCE_CHALLENGE_LEN); off += NONCE_CHALLENGE_LEN;

    if (!hmacSha256(pairedKey.data(), pairedKey.size(), respMacInput, off, outRespPkt + 22)) {
        return false;
    }
    return deriveSessionKeys(pairedKey, sid, watchNonce, pcNonce, outKeys);
}

inline bool verifyHandshakeResp(
    const std::array<uint8_t, KEY_LEN>& pairedKey,
    uint32_t expectedSessionId,
    const uint8_t watchNonce[NONCE_CHALLENGE_LEN],
    const uint8_t* respPkt,
    size_t respLen,
    SessionKeys& outKeys) {
    if (!respPkt || respLen != HANDSHAKE_PACKET_LEN) return false;
    if (respPkt[0] != CRYPTO_VERSION_V1 || respPkt[1] != TYPE_HANDSHAKE_RESP) return false;
    uint32_t sid = readBe32(respPkt + 2);
    if (sid == 0 || sid != expectedSessionId) return false;

    const uint8_t* pcNonce = respPkt + 6;
    static constexpr char kRespLabel[] = "NOMI_HS_RESP";
    uint8_t respMacInput[sizeof(kRespLabel) - 1 + 6 + NONCE_CHALLENGE_LEN + NONCE_CHALLENGE_LEN];
    size_t off = 0;
    std::memcpy(respMacInput + off, kRespLabel, sizeof(kRespLabel) - 1); off += sizeof(kRespLabel) - 1;
    std::memcpy(respMacInput + off, respPkt, 6); off += 6;
    std::memcpy(respMacInput + off, watchNonce, NONCE_CHALLENGE_LEN); off += NONCE_CHALLENGE_LEN;
    std::memcpy(respMacInput + off, pcNonce, NONCE_CHALLENGE_LEN); off += NONCE_CHALLENGE_LEN;

    uint8_t expectedMac[HMAC_LEN]{};
    if (!hmacSha256(pairedKey.data(), pairedKey.size(), respMacInput, off, expectedMac)) {
        return false;
    }
    if (!constantTimeEqual(expectedMac, respPkt + 22, HMAC_LEN)) {
        return false;
    }
    return deriveSessionKeys(pairedKey, sid, watchNonce, pcNonce, outKeys);
}

/**
 * 64-packet sliding-window replay detector.
 * Never call accept() until AES-256-GCM tag verification has succeeded.
 */
class ReplayWindow {
public:
    void reset() {
        maxCounter_ = 0;
        windowBits_ = 0;
    }

    bool isAcceptable(uint64_t counter) const {
        if (counter == 0 || counter >= MAX_PACKET_COUNTER) return false;
        if (counter > maxCounter_) return true;
        uint64_t delta = maxCounter_ - counter;
        if (delta >= 64) return false;
        return (windowBits_ & (1ULL << delta)) == 0;
    }

    void accept(uint64_t counter) {
        if (counter == 0 || counter >= MAX_PACKET_COUNTER) return;
        if (counter > maxCounter_) {
            uint64_t shift = counter - maxCounter_;
            if (shift >= 64) {
                windowBits_ = 1ULL;
            } else {
                windowBits_ = (windowBits_ << shift) | 1ULL;
            }
            maxCounter_ = counter;
        } else {
            uint64_t delta = maxCounter_ - counter;
            if (delta < 64) {
                windowBits_ |= (1ULL << delta);
            }
        }
    }

private:
    uint64_t maxCounter_ = 0;
    uint64_t windowBits_ = 0;
};

/**
 * Single-direction AES-256-GCM packet cipher.
 * Uses Windows CNG (BCryptEncrypt/BCryptDecrypt) on Windows with zero third-party deps.
 */
class DirectionalCipher {
public:
    DirectionalCipher() = default;
    ~DirectionalCipher() { reset(); }

    DirectionalCipher(const DirectionalCipher&) = delete;
    DirectionalCipher& operator=(const DirectionalCipher&) = delete;

    void reset() {
#ifdef _WIN32
        if (hKey_) {
            BCryptDestroyKey(hKey_);
            hKey_ = nullptr;
        }
        if (hAlg_) {
            BCryptCloseAlgorithmProvider(hAlg_, 0);
            hAlg_ = nullptr;
        }
        keyObj_.clear();
#else
        if (evpCtx_) {
            EVP_CIPHER_CTX_free(evpCtx_);
            evpCtx_ = nullptr;
        }
#endif
        active_ = false;
        sessionId_ = 0;
        direction_ = 0;
        txCounter_ = 0;
        replay_.reset();
    }

    bool init(const std::array<uint8_t, KEY_LEN>& key, uint32_t sessionId, uint8_t direction) {
        reset();
        if (sessionId == 0) return false;
        key_ = key;
        sessionId_ = sessionId;
        direction_ = direction;
        txCounter_ = 0;
        replay_.reset();

#ifdef _WIN32
        if (BCryptOpenAlgorithmProvider(&hAlg_, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
            reset();
            return false;
        }
        if (BCryptSetProperty(
                hAlg_, BCRYPT_CHAINING_MODE,
                reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
            reset();
            return false;
        }
        DWORD keyObjLen = 0, cbData = 0;
        if (BCryptGetProperty(
                hAlg_, BCRYPT_OBJECT_LENGTH,
                reinterpret_cast<PUCHAR>(&keyObjLen), sizeof(keyObjLen), &cbData, 0) != 0) {
            reset();
            return false;
        }
        keyObj_.resize(keyObjLen);
        if (BCryptGenerateSymmetricKey(
                hAlg_, &hKey_, keyObj_.data(), keyObjLen,
                const_cast<PUCHAR>(key_.data()), static_cast<ULONG>(key_.size()), 0) != 0) {
            reset();
            return false;
        }
#else
        evpCtx_ = EVP_CIPHER_CTX_new();
        if (!evpCtx_) {
            reset();
            return false;
        }
#endif
        active_ = true;
        return true;
    }

    bool isActive() const { return active_; }
    uint32_t sessionId() const { return sessionId_; }
    bool needsRekey() const { return !active_ || txCounter_ >= MAX_PACKET_COUNTER - 1; }

    size_t encryptInto(
        uint8_t type,
        uint8_t flags,
        uint8_t battery,
        uint8_t srKhz,
        const uint8_t* plain,
        size_t plainLen,
        uint8_t* dst,
        size_t dstCap) {
        if (!active_ || txCounter_ >= MAX_PACKET_COUNTER - 1) return 0;
        uint64_t counter = ++txCounter_;
        return encryptWithCounterInto(type, flags, battery, srKhz, counter, plain, plainLen, dst, dstCap);
    }

    size_t encryptWithCounterInto(
        uint8_t type,
        uint8_t flags,
        uint8_t battery,
        uint8_t srKhz,
        uint64_t counter,
        const uint8_t* plain,
        size_t plainLen,
        uint8_t* dst,
        size_t dstCap) {
        if (!active_ || counter == 0 || counter >= MAX_PACKET_COUNTER) return 0;
        size_t totalLen = UDP_ENC_HEADER_LEN + plainLen + GCM_TAG_LEN;
        if (!dst || dstCap < totalLen) return 0;

        dst[0] = CRYPTO_VERSION_V1;
        dst[1] = type;
        dst[2] = flags;
        dst[3] = battery;
        dst[4] = srKhz;
        dst[5] = 0;
        writeBe32(dst + 6, sessionId_);
        writeBe64(dst + 10, counter);

        uint8_t nonce[GCM_NONCE_LEN];
        nonce[0] = direction_;
        writeBe32(nonce + 1, sessionId_);
        writeBe56(nonce + 5, counter);

        uint8_t* ctOut = dst + UDP_ENC_HEADER_LEN;
        uint8_t* tagOut = ctOut + plainLen;

#ifdef _WIN32
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = nonce;
        authInfo.cbNonce = GCM_NONCE_LEN;
        authInfo.pbAuthData = dst;
        authInfo.cbAuthData = static_cast<ULONG>(UDP_ENC_HEADER_LEN);
        authInfo.pbTag = tagOut;
        authInfo.cbTag = GCM_TAG_LEN;

        ULONG outLen = 0;
        NTSTATUS st = BCryptEncrypt(
            hKey_,
            plainLen > 0 ? const_cast<PUCHAR>(plain) : nullptr,
            static_cast<ULONG>(plainLen),
            &authInfo,
            nullptr, 0,
            plainLen > 0 ? ctOut : nullptr,
            static_cast<ULONG>(plainLen),
            &outLen,
            0);
        if (st != 0 || outLen != plainLen) return 0;
#else
        if (EVP_CIPHER_CTX_reset(evpCtx_) != 1) return 0;
        if (EVP_EncryptInit_ex(evpCtx_, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) return 0;
        if (EVP_CIPHER_CTX_ctrl(evpCtx_, EVP_CTRL_GCM_SET_IVLEN, GCM_NONCE_LEN, nullptr) != 1) return 0;
        if (EVP_EncryptInit_ex(evpCtx_, nullptr, nullptr, key_.data(), nonce) != 1) return 0;
        int len = 0;
        if (EVP_EncryptUpdate(evpCtx_, nullptr, &len, dst, static_cast<int>(UDP_ENC_HEADER_LEN)) != 1) return 0;
        if (plainLen > 0) {
            if (EVP_EncryptUpdate(evpCtx_, ctOut, &len, plain, static_cast<int>(plainLen)) != 1) return 0;
        }
        int finLen = 0;
        if (EVP_EncryptFinal_ex(evpCtx_, ctOut + plainLen, &finLen) != 1) return 0;
        if (EVP_CIPHER_CTX_ctrl(evpCtx_, EVP_CTRL_GCM_GET_TAG, GCM_TAG_LEN, tagOut) != 1) return 0;
#endif
        return totalLen;
    }

    struct DecryptedHeader {
        uint8_t type = 0;
        uint8_t flags = 0;
        uint8_t battery = 0;
        uint8_t srKhz = 0;
        uint32_t sessionId = 0;
        uint64_t counter = 0;
    };

    /**
     * Verifies header, replay window, and AES-256-GCM tag; writes plaintext into plainOut.
     * Commits replay window ONLY after GCM authentication succeeds.
     * Returns true on success and sets outPlainLen.
     */
    bool decryptInto(
        const uint8_t* packet,
        size_t packetLen,
        DecryptedHeader& outHdr,
        uint8_t* plainOut,
        size_t plainCap,
        size_t& outPlainLen) {
        outPlainLen = 0;
        if (!active_ || !packet || packetLen < UDP_ENC_HEADER_LEN + GCM_TAG_LEN) return false;
        if (packet[0] != CRYPTO_VERSION_V1 || packet[5] != 0) return false;

        uint32_t pktSid = readBe32(packet + 6);
        if (pktSid != sessionId_) return false;

        uint64_t counter = readBe64(packet + 10);
        if (!replay_.isAcceptable(counter)) return false;

        size_t plainLen = packetLen - UDP_ENC_HEADER_LEN - GCM_TAG_LEN;
        if (plainLen > plainCap) return false;

        uint8_t nonce[GCM_NONCE_LEN];
        nonce[0] = direction_;
        writeBe32(nonce + 1, sessionId_);
        writeBe56(nonce + 5, counter);

        const uint8_t* ctIn = packet + UDP_ENC_HEADER_LEN;
        const uint8_t* tagIn = ctIn + plainLen;

#ifdef _WIN32
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = nonce;
        authInfo.cbNonce = GCM_NONCE_LEN;
        authInfo.pbAuthData = const_cast<PUCHAR>(packet);
        authInfo.cbAuthData = static_cast<ULONG>(UDP_ENC_HEADER_LEN);
        authInfo.pbTag = const_cast<PUCHAR>(tagIn);
        authInfo.cbTag = GCM_TAG_LEN;

        ULONG outLen = 0;
        NTSTATUS st = BCryptDecrypt(
            hKey_,
            plainLen > 0 ? const_cast<PUCHAR>(ctIn) : nullptr,
            static_cast<ULONG>(plainLen),
            &authInfo,
            nullptr, 0,
            plainLen > 0 ? plainOut : nullptr,
            static_cast<ULONG>(plainLen),
            &outLen,
            0);
        if (st != 0 || outLen != plainLen) return false;
#else
        if (EVP_CIPHER_CTX_reset(evpCtx_) != 1) return false;
        if (EVP_DecryptInit_ex(evpCtx_, EVP_aes_256_gcm(), nullptr, nullptr, nullptr) != 1) return false;
        if (EVP_CIPHER_CTX_ctrl(evpCtx_, EVP_CTRL_GCM_SET_IVLEN, GCM_NONCE_LEN, nullptr) != 1) return false;
        if (EVP_DecryptInit_ex(evpCtx_, nullptr, nullptr, key_.data(), nonce) != 1) return false;
        int len = 0;
        if (EVP_DecryptUpdate(evpCtx_, nullptr, &len, packet, static_cast<int>(UDP_ENC_HEADER_LEN)) != 1) return false;
        if (plainLen > 0) {
            if (EVP_DecryptUpdate(evpCtx_, plainOut, &len, ctIn, static_cast<int>(plainLen)) != 1) return false;
        }
        if (EVP_CIPHER_CTX_ctrl(evpCtx_, EVP_CTRL_GCM_SET_TAG, GCM_TAG_LEN, const_cast<uint8_t*>(tagIn)) != 1) {
            return false;
        }
        int finLen = 0;
        if (EVP_DecryptFinal_ex(evpCtx_, plainOut + plainLen, &finLen) != 1) return false;
#endif

        replay_.accept(counter);
        outHdr.type = packet[1];
        outHdr.flags = packet[2];
        outHdr.battery = packet[3];
        outHdr.srKhz = packet[4];
        outHdr.sessionId = pktSid;
        outHdr.counter = counter;
        outPlainLen = plainLen;
        return true;
    }

private:
    bool active_ = false;
    std::array<uint8_t, KEY_LEN> key_{};
    uint32_t sessionId_ = 0;
    uint8_t direction_ = 0;
    uint64_t txCounter_ = 0;
    ReplayWindow replay_;
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg_ = nullptr;
    BCRYPT_KEY_HANDLE hKey_ = nullptr;
    std::vector<uint8_t> keyObj_;
#else
    EVP_CIPHER_CTX* evpCtx_ = nullptr;
#endif
};

} // namespace crypto
} // namespace nomi
