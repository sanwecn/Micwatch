#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <utility>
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
#include <wincrypt.h>
#else
#include <fstream>
#endif

namespace nomi {

namespace crypto_detail {

inline void secureZero(void* ptr, size_t len) {
    if (!ptr || len == 0) return;
#ifdef _WIN32
    SecureZeroMemory(ptr, len);
#else
    volatile uint8_t* p = static_cast<volatile uint8_t*>(ptr);
    for (size_t i = 0; i < len; ++i) {
        p[i] = 0;
    }
#endif
}

inline bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

inline void writeBe64(uint8_t* dst, uint64_t val) {
    dst[0] = static_cast<uint8_t>((val >> 56) & 0xFFu);
    dst[1] = static_cast<uint8_t>((val >> 48) & 0xFFu);
    dst[2] = static_cast<uint8_t>((val >> 40) & 0xFFu);
    dst[3] = static_cast<uint8_t>((val >> 32) & 0xFFu);
    dst[4] = static_cast<uint8_t>((val >> 24) & 0xFFu);
    dst[5] = static_cast<uint8_t>((val >> 16) & 0xFFu);
    dst[6] = static_cast<uint8_t>((val >> 8) & 0xFFu);
    dst[7] = static_cast<uint8_t>(val & 0xFFu);
}

inline uint64_t readBe64(const uint8_t* src) {
    return (static_cast<uint64_t>(src[0]) << 56) | (static_cast<uint64_t>(src[1]) << 48) |
           (static_cast<uint64_t>(src[2]) << 40) | (static_cast<uint64_t>(src[3]) << 32) |
           (static_cast<uint64_t>(src[4]) << 24) | (static_cast<uint64_t>(src[5]) << 16) |
           (static_cast<uint64_t>(src[6]) << 8) | static_cast<uint64_t>(src[7]);
}

inline std::string toHex(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0Fu];
        out[i * 2 + 1] = kHex[data[i] & 0x0Fu];
    }
    return out;
}

inline std::string toUpperHex(const uint8_t* data, size_t len) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.resize(len * 2);
    for (size_t i = 0; i < len; ++i) {
        out[i * 2] = kHex[(data[i] >> 4) & 0x0Fu];
        out[i * 2 + 1] = kHex[data[i] & 0x0Fu];
    }
    return out;
}

inline int hexNibble(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return 10 + (c - 'a');
    if (c >= 'A' && c <= 'F') return 10 + (c - 'A');
    return -1;
}

inline bool fromHex(const std::string& hex, uint8_t* out, size_t expectedBytes) {
    if (hex.size() != expectedBytes * 2) return false;
    for (size_t i = 0; i < expectedBytes; ++i) {
        int hi = hexNibble(hex[i * 2]);
        int lo = hexNibble(hex[i * 2 + 1]);
        if (hi < 0 || lo < 0) return false;
        out[i] = static_cast<uint8_t>((hi << 4) | lo);
    }
    return true;
}

#ifdef _WIN32

inline bool fillRandomBytes(uint8_t* dst, size_t len) {
    if (len == 0) return true;
    return BCryptGenRandom(nullptr, dst, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
}

inline bool sha256Bytes(const uint8_t* data, size_t len, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) != 0) {
        return false;
    }
    DWORD objLen = 0;
    DWORD cbData = 0;
    bool ok = false;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) ==
            0 &&
        objLen > 0) {
        std::vector<uint8_t> hashObj(objLen, 0);
        BCRYPT_HASH_HANDLE hHash = nullptr;
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objLen, nullptr, 0, 0) == 0) {
            ok = true;
            if (data && len > 0) {
                ok = (BCryptHashData(hHash, const_cast<PUCHAR>(data), static_cast<ULONG>(len), 0) == 0);
            }
            if (ok) {
                ok = (BCryptFinishHash(hHash, out, 32, 0) == 0);
            }
            BCryptDestroyHash(hHash);
        }
        secureZero(hashObj.data(), hashObj.size());
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

inline bool hmacSha256Parts(const uint8_t* key, size_t keyLen,
                            const std::vector<std::pair<const uint8_t*, size_t>>& parts, uint8_t out[32]) {
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return false;
    }
    DWORD objLen = 0;
    DWORD cbData = 0;
    bool ok = false;
    if (BCryptGetProperty(hAlg, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData, 0) ==
            0 &&
        objLen > 0) {
        std::vector<uint8_t> hashObj(objLen, 0);
        BCRYPT_HASH_HANDLE hHash = nullptr;
        if (BCryptCreateHash(hAlg, &hHash, hashObj.data(), objLen, const_cast<PUCHAR>(key), static_cast<ULONG>(keyLen),
                             0) == 0) {
            ok = true;
            for (const auto& p : parts) {
                if (p.first && p.second > 0) {
                    if (BCryptHashData(hHash, const_cast<PUCHAR>(p.first), static_cast<ULONG>(p.second), 0) != 0) {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok) {
                ok = (BCryptFinishHash(hHash, out, 32, 0) == 0);
            }
            BCryptDestroyHash(hHash);
        }
        secureZero(hashObj.data(), hashObj.size());
    }
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return ok;
}

class Aes256GcmKey {
public:
    Aes256GcmKey() = default;
    ~Aes256GcmKey() { reset(); }

    Aes256GcmKey(const Aes256GcmKey&) = delete;
    Aes256GcmKey& operator=(const Aes256GcmKey&) = delete;

    bool init(const uint8_t key[32]) {
        reset();
        if (BCryptOpenAlgorithmProvider(&hAlg_, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
            reset();
            return false;
        }
        if (BCryptSetProperty(hAlg_, BCRYPT_CHAINING_MODE,
                              reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(BCRYPT_CHAIN_MODE_GCM)),
                              sizeof(BCRYPT_CHAIN_MODE_GCM), 0) != 0) {
            reset();
            return false;
        }
        DWORD objLen = 0;
        DWORD cbData = 0;
        if (BCryptGetProperty(hAlg_, BCRYPT_OBJECT_LENGTH, reinterpret_cast<PUCHAR>(&objLen), sizeof(objLen), &cbData,
                              0) != 0 ||
            objLen == 0) {
            reset();
            return false;
        }
        keyObj_.assign(objLen, 0);
        if (BCryptGenerateSymmetricKey(hAlg_, &hKey_, keyObj_.data(), objLen, const_cast<PUCHAR>(key), 32, 0) != 0) {
            reset();
            return false;
        }
        return true;
    }

    void reset() {
        if (hKey_) {
            BCryptDestroyKey(hKey_);
            hKey_ = nullptr;
        }
        if (hAlg_) {
            BCryptCloseAlgorithmProvider(hAlg_, 0);
            hAlg_ = nullptr;
        }
        if (!keyObj_.empty()) {
            secureZero(keyObj_.data(), keyObj_.size());
            keyObj_.clear();
        }
    }

    bool isReady() const { return hKey_ != nullptr; }

    bool encrypt(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* pt, size_t ptLen,
                 uint8_t* ctOut, uint8_t tagOut[16]) const {
        if (!hKey_) return false;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = 12;
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = static_cast<ULONG>(aadLen);
        authInfo.pbTag = tagOut;
        authInfo.cbTag = 16;

        ULONG outLen = 0;
        NTSTATUS st = BCryptEncrypt(hKey_, const_cast<PUCHAR>(pt), static_cast<ULONG>(ptLen), &authInfo, nullptr, 0,
                                    ctOut, static_cast<ULONG>(ptLen), &outLen, 0);
        return st == 0 && outLen == ptLen;
    }

    bool decrypt(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* ct, size_t ctLen,
                 const uint8_t tag[16], uint8_t* ptOut) const {
        if (!hKey_) return false;
        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = 12;
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = static_cast<ULONG>(aadLen);
        authInfo.pbTag = const_cast<PUCHAR>(tag);
        authInfo.cbTag = 16;

        ULONG outLen = 0;
        NTSTATUS st = BCryptDecrypt(hKey_, const_cast<PUCHAR>(ct), static_cast<ULONG>(ctLen), &authInfo, nullptr, 0,
                                    ptOut, static_cast<ULONG>(ctLen), &outLen, 0);
        return st == 0 && outLen == ctLen;
    }

private:
    BCRYPT_ALG_HANDLE hAlg_ = nullptr;
    BCRYPT_KEY_HANDLE hKey_ = nullptr;
    std::vector<uint8_t> keyObj_;
};

#else // Non-Windows portable implementation strictly for Linux C++20 unit test builds

inline bool fillRandomBytes(uint8_t* dst, size_t len) {
    if (len == 0) return true;
    std::ifstream urandom("/dev/urandom", std::ios::in | std::ios::binary);
    if (!urandom) return false;
    urandom.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(len));
    return urandom.gcount() == static_cast<std::streamsize>(len);
}

inline uint32_t rotr32(uint32_t x, uint32_t n) {
    return (x >> n) | (x << (32u - n));
}

class Sha256 {
public:
    Sha256() { reset(); }

    void reset() {
        h_[0] = 0x6a09e667u;
        h_[1] = 0xbb67ae85u;
        h_[2] = 0x3c6ef372u;
        h_[3] = 0xa54ff53au;
        h_[4] = 0x510e527fu;
        h_[5] = 0x9b05688cu;
        h_[6] = 0x1f83d9abu;
        h_[7] = 0x5be0cd19u;
        bufLen_ = 0;
        totalBits_ = 0;
    }

    void update(const uint8_t* data, size_t len) {
        if (!data || len == 0) return;
        totalBits_ += static_cast<uint64_t>(len) * 8ULL;
        size_t i = 0;
        if (bufLen_ > 0) {
            size_t take = std::min(len, 64u - bufLen_);
            std::memcpy(buf_ + bufLen_, data, take);
            bufLen_ += take;
            i += take;
            if (bufLen_ == 64u) {
                compress(buf_);
                bufLen_ = 0;
            }
        }
        while (i + 64u <= len) {
            compress(data + i);
            i += 64u;
        }
        if (i < len) {
            bufLen_ = len - i;
            std::memcpy(buf_, data + i, bufLen_);
        }
    }

    void finish(uint8_t out[32]) {
        buf_[bufLen_++] = 0x80u;
        if (bufLen_ > 56u) {
            std::memset(buf_ + bufLen_, 0, 64u - bufLen_);
            compress(buf_);
            bufLen_ = 0;
        }
        std::memset(buf_ + bufLen_, 0, 56u - bufLen_);
        writeBe64(buf_ + 56, totalBits_);
        compress(buf_);
        for (int i = 0; i < 8; ++i) {
            out[i * 4] = static_cast<uint8_t>((h_[i] >> 24) & 0xFFu);
            out[i * 4 + 1] = static_cast<uint8_t>((h_[i] >> 16) & 0xFFu);
            out[i * 4 + 2] = static_cast<uint8_t>((h_[i] >> 8) & 0xFFu);
            out[i * 4 + 3] = static_cast<uint8_t>(h_[i] & 0xFFu);
        }
    }

private:
    void compress(const uint8_t block[64]) {
        static constexpr uint32_t kK[64] = {
            0x428a2f98u, 0x71374491u, 0xb5c0fbcfu, 0xe9b5dba5u, 0x3956c25bu, 0x59f111f1u, 0x923f82a4u, 0xab1c5ed5u,
            0xd807aa98u, 0x12835b01u, 0x243185beu, 0x550c7dc3u, 0x72be5d74u, 0x80deb1feu, 0x9bdc06a7u, 0xc19bf174u,
            0xe49b69c1u, 0xefbe4786u, 0x0fc19dc6u, 0x240ca1ccu, 0x2de92c6fu, 0x4a7484aau, 0x5cb0a9dcu, 0x76f988dau,
            0x983e5152u, 0xa831c66du, 0xb00327c8u, 0xbf597fc7u, 0xc6e00bf3u, 0xd5a79147u, 0x06ca6351u, 0x14292967u,
            0x27b70a85u, 0x2e1b2138u, 0x4d2c6dfcu, 0x53380d13u, 0x650a7354u, 0x766a0abbu, 0x81c2c92eu, 0x92722c85u,
            0xa2bfe8a1u, 0xa81a664bu, 0xc24b8b70u, 0xc76c51a3u, 0xd192e819u, 0xd6990624u, 0xf40e3585u, 0x106aa070u,
            0x19a4c116u, 0x1e376c08u, 0x2748774cu, 0x34b0bcb5u, 0x391c0cb3u, 0x4ed8aa4au, 0x5b9cca4fu, 0x682e6ff3u,
            0x748f82eeu, 0x78a5636fu, 0x84c87814u, 0x8cc70208u, 0x90befffau, 0xa4506cebu, 0xbef9a3f7u, 0xc67178f2u};
        uint32_t w[64];
        for (int i = 0; i < 16; ++i) {
            w[i] = (static_cast<uint32_t>(block[i * 4]) << 24) | (static_cast<uint32_t>(block[i * 4 + 1]) << 16) |
                   (static_cast<uint32_t>(block[i * 4 + 2]) << 8) | static_cast<uint32_t>(block[i * 4 + 3]);
        }
        for (int i = 16; i < 64; ++i) {
            uint32_t s0 = rotr32(w[i - 15], 7) ^ rotr32(w[i - 15], 18) ^ (w[i - 15] >> 3);
            uint32_t s1 = rotr32(w[i - 2], 17) ^ rotr32(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        uint32_t a = h_[0], b = h_[1], c = h_[2], d = h_[3];
        uint32_t e = h_[4], f = h_[5], g = h_[6], h = h_[7];
        for (int i = 0; i < 64; ++i) {
            uint32_t s1 = rotr32(e, 6) ^ rotr32(e, 11) ^ rotr32(e, 25);
            uint32_t ch = (e & f) ^ ((~e) & g);
            uint32_t temp1 = h + s1 + ch + kK[i] + w[i];
            uint32_t s0 = rotr32(a, 2) ^ rotr32(a, 13) ^ rotr32(a, 22);
            uint32_t maj = (a & b) ^ (a & c) ^ (b & c);
            uint32_t temp2 = s0 + maj;
            h = g;
            g = f;
            f = e;
            e = d + temp1;
            d = c;
            c = b;
            b = a;
            a = temp1 + temp2;
        }
        h_[0] += a;
        h_[1] += b;
        h_[2] += c;
        h_[3] += d;
        h_[4] += e;
        h_[5] += f;
        h_[6] += g;
        h_[7] += h;
    }

    uint32_t h_[8]{};
    uint8_t buf_[64]{};
    size_t bufLen_ = 0;
    uint64_t totalBits_ = 0;
};

inline bool sha256Bytes(const uint8_t* data, size_t len, uint8_t out[32]) {
    if (!out || (!data && len > 0)) return false;
    Sha256 sha;
    if (data && len > 0) {
        sha.update(data, len);
    }
    sha.finish(out);
    return true;
}

inline bool hmacSha256Parts(const uint8_t* key, size_t keyLen,
                            const std::vector<std::pair<const uint8_t*, size_t>>& parts, uint8_t out[32]) {
    if (!out || (!key && keyLen > 0)) return false;
    uint8_t kBlock[64]{};
    if (keyLen > 64) {
        Sha256 sha;
        sha.update(key, keyLen);
        sha.finish(kBlock);
    } else if (keyLen > 0) {
        std::memcpy(kBlock, key, keyLen);
    }
    uint8_t ipad[64];
    uint8_t opad[64];
    for (int i = 0; i < 64; ++i) {
        ipad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x36u);
        opad[i] = static_cast<uint8_t>(kBlock[i] ^ 0x5cu);
    }
    Sha256 inner;
    inner.update(ipad, 64);
    for (const auto& p : parts) {
        if (p.first && p.second > 0) {
            inner.update(p.first, p.second);
        }
    }
    uint8_t innerHash[32];
    inner.finish(innerHash);

    Sha256 outer;
    outer.update(opad, 64);
    outer.update(innerHash, 32);
    outer.finish(out);
    secureZero(kBlock, sizeof(kBlock));
    secureZero(ipad, sizeof(ipad));
    secureZero(opad, sizeof(opad));
    secureZero(innerHash, sizeof(innerHash));
    return true;
}

// Reference AES-256-GCM (NIST FIPS 197 + SP 800-38D) for non-Windows Linux unit tests only
class Aes256GcmKey {
public:
    Aes256GcmKey() = default;
    ~Aes256GcmKey() { reset(); }

    Aes256GcmKey(const Aes256GcmKey&) = delete;
    Aes256GcmKey& operator=(const Aes256GcmKey&) = delete;

    bool init(const uint8_t key[32]) {
        static constexpr uint8_t kRcon[7] = {0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
        std::memcpy(rk_, key, 32);
        size_t bytesGenerated = 32;
        int rconIdx = 0;
        while (bytesGenerated < 240) {
            uint8_t tmp[4];
            std::memcpy(tmp, rk_ + bytesGenerated - 4, 4);
            if (bytesGenerated % 32 == 0) {
                uint8_t t = tmp[0];
                tmp[0] = sbox(tmp[1]) ^ kRcon[rconIdx++];
                tmp[1] = sbox(tmp[2]);
                tmp[2] = sbox(tmp[3]);
                tmp[3] = sbox(t);
            } else if (bytesGenerated % 32 == 16) {
                for (int i = 0; i < 4; ++i) tmp[i] = sbox(tmp[i]);
            }
            for (int i = 0; i < 4; ++i) {
                rk_[bytesGenerated + i] = static_cast<uint8_t>(rk_[bytesGenerated - 32 + i] ^ tmp[i]);
            }
            bytesGenerated += 4;
        }
        uint8_t zero[16]{};
        aesEncryptBlock(zero, h_);
        ready_ = true;
        return true;
    }

    void reset() {
        secureZero(rk_, sizeof(rk_));
        secureZero(h_, sizeof(h_));
        ready_ = false;
    }

    bool isReady() const { return ready_; }

    bool encrypt(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* pt, size_t ptLen,
                 uint8_t* ctOut, uint8_t tagOut[16]) const {
        if (!ready_) return false;
        uint8_t j0[16]{};
        std::memcpy(j0, nonce, 12);
        j0[15] = 1;

        uint8_t ctr[16];
        std::memcpy(ctr, j0, 16);
        gctr(ctr, pt, ptLen, ctOut);

        uint8_t s[16]{};
        ghash(aad, aadLen, ctOut, ptLen, s);
        uint8_t eJ0[16];
        aesEncryptBlock(j0, eJ0);
        for (int i = 0; i < 16; ++i) {
            tagOut[i] = static_cast<uint8_t>(s[i] ^ eJ0[i]);
        }
        return true;
    }

    bool decrypt(const uint8_t nonce[12], const uint8_t* aad, size_t aadLen, const uint8_t* ct, size_t ctLen,
                 const uint8_t tag[16], uint8_t* ptOut) const {
        if (!ready_) return false;
        uint8_t j0[16]{};
        std::memcpy(j0, nonce, 12);
        j0[15] = 1;

        uint8_t s[16]{};
        ghash(aad, aadLen, ct, ctLen, s);
        uint8_t eJ0[16];
        aesEncryptBlock(j0, eJ0);
        uint8_t expectedTag[16];
        for (int i = 0; i < 16; ++i) {
            expectedTag[i] = static_cast<uint8_t>(s[i] ^ eJ0[i]);
        }
        if (!constantTimeEqual(expectedTag, tag, 16)) {
            return false;
        }
        uint8_t ctr[16];
        std::memcpy(ctr, j0, 16);
        gctr(ctr, ct, ctLen, ptOut);
        return true;
    }

private:
    static uint8_t sbox(uint8_t x) {
        static constexpr uint8_t kSbox[256] = {
            0x63, 0x7c, 0x77, 0x7b, 0xf2, 0x6b, 0x6f, 0xc5, 0x30, 0x01, 0x67, 0x2b, 0xfe, 0xd7, 0xab, 0x76, 0xca, 0x82,
            0xc9, 0x7d, 0xfa, 0x59, 0x47, 0xf0, 0xad, 0xd4, 0xa2, 0xaf, 0x9c, 0xa4, 0x72, 0xc0, 0xb7, 0xfd, 0x93, 0x26,
            0x36, 0x3f, 0xf7, 0xcc, 0x34, 0xa5, 0xe5, 0xf1, 0x71, 0xd8, 0x31, 0x15, 0x04, 0xc7, 0x23, 0xc3, 0x18, 0x96,
            0x05, 0x9a, 0x07, 0x12, 0x80, 0xe2, 0xeb, 0x27, 0xb2, 0x75, 0x09, 0x83, 0x2c, 0x1a, 0x1b, 0x6e, 0x5a, 0xa0,
            0x52, 0x3b, 0xd6, 0xb3, 0x29, 0xe3, 0x2f, 0x84, 0x53, 0xd1, 0x00, 0xed, 0x20, 0xfc, 0xb1, 0x5b, 0x6a, 0xcb,
            0xbe, 0x39, 0x4a, 0x4c, 0x58, 0xcf, 0xd0, 0xef, 0xaa, 0xfb, 0x43, 0x4d, 0x33, 0x85, 0x45, 0xf9, 0x02, 0x7f,
            0x50, 0x3c, 0x9f, 0xa8, 0x51, 0xa3, 0x40, 0x8f, 0x92, 0x9d, 0x38, 0xf5, 0xbc, 0xb6, 0xda, 0x21, 0x10, 0xff,
            0xf3, 0xd2, 0xcd, 0x0c, 0x13, 0xec, 0x5f, 0x97, 0x44, 0x17, 0xc4, 0xa7, 0x7e, 0x3d, 0x64, 0x5d, 0x19, 0x73,
            0x60, 0x81, 0x4f, 0xdc, 0x22, 0x2a, 0x90, 0x88, 0x46, 0xee, 0xb8, 0x14, 0xde, 0x5e, 0x0b, 0xdb, 0xe0, 0x32,
            0x3a, 0x0a, 0x49, 0x06, 0x24, 0x5c, 0xc2, 0xd3, 0xac, 0x62, 0x91, 0x95, 0xe4, 0x79, 0xe7, 0xc8, 0x37, 0x6d,
            0x8d, 0xd5, 0x4e, 0xa9, 0x6c, 0x56, 0xf4, 0xea, 0x65, 0x7a, 0xae, 0x08, 0xba, 0x78, 0x25, 0x2e, 0x1c, 0xa6,
            0xb4, 0xc6, 0xe8, 0xdd, 0x74, 0x1f, 0x4b, 0xbd, 0x8b, 0x8a, 0x70, 0x3e, 0xb5, 0x66, 0x48, 0x03, 0xf6, 0x0e,
            0x61, 0x35, 0x57, 0xb9, 0x86, 0xc1, 0x1d, 0x9e, 0xe1, 0xf8, 0x98, 0x11, 0x69, 0xd9, 0x8e, 0x94, 0x9b, 0x1e,
            0x87, 0xe9, 0xce, 0x55, 0x28, 0xdf, 0x8c, 0xa1, 0x89, 0x0d, 0xbf, 0xe6, 0x42, 0x68, 0x41, 0x99, 0x2d, 0x0f,
            0xb0, 0x54, 0xbb, 0x16};
        return kSbox[x];
    }

    static uint8_t xtime(uint8_t x) { return static_cast<uint8_t>((x << 1) ^ ((x & 0x80u) ? 0x1bu : 0x00u)); }

    void aesEncryptBlock(const uint8_t in[16], uint8_t out[16]) const {
        uint8_t st[16];
        for (int i = 0; i < 16; ++i) st[i] = static_cast<uint8_t>(in[i] ^ rk_[i]);
        for (int round = 1; round <= 14; ++round) {
            for (int i = 0; i < 16; ++i) st[i] = sbox(st[i]);
            uint8_t t = st[1];
            st[1] = st[5];
            st[5] = st[9];
            st[9] = st[13];
            st[13] = t;
            std::swap(st[2], st[10]);
            std::swap(st[6], st[14]);
            t = st[15];
            st[15] = st[11];
            st[11] = st[7];
            st[7] = st[3];
            st[3] = t;
            if (round < 14) {
                for (int c = 0; c < 4; ++c) {
                    int idx = c * 4;
                    uint8_t a0 = st[idx], a1 = st[idx + 1], a2 = st[idx + 2], a3 = st[idx + 3];
                    uint8_t xr = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                    st[idx] ^= static_cast<uint8_t>(xtime(static_cast<uint8_t>(a0 ^ a1)) ^ xr);
                    st[idx + 1] ^= static_cast<uint8_t>(xtime(static_cast<uint8_t>(a1 ^ a2)) ^ xr);
                    st[idx + 2] ^= static_cast<uint8_t>(xtime(static_cast<uint8_t>(a2 ^ a3)) ^ xr);
                    st[idx + 3] ^= static_cast<uint8_t>(xtime(static_cast<uint8_t>(a3 ^ a0)) ^ xr);
                }
            }
            const uint8_t* rk = rk_ + round * 16;
            for (int i = 0; i < 16; ++i) st[i] ^= rk[i];
        }
        std::memcpy(out, st, 16);
    }

    static void inc32(uint8_t cb[16]) {
        uint32_t c = (static_cast<uint32_t>(cb[12]) << 24) | (static_cast<uint32_t>(cb[13]) << 16) |
                     (static_cast<uint32_t>(cb[14]) << 8) | static_cast<uint32_t>(cb[15]);
        ++c;
        cb[12] = static_cast<uint8_t>((c >> 24) & 0xFFu);
        cb[13] = static_cast<uint8_t>((c >> 16) & 0xFFu);
        cb[14] = static_cast<uint8_t>((c >> 8) & 0xFFu);
        cb[15] = static_cast<uint8_t>(c & 0xFFu);
    }

    void gctr(uint8_t ctr[16], const uint8_t* in, size_t len, uint8_t* out) const {
        uint8_t ks[16];
        size_t off = 0;
        while (off < len) {
            inc32(ctr);
            aesEncryptBlock(ctr, ks);
            size_t take = std::min<size_t>(16, len - off);
            for (size_t i = 0; i < take; ++i) {
                out[off + i] = static_cast<uint8_t>(in[off + i] ^ ks[i]);
            }
            off += take;
        }
    }

    static void gfMul(const uint8_t x[16], const uint8_t y[16], uint8_t out[16]) {
        uint8_t z[16]{};
        uint8_t v[16];
        std::memcpy(v, y, 16);
        for (int i = 0; i < 128; ++i) {
            if ((x[i / 8] & (0x80u >> (i % 8))) != 0) {
                for (int j = 0; j < 16; ++j) z[j] ^= v[j];
            }
            bool lsb = (v[15] & 1u) != 0;
            for (int j = 15; j > 0; --j) {
                v[j] = static_cast<uint8_t>((v[j] >> 1) | ((v[j - 1] & 1u) << 7));
            }
            v[0] >>= 1;
            if (lsb) v[0] ^= 0xE1u;
        }
        std::memcpy(out, z, 16);
    }

    void ghashBlock(uint8_t y[16], const uint8_t blk[16]) const {
        for (int i = 0; i < 16; ++i) y[i] ^= blk[i];
        uint8_t tmp[16];
        gfMul(y, h_, tmp);
        std::memcpy(y, tmp, 16);
    }

    void ghash(const uint8_t* aad, size_t aadLen, const uint8_t* ct, size_t ctLen, uint8_t y[16]) const {
        std::memset(y, 0, 16);
        uint8_t blk[16];
        for (size_t off = 0; off < aadLen; off += 16) {
            std::memset(blk, 0, 16);
            std::memcpy(blk, aad + off, std::min<size_t>(16, aadLen - off));
            ghashBlock(y, blk);
        }
        for (size_t off = 0; off < ctLen; off += 16) {
            std::memset(blk, 0, 16);
            std::memcpy(blk, ct + off, std::min<size_t>(16, ctLen - off));
            ghashBlock(y, blk);
        }
        writeBe64(blk, static_cast<uint64_t>(aadLen) * 8ULL);
        writeBe64(blk + 8, static_cast<uint64_t>(ctLen) * 8ULL);
        ghashBlock(y, blk);
    }

    uint8_t rk_[240]{};
    uint8_t h_[16]{};
    bool ready_ = false;
};

#endif // _WIN32

} // namespace crypto_detail

inline bool isValidWifiPacketType(uint8_t type) {
    return type == TYPE_MIC_AUDIO || type == TYPE_SPK_AUDIO || type == TYPE_CTRL || type == TYPE_HEARTBEAT;
}

/** Non-secret 8-char uppercase SHA-256 fingerprint of the 32-byte PSK (matches Java WifiCrypto.keyFingerprint). */
inline std::string wifiPskFingerprint(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) {
    uint8_t digest[32]{};
    if (!crypto_detail::sha256Bytes(psk.data(), psk.size(), digest)) {
        return "";
    }
    return crypto_detail::toUpperHex(digest, 4);
}

inline std::wstring wifiPskFingerprintWide(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) {
    std::string fp = wifiPskFingerprint(psk);
    return std::wstring(fp.begin(), fp.end());
}

inline bool hkdfExtractSha256(const uint8_t* salt, size_t saltLen, const uint8_t* ikm, size_t ikmLen,
                              uint8_t outPrk[32]) {
    uint8_t zeroSalt[32]{};
    const uint8_t* effSalt = (salt && saltLen > 0) ? salt : zeroSalt;
    size_t effSaltLen = (salt && saltLen > 0) ? saltLen : sizeof(zeroSalt);
    return crypto_detail::hmacSha256Parts(effSalt, effSaltLen, {{ikm, ikmLen}}, outPrk);
}

inline bool hkdfExpandSha256(const uint8_t prk[32], const uint8_t* info, size_t infoLen, uint8_t* outOkm,
                             size_t outLen) {
    if (outLen > 255u * 32u) return false;
    if (outLen == 0) return true;
    uint8_t t[32]{};
    size_t tLen = 0;
    size_t offset = 0;
    uint8_t counter = 1;
    while (offset < outLen) {
        std::vector<std::pair<const uint8_t*, size_t>> parts;
        if (tLen > 0) parts.emplace_back(t, tLen);
        if (info && infoLen > 0) parts.emplace_back(info, infoLen);
        parts.emplace_back(&counter, 1);
        if (!crypto_detail::hmacSha256Parts(prk, 32, parts, t)) {
            crypto_detail::secureZero(t, sizeof(t));
            return false;
        }
        tLen = 32;
        size_t copy = std::min<size_t>(32, outLen - offset);
        std::memcpy(outOkm + offset, t, copy);
        offset += copy;
        ++counter;
    }
    crypto_detail::secureZero(t, sizeof(t));
    return true;
}

inline bool pbkdf2HmacSha256(const uint8_t* password, size_t passLen, const uint8_t* salt, size_t saltLen,
                             uint32_t iterations, uint8_t* outKey, size_t outLen) {
    if (iterations == 0 || outLen == 0 || outLen > 255u * 32u) return false;
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG) != 0) {
        return false;
    }
    NTSTATUS st = BCryptDeriveKeyPBKDF2(hAlg, const_cast<PUCHAR>(password), static_cast<ULONG>(passLen),
                                        const_cast<PUCHAR>(salt), static_cast<ULONG>(saltLen),
                                        static_cast<ULONGLONG>(iterations), outKey, static_cast<ULONG>(outLen), 0);
    BCryptCloseAlgorithmProvider(hAlg, 0);
    return st == 0;
#else
    size_t blocks = (outLen + 31u) / 32u;
    size_t offset = 0;
    for (uint32_t blk = 1; blk <= blocks; ++blk) {
        uint8_t idx[4] = {static_cast<uint8_t>((blk >> 24) & 0xFFu), static_cast<uint8_t>((blk >> 16) & 0xFFu),
                          static_cast<uint8_t>((blk >> 8) & 0xFFu), static_cast<uint8_t>(blk & 0xFFu)};
        uint8_t u[32]{};
        uint8_t t[32]{};
        if (!crypto_detail::hmacSha256Parts(password, passLen, {{salt, saltLen}, {idx, 4}}, u)) {
            return false;
        }
        std::memcpy(t, u, 32);
        for (uint32_t it = 1; it < iterations; ++it) {
            if (!crypto_detail::hmacSha256Parts(password, passLen, {{u, 32}}, u)) {
                crypto_detail::secureZero(u, sizeof(u));
                crypto_detail::secureZero(t, sizeof(t));
                return false;
            }
            for (int j = 0; j < 32; ++j) t[j] ^= u[j];
        }
        size_t copy = std::min<size_t>(32, outLen - offset);
        std::memcpy(outKey + offset, t, copy);
        offset += copy;
        crypto_detail::secureZero(u, sizeof(u));
        crypto_detail::secureZero(t, sizeof(t));
    }
    return true;
#endif
}

inline bool derivePskFromPairingCode(const std::string& rawCode, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk) {
    std::string norm;
    norm.reserve(rawCode.size());
    for (char c : rawCode) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (!std::isspace(uc) && c != '-') {
            norm.push_back(static_cast<char>(std::toupper(uc)));
        }
    }
    if (norm.size() < 6) return false;
    static constexpr char kSalt[] = "NomiWatchMic-WiFi-PairCode-v1";
    bool ok = pbkdf2HmacSha256(reinterpret_cast<const uint8_t*>(norm.data()), norm.size(),
                               reinterpret_cast<const uint8_t*>(kSalt), sizeof(kSalt) - 1, 100000u, outPsk.data(),
                               outPsk.size());
    crypto_detail::secureZero(norm.data(), norm.size());
    return ok;
}

inline std::string buildWifiWatchHello(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk, int batteryPct,
                                       const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& watchNonce) {
    static constexpr char kLabel[] = "NOMI_HS_W2P_V1";
    uint8_t mac[32]{};
    crypto_detail::hmacSha256Parts(
        psk.data(), psk.size(),
        {{reinterpret_cast<const uint8_t*>(kLabel), sizeof(kLabel) - 1}, {watchNonce.data(), watchNonce.size()}}, mac);
    std::string msg = std::string(DISCOVER_WATCH_PREFIX) + std::to_string(batteryPct) +
                      ":16:v2:" + crypto_detail::toHex(watchNonce.data(), watchNonce.size()) + ":" +
                      crypto_detail::toHex(mac, WIFI_CRYPTO_HS_AUTH_LEN);
    crypto_detail::secureZero(mac, sizeof(mac));
    return msg;
}

inline std::string buildWifiPcHello(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk, uint16_t uplinkPort,
                                    uint16_t downlinkPort, const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& pcNonce,
                                    const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>* watchNonce = nullptr) {
    static constexpr char kLabelP2W[] = "NOMI_HS_P2W_V1";
    static constexpr char kLabelPair[] = "NOMI_HS_PAIR_V1";
    uint8_t portBe[2] = {static_cast<uint8_t>((uplinkPort >> 8) & 0xFFu), static_cast<uint8_t>(uplinkPort & 0xFFu)};
    uint8_t pcMac[32]{};
    crypto_detail::hmacSha256Parts(psk.data(), psk.size(),
                                   {{reinterpret_cast<const uint8_t*>(kLabelP2W), sizeof(kLabelP2W) - 1},
                                    {pcNonce.data(), pcNonce.size()},
                                    {portBe, 2}},
                                   pcMac);
    std::string msg = std::string(DISCOVER_PC_PREFIX) + std::to_string(uplinkPort) + ":" +
                      std::to_string(downlinkPort) + ":v2:" + crypto_detail::toHex(pcNonce.data(), pcNonce.size()) +
                      ":" + crypto_detail::toHex(pcMac, WIFI_CRYPTO_HS_AUTH_LEN);
    crypto_detail::secureZero(pcMac, sizeof(pcMac));
    if (watchNonce != nullptr) {
        uint8_t pairMac[32]{};
        crypto_detail::hmacSha256Parts(psk.data(), psk.size(),
                                       {{reinterpret_cast<const uint8_t*>(kLabelPair), sizeof(kLabelPair) - 1},
                                        {watchNonce->data(), watchNonce->size()},
                                        {pcNonce.data(), pcNonce.size()},
                                        {portBe, 2}},
                                       pairMac);
        msg += ":" + crypto_detail::toHex(watchNonce->data(), watchNonce->size()) + ":" +
               crypto_detail::toHex(pairMac, WIFI_CRYPTO_HS_AUTH_LEN);
        crypto_detail::secureZero(pairMac, sizeof(pairMac));
    }
    return msg;
}

enum class WifiHelloVerifyStatus : uint8_t {
    Ok = 0,
    Malformed = 1,
    HmacMismatch = 2,
    VersionMismatch = 3,
};

inline WifiHelloVerifyStatus verifyWifiWatchHello(const std::string& msg,
                                                  const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk,
                                                  std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& outWatchNonce,
                                                  std::string* outPeerVersion = nullptr) {
    if (outPeerVersion) {
        outPeerVersion->clear();
    }
    const size_t prefixLen = std::strlen(DISCOVER_WATCH_PREFIX);
    if (msg.size() <= prefixLen || msg.compare(0, prefixLen, DISCOVER_WATCH_PREFIX) != 0) {
        return WifiHelloVerifyStatus::Malformed;
    }
    std::string rest = msg.substr(prefixLen);
    while (!rest.empty() && (rest.back() == '\r' || rest.back() == '\n' || rest.back() == ' ')) {
        rest.pop_back();
    }
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= rest.size()) {
        size_t colon = rest.find(':', pos);
        if (colon == std::string::npos) {
            parts.push_back(rest.substr(pos));
            break;
        }
        parts.push_back(rest.substr(pos, colon - pos));
        pos = colon + 1;
    }
    auto isSmallDigits = [](const std::string& s) {
        if (s.empty() || s.size() > 5) return false;
        return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c >= '0' && c <= '9'; });
    };
    if (parts.size() < 2 || !isSmallDigits(parts[0]) || !isSmallDigits(parts[1])) {
        return WifiHelloVerifyStatus::Malformed;
    }
    // Legacy v1 cleartext hello: NOMI_WATCH_HELLO:<batt>:<srKhz>
    if (parts.size() == 2) {
        if (outPeerVersion) {
            *outPeerVersion = "v1";
        }
        return WifiHelloVerifyStatus::VersionMismatch;
    }
    // Expected v2: [0]=batt, [1]=srKhz, [2]=v2, [3]=watchNonceHex, [4]=watchAuthHex
    if (parts[2] != "v2") {
        if (parts[2].empty() || parts[2].size() > 16 ||
            !std::all_of(parts[2].begin(), parts[2].end(), [](unsigned char c) { return c > 0x20u && c <= 0x7Eu; })) {
            return WifiHelloVerifyStatus::Malformed;
        }
        if (outPeerVersion) {
            *outPeerVersion = parts[2];
        }
        return WifiHelloVerifyStatus::VersionMismatch;
    }
    if (parts.size() != 5) return WifiHelloVerifyStatus::Malformed;
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> nonce{};
    uint8_t auth[WIFI_CRYPTO_HS_AUTH_LEN]{};
    if (!crypto_detail::fromHex(parts[3], nonce.data(), nonce.size()) ||
        !crypto_detail::fromHex(parts[4], auth, sizeof(auth))) {
        return WifiHelloVerifyStatus::Malformed;
    }
    static constexpr char kLabel[] = "NOMI_HS_W2P_V1";
    uint8_t expectedMac[32]{};
    if (!crypto_detail::hmacSha256Parts(
            psk.data(), psk.size(),
            {{reinterpret_cast<const uint8_t*>(kLabel), sizeof(kLabel) - 1}, {nonce.data(), nonce.size()}},
            expectedMac)) {
        return WifiHelloVerifyStatus::Malformed;
    }
    bool ok = crypto_detail::constantTimeEqual(auth, expectedMac, WIFI_CRYPTO_HS_AUTH_LEN);
    crypto_detail::secureZero(expectedMac, sizeof(expectedMac));
    if (ok) {
        outWatchNonce = nonce;
        return WifiHelloVerifyStatus::Ok;
    }
    return WifiHelloVerifyStatus::HmacMismatch;
}

inline bool parseAndVerifyWifiWatchHello(const std::string& msg, const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk,
                                         std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& outWatchNonce) {
    return verifyWifiWatchHello(msg, psk, outWatchNonce) == WifiHelloVerifyStatus::Ok;
}

/**
 * Tracks Wi-Fi discovery HMAC mismatch alerts per source IPv4 address (2 failures from the same
 * source within 5 seconds) as a non-blocking diagnostic hint that auto-expires after a 15-second
 * quiet window. Bounded to kMaxTrackedPeers so spoofed-source floods cannot grow memory unboundedly.
 */
class WifiKeyMismatchTracker {
public:
    static constexpr uint64_t kWindowMs = 5000ULL;
    static constexpr uint64_t kExpireMs = 15000ULL;
    static constexpr size_t kMaxTrackedPeers = 16;

    /** Records an HMAC mismatch from sourceIpv4 at nowMs. Returns true if any mismatch hint is active. */
    bool recordMismatch(uint32_t sourceIpv4, uint64_t nowMs) {
        pruneExpired(nowMs);
        auto it = std::find_if(peers_.begin(), peers_.end(),
                               [sourceIpv4](const PeerEntry& entry) { return entry.sourceIpv4 == sourceIpv4; });
        if (it != peers_.end()) {
            if (nowMs >= it->lastMismatchMs && (nowMs - it->lastMismatchMs) <= kWindowMs) {
                it->activeUntilMs = nowMs + kExpireMs;
            }
            it->lastMismatchMs = nowMs;
        } else {
            if (peers_.size() >= kMaxTrackedPeers) {
                auto oldest =
                    std::min_element(peers_.begin(), peers_.end(), [](const PeerEntry& a, const PeerEntry& b) {
                        return a.lastMismatchMs < b.lastMismatchMs;
                    });
                if (oldest != peers_.end()) {
                    peers_.erase(oldest);
                }
            }
            peers_.push_back(PeerEntry{sourceIpv4, nowMs, 0ULL});
        }
        return isActive(nowMs);
    }

    /** Prunes expired peer entries. Returns true if active state transitioned from active to inactive. */
    bool expireIfNeeded(uint64_t nowMs) {
        bool hadActiveEntry = std::any_of(peers_.begin(), peers_.end(),
                                          [](const PeerEntry& entry) { return entry.activeUntilMs > 0ULL; });
        pruneExpired(nowMs);
        return hadActiveEntry && !isActive(nowMs);
    }

    void reset() { peers_.clear(); }

    bool isActive(uint64_t nowMs) const {
        return std::any_of(peers_.begin(), peers_.end(),
                           [nowMs](const PeerEntry& entry) { return entry.activeUntilMs > nowMs; });
    }

private:
    struct PeerEntry {
        uint32_t sourceIpv4 = 0;
        uint64_t lastMismatchMs = 0;
        uint64_t activeUntilMs = 0;
    };

    void pruneExpired(uint64_t nowMs) {
        peers_.erase(std::remove_if(peers_.begin(), peers_.end(),
                                    [nowMs](const PeerEntry& e) {
                                        bool active = (e.activeUntilMs > nowMs);
                                        bool recent =
                                            (nowMs >= e.lastMismatchMs) && ((nowMs - e.lastMismatchMs) <= kWindowMs);
                                        return !active && !recent;
                                    }),
                     peers_.end());
    }

    std::vector<PeerEntry> peers_;
};

class ReplayWindow {
public:
    bool wouldAccept(uint64_t counter) const {
        if (counter == 0) return false;
        if (counter > maxCounter_) return true;
        uint64_t delta = maxCounter_ - counter;
        if (delta >= 64ULL) return false;
        return (windowMask_ & (1ULL << delta)) == 0ULL;
    }

    void accept(uint64_t counter) {
        if (counter == 0) return;
        if (counter > maxCounter_) {
            uint64_t shift = counter - maxCounter_;
            if (shift >= 64ULL) {
                windowMask_ = 1ULL;
            } else {
                windowMask_ = (windowMask_ << shift) | 1ULL;
            }
            maxCounter_ = counter;
        } else {
            uint64_t delta = maxCounter_ - counter;
            if (delta < 64ULL) {
                windowMask_ |= (1ULL << delta);
            }
        }
    }

    void reset() {
        maxCounter_ = 0;
        windowMask_ = 0;
    }

private:
    uint64_t maxCounter_ = 0;
    uint64_t windowMask_ = 0;
};

enum class WifiDecryptStatus : uint8_t {
    Ok = 0,
    VersionMismatch = 1,
    InvalidPacket = 2,
    AuthOrReplayFailed = 3,
};

struct DecryptedWifiPacket {
    uint8_t type = 0;
    uint8_t flags = 0;
    uint8_t battery = 0;
    uint8_t srKhz = 0;
    uint16_t seq = 0;
    uint64_t counter = 0;
    uint8_t payload[2048]{};
    size_t payloadLen = 0;
};

/**
 * Directional AES-256-GCM session context derived via HKDF-SHA256.
 * PC encrypts downlink with P2W key/salt and decrypts uplink with W2P key/salt.
 */
class WifiCryptoSession {
public:
    bool init(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk,
              const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& watchNonce,
              const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& pcNonce) {
        std::lock_guard<std::mutex> txLk(txMtx_);
        std::lock_guard<std::mutex> rxLk(rxMtx_);

        uint8_t salt[WIFI_CRYPTO_HS_NONCE_LEN * 2];
        std::memcpy(salt, watchNonce.data(), WIFI_CRYPTO_HS_NONCE_LEN);
        std::memcpy(salt + WIFI_CRYPTO_HS_NONCE_LEN, pcNonce.data(), WIFI_CRYPTO_HS_NONCE_LEN);

        uint8_t prk[32]{};
        if (!hkdfExtractSha256(salt, sizeof(salt), psk.data(), psk.size(), prk)) {
            return false;
        }
        static constexpr char kInfoW2PKey[] = "nomi-wifi-aes256gcm-w2p-key-v1";
        static constexpr char kInfoP2WKey[] = "nomi-wifi-aes256gcm-p2w-key-v1";
        static constexpr char kInfoW2PIv[] = "nomi-wifi-aes256gcm-w2p-iv-v1";
        static constexpr char kInfoP2WIv[] = "nomi-wifi-aes256gcm-p2w-iv-v1";

        uint8_t w2pKey[32]{};
        uint8_t p2wKey[32]{};
        bool ok =
            hkdfExpandSha256(prk, reinterpret_cast<const uint8_t*>(kInfoW2PKey), sizeof(kInfoW2PKey) - 1, w2pKey, 32) &&
            hkdfExpandSha256(prk, reinterpret_cast<const uint8_t*>(kInfoP2WKey), sizeof(kInfoP2WKey) - 1, p2wKey, 32) &&
            hkdfExpandSha256(prk, reinterpret_cast<const uint8_t*>(kInfoW2PIv), sizeof(kInfoW2PIv) - 1, w2pSalt_,
                             WIFI_CRYPTO_SALT_LEN) &&
            hkdfExpandSha256(prk, reinterpret_cast<const uint8_t*>(kInfoP2WIv), sizeof(kInfoP2WIv) - 1, p2wSalt_,
                             WIFI_CRYPTO_SALT_LEN) &&
            w2pAes_.init(w2pKey) && p2wAes_.init(p2wKey);

        crypto_detail::secureZero(prk, sizeof(prk));
        crypto_detail::secureZero(w2pKey, sizeof(w2pKey));
        crypto_detail::secureZero(p2wKey, sizeof(p2wKey));

        if (!ok) {
            w2pAes_.reset();
            p2wAes_.reset();
            active_ = false;
            return false;
        }
        txCounter_ = 0;
        rxReplay_.reset();
        watchNonce_ = watchNonce;
        pcNonce_ = pcNonce;
        active_ = true;
        return true;
    }

    void reset() {
        std::lock_guard<std::mutex> txLk(txMtx_);
        std::lock_guard<std::mutex> rxLk(rxMtx_);
        active_ = false;
        txCounter_ = 0;
        rxReplay_.reset();
        w2pAes_.reset();
        p2wAes_.reset();
        crypto_detail::secureZero(w2pSalt_, sizeof(w2pSalt_));
        crypto_detail::secureZero(p2wSalt_, sizeof(p2wSalt_));
        crypto_detail::secureZero(watchNonce_.data(), watchNonce_.size());
        crypto_detail::secureZero(pcNonce_.data(), pcNonce_.size());
    }

    bool isActive() const {
        std::lock_guard<std::mutex> txLk(txMtx_);
        return active_;
    }

    bool matchesWatchNonce(const std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& watchNonce,
                           std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN>& outPcNonce) const {
        std::lock_guard<std::mutex> txLk(txMtx_);
        if (!active_) return false;
        if (!crypto_detail::constantTimeEqual(watchNonce_.data(), watchNonce.data(), WIFI_CRYPTO_HS_NONCE_LEN)) {
            return false;
        }
        outPcNonce = pcNonce_;
        return true;
    }

    void setTxCounterForTest(uint64_t counter) {
        std::lock_guard<std::mutex> txLk(txMtx_);
        txCounter_ = counter;
    }

    /** Encrypts a PC -> Watch downlink UDP datagram. Returns wire bytes or 0 on error/rekey-required. */
    size_t encryptDownlink(uint8_t type, uint8_t flags, uint8_t battery, uint8_t srKhz, uint16_t seq,
                           const uint8_t* payload, size_t payloadLen, uint8_t* outWireBuf, size_t outBufCap) {
        return encryptDirectional(false, type, flags, battery, srKhz, seq, payload, payloadLen, outWireBuf, outBufCap);
    }

    /** Encrypts a Watch -> PC uplink UDP datagram (for symmetric unit tests). */
    size_t encryptUplinkForTest(uint8_t type, uint8_t flags, uint8_t battery, uint8_t srKhz, uint16_t seq,
                                const uint8_t* payload, size_t payloadLen, uint8_t* outWireBuf, size_t outBufCap) {
        return encryptDirectional(true, type, flags, battery, srKhz, seq, payload, payloadLen, outWireBuf, outBufCap);
    }

    /** Decrypts and authenticates a Watch -> PC uplink UDP datagram with detailed failure status. */
    WifiDecryptStatus decryptUplinkDetailed(const uint8_t* wireBuf, size_t wireLen, DecryptedWifiPacket& out,
                                            uint8_t* outWireVersion = nullptr) {
        return decryptDirectionalDetailed(true, wireBuf, wireLen, out, outWireVersion);
    }

    /** Decrypts and authenticates a PC -> Watch downlink UDP datagram with detailed status (for unit tests). */
    WifiDecryptStatus decryptDownlinkDetailedForTest(const uint8_t* wireBuf, size_t wireLen, DecryptedWifiPacket& out,
                                                     uint8_t* outWireVersion = nullptr) {
        return decryptDirectionalDetailed(false, wireBuf, wireLen, out, outWireVersion);
    }

    /** Decrypts and authenticates a Watch -> PC uplink UDP datagram. */
    bool decryptUplink(const uint8_t* wireBuf, size_t wireLen, DecryptedWifiPacket& out) {
        return decryptDirectionalDetailed(true, wireBuf, wireLen, out, nullptr) == WifiDecryptStatus::Ok;
    }

    /** Decrypts and authenticates a PC -> Watch downlink UDP datagram (for symmetric unit tests). */
    bool decryptDownlinkForTest(const uint8_t* wireBuf, size_t wireLen, DecryptedWifiPacket& out) {
        return decryptDirectionalDetailed(false, wireBuf, wireLen, out, nullptr) == WifiDecryptStatus::Ok;
    }

private:
    size_t encryptDirectional(bool watchToPc, uint8_t type, uint8_t flags, uint8_t battery, uint8_t srKhz, uint16_t seq,
                              const uint8_t* payload, size_t payloadLen, uint8_t* outWireBuf, size_t outBufCap) {
        if (!isValidWifiPacketType(type) || !outWireBuf || payloadLen > 1024u) return 0;
        const size_t plainLen = WIFI_CRYPTO_INNER_HEADER_LEN + payloadLen;
        const size_t totalLen = WIFI_CRYPTO_HEADER_LEN + plainLen + WIFI_CRYPTO_TAG_LEN;
        if (outBufCap < totalLen) return 0;

        std::lock_guard<std::mutex> txLk(txMtx_);
        if (!active_ || txCounter_ >= WIFI_CRYPTO_MAX_COUNTER) return 0;
        const uint64_t counter = ++txCounter_;

        outWireBuf[0] = WIFI_CRYPTO_VERSION;
        outWireBuf[1] = type;
        crypto_detail::writeBe64(outWireBuf + 2, counter);

        uint8_t nonce[WIFI_CRYPTO_NONCE_LEN];
        const uint8_t* salt = watchToPc ? w2pSalt_ : p2wSalt_;
        std::memcpy(nonce, salt, WIFI_CRYPTO_SALT_LEN);
        crypto_detail::writeBe64(nonce + WIFI_CRYPTO_SALT_LEN, counter);

        uint8_t plain[WIFI_CRYPTO_INNER_HEADER_LEN + 1024];
        plain[0] = flags;
        plain[1] = battery;
        plain[2] = srKhz;
        plain[3] = static_cast<uint8_t>((seq >> 8) & 0xFFu);
        plain[4] = static_cast<uint8_t>(seq & 0xFFu);
        if (payload && payloadLen > 0) {
            std::memcpy(plain + WIFI_CRYPTO_INNER_HEADER_LEN, payload, payloadLen);
        }

        const auto& aes = watchToPc ? w2pAes_ : p2wAes_;
        bool ok = aes.encrypt(nonce, outWireBuf, WIFI_CRYPTO_HEADER_LEN, plain, plainLen,
                              outWireBuf + WIFI_CRYPTO_HEADER_LEN, outWireBuf + WIFI_CRYPTO_HEADER_LEN + plainLen);
        crypto_detail::secureZero(plain, plainLen);
        return ok ? totalLen : 0;
    }

    WifiDecryptStatus decryptDirectionalDetailed(bool watchToPc, const uint8_t* wireBuf, size_t wireLen,
                                                 DecryptedWifiPacket& out, uint8_t* outWireVersion) {
        if (!wireBuf || wireLen < WIFI_CRYPTO_MIN_PACKET_LEN) return WifiDecryptStatus::InvalidPacket;
        if (wireBuf[0] != WIFI_CRYPTO_VERSION) {
            if (outWireVersion) {
                *outWireVersion = wireBuf[0];
            }
            return WifiDecryptStatus::VersionMismatch;
        }
        const uint8_t type = wireBuf[1];
        if (!isValidWifiPacketType(type)) return WifiDecryptStatus::InvalidPacket;

        const size_t ctLen = wireLen - WIFI_CRYPTO_HEADER_LEN - WIFI_CRYPTO_TAG_LEN;
        if (ctLen < WIFI_CRYPTO_INNER_HEADER_LEN) return WifiDecryptStatus::InvalidPacket;
        const size_t payloadLen = ctLen - WIFI_CRYPTO_INNER_HEADER_LEN;
        if (payloadLen > sizeof(out.payload)) return WifiDecryptStatus::InvalidPacket;

        const uint64_t counter = crypto_detail::readBe64(wireBuf + 2);

        std::lock_guard<std::mutex> rxLk(rxMtx_);
        if (!active_ || !rxReplay_.wouldAccept(counter)) return WifiDecryptStatus::AuthOrReplayFailed;

        uint8_t nonce[WIFI_CRYPTO_NONCE_LEN];
        const uint8_t* salt = watchToPc ? w2pSalt_ : p2wSalt_;
        std::memcpy(nonce, salt, WIFI_CRYPTO_SALT_LEN);
        crypto_detail::writeBe64(nonce + WIFI_CRYPTO_SALT_LEN, counter);

        uint8_t plain[WIFI_CRYPTO_INNER_HEADER_LEN + 2048];
        const auto& aes = watchToPc ? w2pAes_ : p2wAes_;
        const uint8_t* ct = wireBuf + WIFI_CRYPTO_HEADER_LEN;
        const uint8_t* tag = ct + ctLen;
        if (!aes.decrypt(nonce, wireBuf, WIFI_CRYPTO_HEADER_LEN, ct, ctLen, tag, plain)) {
            return WifiDecryptStatus::AuthOrReplayFailed;
        }

        // Advance replay window ONLY after GCM authentication tag succeeded
        rxReplay_.accept(counter);

        out.type = type;
        out.flags = plain[0];
        out.battery = plain[1];
        out.srKhz = plain[2];
        out.seq = static_cast<uint16_t>((static_cast<uint16_t>(plain[3]) << 8) | plain[4]);
        out.counter = counter;
        out.payloadLen = payloadLen;
        if (payloadLen > 0) {
            std::memcpy(out.payload, plain + WIFI_CRYPTO_INNER_HEADER_LEN, payloadLen);
        }
        crypto_detail::secureZero(plain, ctLen);
        return WifiDecryptStatus::Ok;
    }

    mutable std::mutex txMtx_;
    mutable std::mutex rxMtx_;
    bool active_ = false;
    uint64_t txCounter_ = 0;
    ReplayWindow rxReplay_;
    crypto_detail::Aes256GcmKey w2pAes_;
    crypto_detail::Aes256GcmKey p2wAes_;
    uint8_t w2pSalt_[WIFI_CRYPTO_SALT_LEN]{};
    uint8_t p2wSalt_[WIFI_CRYPTO_SALT_LEN]{};
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> watchNonce_{};
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> pcNonce_{};
};

#ifdef _WIN32

inline bool saveWifiPskDpapi(const std::wstring& dir, const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk) {
    if (dir.empty()) return false;
    CreateDirectoryW(dir.c_str(), nullptr);

    static constexpr char kEntropy[] = "NomiWatchMic-WiFi-PSK-v1";
    DATA_BLOB inBlob{};
    inBlob.pbData = const_cast<BYTE*>(psk.data());
    inBlob.cbData = static_cast<DWORD>(psk.size());

    DATA_BLOB entropyBlob{};
    entropyBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropyBlob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1);

    DATA_BLOB outBlob{};
    if (!CryptProtectData(&inBlob, L"NomiWatchMic Wi-Fi PSK", &entropyBlob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN,
                          &outBlob)) {
        return false;
    }

    std::wstring path = dir + L"\\wifi_psk.bin";
    std::wstring tmpPath = path + L".tmp";
    HANDLE h = CreateFileW(tmpPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    bool written = false;
    if (h != INVALID_HANDLE_VALUE) {
        DWORD wr = 0;
        written = (WriteFile(h, outBlob.pbData, outBlob.cbData, &wr, nullptr) != 0) && (wr == outBlob.cbData);
        FlushFileBuffers(h);
        CloseHandle(h);
    }
    LocalFree(outBlob.pbData);
    if (!written) {
        DeleteFileW(tmpPath.c_str());
        return false;
    }
    for (int attempt = 0; attempt < 3; ++attempt) {
        if (MoveFileExW(tmpPath.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0) {
            return true;
        }
        Sleep(10);
    }
    DeleteFileW(tmpPath.c_str());
    return false;
}

inline bool loadWifiPskDpapi(const std::wstring& dir, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk) {
    if (dir.empty()) return false;
    std::wstring path = dir + L"\\wifi_psk.bin";
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL,
                           nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER fileSize{};
    if (!GetFileSizeEx(h, &fileSize) || fileSize.QuadPart <= 0 || fileSize.QuadPart > 65536) {
        CloseHandle(h);
        return false;
    }
    std::vector<uint8_t> enc(static_cast<size_t>(fileSize.QuadPart));
    DWORD rd = 0;
    BOOL readOk = ReadFile(h, enc.data(), static_cast<DWORD>(enc.size()), &rd, nullptr);
    CloseHandle(h);
    if (!readOk || rd != enc.size()) return false;

    static constexpr char kEntropy[] = "NomiWatchMic-WiFi-PSK-v1";
    DATA_BLOB inBlob{};
    inBlob.pbData = enc.data();
    inBlob.cbData = static_cast<DWORD>(enc.size());

    DATA_BLOB entropyBlob{};
    entropyBlob.pbData = reinterpret_cast<BYTE*>(const_cast<char*>(kEntropy));
    entropyBlob.cbData = static_cast<DWORD>(sizeof(kEntropy) - 1);

    DATA_BLOB outBlob{};
    if (!CryptUnprotectData(&inBlob, nullptr, &entropyBlob, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        return false;
    }
    bool ok = (outBlob.cbData == WIFI_CRYPTO_KEY_LEN && outBlob.pbData != nullptr);
    if (ok) {
        std::memcpy(outPsk.data(), outBlob.pbData, WIFI_CRYPTO_KEY_LEN);
    }
    if (outBlob.pbData) {
        crypto_detail::secureZero(outBlob.pbData, outBlob.cbData);
        LocalFree(outBlob.pbData);
    }
    return ok;
}

inline bool deleteWifiPskDpapi(const std::wstring& dir) {
    if (dir.empty()) return false;
    std::wstring path = dir + L"\\wifi_psk.bin";
    return DeleteFileW(path.c_str()) != 0;
}

inline bool loadOrCreateWifiPskDpapi(const std::wstring& dir, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk) {
    if (loadWifiPskDpapi(dir, outPsk)) {
        return true;
    }
    if (!crypto_detail::fillRandomBytes(outPsk.data(), outPsk.size())) {
        return false;
    }
    saveWifiPskDpapi(dir, outPsk);
    return true;
}

#endif // _WIN32

} // namespace nomi
