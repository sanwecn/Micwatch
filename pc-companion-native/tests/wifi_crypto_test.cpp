#include "../src/wifi_crypto.hpp"

#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

using namespace nomi;

namespace {

std::vector<uint8_t> hexToBytes(const std::string& hex) {
    assert(hex.size() % 2 == 0);
    std::vector<uint8_t> out(hex.size() / 2);
    assert(crypto_detail::fromHex(hex, out.data(), out.size()));
    return out;
}

template <size_t N> std::array<uint8_t, N> hexToArray(const std::string& hex) {
    std::array<uint8_t, N> out{};
    assert(crypto_detail::fromHex(hex, out.data(), N));
    return out;
}

void testHkdfRfc5869Vector1() {
    auto ikm = hexToBytes("0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b0b");
    auto salt = hexToBytes("000102030405060708090a0b0c");
    auto info = hexToBytes("f0f1f2f3f4f5f6f7f8f9");
    auto expectedPrk = hexToBytes("077709362c2e32df0ddc3f0dc47bba6390b6c73bb50f9c3122ec844ad7c2b3e5");
    auto expectedOkm =
        hexToBytes("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865");

    uint8_t prk[32]{};
    assert(hkdfExtractSha256(salt.data(), salt.size(), ikm.data(), ikm.size(), prk));
    assert(std::memcmp(prk, expectedPrk.data(), 32) == 0);

    uint8_t okm[42]{};
    assert(hkdfExpandSha256(prk, info.data(), info.size(), okm, sizeof(okm)));
    assert(std::memcmp(okm, expectedOkm.data(), sizeof(okm)) == 0);
    std::cout << "[PASS] RFC 5869 HKDF-SHA256 test vector" << std::endl;
}

void testNistAes256GcmVector() {
    // NIST SP 800-38D GCM Test Case 15 (256-bit key, 96-bit IV, 64-byte plaintext, empty AAD)
    auto key = hexToArray<32>("feffe9928665731c6d6a8f9467308308feffe9928665731c6d6a8f9467308308");
    auto iv = hexToArray<12>("cafebabefacedbaddecaf888");
    auto pt = hexToBytes("d9313225f88406e5a55909c5aff5269a86a7a9531534f7da2e4c303d8a318a72"
                         "1c3c0c95956809532fcf0e2449a6b525b16aedf5aa0de657ba637b391aafd255");
    auto expectedCt = hexToBytes("522dc1f099567d07f47f37a32a84427d643a8cdcbfe5c0c97598a2bd2555d1aa"
                                 "8cb08e48590dbb3da7b08b1056828838c5f61e6393ba7a0abcc9f662898015ad");
    auto expectedTag = hexToBytes("b094dac5d93471bdec1a502270e3cc6c");

    crypto_detail::Aes256GcmKey aes;
    assert(aes.init(key.data()));
    std::vector<uint8_t> ct(pt.size());
    uint8_t tag[16]{};
    assert(aes.encrypt(iv.data(), nullptr, 0, pt.data(), pt.size(), ct.data(), tag));
    assert(ct == expectedCt);
    assert(std::memcmp(tag, expectedTag.data(), 16) == 0);

    std::vector<uint8_t> dec(ct.size());
    assert(aes.decrypt(iv.data(), nullptr, 0, ct.data(), ct.size(), tag, dec.data()));
    assert(dec == pt);

    // Flip 1 bit in tag -> decrypt must fail
    tag[0] ^= 0x01;
    assert(!aes.decrypt(iv.data(), nullptr, 0, ct.data(), ct.size(), tag, dec.data()));
    std::cout << "[PASS] NIST SP 800-38D AES-256-GCM test vector" << std::endl;
}

void testPairingCodeDerivation() {
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> k1{};
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> k2{};
    assert(derivePskFromPairingCode("AB12-CD34", k1));
    assert(derivePskFromPairingCode("  ab12 cd34 ", k2));
    assert(k1 == k2);
    auto expected = hexToArray<32>("3996a8e26a0fda531a5072bd75bac0b8a8d95693fd76ac61c50662296e3f513c");
    assert(k1 == expected);
    assert(!derivePskFromPairingCode("12345", k1));
    std::cout << "[PASS] PBKDF2-HMAC-SHA256 pairing code derivation (cross-language golden vector)" << std::endl;
}

void testPskFingerprint() {
    auto psk = hexToArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    std::string fp = wifiPskFingerprint(psk);
    assert(fp.size() == 8);
    // SHA-256(00..1f) starts with 630DCD29
    assert(fp == "630DCD29");
    assert(wifiPskFingerprintWide(psk) == L"630DCD29");
    std::cout << "[PASS] PSK SHA-256 8-char fingerprint matches Java WifiCrypto.keyFingerprint" << std::endl;
}

void testCrossLanguageWireInteropVector() {
    auto psk = hexToArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto wn = hexToArray<16>("112233445566778899aabbccddeeff00");
    auto pn = hexToArray<16>("a0b1c2d3e4f5061728394a5b6c7d8e9f");

    assert(buildWifiWatchHello(psk, 88, wn) ==
           "NOMI_WATCH_HELLO:88:16:v2:112233445566778899aabbccddeeff00:a93e63d3ae08ff7dc613c18758e881fc");
    assert(buildWifiPcHello(psk, 24500, 19680, pn, &wn) ==
           "NOMI_PC_HERE:24500:19680:v2:a0b1c2d3e4f5061728394a5b6c7d8e9f:82a16c1d52b31727933a86746e77c5fd:"
           "112233445566778899aabbccddeeff00:dc33df5f0d6d8244db25056f2c49eeaf");

    WifiCryptoSession s;
    assert(s.init(psk, wn, pn));
    uint8_t payload[8] = {1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t wireUp[128]{};
    size_t upLen = s.encryptUplinkForTest(TYPE_MIC_AUDIO, FLAG_DUPLEX, 91, 16, 42, payload, 8, wireUp, sizeof(wireUp));
    assert(crypto_detail::toHex(wireUp, upLen) ==
           "010100000000000000019e1277fd96ab129c2e2229865ee223059ac62ec375aa15abb8fa4d9f37");

    uint8_t wireDown[128]{};
    size_t downLen = s.encryptDownlink(TYPE_CTRL, FLAG_MUTED, 0, 16, 7, nullptr, 0, wireDown, sizeof(wireDown));
    assert(crypto_detail::toHex(wireDown, downLen) == "0103000000000000000241aa36facb36c69f200f5a66d5dc5cf075fdb41371");
    std::cout << "[PASS] Cross-language Java<->C++ handshake & AES-256-GCM wire vector" << std::endl;
}

void testHandshakeAuth() {
    auto psk = hexToArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto wrongPsk = hexToArray<32>("ff0102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto watchNonce = hexToArray<16>("112233445566778899aabbccddeeff00");

    std::string watchHello = buildWifiWatchHello(psk, 88, watchNonce);
    std::array<uint8_t, 16> parsed{};
    assert(parseAndVerifyWifiWatchHello(watchHello, psk, parsed));
    assert(parsed == watchNonce);

    // Wrong PSK or legacy cleartext discovery must fail
    assert(!parseAndVerifyWifiWatchHello(watchHello, wrongPsk, parsed));
    assert(!parseAndVerifyWifiWatchHello("NOMI_WATCH_HELLO:88:16", psk, parsed));
    std::cout << "[PASS] Mutually authenticated v2 discovery handshake" << std::endl;
}

void testSessionEncryptDecryptTamperReplayAndCounterGuard() {
    auto psk = hexToArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");
    auto watchNonce = hexToArray<16>("112233445566778899aabbccddeeff00");
    auto pcNonce = hexToArray<16>("a0b1c2d3e4f5061728394a5b6c7d8e9f");

    WifiCryptoSession pcSession;
    WifiCryptoSession watchSession;
    assert(pcSession.init(psk, watchNonce, pcNonce));
    assert(watchSession.init(psk, watchNonce, pcNonce));

    uint8_t pcm[640];
    for (size_t i = 0; i < sizeof(pcm); ++i) {
        pcm[i] = static_cast<uint8_t>((i * 37u + 13u) & 0xFFu);
    }

    uint8_t wire[1024]{};
    size_t wireLen = watchSession.encryptUplinkForTest(TYPE_MIC_AUDIO, FLAG_DUPLEX, 91, 16, 42, pcm, sizeof(pcm), wire,
                                                       sizeof(wire));
    assert(wireLen == WIFI_CRYPTO_MIN_PACKET_LEN + sizeof(pcm));

    DecryptedWifiPacket dec;
    // Direction isolation: downlink decryptor must reject uplink packet
    assert(!watchSession.decryptDownlinkForTest(wire, wireLen, dec));

    // Uplink decrypt succeeds
    assert(pcSession.decryptUplink(wire, wireLen, dec));
    assert(dec.type == TYPE_MIC_AUDIO);
    assert(dec.flags == FLAG_DUPLEX);
    assert(dec.battery == 91);
    assert(dec.srKhz == 16);
    assert(dec.seq == 42);
    assert(dec.payloadLen == sizeof(pcm));
    assert(std::memcmp(dec.payload, pcm, sizeof(pcm)) == 0);

    // Replay rejected
    assert(!pcSession.decryptUplink(wire, wireLen, dec));

    // Packet #2: test AAD & tag tamper rejection without advancing replay window
    uint8_t wire2[128]{};
    size_t wire2Len =
        watchSession.encryptUplinkForTest(TYPE_HEARTBEAT, 0, 90, 16, 43, nullptr, 0, wire2, sizeof(wire2));
    assert(wire2Len == WIFI_CRYPTO_MIN_PACKET_LEN);

    uint8_t badAad[128]{};
    std::memcpy(badAad, wire2, wire2Len);
    badAad[1] = TYPE_CTRL;
    assert(!pcSession.decryptUplink(badAad, wire2Len, dec));

    uint8_t badTag[128]{};
    std::memcpy(badTag, wire2, wire2Len);
    badTag[wire2Len - 1] ^= 0x80u;
    assert(!pcSession.decryptUplink(badTag, wire2Len, dec));

    // Untampered packet #2 still accepted
    assert(pcSession.decryptUplink(wire2, wire2Len, dec));
    assert(dec.type == TYPE_HEARTBEAT);

    // Cleartext 6-byte and 646-byte packets rejected
    uint8_t clearCtrl[6] = {TYPE_CTRL, FLAG_MUTED, 0, 16, 0, 1};
    assert(!pcSession.decryptUplink(clearCtrl, sizeof(clearCtrl), dec));
    uint8_t clearAudio[646]{};
    clearAudio[0] = WIFI_CRYPTO_VERSION;
    clearAudio[1] = TYPE_MIC_AUDIO;
    clearAudio[9] = 99;
    assert(!pcSession.decryptUplink(clearAudio, sizeof(clearAudio), dec));

    // Downlink roundtrip (PC -> Watch)
    uint8_t dlWire[128]{};
    size_t dlLen = pcSession.encryptDownlink(TYPE_CTRL, FLAG_MUTED, 0, 16, 7, nullptr, 0, dlWire, sizeof(dlWire));
    assert(dlLen == WIFI_CRYPTO_MIN_PACKET_LEN);
    assert(watchSession.decryptDownlinkForTest(dlWire, dlLen, dec));
    assert(dec.type == TYPE_CTRL);
    assert(dec.flags == FLAG_MUTED);
    assert(dec.seq == 7);

    // Counter exhaustion guard
    pcSession.setTxCounterForTest(WIFI_CRYPTO_MAX_COUNTER);
    assert(pcSession.encryptDownlink(TYPE_HEARTBEAT, 0, 0, 16, 8, nullptr, 0, dlWire, sizeof(dlWire)) == 0);

    // Detailed decrypt distinguishes unsupported WIFI_CRYPTO_VERSION byte from auth/replay failure
    std::vector<uint8_t> badVerPkt(wire, wire + wireLen);
    badVerPkt[0] = 0x09;
    assert(pcSession.decryptUplinkDetailed(badVerPkt.data(), badVerPkt.size(), dec) ==
           WifiDecryptStatus::VersionMismatch);
    uint8_t shortPkt[4]{};
    assert(pcSession.decryptUplinkDetailed(shortPkt, sizeof(shortPkt), dec) == WifiDecryptStatus::InvalidPacket);

    std::cout << "[PASS] Per-packet AES-256-GCM encrypt/decrypt, tamper, replay, version mismatch, and counter guard"
              << std::endl;
}

void testStreamVersionHelloNegotiation() {
    auto payload = buildVersionHelloPayload(2, 1, "1.6.0");
    assert(payload.size() == 3 + 5);
    VersionHelloInfo info;
    assert(parseVersionHelloPayload(payload.data(), payload.size(), info));
    assert(info.protocolVersion == 2);
    assert(info.minProtocolVersion == 1);
    assert(info.appVersion == "1.6.0");
    assert(isStreamProtocolCompatible(2, 1, info.protocolVersion, info.minProtocolVersion));

    // Incompatible future peer requiring min v3 when local supports max v2
    assert(!isStreamProtocolCompatible(2, 1, 3, 3));
    // Backward-compatible future peer supporting min v2 when local supports max v2
    assert(isStreamProtocolCompatible(2, 1, 3, 2));
    // Invalid payloads rejected
    assert(!parseVersionHelloPayload(payload.data(), 2, info));
    uint8_t badRange[3] = {1, 2, 0};
    assert(!parseVersionHelloPayload(badRange, sizeof(badRange), info));

    std::cout << "[PASS] TYPE_VERSION_HELLO encode/decode and compatibility check" << std::endl;
}

void testDiscoveryHmacMismatchClassificationAndTracker() {
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> pskA{};
    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> pskB{};
    for (size_t i = 0; i < WIFI_CRYPTO_KEY_LEN; ++i) {
        pskA[i] = static_cast<uint8_t>(0x10 + i);
        pskB[i] = static_cast<uint8_t>(0xA0 + i);
    }
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> watchNonce{};
    for (size_t i = 0; i < WIFI_CRYPTO_HS_NONCE_LEN; ++i) {
        watchNonce[i] = static_cast<uint8_t>(0x30 + i);
    }

    const std::string validHello = buildWifiWatchHello(pskA, 82, watchNonce);
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> parsedNonce{};

    // Matching PSK -> Ok
    assert(verifyWifiWatchHello(validHello, pskA, parsedNonce) == WifiHelloVerifyStatus::Ok);
    assert(parsedNonce == watchNonce);

    // Structurally valid v2 hello signed with a different PSK -> HmacMismatch
    parsedNonce.fill(0);
    assert(verifyWifiWatchHello(validHello, pskB, parsedNonce) == WifiHelloVerifyStatus::HmacMismatch);
    assert(!parseAndVerifyWifiWatchHello(validHello, pskB, parsedNonce));

    // Legacy v1 and unknown protocol version tokens -> VersionMismatch (distinct from Malformed and HmacMismatch)
    std::string peerVer;
    assert(verifyWifiWatchHello("NOMI_WATCH_HELLO:82:16", pskB, parsedNonce, &peerVer) ==
           WifiHelloVerifyStatus::VersionMismatch);
    assert(peerVer == "v1");
    assert(verifyWifiWatchHello(
               "NOMI_WATCH_HELLO:82:16:v3:00112233445566778899aabbccddeeff:00112233445566778899aabbccddeeff", pskB,
               parsedNonce, &peerVer) == WifiHelloVerifyStatus::VersionMismatch);
    assert(peerVer == "v3");

    // Malformed / wrong prefix / truncated / non-hex packets -> Malformed (never HmacMismatch or VersionMismatch)
    assert(verifyWifiWatchHello("NOMI_MIC_WATCH:82:16", pskB, parsedNonce) == WifiHelloVerifyStatus::Malformed);
    assert(verifyWifiWatchHello("NOMI_WATCH_HELLO:82:16:v2:nothex:alsobad", pskB, parsedNonce) ==
           WifiHelloVerifyStatus::Malformed);
    assert(verifyWifiWatchHello("GARBAGE_PACKET", pskB, parsedNonce) == WifiHelloVerifyStatus::Malformed);

    // Tracker requires 2 mismatches from the SAME source IP within 5000ms and auto-expires after 15s quiet window
    WifiKeyMismatchTracker tracker;
    constexpr uint32_t kPeerA = 0x0A000001u;
    constexpr uint32_t kPeerB = 0x0A000002u;
    assert(!tracker.isActive(1000));
    // Single mismatch from peer A does not trigger
    assert(!tracker.recordMismatch(kPeerA, 1000));
    assert(!tracker.isActive(1000));
    // Mismatch from a DIFFERENT peer B within 5s does NOT aggregate with peer A
    assert(!tracker.recordMismatch(kPeerB, 2000));
    assert(!tracker.isActive(2000));
    // More than 5000ms later from peer A -> still only 1 recent mismatch
    assert(!tracker.recordMismatch(kPeerA, 6001));
    assert(!tracker.isActive(6001));
    // Within 5000ms of previous mismatch from SAME peer A -> becomes active
    assert(tracker.recordMismatch(kPeerA, 11001));
    assert(tracker.isActive(11001));
    // Remains active before quiet expiry (11001 + 15000 = 26001)
    assert(!tracker.expireIfNeeded(26000));
    assert(tracker.isActive(26000));
    // Auto-expires cleanly after 15s quiet window
    assert(tracker.expireIfNeeded(26001));
    assert(!tracker.isActive(26001));
    // Bounded peer capacity under spoofed-source flood does not falsely trigger
    for (uint32_t i = 0; i < 32; ++i) {
        assert(!tracker.recordMismatch(0xC0A80100u + i, 30000 + i));
    }
    assert(!tracker.isActive(30050));
    // reset() clears active state immediately
    assert(!tracker.recordMismatch(kPeerA, 40000));
    assert(tracker.recordMismatch(kPeerA, 42000));
    assert(tracker.isActive(42000));
    tracker.reset();
    assert(!tracker.isActive(42000));

    std::cout << "[PASS] Discovery HMAC mismatch classification and source-IP-scoped auto-expiring tracker"
              << std::endl;
}

#ifdef _WIN32
void testDpapiRoundtrip() {
    wchar_t tempPath[MAX_PATH]{};
    DWORD n = GetTempPathW(MAX_PATH, tempPath);
    assert(n > 0);
    std::wstring dir = std::wstring(tempPath) + L"NomiWatchMicDpapiTest";
    CreateDirectoryW(dir.c_str(), nullptr);

    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> orig{};
    assert(crypto_detail::fillRandomBytes(orig.data(), orig.size()));
    assert(saveWifiPskDpapi(dir, orig));

    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> loaded{};
    assert(loadWifiPskDpapi(dir, loaded));
    assert(loaded == orig);

    assert(deleteWifiPskDpapi(dir));
    assert(!loadWifiPskDpapi(dir, loaded));
    RemoveDirectoryW(dir.c_str());
    std::cout << "[PASS] Windows DPAPI PSK save/load/delete roundtrip" << std::endl;
}
#endif

} // namespace

int main() {
    testHkdfRfc5869Vector1();
    testNistAes256GcmVector();
    testPairingCodeDerivation();
    testPskFingerprint();
    testCrossLanguageWireInteropVector();
    testHandshakeAuth();
    testDiscoveryHmacMismatchClassificationAndTracker();
    testSessionEncryptDecryptTamperReplayAndCounterGuard();
    testStreamVersionHelloNegotiation();
#ifdef _WIN32
    testDpapiRoundtrip();
#endif
    std::cout << "ALL WIFI CRYPTO TESTS PASSED" << std::endl;
    return 0;
}
