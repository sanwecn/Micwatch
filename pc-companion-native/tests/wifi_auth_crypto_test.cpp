// Unit tests for Wi-Fi UDP HMAC-SHA256 authentication, AES-128-GCM encryption, anti-replay, and PSK config hygiene.

#include "../src/config.hpp"
#include "../src/diagnostics.hpp"
#include "../src/wifi_crypto.hpp"

#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

void testRfc4231HmacSha256Vector() {
    // RFC 4231 Test Case 2: key = "Jefe", data = "what do ya want for nothing?"
    const char* key = "Jefe";
    const char* data = "what do ya want for nothing?";
    std::array<uint8_t, 32> mac{};
    assert(nomi::crypto::hmacSha256(reinterpret_cast<const uint8_t*>(key), std::strlen(key),
                                    reinterpret_cast<const uint8_t*>(data), std::strlen(data), mac));
    std::string hex = nomi::crypto::toHex(mac.data(), mac.size());
    assert(hex == "5bdcc146bf60754e6a042426089575c75a003f089d2739839dec58b964ec3843");
    std::printf("[PASS] RFC 4231 HMAC-SHA256 test vector\n");
}

void testNistAes128GcmVector() {
    // NIST SP 800-38D Test Case 4 (128-bit key, 96-bit IV, plaintext + AAD)
    uint8_t key[16]{};
    uint8_t iv[12]{};
    uint8_t aad[20]{};
    uint8_t plain[60]{};
    uint8_t expectedCt[60]{};
    uint8_t expectedTag[16]{};

    assert(nomi::crypto::fromHex("feffe9928665731c6d6a8f9467308308", key, 16));
    assert(nomi::crypto::fromHex("cafebabefacedbaddecaf888", iv, 12));
    assert(nomi::crypto::fromHex("feedfacedeadbeeffeedfacedeadbeefabaddad2", aad, 20));
    assert(nomi::crypto::fromHex("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                                 "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b39",
                                 plain, 60));
    assert(nomi::crypto::fromHex("42831ec2217774244b7221b784d0d49ce3aa212f2c02a4e035c17e2329aca12e"
                                 "21d514b25466931c7d8f6a5aac84aa051ba30b396a0aac973d58e091",
                                 expectedCt, 60));
    assert(nomi::crypto::fromHex("5bc94fbc3221a5db94fae95ae7121a47", expectedTag, 16));

    uint8_t ct[60]{};
    uint8_t tag[16]{};
    assert(nomi::crypto::aes128GcmEncrypt(key, iv, aad, sizeof(aad), plain, sizeof(plain), ct, tag));
    assert(std::memcmp(ct, expectedCt, sizeof(ct)) == 0);
    assert(std::memcmp(tag, expectedTag, sizeof(tag)) == 0);

    uint8_t decrypted[60]{};
    assert(nomi::crypto::aes128GcmDecrypt(key, iv, aad, sizeof(aad), ct, sizeof(ct), tag, decrypted));
    assert(std::memcmp(decrypted, plain, sizeof(plain)) == 0);

    // Flipping 1 bit in AAD or tag must fail authentication
    uint8_t badAad[20]{};
    std::memcpy(badAad, aad, sizeof(aad));
    badAad[0] ^= 0x01;
    assert(!nomi::crypto::aes128GcmDecrypt(key, iv, badAad, sizeof(badAad), ct, sizeof(ct), tag, decrypted));

    uint8_t badTag[16]{};
    std::memcpy(badTag, tag, sizeof(tag));
    badTag[15] ^= 0x80;
    assert(!nomi::crypto::aes128GcmDecrypt(key, iv, aad, sizeof(aad), ct, sizeof(ct), badTag, decrypted));
    std::printf("[PASS] NIST SP 800-38D AES-128-GCM test vector\n");
}

void testHandshakeAndNegativeCases() {
    nomi::WifiPsk psk{};
    nomi::WifiPsk wrongPsk{};
    assert(nomi::crypto::parsePskHex("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f", psk));
    assert(nomi::crypto::parsePskHex("ffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff", wrongPsk));

    nomi::WifiNonce watchNonce{};
    nomi::WifiNonce wrongNonce{};
    nomi::WifiNonce pcNonce{};
    assert(nomi::crypto::fromHex("a0a1a2a3a4a5a6a7a8a9aaabacadaeaf", watchNonce.data(), watchNonce.size()));
    assert(nomi::crypto::fromHex("00000000000000000000000000000001", wrongNonce.data(), wrongNonce.size()));
    assert(nomi::crypto::fromHex("b0b1b2b3b4b5b6b7b8b9babbbcbdbebf", pcNonce.data(), pcNonce.size()));

    // Watch hello nonce parsing
    std::string hello = "NOMI_WATCH_HELLO:88:16:a0a1a2a3a4a5a6a7a8a9aaabacadaeaf";
    nomi::WifiNonce parsedWatchNonce{};
    assert(nomi::crypto::parseWatchHelloNonce(hello, parsedWatchNonce));
    assert(parsedWatchNonce == watchNonce);
    assert(!nomi::crypto::parseWatchHelloNonce("NOMI_WATCH_HELLO:88:16", parsedWatchNonce));

    // Authenticated NOMI_PC_HERE offer & negative cases
    uint32_t sid = 0x11223344u;
    std::string pcHere = nomi::crypto::formatPcHere(psk, 19679, 19680, sid, watchNonce, pcNonce);
    assert(pcHere == "NOMI_PC_HERE:19679:19680:11223344:a0a1a2a3a4a5a6a7a8a9aaabacadaeaf:"
                     "b0b1b2b3b4b5b6b7b8b9babbbcbdbebf:a39676079efa02a3bcf7aeb0276d6ce2");

    nomi::WifiSessionKeys goldenKeys{};
    assert(nomi::crypto::deriveSessionKeys(psk, sid, watchNonce, pcNonce, goldenKeys));
    assert(nomi::crypto::toHex(goldenKeys.authKey.data(), goldenKeys.authKey.size()) ==
           "bd37d214c50ccb7a50620ed2f509eafe5027764d4afd3fbee6cb004bb89ef6b1");
    assert(nomi::crypto::toHex(goldenKeys.encKey.data(), goldenKeys.encKey.size()) ==
           "bcdde91c7431e0236191bace99ff19f9");

    nomi::WifiPsk goldenPbkdf2{};
    assert(nomi::crypto::derivePskFromPairingCode("123456", goldenPbkdf2));
    assert(nomi::crypto::toHex(goldenPbkdf2.data(), goldenPbkdf2.size()) ==
           "83b46abb837e9453bec143b98e3a4630d9e7921f2a89e2aa0b83fbdc0d202753");

    nomi::WifiHandshakeOffer offer{};
    assert(nomi::crypto::parseAndVerifyPcHere(pcHere, psk, watchNonce, offer));
    assert(offer.uplinkPort == 19679);
    assert(offer.downlinkPort == 19680);
    assert(offer.sessionId == sid);

    // Reject unauthenticated legacy discovery
    assert(!nomi::crypto::parseAndVerifyPcHere("NOMI_PC_HERE:19679:19680", psk, watchNonce, offer));
    // Reject wrong PSK
    assert(!nomi::crypto::parseAndVerifyPcHere(pcHere, wrongPsk, watchNonce, offer));
    // Reject wrong/replayed watchNonce
    assert(!nomi::crypto::parseAndVerifyPcHere(pcHere, psk, wrongNonce, offer));
    // Reject tampered uplink port
    std::string tampered = pcHere;
    size_t pos = tampered.find("19679");
    assert(pos != std::string::npos);
    tampered.replace(pos, 5, "19688");
    assert(!nomi::crypto::parseAndVerifyPcHere(tampered, psk, watchNonce, offer));
    std::printf("[PASS] Handshake challenge-response & forged discovery rejection\n");
}

void testPacketAuthEncryptionAndAntiReplay() {
    nomi::WifiPsk psk{};
    nomi::WifiNonce wNonce{};
    nomi::WifiNonce pNonce{};
    assert(nomi::crypto::generatePsk(psk));
    assert(nomi::crypto::generateNonce(wNonce));
    assert(nomi::crypto::generateNonce(pNonce));
    uint32_t sid = nomi::crypto::generateSessionId();
    assert(sid != 0);

    nomi::WifiSessionKeys keys{};
    assert(nomi::crypto::deriveSessionKeys(psk, sid, wNonce, pNonce, keys));

    nomi::WifiReplayWindow rxWindow;
    uint8_t plainPcm[640];
    for (size_t i = 0; i < sizeof(plainPcm); ++i) {
        plainPcm[i] = static_cast<uint8_t>((i * 29 + 7) & 0xFF);
    }

    uint8_t pkt[nomi::UDP_HEADER_LEN + 640 + nomi::UDP_GCM_TAG_LEN + nomi::UDP_HMAC_TAG_LEN]{};
    size_t pktLen = nomi::crypto::buildAuthenticatedAudioPacket(keys, nomi::UDP_DIR_WATCH_TO_PC, nomi::TYPE_MIC_AUDIO,
                                                                nomi::FLAG_DUPLEX, 92, 16, 1ULL, plainPcm,
                                                                sizeof(plainPcm), pkt, sizeof(pkt));
    assert(pktLen == 686);
    assert(std::memcmp(pkt + nomi::UDP_HEADER_LEN, plainPcm, sizeof(plainPcm)) != 0);

    uint8_t outPcm[640]{};
    nomi::WifiDecodedPacket dec{};
    assert(nomi::crypto::verifyAndOpenPacket(keys, rxWindow, nomi::UDP_DIR_WATCH_TO_PC, pkt, pktLen, outPcm,
                                             sizeof(outPcm), dec));
    assert(dec.type == nomi::TYPE_MIC_AUDIO);
    assert(dec.battery == 92);
    assert(dec.payloadLen == 640);
    assert(std::memcmp(outPcm, plainPcm, sizeof(plainPcm)) == 0);

    // Replay of seq=1 must be rejected
    assert(!nomi::crypto::verifyAndOpenPacket(keys, rxWindow, nomi::UDP_DIR_WATCH_TO_PC, pkt, pktLen, outPcm,
                                              sizeof(outPcm), dec));

    // Control packet (TYPE_CTRL) round-trip + forged tag + reflection rejection
    uint8_t ctrlPkt[nomi::UDP_MIN_AUTH_PACKET_LEN]{};
    size_t ctrlLen = nomi::crypto::buildAuthenticatedHeaderOnlyPacket(
        keys, nomi::UDP_DIR_PC_TO_WATCH, nomi::TYPE_CTRL, nomi::FLAG_MUTED, 0, 16, 1ULL, ctrlPkt, sizeof(ctrlPkt));
    assert(ctrlLen == 30);

    nomi::WifiReplayWindow downWindow;
    // Wrong direction (reflection) rejected
    assert(!nomi::crypto::verifyAndOpenPacket(keys, downWindow, nomi::UDP_DIR_WATCH_TO_PC, ctrlPkt, ctrlLen, nullptr, 0,
                                              dec));
    // Forged tag rejected
    uint8_t forgedCtrl[nomi::UDP_MIN_AUTH_PACKET_LEN]{};
    std::memcpy(forgedCtrl, ctrlPkt, ctrlLen);
    forgedCtrl[ctrlLen - 1] ^= 0x01;
    assert(!nomi::crypto::verifyAndOpenPacket(keys, downWindow, nomi::UDP_DIR_PC_TO_WATCH, forgedCtrl, ctrlLen, nullptr,
                                              0, dec));
    // Valid control packet accepted once, replay rejected
    assert(nomi::crypto::verifyAndOpenPacket(keys, downWindow, nomi::UDP_DIR_PC_TO_WATCH, ctrlPkt, ctrlLen, nullptr, 0,
                                             dec));
    assert(dec.type == nomi::TYPE_CTRL && (dec.flags & nomi::FLAG_MUTED) != 0);
    assert(!nomi::crypto::verifyAndOpenPacket(keys, downWindow, nomi::UDP_DIR_PC_TO_WATCH, ctrlPkt, ctrlLen, nullptr, 0,
                                              dec));

    // PBKDF2 pairing code derivation determinism
    nomi::WifiPsk derived1{};
    nomi::WifiPsk derived2{};
    assert(nomi::crypto::derivePskFromPairingCode("123456", derived1));
    assert(nomi::crypto::derivePskFromPairingCode("  123456 ", derived2));
    assert(derived1 == derived2);
    std::printf("[PASS] Authenticated encryption, forged tag, reflection, and anti-replay tests\n");
}

void testConfigPskValidationAndDiagnosticsRedaction() {
    std::wstring validUpper = L"000102030405060708090A0B0C0D0E0F101112131415161718191A1B1C1D1E1F";
    std::wstring expectedLower = L"000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f";
    assert(nomi::parseOptionalWifiPskHex(validUpper) == expectedLower);
    assert(nomi::parseOptionalWifiPskHex(L"short").empty());
    assert(nomi::parseOptionalWifiPskHex(L"zzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzzz").empty());

    nomi::DiagReportContext ctx;
    ctx.mode = nomi::ModePref::Wifi;
    ctx.connected = true;
    ctx.transport = L"Wi-Fi";
    nomi::DiagRingBuffer ring;
    ring.record(nomi::DiagSeverity::Info, L"WIFI", L"WIFI_CONNECTED", L"peer=192.168.1.50");
    std::wstring report = nomi::formatDiagnosticReport(ctx, ring.snapshot());
    assert(report.find(expectedLower) == std::wstring::npos);
    assert(report.find(L"wifi_psk") == std::wstring::npos);
    std::printf("[PASS] PSK config validation and diagnostics redaction\n");
}

} // namespace

int main() {
    testRfc4231HmacSha256Vector();
    testNistAes128GcmVector();
    testHandshakeAndNegativeCases();
    testPacketAuthEncryptionAndAntiReplay();
    testConfigPskValidationAndDiagnosticsRedaction();
    std::printf("ALL WIFI AUTH CRYPTO TESTS PASSED\n");
    return 0;
}
