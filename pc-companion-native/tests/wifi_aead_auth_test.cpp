// Unit tests for paired Wi-Fi UDP AES-256-GCM AEAD authentication, replay window,
// tamper rejection, unauthenticated legacy packet rejection, and cross-platform vector parity.

#include "../src/protocol.hpp"
#include "../src/wifi_crypto.hpp"

#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

nomi::WifiKeyMaterial makeDeterministicKey() {
    nomi::WifiKeyMaterial km;
    for (size_t i = 0; i < nomi::WIFI_KEY_ID_BYTES; ++i) {
        km.keyId[i] = static_cast<uint8_t>(0xA0u + i);
    }
    for (size_t i = 0; i < nomi::WIFI_KEY_BYTES; ++i) {
        km.key[i] = static_cast<uint8_t>(i);
    }
    km.valid = true;
    return km;
}

void testNistAes256GcmVector() {
    // NIST SP 800-38D Test Case 14 (AES-256-GCM, 96-bit IV, 0-byte AAD, 16-byte zero plaintext)
    uint8_t key[32]{};
    uint8_t iv[12]{};
    uint8_t pt[16]{};
    uint8_t ct[16]{};
    uint8_t tag[16]{};
    assert(nomi::aes256GcmEncrypt(key, iv, nullptr, 0, pt, sizeof(pt), ct, tag));

    const uint8_t expectedCt[16] = {0xce, 0xa7, 0x40, 0x3d, 0x4d, 0x60, 0x6b, 0x6e,
                                    0x07, 0x4e, 0xc5, 0xd3, 0xba, 0xf3, 0x9d, 0x18};
    const uint8_t expectedTag[16] = {0xd0, 0xd1, 0xc8, 0xa7, 0x99, 0x99, 0x6b, 0xf0,
                                     0x26, 0x5b, 0x98, 0xb5, 0xd4, 0x8a, 0xb9, 0x19};
    assert(std::memcmp(ct, expectedCt, 16) == 0);
    assert(std::memcmp(tag, expectedTag, 16) == 0);

    uint8_t dec[16]{};
    assert(nomi::aes256GcmDecrypt(key, iv, nullptr, 0, ct, sizeof(ct), tag, dec));
    assert(std::memcmp(dec, pt, 16) == 0);
    std::printf("[PASS] NIST SP 800-38D AES-256-GCM test vector\n");
}

void testRoundTripUplinkDownlinkDiscoveryAndMtu() {
    nomi::WifiKeyMaterial km = makeDeterministicKey();
    nomi::ReplayWindow uplinkReplay;
    nomi::ReplayWindow downReplay;
    nomi::ReplayWindow discReplay;

    // 1. Uplink 20ms PCM audio frame (6-byte inner header + 640-byte PCM = 646 bytes)
    std::vector<uint8_t> uplinkPlain(6 + 640);
    uplinkPlain[0] = nomi::TYPE_MIC_AUDIO;
    uplinkPlain[1] = nomi::FLAG_DUPLEX;
    uplinkPlain[2] = 88;
    uplinkPlain[3] = 16;
    uplinkPlain[4] = 0x00;
    uplinkPlain[5] = 0x01;
    for (size_t i = 6; i < uplinkPlain.size(); ++i) {
        uplinkPlain[i] = static_cast<uint8_t>((i * 37u) & 0xFFu);
    }

    uint8_t wire[2048]{};
    size_t wireLen = nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 1ULL, uplinkPlain.data(), uplinkPlain.size(),
                                          wire, sizeof(wire));
    assert(wireLen == nomi::WIFI_AUTH_OVERHEAD_BYTES + uplinkPlain.size());
    assert(wireLen == 682);
    assert(wireLen <= nomi::WIFI_MAX_UDP_PACKET_BYTES);

    // Ensure ciphertext is not cleartext
    assert(std::memcmp(wire + nomi::WIFI_AUTH_HEADER_BYTES, uplinkPlain.data(), uplinkPlain.size()) != 0);

    uint8_t outPlain[2048]{};
    size_t outLen = 0;
    uint64_t outCtr = 0;
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, uplinkReplay, wire, wireLen, outPlain, sizeof(outPlain),
                                outLen, &outCtr));
    assert(outLen == uplinkPlain.size());
    assert(outCtr == 1ULL);
    assert(std::memcmp(outPlain, uplinkPlain.data(), uplinkPlain.size()) == 0);

    // 2. Downlink speaker audio + control + heartbeat
    std::vector<uint8_t> downPlain(6 + 640, 0x5Au);
    downPlain[0] = nomi::TYPE_SPK_AUDIO;
    size_t downWireLen = nomi::sealWifiPacket(km, nomi::WIFI_DIR_PC_TO_WATCH, 10ULL, downPlain.data(), downPlain.size(),
                                              wire, sizeof(wire));
    assert(downWireLen == 682);
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_PC_TO_WATCH, downReplay, wire, downWireLen, outPlain,
                                sizeof(outPlain), outLen));
    assert(outLen == downPlain.size());
    assert(std::memcmp(outPlain, downPlain.data(), downPlain.size()) == 0);

    // 3. Authenticated discovery hello
    const std::string watchHello = std::string(nomi::DISCOVER_WATCH_PREFIX) + "92:16";
    size_t discWireLen = nomi::sealWifiPacket(km, nomi::WIFI_DIR_DISCOVERY_WATCH, 1ULL,
                                              reinterpret_cast<const uint8_t*>(watchHello.data()), watchHello.size(),
                                              wire, sizeof(wire));
    assert(discWireLen == nomi::WIFI_AUTH_OVERHEAD_BYTES + watchHello.size());
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_DISCOVERY_WATCH, discReplay, wire, discWireLen, outPlain,
                                sizeof(outPlain), outLen));
    assert(outLen == watchHello.size());
    assert(std::string(reinterpret_cast<const char*>(outPlain), outLen) == watchHello);

    std::printf("[PASS] AEAD round-trip for uplink (682B <= 1200B MTU), downlink, and discovery\n");
}

void testTamperedWrongKeyDirectionAndLegacyRejection() {
    nomi::WifiKeyMaterial km = makeDeterministicKey();
    nomi::ReplayWindow replay;

    const uint8_t plain[10] = {nomi::TYPE_MIC_AUDIO, nomi::FLAG_DUPLEX, 90, 16, 0, 1, 0x11, 0x22, 0x33, 0x44};
    uint8_t wire[256]{};
    size_t wireLen =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 5ULL, plain, sizeof(plain), wire, sizeof(wire));
    assert(wireLen == nomi::WIFI_AUTH_OVERHEAD_BYTES + sizeof(plain));

    uint8_t out[256]{};
    size_t outLen = 0;

    // 1. Unauthenticated legacy 6-byte packet with FLAG_DUPLEX must be rejected
    const uint8_t legacyUplink[6] = {nomi::TYPE_MIC_AUDIO, nomi::FLAG_DUPLEX, 100, 16, 0, 1};
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, legacyUplink, sizeof(legacyUplink), out,
                                 sizeof(out), outLen));
    assert(replay.maxCounter() == 0ULL);

    // 2. Unauthenticated cleartext NOMI_WATCH_HELLO: packet must be rejected
    const std::string legacyDisc = "NOMI_WATCH_HELLO:100:16";
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_DISCOVERY_WATCH, replay,
                                 reinterpret_cast<const uint8_t*>(legacyDisc.data()), legacyDisc.size(), out,
                                 sizeof(out), outLen));
    assert(replay.maxCounter() == 0ULL);

    // 3. Tampered header byte (AAD), tampered ciphertext byte, tampered tag byte must all fail
    //    AND must NOT advance replay window!
    for (size_t flipIdx : {size_t{2}, size_t{19}, size_t{20}, wireLen - 1}) {
        uint8_t tampered[256]{};
        std::memcpy(tampered, wire, wireLen);
        tampered[flipIdx] ^= 0x01u;
        assert(
            !nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, tampered, wireLen, out, sizeof(out), outLen));
        assert(replay.maxCounter() == 0ULL);
    }

    // 4. Wrong direction (cross-channel reflection) must be rejected
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_PC_TO_WATCH, replay, wire, wireLen, out, sizeof(out), outLen));
    assert(replay.maxCounter() == 0ULL);

    // 5. Wrong keyId or wrong key must be rejected
    nomi::WifiKeyMaterial wrongKey = km;
    wrongKey.key[0] ^= 0xFFu;
    assert(
        !nomi::openWifiPacket(wrongKey, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, wireLen, out, sizeof(out), outLen));
    assert(replay.maxCounter() == 0ULL);

    nomi::WifiKeyMaterial wrongId = km;
    wrongId.keyId[0] ^= 0x01u;
    assert(!nomi::openWifiPacket(wrongId, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, wireLen, out, sizeof(out), outLen));
    assert(replay.maxCounter() == 0ULL);

    // 6. Unpaired (invalid key) must reject even valid packets
    nomi::WifiKeyMaterial emptyKey;
    assert(
        !nomi::openWifiPacket(emptyKey, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, wireLen, out, sizeof(out), outLen));

    // 7. Original unmodified packet still succeeds because failed attempts did NOT poison replay window
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, wireLen, out, sizeof(out), outLen));
    assert(replay.maxCounter() == 5ULL);

    std::printf("[PASS] Tampered packet, wrong key/direction, and unauthenticated legacy packet rejection\n");
}

void testReplayWindowRejectionAndReordering() {
    nomi::WifiKeyMaterial km = makeDeterministicKey();
    nomi::ReplayWindow replay;
    const uint8_t payload[6] = {nomi::TYPE_HEARTBEAT, 0, 80, 16, 0, 1};
    uint8_t wire[128]{};
    uint8_t out[128]{};
    size_t outLen = 0;

    // Counter 0 is always invalid
    assert(nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 0ULL, payload, sizeof(payload), wire, sizeof(wire)) ==
           0);

    // Packet counter 10 succeeds, replaying counter 10 fails
    size_t n10 =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 10ULL, payload, sizeof(payload), wire, sizeof(wire));
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n10, out, sizeof(out), outLen));
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n10, out, sizeof(out), outLen));

    // Out-of-order packet within 64-packet window (counter 8) succeeds once, then replay fails
    size_t n8 =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 8ULL, payload, sizeof(payload), wire, sizeof(wire));
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n8, out, sizeof(out), outLen));
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n8, out, sizeof(out), outLen));

    // Advance window to 100 -> counter 36 (100 - 64) is outside window and rejected, counter 37 is inside
    size_t n100 =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 100ULL, payload, sizeof(payload), wire, sizeof(wire));
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n100, out, sizeof(out), outLen));

    size_t n36 =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 36ULL, payload, sizeof(payload), wire, sizeof(wire));
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n36, out, sizeof(out), outLen));

    size_t n37 =
        nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 37ULL, payload, sizeof(payload), wire, sizeof(wire));
    assert(nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n37, out, sizeof(out), outLen));
    assert(!nomi::openWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, replay, wire, n37, out, sizeof(out), outLen));

    std::printf("[PASS] Replay-window rejection (duplicates, out-of-window, bounded reordering)\n");
}

void testCrossPlatformGoldenVector() {
    // Shared deterministic vector also verified in watch-app/test/com/nomi/watchmic/WifiCryptoTest.java
    nomi::WifiKeyMaterial km = makeDeterministicKey();
    const uint8_t pt[6] = {nomi::TYPE_HEARTBEAT, nomi::FLAG_DUPLEX, 75, 16, 0x00, 0x2A};
    uint8_t wire[128]{};
    size_t wireLen = nomi::sealWifiPacket(km, nomi::WIFI_DIR_WATCH_TO_PC, 42ULL, pt, sizeof(pt), wire, sizeof(wire));
    assert(wireLen == 42);

    // Verify header bytes
    assert(wire[0] == 0x4E && wire[1] == 0x4D && wire[2] == 0x01 && wire[3] == 0x01);
    assert(nomi::readBe64(wire + 12) == 42ULL);

    // Print and assert exact hex matching watch-app/test/com/nomi/watchmic/WifiCryptoTest.java
    std::string hex;
    static constexpr char kHex[] = "0123456789ABCDEF";
    for (size_t i = 0; i < wireLen; ++i) {
        hex.push_back(kHex[(wire[i] >> 4) & 0x0F]);
        hex.push_back(kHex[wire[i] & 0x0F]);
    }
    static constexpr const char* kExpectedGoldenHex =
        "4E4D0101A0A1A2A3A4A5A6A7000000000000002A0E59B894F9E54373F4FEC955BE93A7543D93658F7295";
    assert(hex == kExpectedGoldenHex);
    std::printf("[PASS] Cross-platform golden wire vector (%zu bytes): %s\n", wireLen, hex.c_str());
}

} // namespace

int main() {
    testNistAes256GcmVector();
    testRoundTripUplinkDownlinkDiscoveryAndMtu();
    testTamperedWrongKeyDirectionAndLegacyRejection();
    testReplayWindowRejectionAndReordering();
    testCrossPlatformGoldenVector();
    std::printf("ALL WIFI AEAD AUTH TESTS PASSED\n");
    return 0;
}
