#pragma once

#include "protocol.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <cstring>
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
#include <cwchar>
#include <wincrypt.h>
#else
#include <fstream>
#include <random>
#endif

namespace nomi {

inline void secureZeroMemory(void* ptr, size_t len) {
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

struct WifiKeyMaterial {
    std::array<uint8_t, WIFI_KEY_ID_BYTES> keyId{};
    std::array<uint8_t, WIFI_KEY_BYTES> key{};
    bool valid = false;

    void clear() {
        secureZeroMemory(keyId.data(), keyId.size());
        secureZeroMemory(key.data(), key.size());
        valid = false;
    }

    std::string keyIdHex() const {
        if (!valid) return "";
        static constexpr char kHex[] = "0123456789ABCDEF";
        std::string out;
        out.reserve(WIFI_KEY_ID_BYTES * 2);
        for (uint8_t b : keyId) {
            out.push_back(kHex[(b >> 4) & 0x0F]);
            out.push_back(kHex[b & 0x0F]);
        }
        return out;
    }

    std::wstring keyIdHexWide() const {
        std::string h = keyIdHex();
        return std::wstring(h.begin(), h.end());
    }
};

/**
 * 64-packet sliding replay window for strictly monotonic 64-bit counters (>= 1).
 * Call check() before decryption (or check without mutation), and ONLY call accept()
 * AFTER AEAD authentication succeeds so unauthenticated packets can never mutate state.
 */
class ReplayWindow {
public:
    static constexpr uint64_t kWindowSize = 64ULL;

    void reset() {
        maxCounter_ = 0;
        bitmap_ = 0;
    }

    bool check(uint64_t counter) const {
        if (counter == 0) return false;
        if (maxCounter_ == 0) return true;
        if (counter > maxCounter_) return true;
        uint64_t diff = maxCounter_ - counter;
        if (diff >= kWindowSize) return false;
        return (bitmap_ & (1ULL << diff)) == 0;
    }

    bool accept(uint64_t counter) {
        if (!check(counter)) return false;
        if (maxCounter_ == 0) {
            maxCounter_ = counter;
            bitmap_ = 1ULL;
            return true;
        }
        if (counter > maxCounter_) {
            uint64_t shift = counter - maxCounter_;
            if (shift >= kWindowSize) {
                bitmap_ = 1ULL;
            } else {
                bitmap_ = (bitmap_ << shift) | 1ULL;
            }
            maxCounter_ = counter;
            return true;
        }
        uint64_t diff = maxCounter_ - counter;
        bitmap_ |= (1ULL << diff);
        return true;
    }

    uint64_t maxCounter() const { return maxCounter_; }

private:
    uint64_t maxCounter_ = 0;
    uint64_t bitmap_ = 0;
};

inline uint64_t seedInitialWifiCounter() {
    auto nowMs =
        std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::system_clock::now().time_since_epoch())
            .count();
    if (nowMs <= 0) return 1ULL;
    // Shift by 16 bits: leaves 65,536 packets/ms headroom and guarantees monotonic jump across restarts.
    uint64_t base = (static_cast<uint64_t>(nowMs) & 0x0000FFFFFFFFFFFFULL) << 16;
    return (base > 0ULL) ? base : 1ULL;
}

inline void writeBe64(uint8_t* dst, uint64_t v) {
    for (int i = 7; i >= 0; --i) {
        dst[i] = static_cast<uint8_t>(v & 0xFFu);
        v >>= 8;
    }
}

inline uint64_t readBe64(const uint8_t* src) {
    uint64_t v = 0;
    for (int i = 0; i < 8; ++i) {
        v = (v << 8) | static_cast<uint64_t>(src[i]);
    }
    return v;
}

inline void buildWifiNonce(uint8_t version, uint8_t direction, uint64_t counter,
                           uint8_t nonceOut[WIFI_AUTH_NONCE_BYTES]) {
    nonceOut[0] = version;
    nonceOut[1] = direction;
    nonceOut[2] = 0;
    nonceOut[3] = 0;
    writeBe64(nonceOut + 4, counter);
}

inline bool constantTimeEqual(const uint8_t* a, const uint8_t* b, size_t len) {
    uint8_t diff = 0;
    for (size_t i = 0; i < len; ++i) {
        diff |= static_cast<uint8_t>(a[i] ^ b[i]);
    }
    return diff == 0;
}

#ifdef _WIN32

namespace detail {

template <typename Fn> inline Fn loadWin32Proc(HMODULE mod, const char* name) {
    FARPROC raw = GetProcAddress(mod, name);
    Fn fn = nullptr;
    static_assert(sizeof(fn) == sizeof(raw), "Function pointer size mismatch");
    std::memcpy(&fn, &raw, sizeof(fn));
    return fn;
}

class CngAesGcmProvider {
public:
    using FnOpenAlg = NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE*, LPCWSTR, LPCWSTR, ULONG);
    using FnCloseAlg = NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE, ULONG);
    using FnSetProp = NTSTATUS(WINAPI*)(BCRYPT_HANDLE, LPCWSTR, PUCHAR, ULONG, ULONG);
    using FnGenSymKey = NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE, BCRYPT_KEY_HANDLE*, PUCHAR, ULONG, PUCHAR, ULONG, ULONG);
    using FnDestroyKey = NTSTATUS(WINAPI*)(BCRYPT_KEY_HANDLE);
    using FnEncrypt = NTSTATUS(WINAPI*)(BCRYPT_KEY_HANDLE, PUCHAR, ULONG, VOID*, PUCHAR, ULONG, PUCHAR, ULONG, ULONG*,
                                        ULONG);
    using FnDecrypt = NTSTATUS(WINAPI*)(BCRYPT_KEY_HANDLE, PUCHAR, ULONG, VOID*, PUCHAR, ULONG, PUCHAR, ULONG, ULONG*,
                                        ULONG);
    using FnGenRandom = NTSTATUS(WINAPI*)(BCRYPT_ALG_HANDLE, PUCHAR, ULONG, ULONG);

    static const CngAesGcmProvider& instance() {
        static CngAesGcmProvider inst;
        return inst;
    }

    bool available() const { return hBcrypt_ && hAlg_ && pGenSymKey_ && pDestroyKey_ && pEncrypt_ && pDecrypt_; }

    bool generateRandom(uint8_t* dst, size_t len) const {
        if (!pGenRandom_ || !dst || len == 0) return false;
        return pGenRandom_(nullptr, dst, static_cast<ULONG>(len), BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0;
    }

    bool encrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES], const uint8_t* aad,
                 size_t aadLen, const uint8_t* plaintext, size_t plaintextLen, uint8_t* ciphertextOut,
                 uint8_t tagOut[WIFI_AUTH_TAG_BYTES]) const {
        if (!available()) return false;
        BCRYPT_KEY_HANDLE hKey = nullptr;
        NTSTATUS st =
            pGenSymKey_(hAlg_, &hKey, nullptr, 0, const_cast<PUCHAR>(key), static_cast<ULONG>(WIFI_KEY_BYTES), 0);
        if (st != 0 || !hKey) return false;

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = static_cast<ULONG>(WIFI_AUTH_NONCE_BYTES);
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = static_cast<ULONG>(aadLen);
        authInfo.pbTag = tagOut;
        authInfo.cbTag = static_cast<ULONG>(WIFI_AUTH_TAG_BYTES);

        ULONG outBytes = 0;
        uint8_t dummy = 0;
        PUCHAR inPtr = (plaintextLen > 0) ? const_cast<PUCHAR>(plaintext) : &dummy;
        PUCHAR outPtr = (plaintextLen > 0) ? ciphertextOut : &dummy;
        st = pEncrypt_(hKey, inPtr, static_cast<ULONG>(plaintextLen), &authInfo, nullptr, 0, outPtr,
                       static_cast<ULONG>(plaintextLen), &outBytes, 0);
        pDestroyKey_(hKey);
        return st == 0 && outBytes == static_cast<ULONG>(plaintextLen);
    }

    bool decrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES], const uint8_t* aad,
                 size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen, const uint8_t tag[WIFI_AUTH_TAG_BYTES],
                 uint8_t* plaintextOut) const {
        if (!available()) return false;
        BCRYPT_KEY_HANDLE hKey = nullptr;
        NTSTATUS st =
            pGenSymKey_(hAlg_, &hKey, nullptr, 0, const_cast<PUCHAR>(key), static_cast<ULONG>(WIFI_KEY_BYTES), 0);
        if (st != 0 || !hKey) return false;

        BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO authInfo;
        BCRYPT_INIT_AUTH_MODE_INFO(authInfo);
        authInfo.pbNonce = const_cast<PUCHAR>(nonce);
        authInfo.cbNonce = static_cast<ULONG>(WIFI_AUTH_NONCE_BYTES);
        authInfo.pbAuthData = const_cast<PUCHAR>(aad);
        authInfo.cbAuthData = static_cast<ULONG>(aadLen);
        authInfo.pbTag = const_cast<PUCHAR>(tag);
        authInfo.cbTag = static_cast<ULONG>(WIFI_AUTH_TAG_BYTES);

        ULONG outBytes = 0;
        uint8_t dummy = 0;
        PUCHAR inPtr = (ciphertextLen > 0) ? const_cast<PUCHAR>(ciphertext) : &dummy;
        PUCHAR outPtr = (ciphertextLen > 0) ? plaintextOut : &dummy;
        st = pDecrypt_(hKey, inPtr, static_cast<ULONG>(ciphertextLen), &authInfo, nullptr, 0, outPtr,
                       static_cast<ULONG>(ciphertextLen), &outBytes, 0);
        pDestroyKey_(hKey);
        return st == 0 && outBytes == static_cast<ULONG>(ciphertextLen);
    }

private:
    CngAesGcmProvider() : hBcrypt_(LoadLibraryExW(L"bcrypt.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32)) {
        if (!hBcrypt_) return;
        pOpenAlg_ = loadWin32Proc<FnOpenAlg>(hBcrypt_, "BCryptOpenAlgorithmProvider");
        pCloseAlg_ = loadWin32Proc<FnCloseAlg>(hBcrypt_, "BCryptCloseAlgorithmProvider");
        pSetProp_ = loadWin32Proc<FnSetProp>(hBcrypt_, "BCryptSetProperty");
        pGenSymKey_ = loadWin32Proc<FnGenSymKey>(hBcrypt_, "BCryptGenerateSymmetricKey");
        pDestroyKey_ = loadWin32Proc<FnDestroyKey>(hBcrypt_, "BCryptDestroyKey");
        pEncrypt_ = loadWin32Proc<FnEncrypt>(hBcrypt_, "BCryptEncrypt");
        pDecrypt_ = loadWin32Proc<FnDecrypt>(hBcrypt_, "BCryptDecrypt");
        pGenRandom_ = loadWin32Proc<FnGenRandom>(hBcrypt_, "BCryptGenRandom");
        if (!pOpenAlg_ || !pCloseAlg_ || !pSetProp_) return;
        if (pOpenAlg_(&hAlg_, BCRYPT_AES_ALGORITHM, nullptr, 0) != 0) {
            hAlg_ = nullptr;
            return;
        }
        const wchar_t* mode = BCRYPT_CHAIN_MODE_GCM;
        if (pSetProp_(hAlg_, BCRYPT_CHAINING_MODE, reinterpret_cast<PUCHAR>(const_cast<wchar_t*>(mode)),
                      static_cast<ULONG>((std::wcslen(mode) + 1) * sizeof(wchar_t)), 0) != 0) {
            pCloseAlg_(hAlg_, 0);
            hAlg_ = nullptr;
        }
    }

    ~CngAesGcmProvider() {
        if (hAlg_ && pCloseAlg_) {
            pCloseAlg_(hAlg_, 0);
            hAlg_ = nullptr;
        }
        if (hBcrypt_) {
            FreeLibrary(hBcrypt_);
            hBcrypt_ = nullptr;
        }
    }

    HMODULE hBcrypt_ = nullptr;
    BCRYPT_ALG_HANDLE hAlg_ = nullptr;
    FnOpenAlg pOpenAlg_ = nullptr;
    FnCloseAlg pCloseAlg_ = nullptr;
    FnSetProp pSetProp_ = nullptr;
    FnGenSymKey pGenSymKey_ = nullptr;
    FnDestroyKey pDestroyKey_ = nullptr;
    FnEncrypt pEncrypt_ = nullptr;
    FnDecrypt pDecrypt_ = nullptr;
    FnGenRandom pGenRandom_ = nullptr;
};

} // namespace detail

inline bool generateRandomBytes(uint8_t* dst, size_t len) {
    return detail::CngAesGcmProvider::instance().generateRandom(dst, len);
}

inline bool aes256GcmEncrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES],
                             const uint8_t* aad, size_t aadLen, const uint8_t* plaintext, size_t plaintextLen,
                             uint8_t* ciphertextOut, uint8_t tagOut[WIFI_AUTH_TAG_BYTES]) {
    return detail::CngAesGcmProvider::instance().encrypt(key, nonce, aad, aadLen, plaintext, plaintextLen,
                                                         ciphertextOut, tagOut);
}

inline bool aes256GcmDecrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES],
                             const uint8_t* aad, size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen,
                             const uint8_t tag[WIFI_AUTH_TAG_BYTES], uint8_t* plaintextOut) {
    return detail::CngAesGcmProvider::instance().decrypt(key, nonce, aad, aadLen, ciphertext, ciphertextLen, tag,
                                                         plaintextOut);
}

#else // !_WIN32: Portable NIST FIPS 197 + SP 800-38D AES-256-GCM for Linux unit tests

namespace detail {

inline uint8_t gfMul2(uint8_t x) {
    return static_cast<uint8_t>((x << 1) ^ ((x & 0x80u) ? 0x1Bu : 0x00u));
}

inline const uint8_t* aesSbox() {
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
    return kSbox;
}

inline void aes256KeyExpand(const uint8_t key[32], uint8_t roundKeys[240]) {
    const uint8_t* sbox = aesSbox();
    std::memcpy(roundKeys, key, 32);
    static constexpr uint8_t kRcon[8] = {0x00, 0x01, 0x02, 0x04, 0x08, 0x10, 0x20, 0x40};
    size_t generated = 32;
    size_t rconIdx = 1;
    uint8_t temp[4];
    while (generated < 240) {
        std::memcpy(temp, roundKeys + generated - 4, 4);
        if ((generated % 32) == 0) {
            uint8_t t = temp[0];
            temp[0] = static_cast<uint8_t>(sbox[temp[1]] ^ kRcon[rconIdx++]);
            temp[1] = sbox[temp[2]];
            temp[2] = sbox[temp[3]];
            temp[3] = sbox[t];
        } else if ((generated % 32) == 16) {
            for (int i = 0; i < 4; ++i) temp[i] = sbox[temp[i]];
        }
        for (int i = 0; i < 4; ++i) {
            roundKeys[generated] = static_cast<uint8_t>(roundKeys[generated - 32] ^ temp[i]);
            ++generated;
        }
    }
}

inline void aes256EncryptBlock(const uint8_t roundKeys[240], const uint8_t in[16], uint8_t out[16]) {
    const uint8_t* sbox = aesSbox();
    uint8_t st[16];
    for (int i = 0; i < 16; ++i) st[i] = static_cast<uint8_t>(in[i] ^ roundKeys[i]);

    for (int round = 1; round <= 14; ++round) {
        for (int i = 0; i < 16; ++i) st[i] = sbox[st[i]];
        // ShiftRows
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
                uint8_t* col = st + c * 4;
                uint8_t a0 = col[0], a1 = col[1], a2 = col[2], a3 = col[3];
                uint8_t xr = static_cast<uint8_t>(a0 ^ a1 ^ a2 ^ a3);
                col[0] = static_cast<uint8_t>(a0 ^ xr ^ gfMul2(static_cast<uint8_t>(a0 ^ a1)));
                col[1] = static_cast<uint8_t>(a1 ^ xr ^ gfMul2(static_cast<uint8_t>(a1 ^ a2)));
                col[2] = static_cast<uint8_t>(a2 ^ xr ^ gfMul2(static_cast<uint8_t>(a2 ^ a3)));
                col[3] = static_cast<uint8_t>(a3 ^ xr ^ gfMul2(static_cast<uint8_t>(a3 ^ a0)));
            }
        }
        const uint8_t* rk = roundKeys + round * 16;
        for (int i = 0; i < 16; ++i) st[i] ^= rk[i];
    }
    std::memcpy(out, st, 16);
}

inline void gcmMulBlock(const uint8_t x[16], const uint8_t h[16], uint8_t out[16]) {
    uint8_t z[16]{};
    uint8_t v[16];
    std::memcpy(v, h, 16);
    for (int i = 0; i < 128; ++i) {
        if ((x[i / 8] >> (7 - (i % 8))) & 1u) {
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

inline void ghashUpdate(uint8_t y[16], const uint8_t h[16], const uint8_t* data, size_t len) {
    size_t offset = 0;
    while (offset < len) {
        size_t chunk = std::min<size_t>(16, len - offset);
        for (size_t i = 0; i < chunk; ++i) y[i] ^= data[offset + i];
        uint8_t next[16];
        gcmMulBlock(y, h, next);
        std::memcpy(y, next, 16);
        offset += chunk;
    }
}

inline void gcmInc32(uint8_t ctr[16]) {
    uint32_t c = (static_cast<uint32_t>(ctr[12]) << 24) | (static_cast<uint32_t>(ctr[13]) << 16) |
                 (static_cast<uint32_t>(ctr[14]) << 8) | static_cast<uint32_t>(ctr[15]);
    ++c;
    ctr[12] = static_cast<uint8_t>((c >> 24) & 0xFFu);
    ctr[13] = static_cast<uint8_t>((c >> 16) & 0xFFu);
    ctr[14] = static_cast<uint8_t>((c >> 8) & 0xFFu);
    ctr[15] = static_cast<uint8_t>(c & 0xFFu);
}

inline void gcmComputeTag(const uint8_t roundKeys[240], const uint8_t h[16], const uint8_t j0[16], const uint8_t* aad,
                          size_t aadLen, const uint8_t* ciphertext, size_t ctLen, uint8_t tagOut[16]) {
    uint8_t y[16]{};
    ghashUpdate(y, h, aad, aadLen);
    ghashUpdate(y, h, ciphertext, ctLen);
    uint8_t lenBlock[16]{};
    writeBe64(lenBlock, static_cast<uint64_t>(aadLen) * 8ULL);
    writeBe64(lenBlock + 8, static_cast<uint64_t>(ctLen) * 8ULL);
    ghashUpdate(y, h, lenBlock, 16);

    uint8_t s[16];
    aes256EncryptBlock(roundKeys, j0, s);
    for (int i = 0; i < 16; ++i) tagOut[i] = static_cast<uint8_t>(y[i] ^ s[i]);
}

} // namespace detail

inline bool generateRandomBytes(uint8_t* dst, size_t len) {
    if (!dst || len == 0) return false;
    std::ifstream urandom("/dev/urandom", std::ios::in | std::ios::binary);
    if (urandom) {
        urandom.read(reinterpret_cast<char*>(dst), static_cast<std::streamsize>(len));
        if (urandom.gcount() == static_cast<std::streamsize>(len)) return true;
    }
    std::random_device rd;
    for (size_t i = 0; i < len; ++i) {
        dst[i] = static_cast<uint8_t>(rd() & 0xFFu);
    }
    return true;
}

inline bool aes256GcmEncrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES],
                             const uint8_t* aad, size_t aadLen, const uint8_t* plaintext, size_t plaintextLen,
                             uint8_t* ciphertextOut, uint8_t tagOut[WIFI_AUTH_TAG_BYTES]) {
    if (!key || !nonce || !tagOut || (plaintextLen > 0 && (!plaintext || !ciphertextOut))) return false;
    uint8_t roundKeys[240];
    detail::aes256KeyExpand(key, roundKeys);

    uint8_t zero[16]{};
    uint8_t h[16];
    detail::aes256EncryptBlock(roundKeys, zero, h);

    uint8_t j0[16]{};
    std::memcpy(j0, nonce, WIFI_AUTH_NONCE_BYTES);
    j0[15] = 1;

    uint8_t ctr[16];
    std::memcpy(ctr, j0, 16);
    size_t offset = 0;
    while (offset < plaintextLen) {
        detail::gcmInc32(ctr);
        uint8_t ks[16];
        detail::aes256EncryptBlock(roundKeys, ctr, ks);
        size_t chunk = std::min<size_t>(16, plaintextLen - offset);
        for (size_t i = 0; i < chunk; ++i) {
            ciphertextOut[offset + i] = static_cast<uint8_t>(plaintext[offset + i] ^ ks[i]);
        }
        offset += chunk;
    }

    detail::gcmComputeTag(roundKeys, h, j0, aad, aadLen, ciphertextOut, plaintextLen, tagOut);
    secureZeroMemory(roundKeys, sizeof(roundKeys));
    return true;
}

inline bool aes256GcmDecrypt(const uint8_t key[WIFI_KEY_BYTES], const uint8_t nonce[WIFI_AUTH_NONCE_BYTES],
                             const uint8_t* aad, size_t aadLen, const uint8_t* ciphertext, size_t ciphertextLen,
                             const uint8_t tag[WIFI_AUTH_TAG_BYTES], uint8_t* plaintextOut) {
    uint8_t roundKeys[240];
    detail::aes256KeyExpand(key, roundKeys);

    uint8_t zero[16]{};
    uint8_t h[16];
    detail::aes256EncryptBlock(roundKeys, zero, h);

    uint8_t j0[16]{};
    std::memcpy(j0, nonce, WIFI_AUTH_NONCE_BYTES);
    j0[15] = 1;

    uint8_t expectedTag[16];
    detail::gcmComputeTag(roundKeys, h, j0, aad, aadLen, ciphertext, ciphertextLen, expectedTag);
    if (!constantTimeEqual(expectedTag, tag, WIFI_AUTH_TAG_BYTES)) {
        secureZeroMemory(roundKeys, sizeof(roundKeys));
        return false;
    }

    uint8_t ctr[16];
    std::memcpy(ctr, j0, 16);
    size_t offset = 0;
    while (offset < ciphertextLen) {
        detail::gcmInc32(ctr);
        uint8_t ks[16];
        detail::aes256EncryptBlock(roundKeys, ctr, ks);
        size_t chunk = std::min<size_t>(16, ciphertextLen - offset);
        for (size_t i = 0; i < chunk; ++i) {
            plaintextOut[offset + i] = static_cast<uint8_t>(ciphertext[offset + i] ^ ks[i]);
        }
        offset += chunk;
    }

    secureZeroMemory(roundKeys, sizeof(roundKeys));
    return true;
}

#endif // _WIN32

inline bool generateWifiKeyMaterial(WifiKeyMaterial& out) {
    out.clear();
    if (!generateRandomBytes(out.keyId.data(), out.keyId.size())) return false;
    if (!generateRandomBytes(out.key.data(), out.key.size())) {
        out.clear();
        return false;
    }
    out.valid = true;
    return true;
}

/**
 * Seals a Wi-Fi UDP datagram with the versioned 20-byte AAD header + AES-256-GCM ciphertext + 16-byte tag.
 * Returns total sealed packet length, or 0 on error.
 */
inline size_t sealWifiPacket(const WifiKeyMaterial& keyMat, uint8_t direction, uint64_t counter,
                             const uint8_t* plaintext, size_t plaintextLen, uint8_t* outBuf, size_t outCap) {
    if (!keyMat.valid || counter == 0 || !outBuf) return 0;
    if (plaintextLen > 0 && !plaintext) return 0;
    const size_t totalLen = WIFI_AUTH_HEADER_BYTES + plaintextLen + WIFI_AUTH_TAG_BYTES;
    if (totalLen > outCap || totalLen > WIFI_MAX_UDP_PACKET_BYTES) return 0;

    outBuf[0] = MAGIC_0;
    outBuf[1] = MAGIC_1;
    outBuf[2] = WIFI_AUTH_VERSION;
    outBuf[3] = direction;
    std::memcpy(outBuf + 4, keyMat.keyId.data(), WIFI_KEY_ID_BYTES);
    writeBe64(outBuf + 12, counter);

    uint8_t nonce[WIFI_AUTH_NONCE_BYTES];
    buildWifiNonce(WIFI_AUTH_VERSION, direction, counter, nonce);

    uint8_t* ctDst = outBuf + WIFI_AUTH_HEADER_BYTES;
    uint8_t* tagDst = ctDst + plaintextLen;
    if (!aes256GcmEncrypt(keyMat.key.data(), nonce, outBuf, WIFI_AUTH_HEADER_BYTES, plaintext, plaintextLen, ctDst,
                          tagDst)) {
        return 0;
    }
    return totalLen;
}

/**
 * Verifies and decrypts an authenticated Wi-Fi UDP datagram.
 * Enforces magic, version, expected direction, keyId match, replay window check, and AEAD tag.
 * Mutates replayWindow ONLY after AEAD verification succeeds.
 */
inline bool openWifiPacket(const WifiKeyMaterial& keyMat, uint8_t expectedDirection, ReplayWindow& replayWindow,
                           const uint8_t* packet, size_t packetLen, uint8_t* plaintextOut, size_t plaintextCap,
                           size_t& plaintextLenOut, uint64_t* counterOut = nullptr) {
    plaintextLenOut = 0;
    if (!keyMat.valid || !packet || packetLen < WIFI_AUTH_OVERHEAD_BYTES) return false;
    if (packet[0] != MAGIC_0 || packet[1] != MAGIC_1) return false;
    if (packet[2] != WIFI_AUTH_VERSION) return false;
    if (packet[3] != expectedDirection) return false;
    if (!constantTimeEqual(packet + 4, keyMat.keyId.data(), WIFI_KEY_ID_BYTES)) return false;

    const uint64_t counter = readBe64(packet + 12);
    if (!replayWindow.check(counter)) return false;

    const size_t ctLen = packetLen - WIFI_AUTH_OVERHEAD_BYTES;
    if (ctLen > plaintextCap) return false;
    if (ctLen > 0 && !plaintextOut) return false;

    uint8_t nonce[WIFI_AUTH_NONCE_BYTES];
    buildWifiNonce(WIFI_AUTH_VERSION, expectedDirection, counter, nonce);

    const uint8_t* ctSrc = packet + WIFI_AUTH_HEADER_BYTES;
    const uint8_t* tagSrc = ctSrc + ctLen;
    if (!aes256GcmDecrypt(keyMat.key.data(), nonce, packet, WIFI_AUTH_HEADER_BYTES, ctSrc, ctLen, tagSrc,
                          plaintextOut)) {
        return false;
    }

    // Commit to replay window ONLY after AEAD tag verification succeeds
    if (!replayWindow.accept(counter)) return false;
    plaintextLenOut = ctLen;
    if (counterOut) *counterOut = counter;
    return true;
}

#ifdef _WIN32

inline bool saveWifiKeyDpapi(const std::wstring& filePath, const WifiKeyMaterial& keyMat) {
    if (filePath.empty() || !keyMat.valid) return false;

    uint8_t raw[WIFI_PAIR_PAYLOAD_BYTES];
    std::memcpy(raw, keyMat.keyId.data(), WIFI_KEY_ID_BYTES);
    std::memcpy(raw + WIFI_KEY_ID_BYTES, keyMat.key.data(), WIFI_KEY_BYTES);

    DATA_BLOB inBlob{};
    inBlob.pbData = raw;
    inBlob.cbData = static_cast<DWORD>(sizeof(raw));
    DATA_BLOB outBlob{};

    HMODULE hCrypt = LoadLibraryExW(L"crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hCrypt) {
        secureZeroMemory(raw, sizeof(raw));
        return false;
    }
    using FnProtect =
        BOOL(WINAPI*)(DATA_BLOB*, LPCWSTR, DATA_BLOB*, PVOID, CRYPTPROTECT_PROMPTSTRUCT*, DWORD, DATA_BLOB*);
    auto pProtect = detail::loadWin32Proc<FnProtect>(hCrypt, "CryptProtectData");
    bool ok = false;
    if (pProtect &&
        pProtect(&inBlob, L"NomiWatchMicWifiKey", nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        HANDLE h =
            CreateFileW(filePath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h != INVALID_HANDLE_VALUE) {
            DWORD wr = 0;
            ok = (WriteFile(h, outBlob.pbData, outBlob.cbData, &wr, nullptr) != 0) && (wr == outBlob.cbData);
            CloseHandle(h);
        }
        LocalFree(outBlob.pbData);
    }
    FreeLibrary(hCrypt);
    secureZeroMemory(raw, sizeof(raw));
    return ok;
}

inline bool loadWifiKeyDpapi(const std::wstring& filePath, WifiKeyMaterial& out) {
    out.clear();
    if (filePath.empty()) return false;

    HANDLE h = CreateFileW(filePath.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                           FILE_ATTRIBUTE_NORMAL, nullptr);
    if (h == INVALID_HANDLE_VALUE) return false;

    LARGE_INTEGER sz{};
    if (!GetFileSizeEx(h, &sz) || sz.QuadPart <= 0 || sz.QuadPart > 65536) {
        CloseHandle(h);
        return false;
    }
    std::vector<uint8_t> enc(static_cast<size_t>(sz.QuadPart));
    DWORD rd = 0;
    BOOL readOk = ReadFile(h, enc.data(), static_cast<DWORD>(enc.size()), &rd, nullptr);
    CloseHandle(h);
    if (!readOk || rd != static_cast<DWORD>(enc.size())) return false;

    HMODULE hCrypt = LoadLibraryExW(L"crypt32.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!hCrypt) return false;
    using FnUnprotect =
        BOOL(WINAPI*)(DATA_BLOB*, LPWSTR*, DATA_BLOB*, PVOID, CRYPTPROTECT_PROMPTSTRUCT*, DWORD, DATA_BLOB*);
    auto pUnprotect = detail::loadWin32Proc<FnUnprotect>(hCrypt, "CryptUnprotectData");

    DATA_BLOB inBlob{};
    inBlob.pbData = enc.data();
    inBlob.cbData = static_cast<DWORD>(enc.size());
    DATA_BLOB outBlob{};

    bool ok = false;
    if (pUnprotect && pUnprotect(&inBlob, nullptr, nullptr, nullptr, nullptr, CRYPTPROTECT_UI_FORBIDDEN, &outBlob)) {
        if (outBlob.cbData == WIFI_PAIR_PAYLOAD_BYTES && outBlob.pbData) {
            std::memcpy(out.keyId.data(), outBlob.pbData, WIFI_KEY_ID_BYTES);
            std::memcpy(out.key.data(), outBlob.pbData + WIFI_KEY_ID_BYTES, WIFI_KEY_BYTES);
            out.valid = true;
            ok = true;
        }
        if (outBlob.pbData) {
            secureZeroMemory(outBlob.pbData, outBlob.cbData);
            LocalFree(outBlob.pbData);
        }
    }
    FreeLibrary(hCrypt);
    return ok;
}

inline void deleteWifiKeyDpapi(const std::wstring& filePath) {
    if (!filePath.empty()) {
        DeleteFileW(filePath.c_str());
    }
}

#endif // _WIN32

} // namespace nomi
