#include <array>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

#include "../src/crypto.hpp"

using namespace nomi;
using namespace nomi::crypto;

namespace {

// Shared deterministic test vectors matching PacketCryptoTest.java and test_crypto.py
constexpr const char* kVecPairedKey =
    "000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
constexpr uint32_t kVecSessionId = 0x11223344u;
constexpr const char* kVecWatchNonce = "a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
constexpr const char* kVecPcNonce = "b0b1b2b3b4b5b6b7b8b9babbbcbdbebf";
constexpr const char* kVecInitPkt =
    "011011223344a0a1a2a3a4a5a6a7a8a9aaabacadaeaf56d220466b3b73ff909367c0cb68d284f4a3516c79b0bebd2732635265908409";
constexpr const char* kVecRespPkt =
    "011111223344b0b1b2b3b4b5b6b7b8b9babbbcbdbebf6b419d4db6e7a31e70102aeb657ce61902da2806f85018150d997a72f677fa27";
constexpr const char* kVecUplinkKey =
    "362525e38383e38b73580da62cc787fa758501b50d5e78c1785f07d527b5bbaf";
constexpr const char* kVecDownlinkKey =
    "0efbfda4a4b928353259e80b796b2cf79535355640d69ed21e887dbcbd6191a7";
constexpr const char* kVecPlaintext = "0102030405060708090a0b0c0d0e0f10";
constexpr const char* kVecEncPkt =
    "0101025510001122334400000000000000014f89563ecff875e135e34f6801bc16c30d97745053401b763bf6de2ce90c3215";

void testSharedVectors() {
    std::array<uint8_t, KEY_LEN> pairedKey{};
    assert(hexToBytes(kVecPairedKey, pairedKey.data(), pairedKey.size()));

    uint8_t watchNonce[NONCE_CHALLENGE_LEN]{};
    uint8_t pcNonce[NONCE_CHALLENGE_LEN]{};
    assert(hexToBytes(kVecWatchNonce, watchNonce, sizeof(watchNonce)));
    assert(hexToBytes(kVecPcNonce, pcNonce, sizeof(pcNonce)));

    uint8_t initPkt[HANDSHAKE_PACKET_LEN]{};
    assert(buildHandshakeInit(pairedKey, kVecSessionId, watchNonce, initPkt));
    assert(bytesToHex(initPkt, sizeof(initPkt)) == kVecInitPkt);

    uint8_t respPkt[HANDSHAKE_PACKET_LEN]{};
    SessionKeys pcKeys{};
    assert(acceptHandshakeInit(pairedKey, initPkt, sizeof(initPkt), pcNonce, respPkt, pcKeys));
    assert(bytesToHex(respPkt, sizeof(respPkt)) == kVecRespPkt);
    assert(bytesToHex(pcKeys.uplinkKey.data(), KEY_LEN) == kVecUplinkKey);
    assert(bytesToHex(pcKeys.downlinkKey.data(), KEY_LEN) == kVecDownlinkKey);

    SessionKeys watchKeys{};
    assert(verifyHandshakeResp(pairedKey, kVecSessionId, watchNonce, respPkt, sizeof(respPkt), watchKeys));
    assert(watchKeys.uplinkKey == pcKeys.uplinkKey);
    assert(watchKeys.downlinkKey == pcKeys.downlinkKey);

    // Wrong key must fail handshake
    auto wrongKey = pairedKey;
    wrongKey[0] ^= 0x01;
    assert(!acceptHandshakeInit(wrongKey, initPkt, sizeof(initPkt), pcNonce, respPkt, pcKeys));
    assert(!verifyHandshakeResp(wrongKey, kVecSessionId, watchNonce, respPkt, sizeof(respPkt), watchKeys));

    // Deterministic encrypt matches shared vector
    uint8_t plain[16]{};
    assert(hexToBytes(kVecPlaintext, plain, sizeof(plain)));

    DirectionalCipher tx;
    assert(tx.init(watchKeys.uplinkKey, kVecSessionId, DIR_UPLINK));
    uint8_t pkt[UDP_ENC_HEADER_LEN + sizeof(plain) + GCM_TAG_LEN]{};
    size_t encLen = tx.encryptWithCounterInto(
        TYPE_MIC_AUDIO, FLAG_DUPLEX, 85, 16, 1, plain, sizeof(plain), pkt, sizeof(pkt));
    assert(encLen == sizeof(pkt));
    assert(bytesToHex(pkt, encLen) == kVecEncPkt);

    // Decrypt vector
    DirectionalCipher rx;
    assert(rx.init(pcKeys.uplinkKey, kVecSessionId, DIR_UPLINK));
    DirectionalCipher::DecryptedHeader hdr{};
    uint8_t dec[64]{};
    size_t decLen = 0;
    assert(rx.decryptInto(pkt, encLen, hdr, dec, sizeof(dec), decLen));
    assert(decLen == sizeof(plain));
    assert(std::memcmp(dec, plain, sizeof(plain)) == 0);
    assert(hdr.type == TYPE_MIC_AUDIO);
    assert(hdr.flags == FLAG_DUPLEX);
    assert(hdr.battery == 85);
    assert(hdr.srKhz == 16);
    assert(hdr.sessionId == kVecSessionId);
    assert(hdr.counter == 1);
}

void testRoundTripAndEmptyControlFrames() {
    std::array<uint8_t, KEY_LEN> key{};
    assert(hexToBytes(kVecUplinkKey, key.data(), key.size()));

    DirectionalCipher tx, rx;
    assert(tx.init(key, 0xCAFEBABEu, DIR_UPLINK));
    assert(rx.init(key, 0xCAFEBABEu, DIR_UPLINK));

    uint8_t pcm[640];
    for (size_t i = 0; i < sizeof(pcm); ++i) pcm[i] = static_cast<uint8_t>((i * 37) & 0xFF);

    uint8_t wire[UDP_ENC_HEADER_LEN + sizeof(pcm) + GCM_TAG_LEN]{};
    size_t encLen = tx.encryptInto(TYPE_MIC_AUDIO, FLAG_DUPLEX, 92, 16, pcm, sizeof(pcm), wire, sizeof(wire));
    assert(encLen == sizeof(wire));
    assert(std::memcmp(wire + UDP_ENC_HEADER_LEN, pcm, sizeof(pcm)) != 0);

    DirectionalCipher::DecryptedHeader hdr{};
    uint8_t out[1024]{};
    size_t decLen = 0;
    assert(rx.decryptInto(wire, encLen, hdr, out, sizeof(out), decLen));
    assert(decLen == sizeof(pcm));
    assert(std::memcmp(out, pcm, sizeof(pcm)) == 0);

    // Empty payload control frame (TYPE_CTRL)
    uint8_t ctrlWire[UDP_ENC_HEADER_LEN + GCM_TAG_LEN]{};
    size_t ctrlLen = tx.encryptInto(TYPE_CTRL, FLAG_MUTED, 0, 16, nullptr, 0, ctrlWire, sizeof(ctrlWire));
    assert(ctrlLen == sizeof(ctrlWire));
    assert(rx.decryptInto(ctrlWire, ctrlLen, hdr, out, sizeof(out), decLen));
    assert(decLen == 0);
    assert(hdr.type == TYPE_CTRL && hdr.flags == FLAG_MUTED);
}

void testTamperRejection() {
    std::array<uint8_t, KEY_LEN> key{};
    assert(hexToBytes(kVecUplinkKey, key.data(), key.size()));

    uint8_t pcm[640];
    std::memset(pcm, 0x5A, sizeof(pcm));

    DirectionalCipher tx;
    assert(tx.init(key, 0x01020304u, DIR_UPLINK));
    uint8_t valid[UDP_ENC_HEADER_LEN + sizeof(pcm) + GCM_TAG_LEN]{};
    size_t len = tx.encryptInto(TYPE_MIC_AUDIO, FLAG_DUPLEX, 77, 16, pcm, sizeof(pcm), valid, sizeof(valid));
    assert(len == sizeof(valid));

    DirectionalCipher::DecryptedHeader hdr{};
    uint8_t out[1024]{};
    size_t decLen = 0;

    // Flip every single byte of the 18-byte AAD header
    for (size_t i = 0; i < UDP_ENC_HEADER_LEN; ++i) {
        DirectionalCipher rx;
        assert(rx.init(key, 0x01020304u, DIR_UPLINK));
        std::vector<uint8_t> tampered(valid, valid + len);
        tampered[i] ^= 0x01;
        assert(!rx.decryptInto(tampered.data(), tampered.size(), hdr, out, sizeof(out), decLen));
    }

    // Flip ciphertext byte
    {
        DirectionalCipher rx;
        assert(rx.init(key, 0x01020304u, DIR_UPLINK));
        std::vector<uint8_t> tampered(valid, valid + len);
        tampered[UDP_ENC_HEADER_LEN + 10] ^= 0x80;
        assert(!rx.decryptInto(tampered.data(), tampered.size(), hdr, out, sizeof(out), decLen));
    }

    // Flip GCM tag byte
    {
        DirectionalCipher rx;
        assert(rx.init(key, 0x01020304u, DIR_UPLINK));
        std::vector<uint8_t> tampered(valid, valid + len);
        tampered[len - 1] ^= 0x01;
        assert(!rx.decryptInto(tampered.data(), tampered.size(), hdr, out, sizeof(out), decLen));
    }

    // Legacy cleartext 6-byte packet
    {
        DirectionalCipher rx;
        assert(rx.init(key, 0x01020304u, DIR_UPLINK));
        uint8_t cleartext[6 + 640]{};
        cleartext[0] = TYPE_MIC_AUDIO;
        assert(!rx.decryptInto(cleartext, sizeof(cleartext), hdr, out, sizeof(out), decLen));
    }

    // Cross-direction nonce separation
    {
        DirectionalCipher rxWrongDir;
        assert(rxWrongDir.init(key, 0x01020304u, DIR_DOWNLINK));
        assert(!rxWrongDir.decryptInto(valid, len, hdr, out, sizeof(out), decLen));
    }
}

void testReplayProtection() {
    std::array<uint8_t, KEY_LEN> key{};
    assert(hexToBytes(kVecDownlinkKey, key.data(), key.size()));

    uint8_t pcm[32]{};
    DirectionalCipher tx, rx;
    assert(tx.init(key, 0x55667788u, DIR_DOWNLINK));
    assert(rx.init(key, 0x55667788u, DIR_DOWNLINK));

    const uint64_t counters[5] = {1, 2, 3, 4, 70};
    uint8_t pkts[5][UDP_ENC_HEADER_LEN + sizeof(pcm) + GCM_TAG_LEN]{};
    for (int i = 0; i < 5; ++i) {
        size_t n = tx.encryptWithCounterInto(
            TYPE_SPK_AUDIO, 0, 0, 16, counters[i], pcm, sizeof(pcm), pkts[i], sizeof(pkts[i]));
        assert(n == sizeof(pkts[i]));
    }

    DirectionalCipher::DecryptedHeader hdr{};
    uint8_t out[64]{};
    size_t decLen = 0;

    // Out-of-order within window: 3 then 2
    assert(rx.decryptInto(pkts[2], sizeof(pkts[2]), hdr, out, sizeof(out), decLen));
    assert(rx.decryptInto(pkts[1], sizeof(pkts[1]), hdr, out, sizeof(out), decLen));

    // Replays must fail
    assert(!rx.decryptInto(pkts[1], sizeof(pkts[1]), hdr, out, sizeof(out), decLen));
    assert(!rx.decryptInto(pkts[2], sizeof(pkts[2]), hdr, out, sizeof(out), decLen));

    // Forged high-counter packet must NOT poison replay window
    std::vector<uint8_t> forged(pkts[3], pkts[3] + sizeof(pkts[3]));
    writeBe64(forged.data() + 10, 100000ULL);
    assert(!rx.decryptInto(forged.data(), forged.size(), hdr, out, sizeof(out), decLen));

    // Counter 1 still succeeds
    assert(rx.decryptInto(pkts[0], sizeof(pkts[0]), hdr, out, sizeof(out), decLen));

    // Advance to counter 70; counter 4 (70 - 4 = 66 >= 64) must now fail
    assert(rx.decryptInto(pkts[4], sizeof(pkts[4]), hdr, out, sizeof(out), decLen));
    assert(!rx.decryptInto(pkts[3], sizeof(pkts[3]), hdr, out, sizeof(out), decLen));
}

} // namespace

int main() {
    testSharedVectors();
    testRoundTripAndEmptyControlFrames();
    testTamperRejection();
    testReplayProtection();
    std::cout << "CPP_CRYPTO_TESTS_PASSED\n";
    return 0;
}
