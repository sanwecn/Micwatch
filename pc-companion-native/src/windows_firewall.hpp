#pragma once

#include "config.hpp"
#include "i18n.hpp"
#include "protocol.hpp"

#include <algorithm>
#include <cstdint>
#include <cwctype>
#include <string>
#include <vector>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <objbase.h>
#include <netfw.h>
#include <oleauto.h>
#include <shellapi.h>
#include <windows.h>
#endif

namespace nomi {

// Mirror Windows NET_FW_PROFILE2_* constants portably for cross-platform unit tests
constexpr uint32_t kFwProfileDomain = 0x00000001u;
constexpr uint32_t kFwProfilePrivate = 0x00000002u;
constexpr uint32_t kFwProfilePublic = 0x00000004u;
constexpr uint32_t kFwProfileKnownMask = kFwProfileDomain | kFwProfilePrivate | kFwProfilePublic;

// Mirror Windows NET_FW_IP_PROTOCOL_* constants
constexpr int kFwProtocolUdp = 17;
constexpr int kFwProtocolAny = 256;

constexpr wchar_t kFirewallHelperFlag[] = L"--allow-firewall-udp";
constexpr wchar_t kFwRuleNameDiscovery[] = L"Micwatch Wi-Fi Discovery (UDP Inbound)";
constexpr wchar_t kFwRuleNameUplink[] = L"Micwatch Wi-Fi Audio (UDP Inbound)";
constexpr wchar_t kFwRuleGroup[] = L"Micwatch";

struct FirewallRuleSnapshot {
    std::wstring name;
    std::wstring applicationName;
    std::wstring localPorts;
    int protocol = 0;
    bool inbound = true;
    bool allow = true;
    bool enabled = false;
    uint32_t profileMask = 0;
};

enum class FirewallProbeOutcome : uint8_t {
    Indeterminate = 0,
    Allowed = 1,
    MissingRule = 2,
    BlockedByRule = 3,
};

struct FirewallProbeResult {
    bool probed = false;
    FirewallProbeOutcome outcome = FirewallProbeOutcome::Indeterminate;
    uint32_t activeProfileMask = 0;
    uint32_t enabledProfileMask = 0;
    bool discoveryPortAllowed = false;
    bool uplinkPortAllowed = false;
    bool discoveryPortBlocked = false;
    bool uplinkPortBlocked = false;
    uint16_t discoveryPort = UDP_DISCOVERY_PORT;
    uint16_t uplinkPort = UDP_UPLINK_PORT;
    std::wstring exePath;

    bool needsAttention() const {
        return probed &&
               (outcome == FirewallProbeOutcome::MissingRule || outcome == FirewallProbeOutcome::BlockedByRule);
    }

    bool isPublicProfileActive() const { return (activeProfileMask & kFwProfilePublic) != 0u; }

    bool isPrivateOrDomainActive() const { return (activeProfileMask & (kFwProfilePrivate | kFwProfileDomain)) != 0u; }

    bool operator==(const FirewallProbeResult& other) const = default;
};

inline std::wstring normalizeWindowsExePath(const std::wstring& rawPath) {
    size_t start = 0;
    while (start < rawPath.size() && std::iswspace(rawPath[start])) {
        ++start;
    }
    size_t end = rawPath.size();
    while (end > start && std::iswspace(rawPath[end - 1])) {
        --end;
    }
    std::wstring path = rawPath.substr(start, end - start);
    if (path.size() >= 2 && path.front() == L'"' && path.back() == L'"') {
        path = path.substr(1, path.size() - 2);
    }
    if (path.size() >= 4 && path.compare(0, 4, L"\\\\?\\") == 0) {
        path.erase(0, 4);
    }
    std::wstring out;
    out.reserve(path.size());
    for (wchar_t ch : path) {
        if (ch == L'/') {
            ch = L'\\';
        }
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
        out.push_back(ch);
    }
    return out;
}

inline bool firewallRuleMatchesExecutable(const std::wstring& ruleAppPath, const std::wstring& currentExePath) {
    const std::wstring normRule = normalizeWindowsExePath(ruleAppPath);
    if (normRule.empty()) {
        // Empty ApplicationName in Windows Firewall applies to all programs
        return true;
    }
    const std::wstring normCurrent = normalizeWindowsExePath(currentExePath);
    if (normCurrent.empty()) {
        return false;
    }
    return normRule == normCurrent;
}

namespace fw_detail {

inline bool parseUnsignedPortToken(const std::wstring& token, uint16_t& outPort) {
    size_t start = 0;
    while (start < token.size() && std::iswspace(token[start])) {
        ++start;
    }
    size_t end = token.size();
    while (end > start && std::iswspace(token[end - 1])) {
        --end;
    }
    if (start >= end) {
        return false;
    }
    uint32_t acc = 0;
    for (size_t i = start; i < end; ++i) {
        const wchar_t ch = token[i];
        if (ch < L'0' || ch > L'9') {
            return false;
        }
        acc = acc * 10u + static_cast<uint32_t>(ch - L'0');
        if (acc > 65535u) {
            return false;
        }
    }
    if (acc == 0u) {
        return false;
    }
    outPort = static_cast<uint16_t>(acc);
    return true;
}

inline bool isUdpOrAnyProtocol(int protocol) {
    return protocol == kFwProtocolUdp || protocol == kFwProtocolAny;
}

} // namespace fw_detail

inline bool firewallPortListMatchesPort(const std::wstring& localPorts, uint16_t targetPort) {
    if (targetPort == 0u) {
        return false;
    }
    size_t start = 0;
    while (start < localPorts.size() && std::iswspace(localPorts[start])) {
        ++start;
    }
    size_t end = localPorts.size();
    while (end > start && std::iswspace(localPorts[end - 1])) {
        --end;
    }
    if (start >= end) {
        // Empty LocalPorts in Windows Firewall means any port
        return true;
    }
    const std::wstring trimmed = localPorts.substr(start, end - start);
    if (trimmed == L"*") {
        return true;
    }

    size_t pos = 0;
    while (pos < trimmed.size()) {
        size_t comma = trimmed.find(L',', pos);
        const std::wstring entry =
            (comma == std::wstring::npos) ? trimmed.substr(pos) : trimmed.substr(pos, comma - pos);
        pos = (comma == std::wstring::npos) ? trimmed.size() : (comma + 1);

        size_t dash = entry.find(L'-');
        if (dash == std::wstring::npos) {
            uint16_t p = 0;
            if (fw_detail::parseUnsignedPortToken(entry, p) && p == targetPort) {
                return true;
            }
        } else {
            uint16_t lo = 0;
            uint16_t hi = 0;
            if (fw_detail::parseUnsignedPortToken(entry.substr(0, dash), lo) &&
                fw_detail::parseUnsignedPortToken(entry.substr(dash + 1), hi) && lo <= hi && targetPort >= lo &&
                targetPort <= hi) {
                return true;
            }
        }
    }
    return false;
}

inline uint32_t computeTargetRuleProfiles(uint32_t activeProfileMask) {
    // Always cover Private and Domain LAN profiles; include Public only if currently active
    uint32_t mask = kFwProfilePrivate | kFwProfileDomain;
    if ((activeProfileMask & kFwProfilePublic) != 0u) {
        mask |= kFwProfilePublic;
    }
    return mask;
}

inline FirewallProbeResult evaluateFirewallRules(uint32_t activeProfileMask, uint32_t enabledProfileMask,
                                                 const std::wstring& currentExePath, uint16_t discoveryPort,
                                                 uint16_t uplinkPort, const std::vector<FirewallRuleSnapshot>& rules,
                                                 uint32_t defaultAllowInboundProfileMask = 0u) {
    FirewallProbeResult res;
    res.activeProfileMask = activeProfileMask & kFwProfileKnownMask;
    res.enabledProfileMask = enabledProfileMask & res.activeProfileMask;
    res.discoveryPort = discoveryPort;
    res.uplinkPort = uplinkPort;
    res.exePath = currentExePath;

    if (res.activeProfileMask == 0u || normalizeWindowsExePath(currentExePath).empty()) {
        // Fail open when profile or executable path cannot be determined
        res.probed = false;
        res.outcome = FirewallProbeOutcome::Indeterminate;
        return res;
    }

    res.probed = true;
    if (res.enabledProfileMask == 0u) {
        // Windows Firewall is disabled on all active profiles
        res.discoveryPortAllowed = true;
        res.uplinkPortAllowed = true;
        res.outcome = FirewallProbeOutcome::Allowed;
        return res;
    }

    bool allProfilesDiscoveryAllowed = true;
    bool allProfilesUplinkAllowed = true;
    bool anyDiscoveryBlocked = false;
    bool anyUplinkBlocked = false;

    const uint32_t kProfiles[3] = {kFwProfileDomain, kFwProfilePrivate, kFwProfilePublic};
    for (uint32_t profileBit : kProfiles) {
        if ((res.enabledProfileMask & profileBit) == 0u) {
            continue;
        }
        bool discAllow = (defaultAllowInboundProfileMask & profileBit) != 0u;
        bool upAllow = (defaultAllowInboundProfileMask & profileBit) != 0u;
        bool discBlock = false;
        bool upBlock = false;

        for (const auto& rule : rules) {
            if (!rule.enabled || !rule.inbound) {
                continue;
            }
            if ((rule.profileMask & profileBit) == 0u) {
                continue;
            }
            if (!fw_detail::isUdpOrAnyProtocol(rule.protocol)) {
                continue;
            }
            if (!firewallRuleMatchesExecutable(rule.applicationName, currentExePath)) {
                continue;
            }
            const bool matchesDisc = firewallPortListMatchesPort(rule.localPorts, discoveryPort);
            const bool matchesUp = firewallPortListMatchesPort(rule.localPorts, uplinkPort);
            if (!matchesDisc && !matchesUp) {
                continue;
            }
            if (rule.allow) {
                if (matchesDisc) discAllow = true;
                if (matchesUp) upAllow = true;
            } else {
                // Explicit block rules override allow rules in Windows Firewall
                if (matchesDisc) discBlock = true;
                if (matchesUp) upBlock = true;
            }
        }

        if (discBlock) {
            anyDiscoveryBlocked = true;
            discAllow = false;
        }
        if (upBlock) {
            anyUplinkBlocked = true;
            upAllow = false;
        }
        if (!discAllow) {
            allProfilesDiscoveryAllowed = false;
        }
        if (!upAllow) {
            allProfilesUplinkAllowed = false;
        }
    }

    res.discoveryPortBlocked = anyDiscoveryBlocked;
    res.uplinkPortBlocked = anyUplinkBlocked;
    res.discoveryPortAllowed = allProfilesDiscoveryAllowed;
    res.uplinkPortAllowed = allProfilesUplinkAllowed;

    if (anyDiscoveryBlocked || anyUplinkBlocked) {
        res.outcome = FirewallProbeOutcome::BlockedByRule;
    } else if (allProfilesDiscoveryAllowed && allProfilesUplinkAllowed) {
        res.outcome = FirewallProbeOutcome::Allowed;
    } else {
        res.outcome = FirewallProbeOutcome::MissingRule;
    }
    return res;
}

inline std::wstring buildFirewallHelperArgs(uint16_t uplinkPort) {
    const uint16_t safePort = (uplinkPort >= 1024u) ? uplinkPort : UDP_UPLINK_PORT;
    return std::wstring(kFirewallHelperFlag) + L" " + std::to_wstring(safePort);
}

inline bool parseFirewallHelperCliArgs(const std::vector<std::wstring>& args, uint16_t& outUplinkPort) {
    if (args.size() != 3 || args[1] != kFirewallHelperFlag) {
        return false;
    }
    uint16_t parsed = 0;
    if (!parseWifiPort(args[2], UDP_UPLINK_PORT, parsed)) {
        return false;
    }
    outUplinkPort = parsed;
    return true;
}

inline std::wstring formatFirewallPortList(uint16_t discoveryPort, uint16_t uplinkPort) {
    if (uplinkPort == discoveryPort) {
        return std::to_wstring(discoveryPort);
    }
    return std::to_wstring(discoveryPort) + L", " + std::to_wstring(uplinkPort);
}

inline std::wstring formatFirewallBannerSubtext(const FirewallProbeResult& probe,
                                                ResolvedLanguage lang = getActiveLanguage()) {
    const std::wstring ports = L"UDP " + formatFirewallPortList(probe.discoveryPort, probe.uplinkPort);
    if (probe.outcome == FirewallProbeOutcome::BlockedByRule) {
        return ports + tr(StrId::BannerFirewallDescBlockedSuffix, lang);
    }
    if (probe.isPublicProfileActive()) {
        return ports + tr(StrId::BannerFirewallDescPublicSuffix, lang);
    }
    return ports + tr(StrId::BannerFirewallDescPrivateSuffix, lang);
}

inline std::wstring formatFirewallElevationFallbackHint(uint16_t uplinkPort, bool canceled, bool publicProfile,
                                                        ResolvedLanguage lang = getActiveLanguage()) {
    const std::wstring ports = formatFirewallPortList(UDP_DISCOVERY_PORT, uplinkPort);
    const wchar_t* prefix =
        tr(canceled ? StrId::HintFirewallUacCanceledPrefix : StrId::HintFirewallUacFailedPrefix, lang);
    const wchar_t* suffix =
        tr(publicProfile ? StrId::HintFirewallManualPublicSuffix : StrId::HintFirewallManualPrivateSuffix, lang);
    return std::wstring(prefix) + ports + suffix;
}

#ifdef _WIN32

namespace fw_win_detail {

// Explicit GUIDs avoid depending on MinGW libuuid.a exports for netfw.h symbols
constexpr CLSID kClsidNetFwPolicy2 = {0xe2b3c97f, 0x6ae1, 0x41ac, {0x81, 0x7a, 0xf6, 0xf9, 0x21, 0x66, 0xd7, 0xdd}};
constexpr IID kIidNetFwPolicy2 = {0x98325047, 0xc671, 0x4174, {0x8d, 0x81, 0xde, 0xfc, 0xd3, 0xf0, 0x31, 0x86}};
constexpr CLSID kClsidNetFwRule = {0x2c5bc43e, 0x3369, 0x4c33, {0xab, 0x0c, 0xbe, 0x94, 0x69, 0x67, 0x7a, 0xf4}};
constexpr IID kIidNetFwRule = {0xaf230d27, 0xbaba, 0x4e42, {0xac, 0xed, 0xf5, 0x24, 0xf2, 0x2c, 0xfc, 0xe2}};

struct ComScopeGuard {
    bool shouldUninit = false;
    bool ok = false;

    ComScopeGuard() {
        const HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        if (hr == S_OK || hr == S_FALSE) {
            shouldUninit = true;
            ok = true;
        } else if (hr == RPC_E_CHANGED_MODE) {
            // Thread already initialized COM in another apartment; proceed safely without uninitializing
            shouldUninit = false;
            ok = true;
        }
    }

    ~ComScopeGuard() {
        if (shouldUninit) {
            CoUninitialize();
        }
    }

    ComScopeGuard(const ComScopeGuard&) = delete;
    ComScopeGuard& operator=(const ComScopeGuard&) = delete;
};

struct BstrGuard {
    BSTR value = nullptr;
    BstrGuard() = default;
    explicit BstrGuard(const std::wstring& s) : value(SysAllocString(s.c_str())) {}
    ~BstrGuard() {
        if (value) {
            SysFreeString(value);
        }
    }
    BstrGuard(const BstrGuard&) = delete;
    BstrGuard& operator=(const BstrGuard&) = delete;
};

inline std::wstring expandEnvIfNeeded(const std::wstring& path) {
    if (path.find(L'%') == std::wstring::npos) {
        return path;
    }
    const DWORD needed = ExpandEnvironmentStringsW(path.c_str(), nullptr, 0);
    if (needed == 0 || needed > 32768) {
        return path;
    }
    std::wstring buf(needed, L'\0');
    const DWORD written = ExpandEnvironmentStringsW(path.c_str(), buf.data(), needed);
    if (written == 0 || written > needed) {
        return path;
    }
    while (!buf.empty() && buf.back() == L'\0') {
        buf.pop_back();
    }
    return buf;
}

inline bool addScopedUdpInboundRule(INetFwRules* rules, const wchar_t* ruleName, const std::wstring& exePath,
                                    uint16_t port, uint32_t profileMask) {
    if (!rules || !ruleName || exePath.empty() || port == 0u) {
        return false;
    }
    // Remove any previous Micwatch rule with the same name so path/port updates stay clean
    {
        BstrGuard bNameRemove(ruleName);
        if (bNameRemove.value) {
            rules->Remove(bNameRemove.value);
        }
    }

    INetFwRule* rule = nullptr;
    HRESULT hr = CoCreateInstance(kClsidNetFwRule, nullptr, CLSCTX_INPROC_SERVER, kIidNetFwRule,
                                  reinterpret_cast<void**>(&rule));
    if (FAILED(hr) || !rule) {
        return false;
    }

    BstrGuard bName(ruleName);
    BstrGuard bGroup(kFwRuleGroup);
    BstrGuard bApp(exePath);
    BstrGuard bPorts(std::to_wstring(port));

    bool ok = false;
    if (bName.value && bGroup.value && bApp.value && bPorts.value) {
        hr = rule->put_Name(bName.value);
        if (SUCCEEDED(hr)) hr = rule->put_Grouping(bGroup.value);
        if (SUCCEEDED(hr)) hr = rule->put_ApplicationName(bApp.value);
        if (SUCCEEDED(hr)) hr = rule->put_Protocol(static_cast<long>(kFwProtocolUdp));
        if (SUCCEEDED(hr)) hr = rule->put_LocalPorts(bPorts.value);
        if (SUCCEEDED(hr)) hr = rule->put_Direction(NET_FW_RULE_DIR_IN);
        if (SUCCEEDED(hr)) hr = rule->put_Action(NET_FW_ACTION_ALLOW);
        if (SUCCEEDED(hr)) hr = rule->put_Profiles(static_cast<long>(profileMask));
        if (SUCCEEDED(hr)) hr = rule->put_Enabled(VARIANT_TRUE);
        if (SUCCEEDED(hr)) {
            hr = rules->Add(rule);
            ok = SUCCEEDED(hr);
        }
    }
    rule->Release();
    return ok;
}

} // namespace fw_win_detail

inline std::wstring getCurrentExecutablePath() {
    std::wstring buf(MAX_PATH, L'\0');
    for (;;) {
        const DWORD len = GetModuleFileNameW(nullptr, buf.data(), static_cast<DWORD>(buf.size()));
        if (len == 0) {
            return L"";
        }
        if (len < buf.size() - 1) {
            buf.resize(len);
            return buf;
        }
        if (buf.size() >= 32768) {
            return L"";
        }
        buf.resize(buf.size() * 2);
    }
}

inline FirewallProbeResult probeWindowsFirewall(const std::wstring& exePath, uint16_t uplinkPort) {
    FirewallProbeResult failOpen;
    failOpen.discoveryPort = UDP_DISCOVERY_PORT;
    failOpen.uplinkPort = uplinkPort;
    failOpen.exePath = exePath;

    if (exePath.empty()) {
        return failOpen;
    }

    fw_win_detail::ComScopeGuard com;
    if (!com.ok) {
        return failOpen;
    }

    INetFwPolicy2* policy = nullptr;
    HRESULT hr = CoCreateInstance(fw_win_detail::kClsidNetFwPolicy2, nullptr, CLSCTX_INPROC_SERVER,
                                  fw_win_detail::kIidNetFwPolicy2, reinterpret_cast<void**>(&policy));
    if (FAILED(hr) || !policy) {
        return failOpen;
    }

    long currentProfiles = 0;
    hr = policy->get_CurrentProfileTypes(&currentProfiles);
    if (FAILED(hr) || currentProfiles <= 0) {
        policy->Release();
        return failOpen;
    }

    const uint32_t activeMask = static_cast<uint32_t>(currentProfiles) & kFwProfileKnownMask;
    uint32_t enabledMask = 0u;
    uint32_t defaultAllowMask = 0u;

    const NET_FW_PROFILE_TYPE2 kWinProfiles[3] = {
        NET_FW_PROFILE2_DOMAIN,
        NET_FW_PROFILE2_PRIVATE,
        NET_FW_PROFILE2_PUBLIC,
    };
    for (NET_FW_PROFILE_TYPE2 prof : kWinProfiles) {
        const uint32_t bit = static_cast<uint32_t>(prof);
        if ((activeMask & bit) == 0u) {
            continue;
        }
        VARIANT_BOOL isEnabled = VARIANT_FALSE;
        if (SUCCEEDED(policy->get_FirewallEnabled(prof, &isEnabled)) && isEnabled != VARIANT_FALSE) {
            enabledMask |= bit;
        }
        NET_FW_ACTION defInbound = NET_FW_ACTION_BLOCK;
        if (SUCCEEDED(policy->get_DefaultInboundAction(prof, &defInbound)) && defInbound == NET_FW_ACTION_ALLOW) {
            defaultAllowMask |= bit;
        }
    }

    if (enabledMask == 0u) {
        policy->Release();
        return evaluateFirewallRules(activeMask, 0u, exePath, UDP_DISCOVERY_PORT, uplinkPort, {}, defaultAllowMask);
    }

    INetFwRules* rules = nullptr;
    hr = policy->get_Rules(&rules);
    if (FAILED(hr) || !rules) {
        policy->Release();
        return failOpen;
    }

    std::vector<FirewallRuleSnapshot> snapshots;
    IUnknown* unkEnum = nullptr;
    hr = rules->get__NewEnum(&unkEnum);
    if (SUCCEEDED(hr) && unkEnum) {
        IEnumVARIANT* enumVar = nullptr;
        hr = unkEnum->QueryInterface(IID_IEnumVARIANT, reinterpret_cast<void**>(&enumVar));
        if (SUCCEEDED(hr) && enumVar) {
            VARIANT var;
            VariantInit(&var);
            ULONG fetched = 0;
            while (enumVar->Next(1, &var, &fetched) == S_OK && fetched == 1) {
                if (var.vt == VT_DISPATCH && var.pdispVal != nullptr) {
                    INetFwRule* rule = nullptr;
                    if (SUCCEEDED(var.pdispVal->QueryInterface(fw_win_detail::kIidNetFwRule,
                                                               reinterpret_cast<void**>(&rule))) &&
                        rule) {
                        VARIANT_BOOL enabled = VARIANT_FALSE;
                        NET_FW_RULE_DIRECTION dir = NET_FW_RULE_DIR_IN;
                        long proto = 0;
                        if (SUCCEEDED(rule->get_Enabled(&enabled)) && enabled != VARIANT_FALSE &&
                            SUCCEEDED(rule->get_Direction(&dir)) && dir == NET_FW_RULE_DIR_IN &&
                            SUCCEEDED(rule->get_Protocol(&proto)) &&
                            fw_detail::isUdpOrAnyProtocol(static_cast<int>(proto))) {
                            FirewallRuleSnapshot snap;
                            snap.enabled = true;
                            snap.inbound = true;
                            snap.protocol = static_cast<int>(proto);

                            NET_FW_ACTION action = NET_FW_ACTION_BLOCK;
                            if (SUCCEEDED(rule->get_Action(&action))) {
                                snap.allow = (action == NET_FW_ACTION_ALLOW);
                            }
                            long profiles = 0;
                            if (SUCCEEDED(rule->get_Profiles(&profiles))) {
                                snap.profileMask = static_cast<uint32_t>(profiles);
                            }
                            BSTR bApp = nullptr;
                            if (SUCCEEDED(rule->get_ApplicationName(&bApp)) && bApp) {
                                snap.applicationName = fw_win_detail::expandEnvIfNeeded(std::wstring(bApp));
                                SysFreeString(bApp);
                            }
                            BSTR bPorts = nullptr;
                            if (SUCCEEDED(rule->get_LocalPorts(&bPorts)) && bPorts) {
                                snap.localPorts = std::wstring(bPorts);
                                SysFreeString(bPorts);
                            }
                            snapshots.push_back(std::move(snap));
                        }
                        rule->Release();
                    }
                }
                VariantClear(&var);
            }
            enumVar->Release();
        }
        unkEnum->Release();
    }

    rules->Release();
    policy->Release();

    return evaluateFirewallRules(activeMask, enabledMask, exePath, UDP_DISCOVERY_PORT, uplinkPort, snapshots,
                                 defaultAllowMask);
}

inline bool applyMicwatchFirewallRules(const std::wstring& exePath, uint16_t uplinkPort) {
    if (exePath.empty() || uplinkPort < 1024u) {
        return false;
    }

    fw_win_detail::ComScopeGuard com;
    if (!com.ok) {
        return false;
    }

    INetFwPolicy2* policy = nullptr;
    HRESULT hr = CoCreateInstance(fw_win_detail::kClsidNetFwPolicy2, nullptr, CLSCTX_INPROC_SERVER,
                                  fw_win_detail::kIidNetFwPolicy2, reinterpret_cast<void**>(&policy));
    if (FAILED(hr) || !policy) {
        return false;
    }

    long currentProfiles = 0;
    uint32_t activeMask = kFwProfilePrivate;
    if (SUCCEEDED(policy->get_CurrentProfileTypes(&currentProfiles)) && currentProfiles > 0) {
        activeMask = static_cast<uint32_t>(currentProfiles) & kFwProfileKnownMask;
    }
    const uint32_t targetProfiles = computeTargetRuleProfiles(activeMask);

    INetFwRules* rules = nullptr;
    hr = policy->get_Rules(&rules);
    if (FAILED(hr) || !rules) {
        policy->Release();
        return false;
    }

    bool ok = fw_win_detail::addScopedUdpInboundRule(rules, kFwRuleNameDiscovery, exePath, UDP_DISCOVERY_PORT,
                                                     targetProfiles);
    if (ok) {
        if (uplinkPort != UDP_DISCOVERY_PORT) {
            ok = fw_win_detail::addScopedUdpInboundRule(rules, kFwRuleNameUplink, exePath, uplinkPort, targetProfiles);
        } else {
            fw_win_detail::BstrGuard bStaleUplink(kFwRuleNameUplink);
            if (bStaleUplink.value) {
                rules->Remove(bStaleUplink.value);
            }
        }
    }

    rules->Release();
    policy->Release();
    return ok;
}

inline void openWindowsFirewallSettings(HWND hwnd) {
    HINSTANCE res =
        ShellExecuteW(hwnd, L"open", L"control.exe", L"/name Microsoft.WindowsFirewall", nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(res) <= 32) {
        ShellExecuteW(hwnd, L"open", L"wf.msc", nullptr, nullptr, SW_SHOWNORMAL);
    }
}

#endif // _WIN32

} // namespace nomi
