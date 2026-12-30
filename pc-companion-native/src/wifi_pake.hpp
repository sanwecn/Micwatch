#pragma once

#include "protocol.hpp"
#include "wifi_crypto.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstdint>
#include <cstring>
#include <string>
#include <utility>
#include <vector>

namespace nomi {

constexpr size_t WIFI_PAKE_POINT_LEN = 65;
constexpr size_t WIFI_PAKE_SCALAR_LEN = 32;
constexpr size_t WIFI_PAKE_CONFIRM_LEN = 32;
constexpr size_t WIFI_PAKE_WRAPPED_PSK_LEN = WIFI_CRYPTO_KEY_LEN + WIFI_CRYPTO_TAG_LEN; // 48
constexpr uint32_t WIFI_PAKE_PBKDF2_ITERATIONS = 4096u;
constexpr uint64_t WIFI_PAKE_COMPLETED_GRACE_MS = 5000ULL;

namespace pake_detail {

inline constexpr char kIdWatch[] = "NomiWatchMic-Watch-v1";
inline constexpr char kIdPc[] = "NomiWatchMic-PC-v1";
inline constexpr char kWDeriveSalt[] = "NomiWatchMic-SPAKE2-P256-w-v1";
inline constexpr char kInfoConfirmPrefix[] = "ConfirmationKeys";
inline constexpr char kInfoWrapKey[] = "NomiWatchMic-PAKE-WrapKey-v1";
inline constexpr char kInfoWrapIv[] = "NomiWatchMic-PAKE-WrapIV-v1";
inline constexpr char kAadM4Prefix[] = "NOMI_PAIR_M4:v1:";

// ==================== Constant-Time NIST P-256 Arithmetic (8 x 32-bit limbs) ====================

struct Fe {
    uint32_t v[8]{};
};

struct JacPoint {
    Fe x{};
    Fe y{};
    Fe z{};

    void clear() {
        crypto_detail::secureZero(x.v, sizeof(x.v));
        crypto_detail::secureZero(y.v, sizeof(y.v));
        crypto_detail::secureZero(z.v, sizeof(z.v));
    }

    void setInfinity() {
        std::memset(x.v, 0, sizeof(x.v));
        std::memset(y.v, 0, sizeof(y.v));
        std::memset(z.v, 0, sizeof(z.v));
    }
};

// p = 2^256 - 2^224 + 2^192 + 2^96 - 1 (little-endian 32-bit limbs)
inline constexpr Fe kP = {
    {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0x00000000u, 0x00000000u, 0x00000000u, 0x00000001u, 0xFFFFFFFFu}};

// p - 2 (big-endian bytes for Fermat inversion)
inline constexpr uint8_t kPMinus2Be[32] = {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
                                           0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff,
                                           0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xfd};

// Curve order n (big-endian bytes)
inline constexpr uint8_t kNBe[32] = {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
                                     0xff, 0xff, 0xff, 0xff, 0xff, 0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17,
                                     0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x51};

// Curve order n - 1 (big-endian bytes)
inline constexpr uint8_t kNMinus1Be[32] = {0xff, 0xff, 0xff, 0xff, 0x00, 0x00, 0x00, 0x00, 0xff, 0xff, 0xff,
                                           0xff, 0xff, 0xff, 0xff, 0xff, 0xbc, 0xe6, 0xfa, 0xad, 0xa7, 0x17,
                                           0x9e, 0x84, 0xf3, 0xb9, 0xca, 0xc2, 0xfc, 0x63, 0x25, 0x50};

// Curve coefficient b (little-endian 32-bit limbs)
inline constexpr Fe kBNorm = {
    {0x27D2604Bu, 0x3BCE3C3Eu, 0xCC53B0F6u, 0x651D06B0u, 0x769886BCu, 0xB3EBBD55u, 0xAA3A93E7u, 0x5AC635D8u}};

// Montgomery R mod p (1 in Montgomery form)
inline constexpr Fe kRModP = {
    {0x00000001u, 0x00000000u, 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFEu, 0x00000000u}};

// Montgomery R^2 mod p
inline constexpr Fe kR2ModP = {
    {0x00000003u, 0x00000000u, 0xFFFFFFFFu, 0xFFFFFFFBu, 0xFFFFFFFEu, 0xFFFFFFFFu, 0xFFFFFFFDu, 0x00000004u}};

// Standard P-256 generator G (uncompressed SEC1)
inline constexpr uint8_t kGUncompressed[WIFI_PAKE_POINT_LEN] = {
    0x04, 0x6b, 0x17, 0xd1, 0xf2, 0xe1, 0x2c, 0x42, 0x47, 0xf8, 0xbc, 0xe6, 0xe5, 0x63, 0xa4, 0x40, 0xf2,
    0x77, 0x03, 0x7d, 0x81, 0x2d, 0xeb, 0x33, 0xa0, 0xf4, 0xa1, 0x39, 0x45, 0xd8, 0x98, 0xc2, 0x96, 0x4f,
    0xe3, 0x42, 0xe2, 0xfe, 0x1a, 0x7f, 0x9b, 0x8e, 0xe7, 0xeb, 0x4a, 0x7c, 0x0f, 0x9e, 0x16, 0x2b, 0xce,
    0x33, 0x57, 0x6b, 0x31, 0x5e, 0xce, 0xcb, 0xb6, 0x40, 0x68, 0x37, 0xbf, 0x51, 0xf5};

// RFC 9382 Section 4 P-256 generator M (02886e2f...8fa12f)
inline constexpr uint8_t kMUncompressed[WIFI_PAKE_POINT_LEN] = {
    0x04, 0x88, 0x6e, 0x2f, 0x97, 0xac, 0xe4, 0x6e, 0x55, 0xba, 0x9d, 0xd7, 0x24, 0x25, 0x79, 0xf2, 0x99,
    0x3b, 0x64, 0xe1, 0x6e, 0xf3, 0xdc, 0xab, 0x95, 0xaf, 0xd4, 0x97, 0x33, 0x3d, 0x8f, 0xa1, 0x2f, 0x5f,
    0xf3, 0x55, 0x16, 0x3e, 0x43, 0xce, 0x22, 0x4e, 0x0b, 0x0e, 0x65, 0xff, 0x02, 0xac, 0x8e, 0x5c, 0x7b,
    0xe0, 0x94, 0x19, 0xc7, 0x85, 0xe0, 0xca, 0x54, 0x7d, 0x55, 0xa1, 0x2e, 0x2d, 0x20};

// RFC 9382 Section 4 P-256 generator N (03d8bbd6...1292b49)
inline constexpr uint8_t kNUncompressed[WIFI_PAKE_POINT_LEN] = {
    0x04, 0xd8, 0xbb, 0xd6, 0xc6, 0x39, 0xc6, 0x29, 0x37, 0xb0, 0x4d, 0x99, 0x7f, 0x38, 0xc3, 0x77, 0x07,
    0x19, 0xc6, 0x29, 0xd7, 0x01, 0x4d, 0x49, 0xa2, 0x4b, 0x4f, 0x98, 0xba, 0xa1, 0x29, 0x2b, 0x49, 0x07,
    0xd6, 0x0a, 0xa6, 0xbf, 0xad, 0xe4, 0x50, 0x08, 0xa6, 0x36, 0x33, 0x7f, 0x51, 0x68, 0xc6, 0x4d, 0x9b,
    0xd3, 0x60, 0x34, 0x80, 0x8c, 0xd5, 0x64, 0x49, 0x0b, 0x1e, 0x65, 0x6e, 0xdb, 0xe7};

inline Fe feFromBe(const uint8_t be[32]) {
    Fe out{};
    for (int i = 0; i < 8; ++i) {
        int off = 28 - 4 * i;
        out.v[i] = (static_cast<uint32_t>(be[off]) << 24) | (static_cast<uint32_t>(be[off + 1]) << 16) |
                   (static_cast<uint32_t>(be[off + 2]) << 8) | static_cast<uint32_t>(be[off + 3]);
    }
    return out;
}

inline void feToBe(const Fe& a, uint8_t out[32]) {
    for (int i = 0; i < 8; ++i) {
        int off = 28 - 4 * i;
        out[off] = static_cast<uint8_t>((a.v[i] >> 24) & 0xFFu);
        out[off + 1] = static_cast<uint8_t>((a.v[i] >> 16) & 0xFFu);
        out[off + 2] = static_cast<uint8_t>((a.v[i] >> 8) & 0xFFu);
        out[off + 3] = static_cast<uint8_t>(a.v[i] & 0xFFu);
    }
}

inline bool feIsZero(const Fe& a) {
    uint32_t acc = 0;
    for (int i = 0; i < 8; ++i) acc |= a.v[i];
    return acc == 0;
}

inline int feCmp(const Fe& a, const Fe& b) {
    for (int i = 7; i >= 0; --i) {
        if (a.v[i] != b.v[i]) return (a.v[i] < b.v[i]) ? -1 : 1;
    }
    return 0;
}

inline void feCselect(Fe& dst, const Fe& src, uint32_t mask) {
    for (int i = 0; i < 8; ++i) {
        dst.v[i] ^= mask & (dst.v[i] ^ src.v[i]);
    }
}

inline void pointCselect(JacPoint& dst, const JacPoint& src, uint32_t mask) {
    feCselect(dst.x, src.x, mask);
    feCselect(dst.y, src.y, mask);
    feCselect(dst.z, src.z, mask);
}

inline void feAdd(const Fe& a, const Fe& b, Fe& out) {
    Fe tmp{};
    uint64_t carry = 0;
    for (int i = 0; i < 8; ++i) {
        uint64_t s = static_cast<uint64_t>(a.v[i]) + b.v[i] + carry;
        tmp.v[i] = static_cast<uint32_t>(s & 0xFFFFFFFFULL);
        carry = s >> 32;
    }
    Fe sub{};
    uint64_t borrow = 0;
    for (int i = 0; i < 8; ++i) {
        uint64_t d = static_cast<uint64_t>(tmp.v[i]) - kP.v[i] - borrow;
        sub.v[i] = static_cast<uint32_t>(d & 0xFFFFFFFFULL);
        borrow = (d >> 63) & 1ULL;
    }
    uint32_t useSubMask = static_cast<uint32_t>(0u - static_cast<uint32_t>((carry | (borrow ^ 1ULL)) & 1ULL));
    for (int i = 0; i < 8; ++i) {
        out.v[i] = tmp.v[i] ^ (useSubMask & (tmp.v[i] ^ sub.v[i]));
    }
}

inline void feSub(const Fe& a, const Fe& b, Fe& out) {
    Fe diff{};
    uint64_t borrow = 0;
    for (int i = 0; i < 8; ++i) {
        uint64_t d = static_cast<uint64_t>(a.v[i]) - b.v[i] - borrow;
        diff.v[i] = static_cast<uint32_t>(d & 0xFFFFFFFFULL);
        borrow = (d >> 63) & 1ULL;
    }
    uint32_t addPMask = static_cast<uint32_t>(0u - static_cast<uint32_t>(borrow));
    uint64_t carry = 0;
    for (int i = 0; i < 8; ++i) {
        uint64_t s = static_cast<uint64_t>(diff.v[i]) + (kP.v[i] & addPMask) + carry;
        out.v[i] = static_cast<uint32_t>(s & 0xFFFFFFFFULL);
        carry = s >> 32;
    }
}

inline void feNeg(const Fe& a, Fe& out) {
    if (feIsZero(a)) {
        std::memset(out.v, 0, sizeof(out.v));
        return;
    }
    feSub(kP, a, out);
}

// CIOS Montgomery multiplication: out = a * b * R^-1 mod p (since -p^-1 mod 2^32 == 1)
inline void feMontMul(const Fe& a, const Fe& b, Fe& out) {
    uint32_t t[10]{};
    for (int i = 0; i < 8; ++i) {
        uint64_t ai = a.v[i];
        uint64_t carry = 0;
        for (int j = 0; j < 8; ++j) {
            uint64_t prod = static_cast<uint64_t>(t[j]) + ai * b.v[j] + carry;
            t[j] = static_cast<uint32_t>(prod & 0xFFFFFFFFULL);
            carry = prod >> 32;
        }
        uint64_t top = static_cast<uint64_t>(t[8]) + carry;
        t[8] = static_cast<uint32_t>(top & 0xFFFFFFFFULL);
        t[9] = static_cast<uint32_t>(static_cast<uint64_t>(t[9]) + (top >> 32));

        uint64_t m = t[0]; // -p^-1 mod 2^32 == 1
        uint64_t c2 = (static_cast<uint64_t>(t[0]) + m * kP.v[0]) >> 32;
        for (int j = 1; j < 8; ++j) {
            uint64_t prod = static_cast<uint64_t>(t[j]) + m * kP.v[j] + c2;
            t[j - 1] = static_cast<uint32_t>(prod & 0xFFFFFFFFULL);
            c2 = prod >> 32;
        }
        uint64_t top2 = static_cast<uint64_t>(t[8]) + c2;
        t[7] = static_cast<uint32_t>(top2 & 0xFFFFFFFFULL);
        t[8] = static_cast<uint32_t>(static_cast<uint64_t>(t[9]) + (top2 >> 32));
        t[9] = 0;
    }
    Fe sub{};
    uint64_t borrow = 0;
    for (int i = 0; i < 8; ++i) {
        uint64_t d = static_cast<uint64_t>(t[i]) - kP.v[i] - borrow;
        sub.v[i] = static_cast<uint32_t>(d & 0xFFFFFFFFULL);
        borrow = (d >> 63) & 1ULL;
    }
    uint32_t useSubMask =
        static_cast<uint32_t>(0u - static_cast<uint32_t>(((t[8] != 0u ? 1u : 0u) | (borrow ^ 1ULL)) & 1ULL));
    for (int i = 0; i < 8; ++i) {
        out.v[i] = t[i] ^ (useSubMask & (t[i] ^ sub.v[i]));
    }
    crypto_detail::secureZero(t, sizeof(t));
    crypto_detail::secureZero(sub.v, sizeof(sub.v));
}

inline void feMontSqr(const Fe& a, Fe& out) {
    feMontMul(a, a, out);
}

inline Fe feToMont(const Fe& a) {
    Fe out{};
    feMontMul(a, kR2ModP, out);
    return out;
}

inline Fe feFromMont(const Fe& a) {
    Fe one{};
    one.v[0] = 1;
    Fe out{};
    feMontMul(a, one, out);
    return out;
}

inline void feMontInv(const Fe& aMont, Fe& outMont) {
    Fe res = kRModP;
    Fe base = aMont;
    Fe tmp{};
    for (int byteIdx = 0; byteIdx < 32; ++byteIdx) {
        uint8_t v = kPMinus2Be[byteIdx];
        for (int bit = 7; bit >= 0; --bit) {
            feMontSqr(res, res);
            feMontMul(res, base, tmp);
            uint32_t mask = static_cast<uint32_t>(0u - static_cast<uint32_t>((v >> bit) & 1u));
            feCselect(res, tmp, mask);
        }
    }
    outMont = res;
    crypto_detail::secureZero(res.v, sizeof(res.v));
    crypto_detail::secureZero(base.v, sizeof(base.v));
    crypto_detail::secureZero(tmp.v, sizeof(tmp.v));
}

inline bool decodePoint(const uint8_t enc[WIFI_PAKE_POINT_LEN], JacPoint& out) {
    if (!enc || enc[0] != 0x04) return false;
    Fe xNorm = feFromBe(enc + 1);
    Fe yNorm = feFromBe(enc + 33);
    if (feCmp(xNorm, kP) >= 0 || feCmp(yNorm, kP) >= 0) return false;
    Fe xM = feToMont(xNorm);
    Fe yM = feToMont(yNorm);
    Fe bM = feToMont(kBNorm);

    Fe lhs{}, x2{}, x3{}, threeX{}, rhs{};
    feMontSqr(yM, lhs);
    feMontSqr(xM, x2);
    feMontMul(x2, xM, x3);
    feAdd(xM, xM, threeX);
    feAdd(threeX, xM, threeX);
    feSub(x3, threeX, rhs);
    feAdd(rhs, bM, rhs);
    if (feCmp(lhs, rhs) != 0) return false;

    out.x = xM;
    out.y = yM;
    out.z = kRModP;
    return true;
}

inline bool encodePoint(const JacPoint& pt, uint8_t out[WIFI_PAKE_POINT_LEN]) {
    if (feIsZero(pt.z)) return false;
    Fe zInv{}, zInv2{}, zInv3{}, axM{}, ayM{};
    feMontInv(pt.z, zInv);
    feMontSqr(zInv, zInv2);
    feMontMul(zInv2, zInv, zInv3);
    feMontMul(pt.x, zInv2, axM);
    feMontMul(pt.y, zInv3, ayM);
    Fe ax = feFromMont(axM);
    Fe ay = feFromMont(ayM);
    out[0] = 0x04;
    feToBe(ax, out + 1);
    feToBe(ay, out + 33);
    crypto_detail::secureZero(zInv.v, sizeof(zInv.v));
    crypto_detail::secureZero(zInv2.v, sizeof(zInv2.v));
    crypto_detail::secureZero(zInv3.v, sizeof(zInv3.v));
    crypto_detail::secureZero(axM.v, sizeof(axM.v));
    crypto_detail::secureZero(ayM.v, sizeof(ayM.v));
    crypto_detail::secureZero(ax.v, sizeof(ax.v));
    crypto_detail::secureZero(ay.v, sizeof(ay.v));
    return true;
}

inline JacPoint pointNeg(const JacPoint& p) {
    JacPoint out = p;
    if (!feIsZero(p.z)) {
        feNeg(p.y, out.y);
    }
    return out;
}

inline void pointDouble(const JacPoint& p, JacPoint& out) {
    if (feIsZero(p.z) || feIsZero(p.y)) {
        out.setInfinity();
        return;
    }
    Fe delta{}, gamma{}, beta{}, t1{}, t2{}, alpha{}, x3{}, y3{}, z3{};
    feMontSqr(p.z, delta);
    feMontSqr(p.y, gamma);
    feMontMul(p.x, gamma, beta);

    feSub(p.x, delta, t1);
    feAdd(p.x, delta, t2);
    feMontMul(t1, t2, alpha);
    feAdd(alpha, alpha, t1);
    feAdd(t1, alpha, alpha);

    feMontSqr(alpha, x3);
    feAdd(beta, beta, t1);
    feAdd(t1, t1, t1);
    feAdd(t1, t1, t2);
    feSub(x3, t2, x3);

    feAdd(p.y, p.z, t2);
    feMontSqr(t2, z3);
    feSub(z3, gamma, z3);
    feSub(z3, delta, z3);

    feSub(t1, x3, t1);
    feMontMul(alpha, t1, y3);
    feMontSqr(gamma, t2);
    feAdd(t2, t2, t2);
    feAdd(t2, t2, t2);
    feAdd(t2, t2, t2);
    feSub(y3, t2, y3);

    out.x = x3;
    out.y = y3;
    out.z = z3;
}

inline void pointAdd(const JacPoint& p, const JacPoint& q, JacPoint& out) {
    if (feIsZero(p.z)) {
        out = q;
        return;
    }
    if (feIsZero(q.z)) {
        out = p;
        return;
    }
    Fe z1z1{}, z2z2{}, u1{}, u2{}, s1{}, s2{}, h{}, r{};
    feMontSqr(p.z, z1z1);
    feMontSqr(q.z, z2z2);
    feMontMul(p.x, z2z2, u1);
    feMontMul(q.x, z1z1, u2);
    feMontMul(p.y, q.z, s1);
    feMontMul(s1, z2z2, s1);
    feMontMul(q.y, p.z, s2);
    feMontMul(s2, z1z1, s2);

    feSub(u2, u1, h);
    feSub(s2, s1, r);

    if (feIsZero(h)) {
        if (feIsZero(r)) {
            pointDouble(p, out);
        } else {
            out.setInfinity();
        }
        return;
    }
    Fe hh{}, hhh{}, v{}, x3{}, y3{}, z3{}, t{};
    feMontSqr(h, hh);
    feMontMul(h, hh, hhh);
    feMontMul(u1, hh, v);

    feMontSqr(r, x3);
    feSub(x3, hhh, x3);
    feAdd(v, v, t);
    feSub(x3, t, x3);

    feSub(v, x3, t);
    feMontMul(r, t, y3);
    feMontMul(s1, hhh, t);
    feSub(y3, t, y3);

    feMontMul(p.z, q.z, z3);
    feMontMul(z3, h, z3);

    out.x = x3;
    out.y = y3;
    out.z = z3;
}

inline JacPoint scalarMul(const uint8_t scalarBe[WIFI_PAKE_SCALAR_LEN], const JacPoint& base) {
    JacPoint acc{};
    JacPoint tmp{};
    for (int byteIdx = 0; byteIdx < 32; ++byteIdx) {
        uint8_t b = scalarBe[byteIdx];
        for (int bit = 7; bit >= 0; --bit) {
            pointDouble(acc, acc);
            pointAdd(acc, base, tmp);
            uint32_t mask = static_cast<uint32_t>(0u - static_cast<uint32_t>((b >> bit) & 1u));
            pointCselect(acc, tmp, mask);
        }
    }
    tmp.clear();
    return acc;
}

inline void reduceMod32(const uint8_t* input, size_t inputLen, const uint8_t modulusBe[32], uint8_t out[32]) {
    std::memset(out, 0, 32);
    uint8_t sub[32]{};
    for (size_t i = 0; i < inputLen; ++i) {
        uint8_t v = input[i];
        for (int bit = 7; bit >= 0; --bit) {
            uint32_t carry = (v >> bit) & 1u;
            for (int j = 31; j >= 0; --j) {
                uint32_t shifted = (static_cast<uint32_t>(out[j]) << 1) | carry;
                out[j] = static_cast<uint8_t>(shifted & 0xFFu);
                carry = (shifted >> 8) & 1u;
            }
            uint32_t borrow = 0;
            for (int j = 31; j >= 0; --j) {
                int32_t d =
                    static_cast<int32_t>(out[j]) - static_cast<int32_t>(modulusBe[j]) - static_cast<int32_t>(borrow);
                sub[j] = static_cast<uint8_t>(d & 0xFF);
                borrow = (d < 0) ? 1u : 0u;
            }
            uint8_t useSubMask = static_cast<uint8_t>(0u - ((carry | (borrow ^ 1u)) & 1u));
            for (int j = 0; j < 32; ++j) {
                out[j] = static_cast<uint8_t>(out[j] ^ (useSubMask & (out[j] ^ sub[j])));
            }
        }
    }
    crypto_detail::secureZero(sub, sizeof(sub));
}

inline void reduceScalarModN(const uint8_t* wideBytes, size_t wideLen, uint8_t out[WIFI_PAKE_SCALAR_LEN]) {
    reduceMod32(wideBytes, wideLen, kNBe, out);
    uint8_t acc = 0;
    for (size_t i = 0; i < WIFI_PAKE_SCALAR_LEN; ++i) acc |= out[i];
    if (acc == 0) {
        out[WIFI_PAKE_SCALAR_LEN - 1] = 1;
    }
}

inline void randomScalarFromWide(const uint8_t* wideBytes, size_t wideLen, uint8_t out[WIFI_PAKE_SCALAR_LEN]) {
    reduceMod32(wideBytes, wideLen, kNMinus1Be, out);
    uint32_t carry = 1u;
    for (int i = 31; i >= 0 && carry != 0u; --i) {
        uint32_t sum = static_cast<uint32_t>(out[i]) + carry;
        out[i] = static_cast<uint8_t>(sum & 0xFFu);
        carry = sum >> 8;
    }
}

inline bool generateRandomScalar(uint8_t out[WIFI_PAKE_SCALAR_LEN]) {
    uint8_t wide[40]{};
    if (!crypto_detail::fillRandomBytes(wide, sizeof(wide))) {
        crypto_detail::secureZero(wide, sizeof(wide));
        return false;
    }
    randomScalarFromWide(wide, sizeof(wide), out);
    crypto_detail::secureZero(wide, sizeof(wide));
    return true;
}

inline void appendLe64(std::vector<uint8_t>& dst, uint64_t v) {
    for (int i = 0; i < 8; ++i) {
        dst.push_back(static_cast<uint8_t>((v >> (i * 8)) & 0xFFu));
    }
}

inline void appendLengthPrefixed(std::vector<uint8_t>& dst, const uint8_t* data, size_t len) {
    appendLe64(dst, static_cast<uint64_t>(len));
    dst.insert(dst.end(), data, data + len);
}

struct DerivedKeys {
    std::array<uint8_t, WIFI_PAKE_CONFIRM_LEN> cA{};
    std::array<uint8_t, WIFI_PAKE_CONFIRM_LEN> cB{};
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> wrapKey{};
    std::array<uint8_t, WIFI_CRYPTO_NONCE_LEN> wrapIv{};

    void clear() {
        crypto_detail::secureZero(cA.data(), cA.size());
        crypto_detail::secureZero(cB.data(), cB.size());
        crypto_detail::secureZero(wrapKey.data(), wrapKey.size());
        crypto_detail::secureZero(wrapIv.data(), wrapIv.size());
    }
};

inline bool deriveKeysFromTranscript(const std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN>& sessionId,
                                     const std::array<uint8_t, WIFI_PAKE_POINT_LEN>& pA,
                                     const std::array<uint8_t, WIFI_PAKE_POINT_LEN>& pB,
                                     const std::array<uint8_t, WIFI_PAKE_POINT_LEN>& kEnc,
                                     const std::array<uint8_t, WIFI_PAKE_SCALAR_LEN>& wEnc, DerivedKeys& out) {
    std::vector<uint8_t> tt;
    tt.reserve(320);
    appendLengthPrefixed(tt, reinterpret_cast<const uint8_t*>(kIdWatch), sizeof(kIdWatch) - 1);
    appendLengthPrefixed(tt, reinterpret_cast<const uint8_t*>(kIdPc), sizeof(kIdPc) - 1);
    appendLengthPrefixed(tt, pA.data(), pA.size());
    appendLengthPrefixed(tt, pB.data(), pB.size());
    appendLengthPrefixed(tt, kEnc.data(), kEnc.size());
    appendLengthPrefixed(tt, wEnc.data(), wEnc.size());

    uint8_t hashTT[32]{};
    uint8_t kcPrk[32]{};
    uint8_t kc[64]{};
    uint8_t wrapPrk[32]{};
    std::vector<uint8_t> kcInfo(sizeof(kInfoConfirmPrefix) - 1 + sessionId.size());
    std::memcpy(kcInfo.data(), kInfoConfirmPrefix, sizeof(kInfoConfirmPrefix) - 1);
    std::memcpy(kcInfo.data() + sizeof(kInfoConfirmPrefix) - 1, sessionId.data(), sessionId.size());

    bool ok = crypto_detail::sha256Bytes(tt.data(), tt.size(), hashTT) &&
              hkdfExtractSha256(nullptr, 0, hashTT + 16, 16, kcPrk) &&
              hkdfExpandSha256(kcPrk, kcInfo.data(), kcInfo.size(), kc, sizeof(kc)) &&
              crypto_detail::hmacSha256Parts(kc, 32, {{tt.data(), tt.size()}}, out.cA.data()) &&
              crypto_detail::hmacSha256Parts(kc + 32, 32, {{tt.data(), tt.size()}}, out.cB.data()) &&
              hkdfExtractSha256(sessionId.data(), sessionId.size(), hashTT, sizeof(hashTT), wrapPrk) &&
              hkdfExpandSha256(wrapPrk, reinterpret_cast<const uint8_t*>(kInfoWrapKey), sizeof(kInfoWrapKey) - 1,
                               out.wrapKey.data(), out.wrapKey.size()) &&
              hkdfExpandSha256(wrapPrk, reinterpret_cast<const uint8_t*>(kInfoWrapIv), sizeof(kInfoWrapIv) - 1,
                               out.wrapIv.data(), out.wrapIv.size());

    crypto_detail::secureZero(tt.data(), tt.size());
    crypto_detail::secureZero(hashTT, sizeof(hashTT));
    crypto_detail::secureZero(kcPrk, sizeof(kcPrk));
    crypto_detail::secureZero(kc, sizeof(kc));
    crypto_detail::secureZero(wrapPrk, sizeof(wrapPrk));
    crypto_detail::secureZero(kcInfo.data(), kcInfo.size());
    if (!ok) {
        out.clear();
    }
    return ok;
}

inline bool wrapPsk(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& wrapKey,
                    const std::array<uint8_t, WIFI_CRYPTO_NONCE_LEN>& wrapIv,
                    const std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN>& sessionId,
                    const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& psk,
                    std::array<uint8_t, WIFI_PAKE_WRAPPED_PSK_LEN>& outWrapped) {
    crypto_detail::Aes256GcmKey aes;
    uint8_t aad[sizeof(kAadM4Prefix) - 1 + WIFI_PAKE_SESSION_ID_LEN]{};
    std::memcpy(aad, kAadM4Prefix, sizeof(kAadM4Prefix) - 1);
    std::memcpy(aad + sizeof(kAadM4Prefix) - 1, sessionId.data(), sessionId.size());
    bool ok = aes.init(wrapKey.data()) && aes.encrypt(wrapIv.data(), aad, sizeof(aad), psk.data(), psk.size(),
                                                      outWrapped.data(), outWrapped.data() + WIFI_CRYPTO_KEY_LEN);
    aes.reset();
    return ok;
}

inline bool unwrapPsk(const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& wrapKey,
                      const std::array<uint8_t, WIFI_CRYPTO_NONCE_LEN>& wrapIv,
                      const std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN>& sessionId,
                      const std::array<uint8_t, WIFI_PAKE_WRAPPED_PSK_LEN>& wrapped,
                      std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk) {
    crypto_detail::Aes256GcmKey aes;
    uint8_t aad[sizeof(kAadM4Prefix) - 1 + WIFI_PAKE_SESSION_ID_LEN]{};
    std::memcpy(aad, kAadM4Prefix, sizeof(kAadM4Prefix) - 1);
    std::memcpy(aad + sizeof(kAadM4Prefix) - 1, sessionId.data(), sessionId.size());
    bool ok =
        aes.init(wrapKey.data()) && aes.decrypt(wrapIv.data(), aad, sizeof(aad), wrapped.data(), WIFI_CRYPTO_KEY_LEN,
                                                wrapped.data() + WIFI_CRYPTO_KEY_LEN, outPsk.data());
    aes.reset();
    return ok;
}

inline std::vector<std::string> splitColonTrim(const std::string& rest) {
    std::string trimmed = rest;
    while (!trimmed.empty() && (trimmed.back() == '\r' || trimmed.back() == '\n' || trimmed.back() == ' ')) {
        trimmed.pop_back();
    }
    std::vector<std::string> parts;
    size_t pos = 0;
    while (pos <= trimmed.size()) {
        size_t colon = trimmed.find(':', pos);
        if (colon == std::string::npos) {
            parts.push_back(trimmed.substr(pos));
            break;
        }
        parts.push_back(trimmed.substr(pos, colon - pos));
        pos = colon + 1;
    }
    return parts;
}

} // namespace pake_detail

/** Normalizes a 6-digit pairing code (digits '0'..'9' only, ignoring whitespace/hyphens) and derives SPAKE2 w. */
inline bool deriveSpake2Scalar(const std::string& rawCode, std::array<uint8_t, WIFI_PAKE_SCALAR_LEN>& outW) {
    std::string norm;
    norm.reserve(6);
    for (char c : rawCode) {
        unsigned char uc = static_cast<unsigned char>(c);
        if (std::isspace(uc) || c == '-') continue;
        if (c < '0' || c > '9' || norm.size() >= 6) {
            crypto_detail::secureZero(norm.data(), norm.size());
            return false;
        }
        norm.push_back(c);
    }
    if (norm.size() != 6) {
        crypto_detail::secureZero(norm.data(), norm.size());
        return false;
    }
    uint8_t wide[40]{};
    bool ok = pbkdf2HmacSha256(reinterpret_cast<const uint8_t*>(norm.data()), norm.size(),
                               reinterpret_cast<const uint8_t*>(pake_detail::kWDeriveSalt),
                               sizeof(pake_detail::kWDeriveSalt) - 1, WIFI_PAKE_PBKDF2_ITERATIONS, wide, sizeof(wide));
    crypto_detail::secureZero(norm.data(), norm.size());
    if (ok) {
        pake_detail::reduceScalarModN(wide, sizeof(wide), outW.data());
    }
    crypto_detail::secureZero(wide, sizeof(wide));
    return ok;
}

inline bool isWifiPairingMessage(const std::string& msg) {
    return msg.starts_with(PAIR_M1_PREFIX) || msg.starts_with(PAIR_M3_PREFIX);
}

/**
 * Low-level SPAKE2-P256 Watch (Party A) session for cross-language and loopback C++ unit tests.
 */
class Spake2WatchSession {
public:
    Spake2WatchSession() = default;
    ~Spake2WatchSession() { reset(); }

    Spake2WatchSession(const Spake2WatchSession&) = delete;
    Spake2WatchSession& operator=(const Spake2WatchSession&) = delete;

    bool init(const std::string& pairingCode,
              const std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN>* fixedSessionId = nullptr,
              const std::array<uint8_t, WIFI_PAKE_SCALAR_LEN>* fixedX = nullptr) {
        reset();
        if (!deriveSpake2Scalar(pairingCode, w_)) return false;
        if (fixedSessionId) {
            sessionId_ = *fixedSessionId;
        } else if (!crypto_detail::fillRandomBytes(sessionId_.data(), sessionId_.size())) {
            reset();
            return false;
        }
        if (fixedX) {
            x_ = *fixedX;
        } else if (!pake_detail::generateRandomScalar(x_.data())) {
            reset();
            return false;
        }
        pake_detail::JacPoint gPt{}, mPt{};
        if (!pake_detail::decodePoint(pake_detail::kGUncompressed, gPt) ||
            !pake_detail::decodePoint(pake_detail::kMUncompressed, mPt)) {
            reset();
            return false;
        }
        pake_detail::JacPoint xG = pake_detail::scalarMul(x_.data(), gPt);
        pake_detail::JacPoint wM = pake_detail::scalarMul(w_.data(), mPt);
        pake_detail::JacPoint pAPt{};
        pake_detail::pointAdd(xG, wM, pAPt);
        bool ok = pake_detail::encodePoint(pAPt, pA_.data());
        xG.clear();
        wM.clear();
        pAPt.clear();
        if (!ok) {
            reset();
            return false;
        }
        initialized_ = true;
        return true;
    }

    std::string buildM1() const {
        if (!initialized_) return "";
        return std::string(PAIR_M1_PREFIX) + PAIR_PROTOCOL_VERSION + ":" +
               crypto_detail::toHex(sessionId_.data(), sessionId_.size()) + ":" +
               crypto_detail::toHex(pA_.data(), pA_.size());
    }

    bool handleM2AndBuildM3(const std::string& m2Msg, std::string& outM3) {
        outM3.clear();
        if (!initialized_ || !m2Msg.starts_with(PAIR_M2_PREFIX)) return false;
        auto parts = pake_detail::splitColonTrim(m2Msg.substr(std::strlen(PAIR_M2_PREFIX)));
        if (parts.size() != 4 || parts[0] != PAIR_PROTOCOL_VERSION) return false;

        std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> sid{};
        std::array<uint8_t, WIFI_PAKE_POINT_LEN> pB{};
        std::array<uint8_t, WIFI_PAKE_CONFIRM_LEN> cBPeer{};
        if (!crypto_detail::fromHex(parts[1], sid.data(), sid.size()) ||
            !crypto_detail::fromHex(parts[2], pB.data(), pB.size()) ||
            !crypto_detail::fromHex(parts[3], cBPeer.data(), cBPeer.size())) {
            return false;
        }
        if (!crypto_detail::constantTimeEqual(sid.data(), sessionId_.data(), sid.size())) return false;

        pake_detail::JacPoint pBPt{}, nPt{};
        if (!pake_detail::decodePoint(pB.data(), pBPt) || !pake_detail::decodePoint(pake_detail::kNUncompressed, nPt)) {
            return false;
        }
        pake_detail::JacPoint wN = pake_detail::scalarMul(w_.data(), nPt);
        pake_detail::JacPoint negWN = pake_detail::pointNeg(wN);
        pake_detail::JacPoint diff{};
        pake_detail::pointAdd(pBPt, negWN, diff);
        pake_detail::JacPoint kPt = pake_detail::scalarMul(x_.data(), diff);
        std::array<uint8_t, WIFI_PAKE_POINT_LEN> kEnc{};
        bool ok = !pake_detail::feIsZero(diff.z) && pake_detail::encodePoint(kPt, kEnc.data());
        pBPt.clear();
        wN.clear();
        negWN.clear();
        diff.clear();
        kPt.clear();
        if (!ok) {
            crypto_detail::secureZero(kEnc.data(), kEnc.size());
            return false;
        }

        pake_detail::DerivedKeys derived{};
        ok = pake_detail::deriveKeysFromTranscript(sessionId_, pA_, pB, kEnc, w_, derived);
        crypto_detail::secureZero(kEnc.data(), kEnc.size());
        if (!ok || !crypto_detail::constantTimeEqual(derived.cB.data(), cBPeer.data(), derived.cB.size())) {
            derived.clear();
            return false;
        }
        keys_.clear();
        keys_ = derived;
        derived.clear();
        confirmed_ = true;
        outM3 = std::string(PAIR_M3_PREFIX) + PAIR_PROTOCOL_VERSION + ":" +
                crypto_detail::toHex(sessionId_.data(), sessionId_.size()) + ":" +
                crypto_detail::toHex(keys_.cA.data(), keys_.cA.size());
        return true;
    }

    bool handleM4AndUnwrapPsk(const std::string& m4Msg, std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>& outPsk) const {
        if (!initialized_ || !confirmed_ || !m4Msg.starts_with(PAIR_M4_PREFIX)) return false;
        auto parts = pake_detail::splitColonTrim(m4Msg.substr(std::strlen(PAIR_M4_PREFIX)));
        if (parts.size() != 3 || parts[0] != PAIR_PROTOCOL_VERSION) return false;

        std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> sid{};
        std::array<uint8_t, WIFI_PAKE_WRAPPED_PSK_LEN> wrapped{};
        if (!crypto_detail::fromHex(parts[1], sid.data(), sid.size()) ||
            !crypto_detail::fromHex(parts[2], wrapped.data(), wrapped.size())) {
            return false;
        }
        if (!crypto_detail::constantTimeEqual(sid.data(), sessionId_.data(), sid.size())) return false;
        return pake_detail::unwrapPsk(keys_.wrapKey, keys_.wrapIv, sessionId_, wrapped, outPsk);
    }

    const std::array<uint8_t, WIFI_PAKE_POINT_LEN>& shareA() const { return pA_; }
    const pake_detail::DerivedKeys& keysForTest() const { return keys_; }

    void reset() {
        initialized_ = false;
        confirmed_ = false;
        crypto_detail::secureZero(sessionId_.data(), sessionId_.size());
        crypto_detail::secureZero(w_.data(), w_.size());
        crypto_detail::secureZero(x_.data(), x_.size());
        crypto_detail::secureZero(pA_.data(), pA_.size());
        keys_.clear();
    }

private:
    bool initialized_ = false;
    bool confirmed_ = false;
    std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> sessionId_{};
    std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> w_{};
    std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> x_{};
    std::array<uint8_t, WIFI_PAKE_POINT_LEN> pA_{};
    pake_detail::DerivedKeys keys_{};
};

/**
 * PC-side time-bounded, rate-limited SPAKE2-P256 pairing controller.
 *
 * Security invariants:
 * - Active pairing code expires automatically after WIFI_PAKE_WINDOW_MS (120 seconds).
 * - Strictly enforces WIFI_PAKE_MAX_ATTEMPTS (5) distinct M1 sessions; aborting after M2
 *   still consumes an attempt so online attackers cannot bypass rate limiting.
 * - Retransmissions of the identical (peerAddr, sessionId, pA) resend cached M2 without
 *   consuming an extra attempt.
 * - Mutual key confirmation (cA in M3) MUST succeed before a fresh random 256-bit PSK is
 *   generated, wrapped in AES-256-GCM, and returned in M4.
 * - Immediately invalidates and zeroizes the pairing code upon completion, lockout, or expiry.
 */
class WifiPakePairingController {
public:
    enum class EventKind : uint8_t { None = 0, ReplyOnly = 1, CompletedPsk = 2, LockedOut = 3, Expired = 4 };

    struct HandleResult {
        EventKind kind = EventKind::None;
        std::string replyMsg;
        std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> newPsk{};

        void zeroPsk() { crypto_detail::secureZero(newPsk.data(), newPsk.size()); }
    };

    WifiPakePairingController() = default;
    ~WifiPakePairingController() { cancel(); }

    WifiPakePairingController(const WifiPakePairingController&) = delete;
    WifiPakePairingController& operator=(const WifiPakePairingController&) = delete;

    bool startPairing(const std::string& pairingCode, uint64_t nowMs) {
        std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> w{};
        if (!deriveSpake2Scalar(pairingCode, w)) {
            crypto_detail::secureZero(w.data(), w.size());
            return false;
        }
        cancel();
        w_ = w;
        crypto_detail::secureZero(w.data(), w.size());
        active_ = true;
        lockedOut_ = false;
        expiresAtMs_ = nowMs + WIFI_PAKE_WINDOW_MS;
        attemptCount_ = 0;
        return true;
    }

    void cancel() {
        active_ = false;
        lockedOut_ = false;
        expiresAtMs_ = 0;
        attemptCount_ = 0;
        crypto_detail::secureZero(w_.data(), w_.size());
        clearPendingHandshake();
        clearCompletedCache();
    }

    bool expireIfNeeded(uint64_t nowMs) {
        bool expiredActive = false;
        if (active_ && nowMs >= expiresAtMs_) {
            active_ = false;
            expiresAtMs_ = 0;
            crypto_detail::secureZero(w_.data(), w_.size());
            clearPendingHandshake();
            expiredActive = true;
        }
        if (hasCompletedCache_ && nowMs >= completedCacheUntilMs_) {
            clearCompletedCache();
        }
        return expiredActive;
    }

    bool isActive(uint64_t nowMs) const { return active_ && nowMs < expiresAtMs_; }

    bool isLockedOut() const { return lockedOut_; }

    uint32_t attemptCount() const { return attemptCount_; }

    uint64_t remainingWindowMs(uint64_t nowMs) const {
        if (!active_ || nowMs >= expiresAtMs_) return 0;
        return expiresAtMs_ - nowMs;
    }

    HandleResult handlePacket(uint32_t peerIpv4, const std::string& msg, uint64_t nowMs,
                              const std::array<uint8_t, WIFI_PAKE_SCALAR_LEN>* fixedYForTest = nullptr,
                              const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>* fixedPskForTest = nullptr) {
        HandleResult res;
        if (expireIfNeeded(nowMs)) {
            res.kind = EventKind::Expired;
        }
        if (msg.starts_with(PAIR_M1_PREFIX)) {
            return handleM1(peerIpv4, msg, nowMs, fixedYForTest, res.kind == EventKind::Expired);
        }
        if (msg.starts_with(PAIR_M3_PREFIX)) {
            return handleM3(peerIpv4, msg, nowMs, fixedPskForTest, res.kind == EventKind::Expired);
        }
        return res;
    }

private:
    static std::string buildErrMsg(const std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN>& sid, const char* reason) {
        return std::string(PAIR_ERR_PREFIX) + PAIR_PROTOCOL_VERSION + ":" +
               crypto_detail::toHex(sid.data(), sid.size()) + ":" + reason;
    }

    void clearPendingHandshake() {
        hasPending_ = false;
        pendingPeerIpv4_ = 0;
        crypto_detail::secureZero(pendingSessionId_.data(), pendingSessionId_.size());
        crypto_detail::secureZero(pendingPA_.data(), pendingPA_.size());
        pendingKeys_.clear();
        if (!pendingM2Reply_.empty()) {
            crypto_detail::secureZero(pendingM2Reply_.data(), pendingM2Reply_.size());
            pendingM2Reply_.clear();
        }
    }

    void clearCompletedCache() {
        hasCompletedCache_ = false;
        completedPeerIpv4_ = 0;
        completedCacheUntilMs_ = 0;
        crypto_detail::secureZero(completedSessionId_.data(), completedSessionId_.size());
        if (!completedM4Reply_.empty()) {
            crypto_detail::secureZero(completedM4Reply_.data(), completedM4Reply_.size());
            completedM4Reply_.clear();
        }
    }

    void triggerLockout() {
        active_ = false;
        lockedOut_ = true;
        expiresAtMs_ = 0;
        crypto_detail::secureZero(w_.data(), w_.size());
        clearPendingHandshake();
    }

    HandleResult handleM1(uint32_t peerIpv4, const std::string& msg, uint64_t nowMs,
                          const std::array<uint8_t, WIFI_PAKE_SCALAR_LEN>* fixedYForTest, bool justExpired) {
        HandleResult res;
        auto parts = pake_detail::splitColonTrim(msg.substr(std::strlen(PAIR_M1_PREFIX)));
        if (parts.size() != 3 || parts[0] != PAIR_PROTOCOL_VERSION) return res;

        std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> sid{};
        std::array<uint8_t, WIFI_PAKE_POINT_LEN> pA{};
        if (!crypto_detail::fromHex(parts[1], sid.data(), sid.size()) ||
            !crypto_detail::fromHex(parts[2], pA.data(), pA.size())) {
            return res;
        }

        if (!active_) {
            res.kind = justExpired ? EventKind::Expired : EventKind::ReplyOnly;
            res.replyMsg = buildErrMsg(sid, lockedOut_ ? "LOCKED" : (justExpired ? "EXPIRED" : "INACTIVE"));
            return res;
        }

        // UDP retransmit of the exact same (peer, sessionId, pA): resend cached M2 without burning an attempt
        if (hasPending_ && pendingPeerIpv4_ == peerIpv4 &&
            crypto_detail::constantTimeEqual(pendingSessionId_.data(), sid.data(), sid.size()) &&
            crypto_detail::constantTimeEqual(pendingPA_.data(), pA.data(), pA.size())) {
            res.kind = EventKind::ReplyOnly;
            res.replyMsg = pendingM2Reply_;
            return res;
        }

        if (attemptCount_ >= WIFI_PAKE_MAX_ATTEMPTS) {
            triggerLockout();
            res.kind = EventKind::LockedOut;
            res.replyMsg = buildErrMsg(sid, "LOCKED");
            return res;
        }

        pake_detail::JacPoint pAPt{}, gPt{}, mPt{}, nPt{};
        if (!pake_detail::decodePoint(pA.data(), pAPt) || !pake_detail::decodePoint(pake_detail::kGUncompressed, gPt) ||
            !pake_detail::decodePoint(pake_detail::kMUncompressed, mPt) ||
            !pake_detail::decodePoint(pake_detail::kNUncompressed, nPt)) {
            return res;
        }

        std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> y{};
        if (fixedYForTest) {
            y = *fixedYForTest;
        } else if (!pake_detail::generateRandomScalar(y.data())) {
            pAPt.clear();
            return res;
        }

        pake_detail::JacPoint yG = pake_detail::scalarMul(y.data(), gPt);
        pake_detail::JacPoint wN = pake_detail::scalarMul(w_.data(), nPt);
        pake_detail::JacPoint pBPt{};
        pake_detail::pointAdd(yG, wN, pBPt);

        std::array<uint8_t, WIFI_PAKE_POINT_LEN> pB{};
        bool ok = pake_detail::encodePoint(pBPt, pB.data());

        pake_detail::JacPoint wM = pake_detail::scalarMul(w_.data(), mPt);
        pake_detail::JacPoint negWM = pake_detail::pointNeg(wM);
        pake_detail::JacPoint diff{};
        pake_detail::pointAdd(pAPt, negWM, diff);
        pake_detail::JacPoint kPt = pake_detail::scalarMul(y.data(), diff);
        std::array<uint8_t, WIFI_PAKE_POINT_LEN> kEnc{};
        ok = ok && !pake_detail::feIsZero(diff.z) && pake_detail::encodePoint(kPt, kEnc.data());

        crypto_detail::secureZero(y.data(), y.size());
        pAPt.clear();
        yG.clear();
        wN.clear();
        pBPt.clear();
        wM.clear();
        negWM.clear();
        diff.clear();
        kPt.clear();

        if (!ok) {
            crypto_detail::secureZero(kEnc.data(), kEnc.size());
            return res;
        }

        pake_detail::DerivedKeys derived{};
        ok = pake_detail::deriveKeysFromTranscript(sid, pA, pB, kEnc, w_, derived);
        crypto_detail::secureZero(kEnc.data(), kEnc.size());
        if (!ok) {
            derived.clear();
            return res;
        }

        // Count this new M1 session against the online attempt budget immediately
        ++attemptCount_;
        clearPendingHandshake();
        hasPending_ = true;
        pendingPeerIpv4_ = peerIpv4;
        pendingSessionId_ = sid;
        pendingPA_ = pA;
        pendingKeys_ = derived;
        derived.clear();
        pendingM2Reply_ = std::string(PAIR_M2_PREFIX) + PAIR_PROTOCOL_VERSION + ":" +
                          crypto_detail::toHex(sid.data(), sid.size()) + ":" +
                          crypto_detail::toHex(pB.data(), pB.size()) + ":" +
                          crypto_detail::toHex(pendingKeys_.cB.data(), pendingKeys_.cB.size());

        res.kind = EventKind::ReplyOnly;
        res.replyMsg = pendingM2Reply_;
        (void)nowMs;
        return res;
    }

    HandleResult handleM3(uint32_t peerIpv4, const std::string& msg, uint64_t nowMs,
                          const std::array<uint8_t, WIFI_CRYPTO_KEY_LEN>* fixedPskForTest, bool justExpired) {
        HandleResult res;
        auto parts = pake_detail::splitColonTrim(msg.substr(std::strlen(PAIR_M3_PREFIX)));
        if (parts.size() != 3 || parts[0] != PAIR_PROTOCOL_VERSION) return res;

        std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> sid{};
        std::array<uint8_t, WIFI_PAKE_CONFIRM_LEN> cAPeer{};
        if (!crypto_detail::fromHex(parts[1], sid.data(), sid.size()) ||
            !crypto_detail::fromHex(parts[2], cAPeer.data(), cAPeer.size())) {
            return res;
        }

        // UDP retransmit of M3 for a just-completed handshake: resend cached M4 without re-running pairing
        if (hasCompletedCache_ && nowMs < completedCacheUntilMs_ && completedPeerIpv4_ == peerIpv4 &&
            crypto_detail::constantTimeEqual(completedSessionId_.data(), sid.data(), sid.size())) {
            res.kind = EventKind::ReplyOnly;
            res.replyMsg = completedM4Reply_;
            return res;
        }

        if (!active_) {
            res.kind = justExpired ? EventKind::Expired : EventKind::ReplyOnly;
            res.replyMsg = buildErrMsg(sid, lockedOut_ ? "LOCKED" : (justExpired ? "EXPIRED" : "INACTIVE"));
            return res;
        }

        if (!hasPending_ || pendingPeerIpv4_ != peerIpv4 ||
            !crypto_detail::constantTimeEqual(pendingSessionId_.data(), sid.data(), sid.size())) {
            return res;
        }

        // Constant-time mutual key confirmation check BEFORE generating/wrapping the random PSK
        if (!crypto_detail::constantTimeEqual(pendingKeys_.cA.data(), cAPeer.data(), pendingKeys_.cA.size())) {
            clearPendingHandshake();
            if (attemptCount_ >= WIFI_PAKE_MAX_ATTEMPTS) {
                triggerLockout();
                res.kind = EventKind::LockedOut;
                res.replyMsg = buildErrMsg(sid, "LOCKED");
            } else {
                res.kind = EventKind::ReplyOnly;
                res.replyMsg = buildErrMsg(sid, "AUTH_FAIL");
            }
            return res;
        }

        std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> freshPsk{};
        if (fixedPskForTest) {
            freshPsk = *fixedPskForTest;
        } else if (!crypto_detail::fillRandomBytes(freshPsk.data(), freshPsk.size())) {
            clearPendingHandshake();
            return res;
        }

        std::array<uint8_t, WIFI_PAKE_WRAPPED_PSK_LEN> wrapped{};
        bool wrappedOk = pake_detail::wrapPsk(pendingKeys_.wrapKey, pendingKeys_.wrapIv, sid, freshPsk, wrapped);
        if (!wrappedOk) {
            crypto_detail::secureZero(freshPsk.data(), freshPsk.size());
            clearPendingHandshake();
            return res;
        }

        std::string m4 = std::string(PAIR_M4_PREFIX) + PAIR_PROTOCOL_VERSION + ":" +
                         crypto_detail::toHex(sid.data(), sid.size()) + ":" +
                         crypto_detail::toHex(wrapped.data(), wrapped.size());

        // Immediately disable the single-use pairing code and zeroize all PAKE secrets
        active_ = false;
        lockedOut_ = false;
        expiresAtMs_ = 0;
        attemptCount_ = 0;
        crypto_detail::secureZero(w_.data(), w_.size());
        clearPendingHandshake();

        // Briefly cache M4 only for UDP retry of this confirmed session
        hasCompletedCache_ = true;
        completedPeerIpv4_ = peerIpv4;
        completedSessionId_ = sid;
        completedM4Reply_ = m4;
        completedCacheUntilMs_ = nowMs + WIFI_PAKE_COMPLETED_GRACE_MS;

        res.kind = EventKind::CompletedPsk;
        res.replyMsg = std::move(m4);
        res.newPsk = freshPsk;
        crypto_detail::secureZero(freshPsk.data(), freshPsk.size());
        return res;
    }

    bool active_ = false;
    bool lockedOut_ = false;
    uint64_t expiresAtMs_ = 0;
    uint32_t attemptCount_ = 0;
    std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> w_{};

    bool hasPending_ = false;
    uint32_t pendingPeerIpv4_ = 0;
    std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> pendingSessionId_{};
    std::array<uint8_t, WIFI_PAKE_POINT_LEN> pendingPA_{};
    pake_detail::DerivedKeys pendingKeys_{};
    std::string pendingM2Reply_;

    bool hasCompletedCache_ = false;
    uint32_t completedPeerIpv4_ = 0;
    uint64_t completedCacheUntilMs_ = 0;
    std::array<uint8_t, WIFI_PAKE_SESSION_ID_LEN> completedSessionId_{};
    std::string completedM4Reply_;
};

} // namespace nomi
