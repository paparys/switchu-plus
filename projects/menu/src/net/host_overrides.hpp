#pragma once

// HOME applets cannot always use DNS while an overlay is open (bsd answers
// "busy" for some hosts). The menu resolves Discord's hosts on its own worker
// and remembers the addresses here; curl's normal name lookup is then skipped
// for those hosts with CURLOPT_RESOLVE. A host without an entry is left alone,
// so every other network path keeps its existing behaviour.

#include <curl/curl.h>

#include <map>
#include <mutex>
#include <string>
#include <cstdlib>
#include <atomic>
#include <fstream>
#include <sstream>

namespace switchu::net {

inline std::mutex& hostMutex() {
    static std::mutex mutex;
    return mutex;
}

inline std::map<std::string, std::string>& hostAddresses() {
    static std::map<std::string, std::string> addresses;
    return addresses;
}

inline std::atomic<bool>& hostFallbackAllowed() {
    static std::atomic<bool> allowed{false};
    return allowed;
}

inline void setHostFallbackAllowed(bool allowed) { hostFallbackAllowed().store(allowed); }
inline bool hostFallbackAvailable() { return hostFallbackAllowed().load(); }

inline void rememberHost(const std::string& host, const std::string& ip) {
    if (host.empty() || ip.empty()) return;
    std::lock_guard<std::mutex> lock(hostMutex());
    hostAddresses()[host] = ip;
}

inline void loadHostsFile() {
    std::ifstream file("sdmc:/config/SwitchU/discord_hosts.txt");
    std::string line;
    while (std::getline(file, line)) {
        std::istringstream fields(line);
        std::string host, ip;
        if (!(fields >> host >> ip) || host.empty() || ip.empty()) continue;
        rememberHost(host, ip);
    }
}

inline bool isDiscordHost(const std::string& host) {
    return host.find("discord") != std::string::npos
        || host == "cdn.jsdelivr.net"
        || host == "media.tenor.com"
        || host == "media.giphy.com";
}

inline std::string lookupHost(const std::string& host) {
    std::lock_guard<std::mutex> lock(hostMutex());
    const auto it = hostAddresses().find(host);
    return it == hostAddresses().end() ? std::string() : it->second;
}

// A list curl owns until the caller's ResolveList goes out of scope.
struct ResolveList {
    curl_slist* list = nullptr;
    ResolveList() = default;
    ResolveList(const ResolveList&) = delete;
    ResolveList& operator=(const ResolveList&) = delete;
    ResolveList(ResolveList&& other) noexcept : list(other.list) { other.list = nullptr; }
    ResolveList& operator=(ResolveList&& other) noexcept {
        if (this == &other) return *this;
        if (list) curl_slist_free_all(list);
        list = other.list;
        other.list = nullptr;
        return *this;
    }
    ~ResolveList() {
        if (list) curl_slist_free_all(list);
    }
};

inline ResolveList resolveFor(const std::string& host, int port) {
    ResolveList out;
    if (host.empty() || port <= 0) return out;
    std::string ip = lookupHost(host);
    if (ip.empty() && isDiscordHost(host)) {
        // The file written on an earlier run is still useful when a fresh
        // lookup fails during this one.
        loadHostsFile();
        ip = lookupHost(host);
    }
    if (ip.empty() && host == "remote-auth-gateway.discord.gg") {
        // Remote auth and the gateway share Discord's Cloudflare edge. If a
        // resolver knows one but not the other, the old gateway address is a
        // valid fallback for the QR handshake.
        ip = lookupHost("gateway.discord.gg");
    }
    if (ip.empty() && hostFallbackAvailable()) {
        // Last resort for a HOME applet whose resolver answers BUSY while the
        // overlay is open. These are Discord's long-lived Cloudflare anycast
        // edges; the TLS SNI still comes from the requested hostname.
        if (host == "discord.com")
            ip = "162.159.128.233";
        else if (host == "gateway.discord.gg" || host == "remote-auth-gateway.discord.gg")
            ip = "162.159.130.234";
    }
    if (ip.empty()) return out;
    const std::string entry = host + ":" + std::to_string(port) + ":" + ip;
    out.list = curl_slist_append(nullptr, entry.c_str());
    return out;
}

// http(s)://host[:port]/... -> host, port. Returns false for a URL without a
// host, leaving the caller with curl's usual lookup.
inline bool splitHttpUrl(const std::string& url, std::string& host, int& port) {
    const std::size_t scheme = url.find("://");
    if (scheme == std::string::npos) return false;
    const bool https = url.compare(0, scheme, "https") == 0;
    const std::size_t start = scheme + 3;
    const std::size_t end = url.find_first_of(":/?#", start);
    host = url.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (host.empty()) return false;
    port = https ? 443 : 80;
    if (end != std::string::npos && url[end] == ':') {
        const std::size_t digits = url.find_first_not_of("0123456789", end + 1);
        port = std::atoi(url.substr(end + 1, digits - end - 1).c_str());
    }
    return port > 0;
}

}  // namespace switchu::net