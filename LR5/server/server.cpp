#include "protocol.h"
#include "net_utils.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <algorithm>
#include <deque>
#include <unordered_map>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>
#include <cstdlib>
#include <cstdio>
#include <cstdint>
#include <limits>

struct CacheEntry { std::string key; std::string response; };
struct Stats {
    std::uint64_t logicalRequests = 0, duplicates = 0, malformed = 0;
    std::uint64_t sent = 0, simulatedDrops = 0, bytesIn = 0, bytesOut = 0;
};

static std::string makeKey(const protocol::Message& m) {
    return m.clientId + "\n" + m.requestId;
}
static std::string reverseUtf8(const std::string& s) {
    std::vector<std::string> points;
    for (std::size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        std::size_t len = (c < 0x80) ? 1 : ((c & 0xE0) == 0xC0) ? 2 :
                          ((c & 0xF0) == 0xE0) ? 3 : ((c & 0xF8) == 0xF0) ? 4 : 1;
        if (i + len > s.size()) len = 1;
        points.emplace_back(s.substr(i, len));
        i += len;
    }
    std::string result;
    for (auto it = points.rbegin(); it != points.rend(); ++it) result += *it;
    return result;
}
static bool parseInt64(const std::string& s, std::int64_t& value) {
    try {
        std::size_t used = 0;
        long long v = std::stoll(s, &used);
        if (used != s.size()) return false;
        value = static_cast<std::int64_t>(v);
        return true;
    } catch (...) { return false; }
}
static std::string processCommand(const protocol::Message& req, const Stats& stats) {
    std::string result;
    if (req.type != "REQUEST") return "ERROR|UNKNOWN_MESSAGE_TYPE";
    std::istringstream in(req.payload);
    std::string command;
    in >> command;
    if (command == "TIME") {
        SYSTEMTIME st{};
        GetLocalTime(&st);
        char b[64];
        std::snprintf(b, sizeof(b), "%04u-%02u-%02uT%02u:%02u:%02u.%03u",
            st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
        result = std::string("OK|") + b;
    } else if (command == "ECHO") {
        std::string rest;
        std::getline(in, rest);
        if (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
        result = "OK|" + rest;
    } else if (command == "ADD") {
        std::string a, b, extra;
        in >> a >> b;
        if (a.empty() || b.empty() || (in >> extra)) return "ERROR|ADD_EXPECTS_TWO_INTEGERS";
        std::int64_t x = 0, y = 0;
        if (!parseInt64(a, x) || !parseInt64(b, y)) return "ERROR|INVALID_INTEGER";
        if ((y > 0 && x > (std::numeric_limits<std::int64_t>::max)() - y) ||
            (y < 0 && x < (std::numeric_limits<std::int64_t>::min)() - y))
            return "ERROR|INTEGER_OVERFLOW";
        result = "OK|" + std::to_string(x + y);
    } else if (command == "REVERSE") {
        std::string rest;
        std::getline(in, rest);
        if (!rest.empty() && rest.front() == ' ') rest.erase(0, 1);
        result = "OK|" + reverseUtf8(rest);
    } else if (command == "STATS") {
        result = "OK|logical=" + std::to_string(stats.logicalRequests) +
            ";duplicates=" + std::to_string(stats.duplicates) +
            ";malformed=" + std::to_string(stats.malformed) +
            ";sent=" + std::to_string(stats.sent) +
            ";simulatedDrops=" + std::to_string(stats.simulatedDrops);
    } else {
        return "ERROR|UNKNOWN_COMMAND";
    }
    return result;
}

int main(int argc, char* argv[]) {
    std::string host = "127.0.0.1";
    unsigned short port = 20104;
    int dropEvery = 0;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        if (a == "--host" && i + 1 < argc) host = argv[++i];
        else if (a == "--port" && i + 1 < argc) {
            if (!net::parsePort(argv[++i], port)) { std::cerr << "Invalid --port\n"; return 2; }
        } else if (a == "--drop-every" && i + 1 < argc) {
            dropEvery = std::atoi(argv[++i]);
            if (dropEvery < 0) { std::cerr << "Invalid --drop-every\n"; return 2; }
        } else if (a == "--help") {
            std::cout << "server [--host 127.0.0.1] [--port 20104] [--drop-every N]\n";
            return 0;
        } else { std::cerr << "Unknown argument: " << a << "\n"; return 2; }
    }

    net::WinsockSession winsock;
    if (!winsock.ok()) return 1;
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        int e = WSAGetLastError();
        net::logLine("SERVER", "ERROR function=socket code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
        return 1;
    }
    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &local.sin_addr) != 1) {
        std::cerr << "Invalid IPv4 address: " << host << "\n";
        closesocket(sock); return 2;
    }
    if (bind(sock, reinterpret_cast<sockaddr*>(&local), sizeof(local)) == SOCKET_ERROR) {
        int e = WSAGetLastError();
        net::logLine("SERVER", "ERROR function=bind code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
        closesocket(sock); return 1;
    }

    std::deque<CacheEntry> cache;
    std::unordered_map<std::string, std::string> cacheMap;
    Stats stats;
    std::uint64_t responseOrdinal = 0;
    net::logLine("SERVER", "START host=" + host + " port=" + std::to_string(port) +
                 " cache=100 dropEvery=" + std::to_string(dropEvery));
    bool running = true;
    while (running) {
        char buffer[protocol::MAX_DATAGRAM_PAYLOAD + 1]{};
        sockaddr_in peer{};
        int peerLen = sizeof(peer);
        int n = recvfrom(sock, buffer, protocol::MAX_DATAGRAM_PAYLOAD + 1, 0,
                         reinterpret_cast<sockaddr*>(&peer), &peerLen);
        if (n == SOCKET_ERROR) {
            int e = WSAGetLastError();
            net::logLine("SERVER", "ERROR function=recvfrom code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
            if (e == WSAEINTR) continue;
            break;
        }
        stats.bytesIn += static_cast<std::uint64_t>(n);
        char ip[INET_ADDRSTRLEN]{};
        inet_ntop(AF_INET, &peer.sin_addr, ip, sizeof(ip));
        const unsigned peerPort = ntohs(peer.sin_port);

        protocol::Message req;
        std::string error;
        if (n > static_cast<int>(protocol::MAX_DATAGRAM_PAYLOAD) ||
            !protocol::decode(buffer, static_cast<std::size_t>(n), req, error)) {
            ++stats.malformed;
            protocol::Message bad{protocol::VERSION, "RESPONSE", "invalid", "server", "ERROR|" +
                (n > static_cast<int>(protocol::MAX_DATAGRAM_PAYLOAD) ? std::string("DATAGRAM_TOO_LARGE") : error)};
            std::string out = protocol::encode(bad);
            sendto(sock, out.data(), static_cast<int>(out.size()), 0, reinterpret_cast<sockaddr*>(&peer), peerLen);
            net::logLine("SERVER", "MALFORMED from=" + std::string(ip) + ":" + std::to_string(peerPort) + " reason=" + error);
            continue;
        }
        if (!protocol::isValidRequestId(req.requestId) || !protocol::isValidClientId(req.clientId)) {
            ++stats.malformed;
            protocol::Message bad{protocol::VERSION, "RESPONSE", req.requestId, req.clientId, "ERROR|INVALID_IDENTIFIER"};
            std::string out = protocol::encode(bad);
            sendto(sock, out.data(), static_cast<int>(out.size()), 0, reinterpret_cast<sockaddr*>(&peer), peerLen);
            continue;
        }

        const std::string key = makeKey(req);
        std::string responsePayload;
        auto found = cacheMap.find(key);
        if (found != cacheMap.end()) {
            ++stats.duplicates;
            responsePayload = found->second;
            net::logLine("SERVER", "DUPLICATE client=" + req.clientId + " requestId=" + req.requestId);
        } else {
            ++stats.logicalRequests;
            responsePayload = processCommand(req, stats);
            cache.push_back({key, responsePayload});
            cacheMap[key] = responsePayload;
            if (cache.size() > 100) {
                cacheMap.erase(cache.front().key);
                cache.pop_front();
            }
            net::logLine("SERVER", "REQUEST client=" + req.clientId + " requestId=" + req.requestId +
                         " command=" + req.payload.substr(0, req.payload.find(' ')));
        }

        protocol::Message response{protocol::VERSION, "RESPONSE", req.requestId, req.clientId, responsePayload};
        std::string out = protocol::encode(response);
        ++responseOrdinal;
        if (dropEvery > 0 && responseOrdinal % static_cast<std::uint64_t>(dropEvery) == 0) {
            ++stats.simulatedDrops;
            net::logLine("SERVER", "SIMULATED_DROP client=" + req.clientId + " requestId=" + req.requestId);
            continue;
        }
        int sent = sendto(sock, out.data(), static_cast<int>(out.size()), 0,
                          reinterpret_cast<sockaddr*>(&peer), peerLen);
        if (sent == SOCKET_ERROR) {
            int e = WSAGetLastError();
            net::logLine("SERVER", "ERROR function=sendto code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
        } else {
            ++stats.sent;
            stats.bytesOut += static_cast<std::uint64_t>(sent);
            net::logLine("SERVER", "SEND client=" + req.clientId + " requestId=" + req.requestId +
                         " bytes=" + std::to_string(sent) + " to=" + ip + ":" + std::to_string(peerPort));
        }
    }
    shutdown(sock, SD_BOTH);
    closesocket(sock);
    net::logLine("SERVER", "STOP logical=" + std::to_string(stats.logicalRequests) +
                 " duplicates=" + std::to_string(stats.duplicates) +
                 " bytesIn=" + std::to_string(stats.bytesIn) + " bytesOut=" + std::to_string(stats.bytesOut));
    return 0;
}
