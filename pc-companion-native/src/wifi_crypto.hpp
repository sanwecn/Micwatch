#pragma once

#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "protocol.hpp"

#ifdef _WIN32
#include <bcrypt.h>
#include <wincrypt.h>
#elif defined(NOMI_CRYPTO_OPENSSL_TEST)
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/rand.h>
#else
#error "wifi_crypto.hpp requires Windows CNG (_WIN32) or NOMI_CRYPTO_OPENSSL_TEST"
#endif

namespace nomi {

inline void secureZero(void* ptr, size_t len) {
    if (!ptr || len == 0) return;
#ifdef _WIN32
    SecureZeroMemory(ptr, len);
#else
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i) p[i] = 0;
#endif
}

inline bool constantTimeEquals(const uint8_t* a, const uint8_t* b, size_t len) {
    if (!a || !b) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline uint32_t readU32BE(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24)
         | (static_cast<uint32_t>(p[1]) << 16)
         | (static_cast<uint32_t>(p[2]) << 8)
         | static_cast<uint32_t>(p[3]);
}

inline void writeU32BE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

inline uint64_t readU64BE(const uint8_t* p) {
    return (static_cast<uint64_t>(p[0]) << 56)
         | (static_cast<uint64_t>(p[1]) << 48)
         | (static_cast<uint64_t>(p[2]) << 40)
         | (static_cast<uint64_t>(p[3]) << 32)
         | (static_cast<uint64_t>(p[4]) << 24)
         | (static_cast<uint64_t>(p[5]) << 16)
         | (static_cast<uint64_t>(p[6]) << 8)
         | static_cast<uint64_t>(p[7]);
}

inline void writeU64BE(uint8_t* p, uint64_t v) {
    p[0] = static_cast<uint8_t>((v >> 56) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 48) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 40) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 32) & 0xFF);
    p[4] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[5] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[6] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[7] = static_cast<uint8_t>(v & 0xFF);
}

inline std::string toHexLower(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(len * 2, '\0');
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

inline bool fromHex(const std::string& hex, std::vector<uint8_t>& out) {
    if ((hex.size() & 1u) != 0) return false;
    out.resize(hex.size() / 2);
    auto nib = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
        if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
        return -1;
    };
    for (size_t i = 0; i < out.size(); ++i) {
        int hi = nib(hex[i * 2]);
        int lo = nib(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

// ==================== PLATFORM CRYPTO PRIMITIVES ====================

inline bool cryptoRandomBytes(uint8_t* out, size_t len) {
    if (!out || len == 0) return false;
#ifdef _WIN32
    return BCryptGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
#else
    return RAND_bytes(out, static_cast<int>(len)) == 1;
#endif
}

inline bool cryptoHmacSha256(
    const uint8_t* key, size_t keyLen,
    const uint8_t* msg, size_t msgLen,
    uint8_t outMac[WIFI_MAC_LEN]) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0,
                             const_cast<PUCHAR>(key), static_cast<ULONG>(keyLen), 0) == 0) {
            uint8_t dummy = 0;
            PUCHAR dataPtr = (msgLen > 0) ? const_cast<PUCHAR>(msg) : &dummy;
            if (BCryptHashData(hHash, dataPtr, static_cast<ULONG>(msgLen), 0) == 0
                && BCryptFinishHash(hHash, outMac, WIFI_MAC_LEN, 0) == 0) {
                ok = true;
            }
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
#else
    unsigned int outLen = 0;
    return HMAC(EVP_sha256(), key, static_cast<int>(keyLen), msg, msgLen, outMac, &outLen) != nullptr
        && outLen == WIFI_MAC_LEN;
#endif
}

inline bool cryptoAes128GcmEncrypt(
    const uint8_t key[WIFI_AEAD_KEY_LEN],
    const uint8_t nonce[WIFI_AEAD_NONCE_LEN],
    const uint8_t* aad, size_t aadLen,
    const uint8_t* pt, size_t ptLen,
    uint8_t* ctOut,
    uint8_t tagOut[WIFI_AEAD_TAG_LEN]) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              static_cast<ULONG>(sizeof(BCRYPT_CHAIN_MODE_GCM)), 0) == 0) {
            if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                                           const_cast<PUCHAR>(key), WIFI_AEAD_KEY_LEN, 0) == 0) {
                BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
                BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
                uint8_t nonceCopy[WIFI_AEAD_NONCE_LEN];
                std::memcpy(nonceCopy, nonce, WIFI_AEAD_NONCE_LEN);
                authInfo.pbNonce = nonceCopy;
                authInfo.cbNonce = WIFI_AEAD_NONCE_LEN;
                authInfo.pbAuthData = const_cast<PUCHAR>(aad);
                authInfo.cbAuthData = static_cast<ULONG>(aadLen);
                authInfo.pbTag = tagOut;
                authInfo.cbTag = WIFI_AEAD_TAG_LEN;

                uint8_t dummy = 0;
                PUCHAR inPtr = (ptLen > 0) ? const_cast<PUCHAR>(pt) : &dummy;
                PUCHAR outPtr = (ptLen > 0) ? ctOut : &dummy;
                ULONG written = 0;
                if (BCryptEncrypt(hKey, inPtr, static_cast<ULONG>(ptLen), &authInfo,
                                  nullptr, 0, outPtr, static_cast<ULONG>(ptLen), &written, 0) == 0
                    && written == static_cast<ULONG>(ptLen)) {
                    ok = true;
                }
                BCryptDestroyKey(hKey);
            }
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
#else
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = false;
    int len = 0;
    if (EVP_EncryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, nullptr, nullptr) == 1
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, WIFI_AEAD_NONCE_LEN, nullptr) == 1
        && EVP_EncryptInit_ex(ctx, nullptr, nullptr, key, nonce) == 1) {
        if (aadLen == 0 || EVP_EncryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aadLen)) == 1) {
            int ctLen = 0;
            if (ptLen == 0 || EVP_EncryptUpdate(ctx, ctOut, &ctLen, pt, static_cast<int>(ptLen)) == 1) {
                int finLen = 0;
                if (EVP_EncryptFinal_ex(ctx, ctOut + ctLen, &finLen) == 1
                    && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_GET_TAG, WIFI_AEAD_TAG_LEN, tagOut) == 1) {
                    ok = true;
                }
            }
        }
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
#endif
}

inline bool cryptoAes128GcmDecrypt(
    const uint8_t key[WIFI_AEAD_KEY_LEN],
    const uint8_t nonce[WIFI_AEAD_NONCE_LEN],
    const uint8_t* aad, size_t aadLen,
    const uint8_t* ct, size_t ctLen,
    const uint8_t tag[WIFI_AEAD_TAG_LEN],
    uint8_t* ptOut) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    bool ok = false;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_AES_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptSetProperty(hAlg, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              static_cast<ULONG>(sizeof(BCRYPT_CHAIN_MODE_GCM)), 0) == 0) {
            if (BCryptGenerateSymmetricKey(hAlg, &hKey, nullptr, 0,
                                           const_cast<PUCHAR>(key), WIFI_AEAD_KEY_LEN, 0) == 0) {
                BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
                BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
                uint8_t nonceCopy[WIFI_AEAD_NONCE_LEN];
                uint8_t tagCopy[WIFI_AEAD_TAG_LEN];
                std::memcpy(nonceCopy, nonce, WIFI_AEAD_NONCE_LEN);
                std::memcpy(tagCopy, tag, WIFI_AEAD_TAG_LEN);
                authInfo.pbNonce = nonceCopy;
                authInfo.cbNonce = WIFI_AEAD_NONCE_LEN;
                authInfo.pbAuthData = const_cast<PUCHAR>(aad);
                authInfo.cbAuthData = static_cast<ULONG>(aadLen);
                authInfo.pbTag = tagCopy;
                authInfo.cbTag = WIFI_AEAD_TAG_LEN;

                uint8_t dummy = 0;
                PUCHAR inPtr = (ctLen > 0) ? const_cast<PUCHAR>(ct) : &dummy;
                PUCHAR outPtr = (ctLen > 0) ? ptOut : &dummy;
                ULONG written = 0;
                if (BCryptDecrypt(hKey, inPtr, static_cast<ULONG>(ctLen), &authInfo,
                                  nullptr, 0, outPtr, static_cast<ULONG>(ctLen), &written, 0) == 0
                    && written == static_cast<ULONG>(ctLen)) {
                    ok = true;
                }
                BCryptDestroyKey(hKey);
            }
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return ok;
#else
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return false;
    bool ok = false;
    int len = 0;
    if (EVP_DecryptInit_ex(ctx, EVP_aes_128_gcm(), nullptr, nullptr, nullptr) == 1
        && EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_IVLEN, WIFI_AEAD_NONCE_LEN, nullptr) == 1
        && EVP_DecryptInit_ex(ctx, nullptr, nullptr, key, nonce) == 1) {
        if (aadLen == 0 || EVP_DecryptUpdate(ctx, nullptr, &len, aad, static_cast<int>(aadLen)) == 1) {
            int ptLen = 0;
            if (ctLen == 0 || EVP_DecryptUpdate(ctx, ptOut, &ptLen, ct, static_cast<int>(ctLen)) == 1) {
                uint8_t tagCopy[WIFI_AEAD_TAG_LEN];
                std::memcpy(tagCopy, tag, WIFI_AEAD_TAG_LEN);
                if (EVP_CIPHER_CTX_ctrl(ctx, EVP_CTRL_GCM_SET_TAG, WIFI_AEAD_TAG_LEN, tagCopy) == 1) {
                    int finLen = 0;
                    if (EVP_DecryptFinal_ex(ctx, ptOut + ptLen, &finLen) == 1) {
                        ok = true;
                    }
                }
            }
        }
    }
    EVP_CIPHER_CTX_free(ctx);
    return ok;
#endif
}

// ==================== WINDOWS DPAPI PSK STORAGE ====================

#ifdef _WIN32
inline bool saveWifiPskDpapi(const std::wstring& path, const std::array<uint8_t, WIFI_PSK_LEN>& psk) {
    DATA_BLOB inBlob{};
    inBlob.pbData = const_cast<BYTE*>(psk.data());
    inBlob.cbData = static_cast<DWORD>(psk.size());
    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"NomiWatchMicWifiPsk", nullptr, nullptr, nullptr,
                          CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }
    bool ok = false;
    HANDLE h = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        ok = WriteFile(h, outBlob.pbData, outBlob.cbData, &wr, nullptr) && wr == outBlob.cbData;
        CloseHandle(h);
    }
    LocalFree(outBlob.pbData);
    return ok;
}

inline bool loadWifiPskDpapi(const std::wstring& path, std::array<uint8_t, WIFI_PSK_LEN>& outPsk) {
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 8192) {
        CloseHandle(h);
        return false;
    }
    std::vector<uint8_t> enc(static_cast<size_t>(sz.QuadPart));
    DWORD rd = 0;
    bool readOk = ReadFile(h, enc.data(), static_cast<DWORD>(enc.size()), &rd, nullptr)
               && rd == static_cast<DWORD>(enc.size());
    CloseHandle(h);
    if (!readOk) return false;

    DATA_BLOB inBlob{};
    inBlob.pbData = enc.data();
    inBlob.cbData = static_cast<DWORD>(enc.size());
    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, nullptr, nullptr, nullptr,
                            CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }
    bool ok = false;
    if (outBlob.cbData == WIFI_PSK_LEN) {
        std::memcpy(outPsk.data(), outBlob.pbData, WIFI_PSK_LEN);
        ok = true;
    }
    secureZero(outBlob.pbData, outBlob.cbData);
    LocalFree(outBlob.pbData);
    return ok;
}
#endif

// ==================== HKDF-SHA256 & SESSION KEYS ====================

struct WifiSessionKeys {
    std::array<uint8_t, WIFI_AEAD_KEY_LEN> watchToPcKey{};
    std::array<uint8_t, WIFI_AEAD_KEY_LEN> pcToWatchKey{};
    std::array<uint8_t, WIFI_MAC_LEN> hsAuthKey{};

    void clear() {
        secureZero(watchToPcKey.data(), watchToPcKey.size());
        secureZero(pcToWatchKey.data(), pcToWatchKey.size());
        secureZero(hsAuthKey.data(), hsAuthKey.size());
    }
};

inline bool hkdfSha256(
    const uint8_t* salt, size_t saltLen,
    const uint8_t* ikm, size_t ikmLen,
    const uint8_t* info, size_t infoLen,
    uint8_t* out, size_t outLen) {
    uint8_t prk[WIFI_MAC_LEN]{};
    if (!cryptoHmacSha256(salt, saltLen, ikm, ikmLen, prk)) {
        return false;
    }
    uint8_t prev[WIFI_MAC_LEN]{};
    size_t prevLen = 0;
    size_t offset = 0;
    uint8_t counter = 1;
    std::vector<uint8_t> buf;
    buf.reserve(WIFI_MAC_LEN + infoLen + 1);
    while (offset < outLen) {
        buf.clear();
        if (prevLen > 0) buf.insert(buf.end(), prev, prev + prevLen);
        if (infoLen > 0) buf.insert(buf.end(), info, info + infoLen);
        buf.push_back(counter++);
        if (!cryptoHmacSha256(prk, WIFI_MAC_LEN, buf.data(), buf.size(), prev)) {
            secureZero(prk, sizeof(prk));
            return false;
        }
        prevLen = WIFI_MAC_LEN;
        size_t take = (outLen - offset < WIFI_MAC_LEN) ? (outLen - offset) : WIFI_MAC_LEN;
        std::memcpy(out + offset, prev, take);
        offset += take;
    }
    secureZero(prk, sizeof(prk));
    secureZero(prev, sizeof(prev));
    return true;
}

inline bool deriveWifiSessionKeys(
    const std::array<uint8_t, WIFI_PSK_LEN>& psk,
    uint32_t sessionId,
    const uint8_t watchNonce[WIFI_NONCE_LEN],
    const uint8_t pcNonce[WIFI_NONCE_LEN],
    WifiSessionKeys& outKeys) {
    uint8_t salt[WIFI_NONCE_LEN * 2];
    std::memcpy(salt, watchNonce, WIFI_NONCE_LEN);
    std::memcpy(salt + WIFI_NONCE_LEN, pcNonce, WIFI_NONCE_LEN);

    static constexpr char kInfoPrefix[] = "NOMI_WIFI_AEAD_V1";
    constexpr size_t kPrefixLen = sizeof(kInfoPrefix) - 1;
    uint8_t info[kPrefixLen + 4];
    std::memcpy(info, kInfoPrefix, kPrefixLen);
    writeU32BE(info + kPrefixLen, sessionId);

    uint8_t okm[64]{};
    if (!hkdfSha256(salt, sizeof(salt), psk.data(), psk.size(), info, sizeof(info), okm, sizeof(okm))) {
        return false;
    }
    std::memcpy(outKeys.watchToPcKey.data(), okm, 16);
    std::memcpy(outKeys.pcToWatchKey.data(), okm + 16, 16);
    std::memcpy(outKeys.hsAuthKey.data(), okm + 32, 32);
    secureZero(okm, sizeof(okm));
    return true;
}

// ==================== AUTHENTICATED DISCOVERY ====================

inline std::string buildAuthenticatedDiscovery(
    const std::array<uint8_t, WIFI_PSK_LEN>& psk,
    const std::string& bodyWithoutNonce) {
    uint8_t nonce[WIFI_NONCE_LEN]{};
    if (!cryptoRandomBytes(nonce, sizeof(nonce))) return "";
    std::string msg = bodyWithoutNonce + ":" + toHexLower(nonce, sizeof(nonce));
    std::string macInput = "NOMI_DISC_V1|" + msg;
    uint8_t tag[WIFI_MAC_LEN]{};
    if (!cryptoHmacSha256(psk.data(), psk.size(),
                          reinterpret_cast<const uint8_t*>(macInput.data()), macInput.size(), tag)) {
        return "";
    }
    return msg + ":" + toHexLower(tag, sizeof(tag));
}

inline bool verifyAuthenticatedDiscovery(
    const std::array<uint8_t, WIFI_PSK_LEN>& psk,
    const std::string& message,
    const char* expectedPrefix) {
    size_t prefixLen = std::strlen(expectedPrefix);
    if (message.size() <= prefixLen || message.compare(0, prefixLen, expectedPrefix) != 0) {
        return false;
    }
    size_t lastColon = message.rfind(':');
    if (lastColon == std::string::npos || lastColon <= prefixLen) return false;
    std::string tagHex = message.substr(lastColon + 1);
    if (tagHex.size() != WIFI_MAC_LEN * 2) return false;

    std::string msgWithoutTag = message.substr(0, lastColon);
    size_t nonceColon = msgWithoutTag.rfind(':');
    if (nonceColon == std::string::npos || nonceColon < prefixLen - 1) return false;
    std::string nonceHex = msgWithoutTag.substr(nonceColon + 1);
    std::vector<uint8_t> nonceBytes;
    if (nonceHex.size() != WIFI_NONCE_LEN * 2 || !fromHex(nonceHex, nonceBytes)) return false;

    std::vector<uint8_t> providedTag;
    if (!fromHex(tagHex, providedTag) || providedTag.size() != WIFI_MAC_LEN) return false;

    std::string macInput = "NOMI_DISC_V1|" + msgWithoutTag;
    uint8_t expectedTag[WIFI_MAC_LEN]{};
    if (!cryptoHmacSha256(psk.data(), psk.size(),
                          reinterpret_cast<const uint8_t*>(macInput.data()), macInput.size(), expectedTag)) {
        return false;
    }
    return constantTimeEquals(expectedTag, providedTag.data(), WIFI_MAC_LEN);
}

// ==================== 3-MESSAGE HANDSHAKE (PC RESPONDER) ====================

inline bool verifyHsInit(
    const std::array<uint8_t, WIFI_PSK_LEN>& psk,
    const uint8_t* pkt, size_t len,
    uint32_t& outSessionId,
    uint8_t outWatchNonce[WIFI_NONCE_LEN]) {
    if (!pkt || len != WIFI_HS_INIT_LEN) return false;
    if (pkt[0] != TYPE_HS_INIT || pkt[1] != WIFI_PROTO_VERSION) return false;
    uint32_t sid = readU32BE(pkt + 2);
    if (sid == 0) return false;

    static constexpr char kDom[] = "NOMI_HS1_V1";
    constexpr size_t kDomLen = sizeof(kDom) - 1;
    uint8_t macIn[kDomLen + 5 + WIFI_NONCE_LEN];
    std::memcpy(macIn, kDom, kDomLen);
    std::memcpy(macIn + kDomLen, pkt + 1, 5 + WIFI_NONCE_LEN);

    uint8_t expected[WIFI_MAC_LEN]{};
    if (!cryptoHmacSha256(psk.data(), psk.size(), macIn, sizeof(macIn), expected)) {
        return false;
    }
    if (!constantTimeEquals(expected, pkt + 22, WIFI_MAC_LEN)) {
        return false;
    }
    outSessionId = sid;
    std::memcpy(outWatchNonce, pkt + 6, WIFI_NONCE_LEN);
    return true;
}

inline bool buildHsResp(
    const uint8_t hsAuthKey[WIFI_MAC_LEN],
    uint32_t sessionId,
    const uint8_t watchNonce[WIFI_NONCE_LEN],
    const uint8_t pcNonce[WIFI_NONCE_LEN],
    uint8_t outPkt[WIFI_HS_RESP_LEN]) {
    outPkt[0] = TYPE_HS_RESP;
    outPkt[1] = WIFI_PROTO_VERSION;
    writeU32BE(outPkt + 2, sessionId);
    std::memcpy(outPkt + 6, watchNonce, WIFI_NONCE_LEN);
    std::memcpy(outPkt + 22, pcNonce, WIFI_NONCE_LEN);

    static constexpr char kDom[] = "NOMI_HS2_V1";
    constexpr size_t kDomLen = sizeof(kDom) - 1;
    uint8_t macIn[kDomLen + 5 + WIFI_NONCE_LEN * 2];
    std::memcpy(macIn, kDom, kDomLen);
    std::memcpy(macIn + kDomLen, outPkt + 1, 5 + WIFI_NONCE_LEN * 2);

    return cryptoHmacSha256(hsAuthKey, WIFI_MAC_LEN, macIn, sizeof(macIn), outPkt + 38);
}

inline bool verifyHsFin(
    const uint8_t hsAuthKey[WIFI_MAC_LEN],
    uint32_t expectedSessionId,
    const uint8_t watchNonce[WIFI_NONCE_LEN],
    const uint8_t pcNonce[WIFI_NONCE_LEN],
    const uint8_t* pkt, size_t len) {
    if (!pkt || len != WIFI_HS_FIN_LEN) return false;
    if (pkt[0] != TYPE_HS_FIN || pkt[1] != WIFI_PROTO_VERSION) return false;
    uint32_t sid = readU32BE(pkt + 2);
    if (sid == 0 || sid != expectedSessionId) return false;

    static constexpr char kDom[] = "NOMI_HS3_V1";
    constexpr size_t kDomLen = sizeof(kDom) - 1;
    uint8_t macIn[kDomLen + 5 + WIFI_NONCE_LEN * 2];
    std::memcpy(macIn, kDom, kDomLen);
    std::memcpy(macIn + kDomLen, pkt + 1, 5);
    std::memcpy(macIn + kDomLen + 5, watchNonce, WIFI_NONCE_LEN);
    std::memcpy(macIn + kDomLen + 5 + WIFI_NONCE_LEN, pcNonce, WIFI_NONCE_LEN);

    uint8_t expected[WIFI_MAC_LEN]{};
    if (!cryptoHmacSha256(hsAuthKey, WIFI_MAC_LEN, macIn, sizeof(macIn), expected)) {
        return false;
    }
    return constantTimeEquals(expected, pkt + 6, WIFI_MAC_LEN);
}

// ==================== AEAD PACKET SEAL / OPEN ====================

inline size_t sealAeadPacket(
    const std::array<uint8_t, WIFI_AEAD_KEY_LEN>& key,
    uint32_t sessionId,
    uint64_t counter,
    uint8_t type,
    uint8_t flags,
    uint8_t battery,
    uint8_t srKhz,
    const uint8_t* plaintext,
    size_t ptLen,
    uint8_t* outBuf,
    size_t outCap) {
    size_t total = WIFI_AEAD_HEADER_LEN + ptLen + WIFI_AEAD_TAG_LEN;
    if (sessionId == 0 || counter == 0 || outCap < total) return 0;

    outBuf[0] = type;
    outBuf[1] = flags;
    outBuf[2] = battery;
    outBuf[3] = srKhz;
    writeU32BE(outBuf + 4, sessionId);
    writeU64BE(outBuf + 8, counter);

    uint8_t nonce[WIFI_AEAD_NONCE_LEN];
    writeU32BE(nonce, sessionId);
    writeU64BE(nonce + 4, counter);

    if (!cryptoAes128GcmEncrypt(
            key.data(), nonce,
            outBuf, WIFI_AEAD_HEADER_LEN,
            plaintext, ptLen,
            outBuf + WIFI_AEAD_HEADER_LEN,
            outBuf + WIFI_AEAD_HEADER_LEN + ptLen)) {
        return 0;
    }
    return total;
}

inline int openAeadPacket(
    const std::array<uint8_t, WIFI_AEAD_KEY_LEN>& key,
    const uint8_t* pkt,
    size_t pktLen,
    uint8_t* ptOut,
    size_t ptCap) {
    if (!pkt || pktLen < WIFI_AEAD_MIN_PACKET_LEN) return -1;
    uint32_t sessionId = readU32BE(pkt + 4);
    uint64_t counter = readU64BE(pkt + 8);
    if (sessionId == 0 || counter == 0) return -1;

    size_t ctLen = pktLen - WIFI_AEAD_MIN_PACKET_LEN;
    if (ptCap < ctLen) return -1;

    uint8_t nonce[WIFI_AEAD_NONCE_LEN];
    writeU32BE(nonce, sessionId);
    writeU64BE(nonce + 4, counter);

    if (!cryptoAes128GcmDecrypt(
            key.data(), nonce,
            pkt, WIFI_AEAD_HEADER_LEN,
            pkt + WIFI_AEAD_HEADER_LEN, ctLen,
            pkt + WIFI_AEAD_HEADER_LEN + ctLen,
            ptOut)) {
        return -1;
    }
    return static_cast<int>(ctLen);
}

// ==================== 64-PACKET SLIDING REPLAY WINDOW ====================

class ReplayWindow {
public:
    void reset() {
        maxCounter_ = 0;
        bitmap_ = 0;
    }

    bool check(uint64_t counter) const {
        if (counter == 0) return false;
        if (maxCounter_ == 0) return true;
        if (counter > maxCounter_) return true;
        uint64_t diff = maxCounter_ - counter;
        if (diff >= WIFI_REPLAY_WINDOW_SIZE) return false;
        return (bitmap_ & (uint64_t{1} << diff)) == 0;
    }

    void accept(uint64_t counter) {
        if (maxCounter_ == 0) {
            maxCounter_ = counter;
            bitmap_ = 1;
            return;
        }
        if (counter > maxCounter_) {
            uint64_t shift = counter - maxCounter_;
            if (shift >= WIFI_REPLAY_WINDOW_SIZE) {
                bitmap_ = 1;
            } else {
                bitmap_ = (bitmap_ << shift) | uint64_t{1};
            }
            maxCounter_ = counter;
        } else {
            uint64_t diff = maxCounter_ - counter;
            if (diff < WIFI_REPLAY_WINDOW_SIZE) {
                bitmap_ |= (uint64_t{1} << diff);
            }
        }
    }

private:
    uint64_t maxCounter_ = 0;
    uint64_t bitmap_ = 0;
};

} // namespace nomi
