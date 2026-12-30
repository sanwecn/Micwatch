// Portable C++20 unit tests for Windows Firewall rule evaluation, executable path normalization,
// port list matching, custom wifi_uplink_port handling, CLI helper arg parsing, and bilingual hints.

#include "../src/windows_firewall.hpp"

#include <cassert>
#include <cstdio>
#include <string>
#include <vector>

namespace {

nomi::FirewallRuleSnapshot makeUdpAllowRule(const std::wstring& exePath, const std::wstring& ports,
                                            uint32_t profiles = nomi::kFwProfilePrivate | nomi::kFwProfileDomain) {
    nomi::FirewallRuleSnapshot r;
    r.name = L"Micwatch Rule";
    r.applicationName = exePath;
    r.localPorts = ports;
    r.protocol = nomi::kFwProtocolUdp;
    r.inbound = true;
    r.allow = true;
    r.enabled = true;
    r.profileMask = profiles;
    return r;
}

void testPathNormalizationAndMatching() {
    assert(nomi::normalizeWindowsExePath(L"C:\\Tools\\Micwatch\\NomiWatchMic.exe") ==
           L"c:\\tools\\micwatch\\nomiwatchmic.exe");
    assert(nomi::normalizeWindowsExePath(L"  \"C:/Tools/Micwatch/NomiWatchMic.exe\"  ") ==
           L"c:\\tools\\micwatch\\nomiwatchmic.exe");
    assert(nomi::normalizeWindowsExePath(L"\\\\?\\D:\\Portable\\NomiWatchMic.exe") ==
           L"d:\\portable\\nomiwatchmic.exe");

    assert(nomi::firewallRuleMatchesExecutable(L"C:/Tools/NomiWatchMic.exe", L"c:\\tools\\nomiwatchmic.exe"));
    assert(nomi::firewallRuleMatchesExecutable(L"", L"C:\\Tools\\NomiWatchMic.exe"));
    assert(
        !nomi::firewallRuleMatchesExecutable(L"C:\\OldFolder\\NomiWatchMic.exe", L"D:\\NewFolder\\NomiWatchMic.exe"));
    assert(!nomi::firewallRuleMatchesExecutable(L"C:\\Tools\\NomiWatchMic.exe", L""));

    std::printf("[PASS] Windows executable path normalization and matching\n");
}

void testPortListMatching() {
    assert(nomi::firewallPortListMatchesPort(L"*", 19678));
    assert(nomi::firewallPortListMatchesPort(L"", 19679));
    assert(nomi::firewallPortListMatchesPort(L"19678", 19678));
    assert(!nomi::firewallPortListMatchesPort(L"19678", 19679));
    assert(nomi::firewallPortListMatchesPort(L"19678, 19679", 19678));
    assert(nomi::firewallPortListMatchesPort(L"19678, 19679", 19679));
    assert(!nomi::firewallPortListMatchesPort(L"19678, 19679", 24500));
    assert(nomi::firewallPortListMatchesPort(L"19670-19685", 19679));
    assert(!nomi::firewallPortListMatchesPort(L"19670-19678", 19679));
    assert(nomi::firewallPortListMatchesPort(L"RPC, 24500, 30000-30010", 24500));
    assert(nomi::firewallPortListMatchesPort(L"RPC, 24500, 30000-30010", 30005));
    assert(!nomi::firewallPortListMatchesPort(L"RPC", 19678));
    assert(!nomi::firewallPortListMatchesPort(L"20000-19000", 19678));
    assert(!nomi::firewallPortListMatchesPort(L"19678", 0));

    std::printf("[PASS] Windows Firewall port list and range matching\n");
}

void testDefaultPortRuleEvaluation() {
    const std::wstring exe = L"C:\\Apps\\Micwatch\\NomiWatchMic.exe";

    // No rules -> MissingRule
    {
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, {});
        assert(res.probed);
        assert(res.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(res.needsAttention());
        assert(!res.discoveryPortAllowed);
        assert(!res.uplinkPortAllowed);
    }

    // Only discovery port allowed -> still MissingRule
    {
        std::vector<nomi::FirewallRuleSnapshot> rules = {
            makeUdpAllowRule(exe, L"19678"),
        };
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, rules);
        assert(res.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(res.needsAttention());
        assert(res.discoveryPortAllowed);
        assert(!res.uplinkPortAllowed);
    }

    // Both default ports allowed by separate scoped rules -> Allowed
    {
        std::vector<nomi::FirewallRuleSnapshot> rules = {
            makeUdpAllowRule(exe, L"19678"),
            makeUdpAllowRule(exe, L"19679"),
        };
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, rules);
        assert(res.probed);
        assert(res.outcome == nomi::FirewallProbeOutcome::Allowed);
        assert(!res.needsAttention());
        assert(res.discoveryPortAllowed);
        assert(res.uplinkPortAllowed);
    }

    // TCP-only, disabled, or outbound-only rules must NOT satisfy inbound UDP check
    {
        auto tcpRule = makeUdpAllowRule(exe, L"19678,19679");
        tcpRule.protocol = 6; // TCP
        auto disabledRule = makeUdpAllowRule(exe, L"19678,19679");
        disabledRule.enabled = false;
        auto outboundRule = makeUdpAllowRule(exe, L"19678,19679");
        outboundRule.inbound = false;

        auto res =
            nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe, nomi::UDP_DISCOVERY_PORT,
                                        nomi::UDP_UPLINK_PORT, {tcpRule, disabledRule, outboundRule});
        assert(res.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(res.needsAttention());
    }

    std::printf("[PASS] default port 19678/19679 firewall rule evaluation\n");
}

void testCustomPortAndPathMismatch() {
    const std::wstring exe = L"C:\\Users\\Alice\\Desktop\\NomiWatchMic.exe";
    const std::wstring oldExe = L"C:\\Users\\Alice\\Downloads\\NomiWatchMic.exe";

    // Custom wifi_uplink_port=24500: rules only covering 19678 & 19679 must report MissingRule
    {
        std::vector<nomi::FirewallRuleSnapshot> rules = {
            makeUdpAllowRule(exe, L"19678"),
            makeUdpAllowRule(exe, L"19679"),
        };
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, 24500, rules);
        assert(res.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(res.needsAttention());
        assert(res.discoveryPortAllowed);
        assert(!res.uplinkPortAllowed);
        assert(res.uplinkPort == 24500);
    }

    // Custom wifi_uplink_port=24500 covered -> Allowed
    {
        std::vector<nomi::FirewallRuleSnapshot> rules = {
            makeUdpAllowRule(exe, L"19678"),
            makeUdpAllowRule(exe, L"24500"),
        };
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, 24500, rules);
        assert(res.outcome == nomi::FirewallProbeOutcome::Allowed);
        assert(!res.needsAttention());
        assert(res.discoveryPortAllowed);
        assert(res.uplinkPortAllowed);
    }

    // Relocated portable executable: rules pointing to old path do NOT satisfy new path
    {
        std::vector<nomi::FirewallRuleSnapshot> rules = {
            makeUdpAllowRule(oldExe, L"19678"),
            makeUdpAllowRule(oldExe, L"19679"),
        };
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe,
                                               nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, rules);
        assert(res.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(res.needsAttention());
        assert(!res.discoveryPortAllowed);
        assert(!res.uplinkPortAllowed);
    }

    std::printf("[PASS] custom wifi_uplink_port and relocated executable path mismatch\n");
}

void testBlockPrecedenceProfilesAndFailOpen() {
    const std::wstring exe = L"C:\\Portable\\NomiWatchMic.exe";

    // Explicit inbound block rule overrides allow rule
    {
        auto allowBoth = makeUdpAllowRule(exe, L"19678,19679");
        auto blockUplink = makeUdpAllowRule(exe, L"19679");
        blockUplink.allow = false;

        auto res =
            nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe, nomi::UDP_DISCOVERY_PORT,
                                        nomi::UDP_UPLINK_PORT, {allowBoth, blockUplink});
        assert(res.outcome == nomi::FirewallProbeOutcome::BlockedByRule);
        assert(res.needsAttention());
        assert(res.uplinkPortBlocked);
        assert(!res.uplinkPortAllowed);
    }

    // Active Public + Private: rule covering only Private is MissingRule; covering both is Allowed
    {
        const uint32_t bothActive = nomi::kFwProfilePrivate | nomi::kFwProfilePublic;
        auto privOnly = makeUdpAllowRule(exe, L"19678,19679", nomi::kFwProfilePrivate);
        auto resMissing = nomi::evaluateFirewallRules(bothActive, bothActive, exe, nomi::UDP_DISCOVERY_PORT,
                                                      nomi::UDP_UPLINK_PORT, {privOnly});
        assert(resMissing.outcome == nomi::FirewallProbeOutcome::MissingRule);
        assert(resMissing.isPublicProfileActive());

        auto bothProfiles = makeUdpAllowRule(exe, L"19678,19679", bothActive);
        auto resOk = nomi::evaluateFirewallRules(bothActive, bothActive, exe, nomi::UDP_DISCOVERY_PORT,
                                                 nomi::UDP_UPLINK_PORT, {bothProfiles});
        assert(resOk.outcome == nomi::FirewallProbeOutcome::Allowed);
        assert(!resOk.needsAttention());
    }

    // Firewall disabled on all active profiles -> Allowed
    {
        auto res = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, 0u, exe, nomi::UDP_DISCOVERY_PORT,
                                               nomi::UDP_UPLINK_PORT, {});
        assert(res.probed);
        assert(res.outcome == nomi::FirewallProbeOutcome::Allowed);
        assert(!res.needsAttention());
    }

    // Default inbound allow profile without block rules -> Allowed
    {
        auto res =
            nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, exe, nomi::UDP_DISCOVERY_PORT,
                                        nomi::UDP_UPLINK_PORT, {}, nomi::kFwProfilePrivate);
        assert(res.probed);
        assert(res.outcome == nomi::FirewallProbeOutcome::Allowed);
        assert(!res.needsAttention());
    }

    // Indeterminate fail-open when profile mask is 0 or exe path is empty
    {
        auto resNoProf = nomi::evaluateFirewallRules(0u, 0u, exe, nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, {});
        assert(!resNoProf.probed);
        assert(resNoProf.outcome == nomi::FirewallProbeOutcome::Indeterminate);
        assert(!resNoProf.needsAttention());

        auto resNoExe = nomi::evaluateFirewallRules(nomi::kFwProfilePrivate, nomi::kFwProfilePrivate, L"",
                                                    nomi::UDP_DISCOVERY_PORT, nomi::UDP_UPLINK_PORT, {});
        assert(!resNoExe.probed);
        assert(resNoExe.outcome == nomi::FirewallProbeOutcome::Indeterminate);
        assert(!resNoExe.needsAttention());
    }

    // Target rule profiles: never add Public unless Public is currently active
    assert(nomi::computeTargetRuleProfiles(nomi::kFwProfilePrivate) ==
           (nomi::kFwProfilePrivate | nomi::kFwProfileDomain));
    assert(nomi::computeTargetRuleProfiles(nomi::kFwProfileDomain) ==
           (nomi::kFwProfilePrivate | nomi::kFwProfileDomain));
    assert(nomi::computeTargetRuleProfiles(nomi::kFwProfilePublic) ==
           (nomi::kFwProfilePrivate | nomi::kFwProfileDomain | nomi::kFwProfilePublic));

    std::printf("[PASS] block precedence, profile scoping, and fail-open indeterminate handling\n");
}

void testHelperCliArgsAndBilingualFormatting() {
    assert(nomi::buildFirewallHelperArgs(19679) == L"--allow-firewall-udp 19679");
    assert(nomi::buildFirewallHelperArgs(24500) == L"--allow-firewall-udp 24500");
    assert(nomi::buildFirewallHelperArgs(80) == L"--allow-firewall-udp 19679");

    uint16_t port = 0;
    assert(nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp", L"19679"}, port));
    assert(port == 19679);
    assert(nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp", L"24500"}, port));
    assert(port == 24500);

    // Reject invalid flags, missing args, privileged ports < 1024, non-numeric input
    assert(!nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp"}, port));
    assert(!nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--alert", L"19679"}, port));
    assert(!nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp", L"80"}, port));
    assert(!nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp", L"abc"}, port));
    assert(!nomi::parseFirewallHelperCliArgs({L"NomiWatchMic.exe", L"--allow-firewall-udp", L"19679", L"extra"}, port));

    // Bilingual subtext and elevation fallback hints
    nomi::FirewallProbeResult probe;
    probe.probed = true;
    probe.outcome = nomi::FirewallProbeOutcome::MissingRule;
    probe.activeProfileMask = nomi::kFwProfilePublic;
    probe.discoveryPort = 19678;
    probe.uplinkPort = 24500;

    const std::wstring enSub = nomi::formatFirewallBannerSubtext(probe, nomi::ResolvedLanguage::English);
    const std::wstring zhSub = nomi::formatFirewallBannerSubtext(probe, nomi::ResolvedLanguage::Chinese);
    assert(enSub.find(L"19678, 24500") != std::wstring::npos);
    assert(enSub.find(L"Public") != std::wstring::npos);
    assert(zhSub.find(L"19678, 24500") != std::wstring::npos);
    assert(zhSub.find(L"公用网络") != std::wstring::npos);

    const std::wstring enCancel =
        nomi::formatFirewallElevationFallbackHint(24500, true, true, nomi::ResolvedLanguage::English);
    const std::wstring zhCancel =
        nomi::formatFirewallElevationFallbackHint(24500, true, true, nomi::ResolvedLanguage::Chinese);
    assert(enCancel.find(L"19678, 24500") != std::wstring::npos);
    assert(enCancel.find(L"Private") != std::wstring::npos);
    assert(zhCancel.find(L"19678, 24500") != std::wstring::npos);
    assert(zhCancel.find(L"专用") != std::wstring::npos);

    std::printf("[PASS] helper CLI arg parsing and bilingual firewall messages\n");
}

} // namespace

int main() {
    testPathNormalizationAndMatching();
    testPortListMatching();
    testDefaultPortRuleEvaluation();
    testCustomPortAndPathMismatch();
    testBlockPrecedenceProfilesAndFailOpen();
    testHelperCliArgsAndBilingualFormatting();
    std::printf("ALL WINDOWS FIREWALL TESTS PASSED\n");
    return 0;
}
