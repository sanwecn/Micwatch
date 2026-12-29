#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>
#include <vector>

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
#include <fstream>
#endif

namespace nomi {

using WifiPsk = std::array<uint8_t, UDP_PSK_LEN>;
using WifiNonce = std::array<uint8_t, UDP_NONCE_LEN>;
using WifiHmacTag = std::array<uint8_t, UDP_HMAC_TAG_LEN>;

struct WifiSessionKeys {
    uint32_t sessionId = 0;
    std::array<uint8_t, 32> authKey{};
    std::array<uint8_t, 16> encKey{};
};

struct WifiHandshakeOffer {
    uint16_t uplinkPort = 0;
    uint16_t downlinkPort = 0;
    uint32_t sessionId = 0;
    WifiNonce watchNonce{};
    WifiNonce pcNonce{};
    WifiHmacTag tag{};
};

struct WifiDecodedPacket {
    uint8_t type = 0;
    uint8_t flags = 0;
    uint8_t battery = 0;
    uint8_t srKhz = 0;
    uint32_t sessionId = 0;
    uint64_t seq = 0;
    size_t payloadLen = 0;
};

class WifiReplayWindow {
public:
    void reset() {
        std::lock_guard<std::mutex> lk(mtx_);
        highestSeq_ = 0;
        seenMask_ = 0;
    }

    bool isAcceptable(uint64_t seq) const {
        std::lock_guard<std::mutex> lk(mtx_);
        return isAcceptableLocked(seq);
    }

    bool accept(uint64_t seq) {
        std::lock_guard<std::mutex> lk(mtx_);
        if (!isAcceptableLocked(seq)) {
            return false;
        }
        if (highestSeq_ == 0) {
            highestSeq_ = seq;
            seenMask_ = 1ULL;
            return true;
        }
        if (seq > highestSeq_) {
            uint64_t shift = seq - highestSeq_;
            if (shift >= 64ULL) {
                seenMask_ = 1ULL;
            } else {
                seenMask_ = (seenMask_ << shift) | 1ULL;
            }
            highestSeq_ = seq;
            return true;
        }
        uint64_t delta = highestSeq_ - seq;
        seenMask_ |= (1ULL << delta);
        return true;
    }

private:
    bool isAcceptableLocked(uint64_t seq) const {
        if (seq == 0 || seq > 0xFFFFFFFFFFFFULL) {
            return false;
        }
        if (highestSeq_ == 0) {
            return true;
        }
        if (seq > highestSeq_) {
            return true;
        }
        uint64_t delta = highestSeq_ - seq;
        if (delta >= 64ULL) {
            return false;
        }
        return (seenMask_ & (1ULL << delta)) == 0ULL;
    }

    mutable std::mutex mtx_;
    uint64_t highestSeq_ = 0;
    uint64_t seenMask_ = 0;
};

namespace crypto {

inline bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    if (!a || !b) return false;
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline uint32_t readU32BE(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

inline void writeU32BE(uint8_t* p, uint32_t v) {
    p[0] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[3] = static_cast<uint8_t>(v & 0xFF);
}

inline uint64_t readU48BE(const uint8_t* p) {
    return (static_cast<uint64_t>(p[0]) << 40) | (static_cast<uint64_t>(p[1]) << 32) |
           (static_cast<uint64_t>(p[2]) << 24) | (static_cast<uint64_t>(p[3]) << 16) |
           (static_cast<uint64_t>(p[4]) << 8) | static_cast<uint64_t>(p[5]);
}

inline void writeU48BE(uint8_t* p, uint64_t v) {
    p[0] = static_cast<uint8_t>((v >> 40) & 0xFF);
    p[1] = static_cast<uint8_t>((v >> 32) & 0xFF);
    p[2] = static_cast<uint8_t>((v >> 24) & 0xFF);
    p[3] = static_cast<uint8_t>((v >> 16) & 0xFF);
    p[4] = static_cast<uint8_t>((v >> 8) & 0xFF);
    p[5] = static_cast<uint8_t>(v & 0xFF);
}

inline std::string toHex(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0F];
        out[i * 2 + 1] = kHex[data[i] & 0x0F];
    }
    return out;
}

inline std::wstring toWideHex(const uint8_t* data, size_t len) {
    std::string ascii = toHex(data, len);
    return std::wstring(ascii.begin(), ascii.end());
}

inline int hexDigitValue(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline bool fromHex(const std::string& hex, uint8_t* out, size_t expectedBytes) {
    size_t start = 0;
    while (start < hex.size() &&
           (hex[start] == ' ' || hex[start] == '\t' || hex[start] == '\r' || hex[start] == '\n')) {
        ++start;
    }
    size_t end = hex.size();
    while (end > start &&
           (hex[end - 1] == ' ' || hex[end - 1] == '\t' || hex[end - 1] == '\r' || hex[end - 1] == '\n')) {
        --end;
    }
    if ((end - start) != expectedBytes * 2) return false;
    for (size_t i = 0; i < expectedBytes; ++i) {
        int hi = hexDigitValue(hex[start + i * 2]);
        int lo = hexDigitValue(hex[start + i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

inline bool parsePskHex(const std::string& hex, WifiPsk& out) {
    return fromHex(hex, out.data(), out.size());
}

inline bool parsePskWideHex(const std::wstring& hex, WifiPsk& out) {
    std::string ascii;
    ascii.reserve(hex.size());
    for (wchar_t c : hex) {
        if (c < 0x20 || c > 0x7E) return false;
        ascii.push_back(static_cast<char>(c));
    }
    return parsePskHex(ascii, out);
}

inline std::string u32ToHex8(uint32_t v) {
    uint8_t b[4];
    writeU32BE(b, v);
    return toHex(b, 4);
}

#ifdef _WIN32

namespace cng_detail {

struct BcryptApi {
    HMODULE mod = nullptr;
    decltype(&BCryptGenRandom) pGenRandom = nullptr;
    decltype(&BCryptOpenAlgorithmProvider) pOpenAlg = nullptr;
    decltype(&BCryptCloseAlgorithmProvider) pCloseAlg = nullptr;
    decltype(&BCryptSetProperty) pSetProp = nullptr;
    decltype(&BCryptCreateHash) pCreateHash = nullptr;
    decltype(&BCryptHashData) pHashData = nullptr;
    decltype(&BCryptFinishHash) pFinishHash = nullptr;
    decltype(&BCryptDestroyHash) pDestroyHash = nullptr;
    decltype(&BCryptGenerateSymmetricKey) pGenKey = nullptr;
    decltype(&BCryptDestroyKey) pDestroyKey = nullptr;
    decltype(&BCryptEncrypt) pEncrypt = nullptr;
    decltype(&BCryptDecrypt) pDecrypt = nullptr;
    BCRYPT_ALG_HANDLE hHmacSha256 = nullptr;
    BCRYPT_ALG_HANDLE hAesGcm = nullptr;
    bool ready = false;

    template <typename Fn> static bool loadProc(HMODULE m, const char* name, Fn& out) {
        FARPROC raw = GetProcAddress(m, name);
        if (!raw) return false;
        out = reinterpret_cast<Fn>(reinterpret_cast<void*>(raw));
        return out != nullptr;
    }

    BcryptApi() : mod(LoadLibraryExW(L"bcrypt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!mod) return;
        if (!loadProc(mod, "BCryptGenRandom", pGenRandom) || !loadProc(mod, "BCryptOpenAlgorithmProvider", pOpenAlg) ||
            !loadProc(mod, "BCryptCloseAlgorithmProvider", pCloseAlg) ||
            !loadProc(mod, "BCryptSetProperty", pSetProp) || !loadProc(mod, "BCryptCreateHash", pCreateHash) ||
            !loadProc(mod, "BCryptHashData", pHashData) || !loadProc(mod, "BCryptFinishHash", pFinishHash) ||
            !loadProc(mod, "BCryptDestroyHash", pDestroyHash) ||
            !loadProc(mod, "BCryptGenerateSymmetricKey", pGenKey) || !loadProc(mod, "BCryptDestroyKey", pDestroyKey) ||
            !loadProc(mod, "BCryptEncrypt", pEncrypt) || !loadProc(mod, "BCryptDecrypt", pDecrypt)) {
            return;
        }
        if (pOpenAlg(&hHmacSha256, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) < 0) {
            return;
        }
        if (pOpenAlg(&hAesGcm, BCRYPT_AES_ALGORITHM, nullptr, 0) < 0) {
            return;
        }
        const wchar_t* gcmMode = BCRYPT_CHAIN_MODE_GCM;
        ULONG modeBytes = static_cast<ULONG>((std::wcslen(gcmMode) + 1) * sizeof(wchar_t));
        if (pSetProp(hAesGcm, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(gcmMode)), modeBytes,
                     0) < 0) {
            return;
        }
        ready = true;
    }

    ~BcryptApi() {
        if (hHmacSha256 && pCloseAlg) pCloseAlg(hHmacSha256, 0);
        if (hAesGcm && pCloseAlg) pCloseAlg(hAesGcm, 0);
        if (mod) FreeLibrary(mod);
    }
};

inline BcryptApi& api() {
    static BcryptApi inst;
    return inst;
}

} // namespace cng_detail

inline bool generateRandomBytes(uint8_t* out, size_t len) {
    auto& a = cng_detail::api();
    if (!a.ready || !out || len == 0) return false;
    return a.pGenRandom(nullptr, out, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) >= 0;
}

inline bool hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t dataLen,
                       std::array<uint8_t, 32>& out) {
    auto& a = cng_detail::api();
    if (!a.ready || !key || keyLen == 0) return false;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    if (a.pCreateHash(a.hHmacSha256, &hHash, nullptr, 0, const_cast<PUCHAR>(key), static_cast<ULONG>(keyLen), 0) < 0) {
        return false;
    }
    bool ok = true;
    if (data && dataLen > 0) {
        ok = (a.pHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(dataLen), 0) >= 0);
    }
    if (ok) {
        ok = (a.pFinishHash(hHash, out.data(), static_cast<ULONG>(out.size()), 0) >= 0);
    }
    a.pDestroyHash(hHash);
    return ok;
}

inline bool aes128GcmEncrypt(const uint8_t key[16], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* plain, size_t plainLen, uint8_t* cipherOut, uint8_t tagOut[16]) {
    auto& a = cng_detail::api();
    if (!a.ready) return false;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (a.pGenKey(a.hAesGcm, &hKey, nullptr, 0, const_cast<PUCHAR>(key), 16, 0) < 0) {
        return false;
    }
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = const_cast<PUCHAR>(iv);
    authInfo.cbNonce = 12;
    authInfo.pbAuthData = const_cast<PUCHAR>(aad);
    authInfo.cbAuthData = static_cast<ULONG>(aadLen);
    authInfo.pbTag = tagOut;
    authInfo.cbTag = 16;

    ULONG cbResult = 0;
    NTSTATUS st = a.pEncrypt(hKey, const_cast<PUCHAR>(plain), static_cast<ULONG>(plainLen), &authInfo, nullptr, 0,
                             cipherOut, static_cast<ULONG>(plainLen), &cbResult, 0);
    a.pDestroyKey(hKey);
    return (st >= 0) && (cbResult == static_cast<ULONG>(plainLen));
}

inline bool aes128GcmDecrypt(const uint8_t key[16], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* cipher, size_t cipherLen, const uint8_t tag[16], uint8_t* plainOut) {
    auto& a = cng_detail::api();
    if (!a.ready) return false;
    BCRYPT_KEY_HANDLE hKey = nullptr;
    if (a.pGenKey(a.hAesGcm, &hKey, nullptr, 0, const_cast<PUCHAR>(key), 16, 0) < 0) {
        return false;
    }
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
    BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
    authInfo.pbNonce = const_cast<PUCHAR>(iv);
    authInfo.cbNonce = 12;
    authInfo.pbAuthData = const_cast<PUCHAR>(aad);
    authInfo.cbAuthData = static_cast<ULONG>(aadLen);
    authInfo.pbTag = const_cast<PUCHAR>(tag);
    authInfo.cbTag = 16;

    ULONG cbResult = 0;
    NTSTATUS st = a.pDecrypt(hKey, const_cast<PUCHAR>(cipher), static_cast<ULONG>(cipherLen), &authInfo, nullptr, 0,
                             plainOut, static_cast<ULONG>(cipherLen), &cbResult, 0);
    a.pDestroyKey(hKey);
    return (st >= 0) && (cbResult == static_cast<ULONG>(cipherLen));
}

#else // Non-Windows zero-dependency portable C++20 implementation (Linux CI unit tests)

namespace portable_detail {

inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

inline void sha256(const uint8_t* data, size_t len, uint8_t out[32]) {
    static constexpr uint32_t kK[64] = {
        0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
        0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
        0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
        0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
        0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
        0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
        0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
        0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};

    uint32_t h[8] = {0x6a09e667u, 0xbb67ae85u, 0x3c6ef372u, 0xa54ff53au,
                     0x510e527fu, 0x9b05688cu, 0x1f83d9abu, 0x5be0cd19u};

    auto compress = [&](const uint8_t block[64]) {
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = readU32BE(block + i * 4);
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
        uint32_t e = h[4], f = h[5], g = h[6], hh = h[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t S1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = hh + S1 + ch + kK[i] + w[i];
            uint32_t S0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = S0 + maj;
            hh = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    };

    size_t off = 0;
    while (off + 64 <= len) {
        compress(data + off);
        off += 64;
    }
    uint8_t tail[128]{};
    size_t rem = len - off;
    if (rem > 0) {
        std::memcpy(tail, data + off, rem);
    }
    tail[rem] = 0x80;
    size_t totalPad = (rem < 56) ? 64 : 128;
    uint64_t bitLen = static_cast<uint64_t>(len) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        tail[totalPad - 8 + i] = static_cast<uint8_t>((bitLen >> (56 - i * 8)) & 0xFF);
    }
    compress(tail);
    if (totalPad == 128) {
        compress(tail + 64);
    }
    for (int i = 0; i < 8; ++i) {
        writeU32BE(out + i * 4, h[i]);
    }
}

static constexpr uint8_t kAesSbox[256] = {
    0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82, 0xc9,
    0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26, 0x36, 0x3f,
    0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96, 0x05, 0x9a, 0x07,
    0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0, 0x52, 0x3b, 0xd6, 0xb3,
    0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb, 0xbe, 0x39, 0x4a, 0x4c, 0x58,
    0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f, 0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3,
    0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff, 0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f,
    0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73, 0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88,
    0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32, 0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac,
    0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d, 0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a,
    0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6, 0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70,
    0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e, 0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11,
    0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e, 0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42,
    0x68, 0x41, 0x99, 0x2d, 0x0f, 0xb0, 0x54, 0xbb, 0x16};

inline uint8_t xtime(uint8_t x) {
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u));
}

inline void aes128KeyExpand(const uint8_t key[16], uint8_t rk[176]) {
    static constexpr uint8_t kRcon[10] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40, 0x80, 0x1b, 0x36};
    std::memcpy(rk, key, 16);
    for (int i = 4; i < 44; ++i) {
        uint8_t t[4];
        std::memcpy(t, rk + (i - 1) * 4, 4);
        if ((i % 4) == 0) {
            uint8_t tmp = t[0];
            t[0] = kAesSbox[t[1]] ^ kRcon[(i / 4) - 1];
            t[1] = kAesSbox[t[2]];
            t[2] = kAesSbox[t[3]];
            t[3] = kAesSbox[tmp];
        }
        for (int j = 0; j < 4; ++j) {
            rk[i * 4 + j] = static_cast<uint8_t>(rk[(i - 4) * 4 + j] ^ t[j]);
        }
    }
}

inline void aes128EncryptBlock(const uint8_t rk[176], const uint8_t in[16], uint8_t out[16]) {
    uint8_t s[16];
    for (int i = 0; i < 16; ++i) s[i] = static_cast<uint8_t>(in[i] ^ rk[i]);
    for (int round = 1; round <= 10; ++round) {
        for (int i = 0; i < 16; ++i) s[i] = kAesSbox[s[i]];
        // ShiftRows
        uint8_t t = s[1];
        s[1] = s[5];
        s[5] = s[9];
        s[9] = s[13];
        s[13] = t;
        std::swap(s[2], s[10]);
        std::swap(s[6], s[14]);
        t = s[15];
        s[15] = s[11];
        s[11] = s[7];
        s[7] = s[3];
        s[3] = t;
        if (round < 10) {
            // MixColumns
            for (int c = 0; c < 4; ++c) {
                int idx = c * 4;
                uint8_t a0 = s[idx], a1 = s[idx + 1], a2 = s[idx + 2], a3 = s[idx + 3];
                uint8_t xr = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                s[idx] = static_cast<uint8_t>(a0 ^ xr ^ xtime(static_cast<uint8_t>(a0 ^ a1)));
                s[idx + 1] = static_cast<uint8_t>(a1 ^ xr ^ xtime(static_cast<uint8_t>(a1 ^ a2)));
                s[idx + 2] = static_cast<uint8_t>(a2 ^ xr ^ xtime(static_cast<uint8_t>(a2 ^ a3)));
                s[idx + 3] = static_cast<uint8_t>(a3 ^ xr ^ xtime(static_cast<uint8_t>(a3 ^ a0)));
            }
        }
        const uint8_t* rkp = rk + round * 16;
        for (int i = 0; i < 16; ++i) s[i] = static_cast<uint8_t>(s[i] ^ rkp[i]);
    }
    std::memcpy(out, s, 16);
}

inline void ghashMul(uint8_t x[16], const uint8_t h[16]) {
    uint8_t z[16]{};
    uint8_t v[16];
    std::memcpy(v, h, 16);
    for (int i = 0; i < 128; ++i) {
        if ((x[i >> 3] & (0x80u >> (i & 7))) != 0) {
            for (int j = 0; j < 16; ++j) z[j] ^= v[j];
        }
        bool lsb = (v[15] & 1u) != 0;
        for (int j = 15; j > 0; --j) {
            v[j] = static_cast<uint8_t>((v[j] >> 1) | ((v[j - 1] & 1u) << 7));
        }
        v[0] >>= 1;
        if (lsb) v[0] ^= 0xe1u;
    }
    std::memcpy(x, z, 16);
}

inline void ghashUpdate(uint8_t y[16], const uint8_t h[16], const uint8_t* data, size_t len) {
    size_t off = 0;
    while (off < len) {
        size_t chunk = std::min<size_t>(16, len - off);
        for (size_t i = 0; i < chunk; ++i) {
            y[i] ^= data[off + i];
        }
        ghashMul(y, h);
        off += chunk;
    }
}

inline void gcmCtrCrypt(const uint8_t rk[176], const uint8_t j0[16], const uint8_t* in, size_t len, uint8_t* out) {
    uint8_t ctr[16];
    std::memcpy(ctr, j0, 16);
    uint32_t counter = readU32BE(ctr + 12);
    size_t off = 0;
    while (off < len) {
        ++counter;
        writeU32BE(ctr + 12, counter);
        uint8_t ks[16];
        aes128EncryptBlock(rk, ctr, ks);
        size_t chunk = std::min<size_t>(16, len - off);
        for (size_t i = 0; i < chunk; ++i) {
            out[off + i] = static_cast<uint8_t>(in[off + i] ^ ks[i]);
        }
        off += chunk;
    }
}

inline void gcmComputeTag(const uint8_t rk[176], const uint8_t j0[16], const uint8_t h[16], const uint8_t* aad,
                          size_t aadLen, const uint8_t* cipher, size_t cipherLen, uint8_t tagOut[16]) {
    uint8_t y[16]{};
    if (aad && aadLen > 0) ghashUpdate(y, h, aad, aadLen);
    if (cipher && cipherLen > 0) ghashUpdate(y, h, cipher, cipherLen);
    uint8_t lenBlock[16]{};
    uint64_t aadBits = static_cast<uint64_t>(aadLen) * 8ULL;
    uint64_t ctBits = static_cast<uint64_t>(cipherLen) * 8ULL;
    for (int i = 0; i < 8; ++i) {
        lenBlock[i] = static_cast<uint8_t>((aadBits >> (56 - i * 8)) & 0xFF);
        lenBlock[8 + i] = static_cast<uint8_t>((ctBits >> (56 - i * 8)) & 0xFF);
    }
    ghashUpdate(y, h, lenBlock, 16);
    uint8_t s0[16];
    aes128EncryptBlock(rk, j0, s0);
    for (int i = 0; i < 16; ++i) tagOut[i] = static_cast<uint8_t>(y[i] ^ s0[i]);
}

} // namespace portable_detail

inline bool generateRandomBytes(uint8_t* out, size_t len) {
    if (!out || len == 0) return false;
    std::ifstream urand("/dev/urandom", std::ios::binary);
    if (!urand) return false;
    urand.read(reinterpret_cast<char*>(out), static_cast<std::streamsize>(len));
    return urand.gcount() == static_cast<std::streamsize>(len);
}

inline bool hmacSha256(const uint8_t* key, size_t keyLen, const uint8_t* data, size_t dataLen,
                       std::array<uint8_t, 32>& out) {
    if (!key || keyLen == 0) return false;
    uint8_t kBlock[64]{};
    if (keyLen > 64) {
        portable_detail::sha256(key, keyLen, kBlock);
    } else {
        std::memcpy(kBlock, key, keyLen);
    }
    std::vector<uint8_t> inner(64 + dataLen);
    for (int i = 0; i < 64; ++i) inner[i] = static_cast<uint8_t>(kBlock[i] ^ 0x36u);
    if (data && dataLen > 0) {
        std::memcpy(inner.data() + 64, data, dataLen);
    }
    uint8_t innerHash[32];
    portable_detail::sha256(inner.data(), inner.size(), innerHash);

    uint8_t outer[64 + 32];
    for (int i = 0; i < 64; ++i) outer[i] = static_cast<uint8_t>(kBlock[i] ^ 0x5cu);
    std::memcpy(outer + 64, innerHash, 32);
    portable_detail::sha256(outer, sizeof(outer), out.data());
    return true;
}

inline bool aes128GcmEncrypt(const uint8_t key[16], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* plain, size_t plainLen, uint8_t* cipherOut, uint8_t tagOut[16]) {
    if (!key || !iv || !tagOut || (plainLen > 0 && (!plain || !cipherOut))) return false;
    uint8_t rk[176];
    portable_detail::aes128KeyExpand(key, rk);
    uint8_t zero[16]{};
    uint8_t h[16];
    portable_detail::aes128EncryptBlock(rk, zero, h);
    uint8_t j0[16]{};
    std::memcpy(j0, iv, 12);
    j0[15] = 1;
    if (plainLen > 0) {
        portable_detail::gcmCtrCrypt(rk, j0, plain, plainLen, cipherOut);
    }
    portable_detail::gcmComputeTag(rk, j0, h, aad, aadLen, cipherOut, plainLen, tagOut);
    return true;
}

inline bool aes128GcmDecrypt(const uint8_t key[16], const uint8_t iv[12], const uint8_t* aad, size_t aadLen,
                             const uint8_t* cipher, size_t cipherLen, const uint8_t tag[16], uint8_t* plainOut) {
    uint8_t rk[176];
    portable_detail::aes128KeyExpand(key, rk);
    uint8_t zero[16]{};
    uint8_t h[16];
    portable_detail::aes128EncryptBlock(rk, zero, h);
    uint8_t j0[16]{};
    std::memcpy(j0, iv, 12);
    j0[15] = 1;
    uint8_t expectedTag[16];
    portable_detail::gcmComputeTag(rk, j0, h, aad, aadLen, cipher, cipherLen, expectedTag);
    if (!constantTimeEqual(expectedTag, tag, 16)) {
        return false;
    }
    if (cipherLen > 0) {
        portable_detail::gcmCtrCrypt(rk, j0, cipher, cipherLen, plainOut);
    }
    return true;
}

#endif // _WIN32

inline bool generatePsk(WifiPsk& out) {
    return generateRandomBytes(out.data(), out.size());
}

inline bool generateNonce(WifiNonce& out) {
    return generateRandomBytes(out.data(), out.size());
}

inline uint32_t generateSessionId() {
    uint32_t id = 0;
    for (int attempt = 0; attempt < 8 && id == 0; ++attempt) {
        uint8_t b[4]{};
        if (generateRandomBytes(b, 4)) {
            id = readU32BE(b);
        }
    }
    return (id == 0) ? 1u : id;
}

inline bool derivePskFromPairingCode(const std::string& code, WifiPsk& out) {
    size_t start = 0;
    while (start < code.size() &&
           (code[start] == ' ' || code[start] == '\t' || code[start] == '\r' || code[start] == '\n')) {
        ++start;
    }
    size_t end = code.size();
    while (end > start &&
           (code[end - 1] == ' ' || code[end - 1] == '\t' || code[end - 1] == '\r' || code[end - 1] == '\n')) {
        --end;
    }
    if (start >= end) return false;
    std::string trimmed = code.substr(start, end - start);

    // PBKDF2-HMAC-SHA256 (10,000 iterations, 1 block = 32 bytes), matching WifiCrypto.java
    static constexpr const char kSalt[] = "NOMI-WIFI-PAIR-V1";
    std::vector<uint8_t> saltBlock(sizeof(kSalt) - 1 + 4);
    std::memcpy(saltBlock.data(), kSalt, sizeof(kSalt) - 1);
    writeU32BE(saltBlock.data() + (sizeof(kSalt) - 1), 1u);

    std::array<uint8_t, 32> u{};
    if (!hmacSha256(reinterpret_cast<const uint8_t*>(trimmed.data()), trimmed.size(), saltBlock.data(),
                    saltBlock.size(), u)) {
        return false;
    }
    std::array<uint8_t, 32> acc = u;
    for (int iter = 1; iter < 10000; ++iter) {
        if (!hmacSha256(reinterpret_cast<const uint8_t*>(trimmed.data()), trimmed.size(), u.data(), u.size(), u)) {
            return false;
        }
        for (size_t i = 0; i < 32; ++i) {
            acc[i] ^= u[i];
        }
    }
    out = acc;
    return true;
}

inline bool hmacSha256Trunc16(const std::array<uint8_t, 32>& key, uint8_t dirByte, const uint8_t* data, size_t len,
                              WifiHmacTag& tagOut) {
    std::vector<uint8_t> buf(1 + len);
    buf[0] = dirByte;
    if (data && len > 0) {
        std::memcpy(buf.data() + 1, data, len);
    }
    std::array<uint8_t, 32> full{};
    if (!hmacSha256(key.data(), key.size(), buf.data(), buf.size(), full)) {
        return false;
    }
    std::memcpy(tagOut.data(), full.data(), UDP_HMAC_TAG_LEN);
    return true;
}

inline bool computeHandshakeTag(const WifiPsk& psk, uint16_t uplinkPort, uint16_t downlinkPort, uint32_t sessionId,
                                const WifiNonce& watchNonce, const WifiNonce& pcNonce, WifiHmacTag& tagOut) {
    std::string transcript = "NOMI_HANDSHAKE_V1|" + std::to_string(uplinkPort) + "|" + std::to_string(downlinkPort) +
                             "|" + u32ToHex8(sessionId) + "|" + toHex(watchNonce.data(), watchNonce.size()) + "|" +
                             toHex(pcNonce.data(), pcNonce.size());
    std::array<uint8_t, 32> full{};
    if (!hmacSha256(psk.data(), psk.size(), reinterpret_cast<const uint8_t*>(transcript.data()), transcript.size(),
                    full)) {
        return false;
    }
    std::memcpy(tagOut.data(), full.data(), UDP_HMAC_TAG_LEN);
    return true;
}

inline std::string formatPcHere(const WifiPsk& psk, uint16_t uplinkPort, uint16_t downlinkPort, uint32_t sessionId,
                                const WifiNonce& watchNonce, const WifiNonce& pcNonce) {
    WifiHmacTag tag{};
    if (!computeHandshakeTag(psk, uplinkPort, downlinkPort, sessionId, watchNonce, pcNonce, tag)) {
        return "";
    }
    return std::string(DISCOVER_PC_PREFIX) + std::to_string(uplinkPort) + ":" + std::to_string(downlinkPort) + ":" +
           u32ToHex8(sessionId) + ":" + toHex(watchNonce.data(), watchNonce.size()) + ":" +
           toHex(pcNonce.data(), pcNonce.size()) + ":" + toHex(tag.data(), tag.size());
}

inline bool parseWatchHelloNonce(const std::string& msg, WifiNonce& watchNonceOut) {
    size_t prefixLen = std::strlen(DISCOVER_WATCH_PREFIX);
    if (msg.size() <= prefixLen || msg.compare(0, prefixLen, DISCOVER_WATCH_PREFIX) != 0) {
        return false;
    }
    std::string rest = msg.substr(prefixLen);
    // Format: <battery>:<srKhz>:<watchNonceHex32>
    size_t c1 = rest.find(':');
    if (c1 == std::string::npos) return false;
    size_t c2 = rest.find(':', c1 + 1);
    if (c2 == std::string::npos) return false;
    std::string nonceHex = rest.substr(c2 + 1);
    return fromHex(nonceHex, watchNonceOut.data(), watchNonceOut.size());
}

inline bool parseAndVerifyPcHere(const std::string& msg, const WifiPsk& psk, const WifiNonce& expectedWatchNonce,
                                 WifiHandshakeOffer& out) {
    size_t prefixLen = std::strlen(DISCOVER_PC_PREFIX);
    if (msg.size() <= prefixLen || msg.compare(0, prefixLen, DISCOVER_PC_PREFIX) != 0) {
        return false;
    }
    std::string rest = msg.substr(prefixLen);
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= rest.size()) {
        size_t next = rest.find(':', pos);
        if (next == std::string::npos) {
            parts.push_back(rest.substr(pos));
            break;
        }
        parts.push_back(rest.substr(pos, next - pos));
        pos = next + 1;
    }
    if (parts.size() != 6) return false;

    auto parsePortStr = [](const std::string& s, uint16_t& pOut) -> bool {
        if (s.empty() || s.size() > 5) return false;
        uint32_t v = 0;
        for (char c : s) {
            if (c < '0' || c > '9') return false;
            v = v * 10u + static_cast<uint32_t>(c - '0');
        }
        if (v < 1024u || v > 65535u) return false;
        pOut = static_cast<uint16_t>(v);
        return true;
    };

    uint16_t upPort = 0;
    uint16_t downPort = 0;
    if (!parsePortStr(parts[0], upPort) || !parsePortStr(parts[1], downPort)) return false;

    uint8_t sidBytes[4]{};
    WifiNonce wNonce{};
    WifiNonce pNonce{};
    WifiHmacTag tag{};
    if (!fromHex(parts[2], sidBytes, 4) || !fromHex(parts[3], wNonce.data(), wNonce.size()) ||
        !fromHex(parts[4], pNonce.data(), pNonce.size()) || !fromHex(parts[5], tag.data(), tag.size())) {
        return false;
    }
    uint32_t sid = readU32BE(sidBytes);
    if (sid == 0) return false;
    if (!constantTimeEqual(wNonce.data(), expectedWatchNonce.data(), UDP_NONCE_LEN)) {
        return false;
    }
    WifiHmacTag expectedTag{};
    if (!computeHandshakeTag(psk, upPort, downPort, sid, wNonce, pNonce, expectedTag)) {
        return false;
    }
    if (!constantTimeEqual(tag.data(), expectedTag.data(), UDP_HMAC_TAG_LEN)) {
        return false;
    }
    out.uplinkPort = upPort;
    out.downlinkPort = downPort;
    out.sessionId = sid;
    out.watchNonce = wNonce;
    out.pcNonce = pNonce;
    out.tag = tag;
    return true;
}

inline bool deriveSessionKeys(const WifiPsk& psk, uint32_t sessionId, const WifiNonce& watchNonce,
                              const WifiNonce& pcNonce, WifiSessionKeys& out) {
    uint8_t sidBytes[4];
    writeU32BE(sidBytes, sessionId);

    auto deriveWithLabel = [&](const char* label, std::array<uint8_t, 32>& dest) -> bool {
        size_t lLen = std::strlen(label);
        std::vector<uint8_t> msg(lLen + 4 + UDP_NONCE_LEN * 2);
        std::memcpy(msg.data(), label, lLen);
        std::memcpy(msg.data() + lLen, sidBytes, 4);
        std::memcpy(msg.data() + lLen + 4, watchNonce.data(), UDP_NONCE_LEN);
        std::memcpy(msg.data() + lLen + 4 + UDP_NONCE_LEN, pcNonce.data(), UDP_NONCE_LEN);
        return hmacSha256(psk.data(), psk.size(), msg.data(), msg.size(), dest);
    };

    std::array<uint8_t, 32> authKey{};
    std::array<uint8_t, 32> encFull{};
    if (!deriveWithLabel("NOMI_SESS_AUTH_V1|", authKey) || !deriveWithLabel("NOMI_SESS_ENC_V1|", encFull)) {
        return false;
    }
    out.sessionId = sessionId;
    out.authKey = authKey;
    std::memcpy(out.encKey.data(), encFull.data(), 16);
    return true;
}

inline void buildGcmIv(uint8_t dirByte, uint32_t sessionId, uint64_t seq, uint8_t ivOut[UDP_GCM_IV_LEN]) {
    ivOut[0] = dirByte;
    ivOut[1] = 0;
    writeU32BE(ivOut + 2, sessionId);
    writeU48BE(ivOut + 6, seq);
}

inline void writeHeader(uint8_t* dst, uint8_t type, uint8_t flags, uint8_t battery, uint8_t srKhz, uint32_t sessionId,
                        uint64_t seq) {
    dst[0] = type;
    dst[1] = flags;
    dst[2] = battery;
    dst[3] = srKhz;
    writeU32BE(dst + 4, sessionId);
    writeU48BE(dst + 8, seq);
}

inline size_t buildAuthenticatedHeaderOnlyPacket(const WifiSessionKeys& keys, uint8_t dirByte, uint8_t type,
                                                 uint8_t flags, uint8_t battery, uint8_t srKhz, uint64_t seq,
                                                 uint8_t* dst, size_t dstCap) {
    if (!dst || dstCap < UDP_MIN_AUTH_PACKET_LEN) return 0;
    writeHeader(dst, type, flags, battery, srKhz, keys.sessionId, seq);
    WifiHmacTag tag{};
    if (!hmacSha256Trunc16(keys.authKey, dirByte, dst, UDP_HEADER_LEN, tag)) {
        return 0;
    }
    std::memcpy(dst + UDP_HEADER_LEN, tag.data(), UDP_HMAC_TAG_LEN);
    return UDP_MIN_AUTH_PACKET_LEN;
}

inline size_t buildAuthenticatedAudioPacket(const WifiSessionKeys& keys, uint8_t dirByte, uint8_t type, uint8_t flags,
                                            uint8_t battery, uint8_t srKhz, uint64_t seq, const uint8_t* pcmPlain,
                                            size_t pcmLen, uint8_t* dst, size_t dstCap) {
    size_t totalLen = UDP_HEADER_LEN + pcmLen + UDP_GCM_TAG_LEN + UDP_HMAC_TAG_LEN;
    if (!dst || !pcmPlain || pcmLen == 0 || dstCap < totalLen) return 0;
    uint8_t effectiveFlags = static_cast<uint8_t>(flags | FLAG_ENCRYPTED);
    writeHeader(dst, type, effectiveFlags, battery, srKhz, keys.sessionId, seq);

    uint8_t iv[UDP_GCM_IV_LEN];
    buildGcmIv(dirByte, keys.sessionId, seq, iv);
    if (!aes128GcmEncrypt(keys.encKey.data(), iv, dst, UDP_HEADER_LEN, pcmPlain, pcmLen, dst + UDP_HEADER_LEN,
                          dst + UDP_HEADER_LEN + pcmLen)) {
        return 0;
    }

    size_t macInputLen = UDP_HEADER_LEN + pcmLen + UDP_GCM_TAG_LEN;
    WifiHmacTag hmacTag{};
    if (!hmacSha256Trunc16(keys.authKey, dirByte, dst, macInputLen, hmacTag)) {
        return 0;
    }
    std::memcpy(dst + macInputLen, hmacTag.data(), UDP_HMAC_TAG_LEN);
    return totalLen;
}

inline bool verifyAndOpenPacket(const WifiSessionKeys& keys, WifiReplayWindow& replayWindow, uint8_t expectedDirByte,
                                const uint8_t* pkt, size_t pktLen, uint8_t* plainOut, size_t plainCap,
                                WifiDecodedPacket& out) {
    if (!pkt || pktLen < UDP_MIN_AUTH_PACKET_LEN) return false;
    uint32_t sessionId = readU32BE(pkt + 4);
    if (sessionId != keys.sessionId) return false;
    uint64_t seq = readU48BE(pkt + 8);
    if (!replayWindow.isAcceptable(seq)) return false;

    size_t macInputLen = pktLen - UDP_HMAC_TAG_LEN;
    WifiHmacTag expectedTag{};
    if (!hmacSha256Trunc16(keys.authKey, expectedDirByte, pkt, macInputLen, expectedTag)) {
        return false;
    }
    if (!constantTimeEqual(expectedTag.data(), pkt + macInputLen, UDP_HMAC_TAG_LEN)) {
        return false;
    }

    uint8_t type = pkt[0];
    uint8_t flags = pkt[1];
    size_t bodyLen = macInputLen - UDP_HEADER_LEN;
    size_t plainLen = 0;

    if (type == TYPE_MIC_AUDIO || type == TYPE_SPK_AUDIO) {
        if ((flags & FLAG_ENCRYPTED) == 0 || bodyLen <= UDP_GCM_TAG_LEN) return false;
        plainLen = bodyLen - UDP_GCM_TAG_LEN;
        if (!plainOut || plainCap < plainLen) return false;
        uint8_t iv[UDP_GCM_IV_LEN];
        buildGcmIv(expectedDirByte, sessionId, seq, iv);
        if (!aes128GcmDecrypt(keys.encKey.data(), iv, pkt, UDP_HEADER_LEN, pkt + UDP_HEADER_LEN, plainLen,
                              pkt + UDP_HEADER_LEN + plainLen, plainOut)) {
            return false;
        }
    } else if (type == TYPE_CTRL || type == TYPE_HEARTBEAT) {
        if (bodyLen != 0) return false;
    } else {
        return false;
    }

    if (!replayWindow.accept(seq)) {
        return false;
    }

    out.type = type;
    out.flags = flags;
    out.battery = pkt[2];
    out.srKhz = pkt[3];
    out.sessionId = sessionId;
    out.seq = seq;
    out.payloadLen = plainLen;
    return true;
}

} // namespace crypto
} // namespace nomi
