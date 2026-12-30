#include "../src/wifi_pake.hpp"

#include <array>
#include <cassert>
#include <iostream>
#include <string>

using namespace nomi;

namespace {

template <size_t N> std::array<uint8_t, N> hexToArray(const std::string& hex) {
    std::array<uint8_t, N> out{};
    bool ok = crypto_detail::fromHex(hex, out.data(), out.size());
    assert(ok);
    return out;
}

void testP256CurveAndGenerators() {
    pake_detail::JacPoint g{}, m{}, n{};
    assert(pake_detail::decodePoint(pake_detail::kGUncompressed, g));
    assert(pake_detail::decodePoint(pake_detail::kMUncompressed, m));
    assert(pake_detail::decodePoint(pake_detail::kNUncompressed, n));

    uint8_t gEnc[WIFI_PAKE_POINT_LEN]{};
    assert(pake_detail::encodePoint(g, gEnc));
    assert(std::memcmp(gEnc, pake_detail::kGUncompressed, WIFI_PAKE_POINT_LEN) == 0);

    // Off-curve point must be rejected
    uint8_t bad[WIFI_PAKE_POINT_LEN]{};
    std::memcpy(bad, pake_detail::kGUncompressed, WIFI_PAKE_POINT_LEN);
    bad[64] ^= 0x01;
    pake_detail::JacPoint badPt{};
    assert(!pake_detail::decodePoint(bad, badPt));

    // Invalid prefix must be rejected
    std::memcpy(bad, pake_detail::kGUncompressed, WIFI_PAKE_POINT_LEN);
    bad[0] = 0x02;
    assert(!pake_detail::decodePoint(bad, badPt));
    std::cout << "[PASS] P-256 curve point validation & RFC 9382 M/N generators" << std::endl;
}

void testCrossLanguageGoldenVector() {
    std::array<uint8_t, WIFI_PAKE_SCALAR_LEN> w{};
    assert(deriveSpake2Scalar("000-042", w));
    assert(w == hexToArray<32>("6f282d91a91403610a65d2425b5fe5881eef1123bffaacfd997af15cc98d786b"));

    auto sid = hexToArray<16>("a1b2c3d4e5f60718293a4b5c6d7e8f90");
    auto x = hexToArray<32>("1111111111111111111111111111111111111111111111111111111111111112");
    auto y = hexToArray<32>("2222222222222222222222222222222222222222222222222222222222222223");
    auto fixedPsk = hexToArray<32>("000102030405060708090a0b0c0d0e0f101112131415161718191a1b1c1d1e1f");

    Spake2WatchSession watch;
    assert(watch.init("000042", &sid, &x));
    assert(watch.shareA() == hexToArray<65>("042b92286667e112fbbc4023820037433464f962f285497408a2365503e2acfad2"
                                            "b383d039dfeca66c89870429b2518efecb64bc44c6f069bc4021bd7d8bea11cb"));

    WifiPakePairingController pc;
    assert(pc.startPairing("000042", 1000ULL));

    std::string m1 = watch.buildM1();
    auto r2 = pc.handlePacket(0x0100007Fu, m1, 1100ULL, &y, &fixedPsk);
    assert(r2.kind == WifiPakePairingController::EventKind::ReplyOnly);
    assert(r2.replyMsg.starts_with(PAIR_M2_PREFIX));

    std::string m3;
    assert(watch.handleM2AndBuildM3(r2.replyMsg, m3));
    assert(m3.starts_with(PAIR_M3_PREFIX));
    assert(watch.keysForTest().cA ==
           hexToArray<32>("5c59701b0058337a24253d5c949d73953d4bf7ea2debaa98951ef1efa914a9aa"));
    assert(watch.keysForTest().cB ==
           hexToArray<32>("004a878ff5b4d5e3db67c1cb4e8ff47f2944d29b89783dea3b1c3d4d626efb56"));
    assert(watch.keysForTest().wrapKey ==
           hexToArray<32>("b52020455fa5edfe6ba0db4840d62c7f855a5f19e3533451118c4ac7fcfeb390"));
    assert(watch.keysForTest().wrapIv == hexToArray<12>("b0d369af0df33abf978e3a8f"));

    auto r4 = pc.handlePacket(0x0100007Fu, m3, 1200ULL, &y, &fixedPsk);
    assert(r4.kind == WifiPakePairingController::EventKind::CompletedPsk);
    assert(r4.newPsk == fixedPsk);
    assert(!pc.isActive(1200ULL)); // Single-use code immediately disabled

    std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> watchPsk{};
    assert(watch.handleM4AndUnwrapPsk(r4.replyMsg, watchPsk));
    assert(watchPsk == fixedPsk);

    // M3 UDP retransmit within grace window resends cached M4 without reactivating pairing
    auto r4Retry = pc.handlePacket(0x0100007Fu, m3, 2000ULL);
    assert(r4Retry.kind == WifiPakePairingController::EventKind::ReplyOnly);
    assert(r4Retry.replyMsg == r4.replyMsg);
    std::cout << "[PASS] RFC 9382 SPAKE2-P256 cross-language Java<->C++ golden vector" << std::endl;
}

void testTwoRunsSameCodeProduceDistinctRandomPsks() {
    auto runOnce = [](const std::string& code) {
        WifiPakePairingController pc;
        assert(pc.startPairing(code, 5000ULL));
        Spake2WatchSession watch;
        assert(watch.init(code));
        auto r2 = pc.handlePacket(0x0A000002u, watch.buildM1(), 5100ULL);
        assert(r2.kind == WifiPakePairingController::EventKind::ReplyOnly);
        std::string m3;
        assert(watch.handleM2AndBuildM3(r2.replyMsg, m3));
        auto r4 = pc.handlePacket(0x0A000002u, m3, 5200ULL);
        assert(r4.kind == WifiPakePairingController::EventKind::CompletedPsk);
        std::array<uint8_t, WIFI_CRYPTO_KEY_LEN> watchPsk{};
        assert(watch.handleM4AndUnwrapPsk(r4.replyMsg, watchPsk));
        assert(watchPsk == r4.newPsk);
        return watchPsk;
    };

    auto psk1 = runOnce("000042");
    auto psk2 = runOnce("000042");
    assert(psk1 != psk2);

    // Verify established random PSK works directly with v2 discovery & AES-256-GCM session
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> wn{}, pn{};
    assert(crypto_detail::fillRandomBytes(wn.data(), wn.size()));
    assert(crypto_detail::fillRandomBytes(pn.data(), pn.size()));
    std::string hello = buildWifiWatchHello(psk1, 90, wn);
    std::array<uint8_t, WIFI_CRYPTO_HS_NONCE_LEN> parsedWn{};
    assert(parseAndVerifyWifiWatchHello(hello, psk1, parsedWn));
    assert(parsedWn == wn);
    assert(!parseAndVerifyWifiWatchHello(hello, psk2, parsedWn));
    std::cout << "[PASS] Two PAKE runs with identical 6-digit code produce distinct 256-bit PSKs" << std::endl;
}

void testOnlineAttemptLockoutAndRetransmitIdempotency() {
    WifiPakePairingController pc;
    assert(pc.startPairing("482915", 10000ULL));
    assert(pc.isActive(10000ULL));
    assert(!pc.isLockedOut());

    // 5 distinct wrong-code M1 attempts (attacker aborts after M2 without sending M3!)
    for (uint32_t i = 0; i < WIFI_PAKE_MAX_ATTEMPTS; ++i) {
        Spake2WatchSession attacker;
        assert(attacker.init("00000" + std::to_string(i)));
        std::string m1 = attacker.buildM1();
        auto r2 = pc.handlePacket(0x0A000099u, m1, 10000ULL + i * 100ULL);
        assert(r2.kind == WifiPakePairingController::EventKind::ReplyOnly);
        assert(r2.replyMsg.starts_with(PAIR_M2_PREFIX));
        assert(pc.attemptCount() == i + 1);

        // Retransmitting the exact same M1 does NOT burn an additional attempt
        auto r2Dup = pc.handlePacket(0x0A000099u, m1, 10050ULL + i * 100ULL);
        assert(r2Dup.replyMsg == r2.replyMsg);
        assert(pc.attemptCount() == i + 1);

        // Attacker fails to verify cB
        std::string m3;
        assert(!attacker.handleM2AndBuildM3(r2.replyMsg, m3));
    }

    // 6th attempt (even with the RIGHT code!) must trigger lockout and invalidate the code
    Spake2WatchSession legit;
    assert(legit.init("482915"));
    auto rLock = pc.handlePacket(0x0A000002u, legit.buildM1(), 12000ULL);
    assert(rLock.kind == WifiPakePairingController::EventKind::LockedOut);
    assert(rLock.replyMsg.find(":LOCKED") != std::string::npos);
    assert(pc.isLockedOut());
    assert(!pc.isActive(12000ULL));

    // Also verify bad M3 on the 5th attempt locks out immediately
    assert(pc.startPairing("999111", 20000ULL));
    for (uint32_t i = 0; i < WIFI_PAKE_MAX_ATTEMPTS; ++i) {
        Spake2WatchSession s;
        assert(s.init("999111"));
        auto r2 = pc.handlePacket(0x0A000003u, s.buildM1(), 20000ULL + i * 50ULL);
        std::string m3;
        assert(s.handleM2AndBuildM3(r2.replyMsg, m3));
        // Corrupt cA
        m3.back() = (m3.back() == '0') ? '1' : '0';
        auto r3 = pc.handlePacket(0x0A000003u, m3, 20010ULL + i * 50ULL);
        if (i + 1 < WIFI_PAKE_MAX_ATTEMPTS) {
            assert(r3.kind == WifiPakePairingController::EventKind::ReplyOnly);
            assert(r3.replyMsg.find(":AUTH_FAIL") != std::string::npos);
            assert(pc.isActive(20020ULL + i * 50ULL));
        } else {
            assert(r3.kind == WifiPakePairingController::EventKind::LockedOut);
            assert(r3.replyMsg.find(":LOCKED") != std::string::npos);
            assert(pc.isLockedOut());
            assert(!pc.isActive(20020ULL + i * 50ULL));
        }
    }
    std::cout << "[PASS] 5-attempt online lockout (abort-after-M2 & bad-M3) and M1 retry idempotency" << std::endl;
}

void testTimeBoundedPairingWindowExpiry() {
    WifiPakePairingController pc;
    assert(pc.startPairing("135790", 100000ULL));
    assert(pc.isActive(100000ULL + WIFI_PAKE_WINDOW_MS - 1ULL));
    assert(!pc.isActive(100000ULL + WIFI_PAKE_WINDOW_MS));

    Spake2WatchSession watch;
    assert(watch.init("135790"));
    auto rExp = pc.handlePacket(0x0A000005u, watch.buildM1(), 100000ULL + WIFI_PAKE_WINDOW_MS);
    assert(rExp.kind == WifiPakePairingController::EventKind::Expired);
    assert(rExp.replyMsg.find(":EXPIRED") != std::string::npos);
    assert(!pc.isActive(100000ULL + WIFI_PAKE_WINDOW_MS));
    std::cout << "[PASS] 120-second pairing window expiry invalidates active code" << std::endl;
}

} // namespace

int main() {
    testP256CurveAndGenerators();
    testCrossLanguageGoldenVector();
    testTwoRunsSameCodeProduceDistinctRandomPsks();
    testOnlineAttemptLockoutAndRetransmitIdempotency();
    testTimeBoundedPairingWindowExpiry();
    std::cout << "ALL WIFI PAKE TESTS PASSED" << std::endl;
    return 0;
}
