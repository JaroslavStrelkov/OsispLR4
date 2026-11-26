#include "protocol.h"
#include "net_utils.h"
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <iostream>
#include <fstream>
#include <sstream>
#include <iomanip>
#include <string>
#include <vector>
#include <cstdint>
#include <cstdlib>

static double elapsedMs(LARGE_INTEGER a, LARGE_INTEGER b, LARGE_INTEGER frequency) {
    return 1000.0 * static_cast<double>(b.QuadPart - a.QuadPart) /
           static_cast<double>(frequency.QuadPart);
}
static std::string makeRequestId(const std::string& client, std::uint64_t sequence) {
    return client + "-" + std::to_string(sequence);
}
static std::string commandFor(std::uint64_t i, const std::string& fixedCommand,
                              const std::string& fixedPayload) {
    if (!fixedCommand.empty()) return fixedCommand + (fixedPayload.empty() ? "" : " " + fixedPayload);
    switch (i % 5) {
        case 0: return "TIME";
        case 1: return "ECHO lab05-" + std::to_string(i);
        case 2: return "ADD " + std::to_string(i) + " 104";
        case 3: return "REVERSE network-" + std::to_string(i);
        default: return "STATS";
    }
}
int main(int argc, char* argv[]) {
    std::string host = "127.0.0.1", clientId = "104-1", fixedCommand, fixedPayload, csvPath = "client_results.csv";
    unsigned short port = 20104;
    int timeoutMs = 200, retries = 2;
    std::uint64_t count = 1;
    bool help = false;
    for (int i = 1; i < argc; ++i) {
        std::string a = argv[i];
        auto need = [&](const char* name) -> std::string {
            if (i + 1 >= argc) { std::cerr << "Missing value for " << name << "\n"; std::exit(2); }
            return argv[++i];
        };
        if (a == "--host") host = need("--host");
        else if (a == "--port") { if (!net::parsePort(need("--port"), port)) { std::cerr << "Invalid port\n"; return 2; } }
        else if (a == "--id") clientId = need("--id");
        else if (a == "--count") { try { count = std::stoull(need("--count")); } catch (...) { return 2; } }
        else if (a == "--timeout-ms") { timeoutMs = std::atoi(need("--timeout-ms").c_str()); }
        else if (a == "--retries") { retries = std::atoi(need("--retries").c_str()); }
        else if (a == "--command") fixedCommand = need("--command");
        else if (a == "--payload") fixedPayload = need("--payload");
        else if (a == "--csv") csvPath = need("--csv");
        else if (a == "--help") help = true;
        else { std::cerr << "Unknown argument: " << a << "\n"; return 2; }
    }
    if (help) {
        std::cout << "client [--host 127.0.0.1] [--port 20104] [--id 104-1] [--count N]\n"
                     "       [--timeout-ms 200] [--retries 2] [--command TIME|ECHO|ADD|REVERSE|STATS]\n"
                     "       [--payload TEXT] [--csv client_results.csv]\n";
        return 0;
    }
    if (timeoutMs <= 0 || retries < 0 || retries > 2 || count == 0 ||
        !protocol::isValidClientId(clientId)) {
        std::cerr << "Invalid arguments (retries must be 0..2; id: letters/digits/_/-)\n";
        return 2;
    }
    net::WinsockSession winsock;
    if (!winsock.ok()) return 1;
    SOCKET sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sock == INVALID_SOCKET) {
        int e = WSAGetLastError();
        net::logLine("CLIENT", "ERROR function=socket code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
        return 1;
    }
    sockaddr_in server{};
    server.sin_family = AF_INET;
    server.sin_port = htons(port);
    if (inet_pton(AF_INET, host.c_str(), &server.sin_addr) != 1) {
        std::cerr << "Invalid IPv4 address\n"; closesocket(sock); return 2;
    }
    LARGE_INTEGER freq{};
    QueryPerformanceFrequency(&freq);

    std::ofstream csv(csvPath, std::ios::out | std::ios::trunc);
    if (!csv) { std::cerr << "Cannot open CSV: " << csvPath << "\n"; closesocket(sock); return 1; }
    csv << "client_id,sequence,request_id,command,attempts,status,rtt_ms,request_bytes,response_bytes\n";

    std::uint64_t success = 0, failures = 0, sentBytes = 0, receivedBytes = 0, attemptsTotal = 0;
    LARGE_INTEGER totalStart{}, totalEnd{};
    QueryPerformanceCounter(&totalStart);
    net::logLine("CLIENT", "START id=" + clientId + " server=" + host + ":" + std::to_string(port) +
                 " count=" + std::to_string(count) + " timeoutMs=" + std::to_string(timeoutMs) +
                 " retries=" + std::to_string(retries));

    for (std::uint64_t i = 1; i <= count; ++i) {
        std::string requestId = makeRequestId(clientId, i);
        std::string command = commandFor(i - 1, fixedCommand, fixedPayload);
        protocol::Message request{protocol::VERSION, "REQUEST", requestId, clientId, command};
        std::string wire = protocol::encode(request);
        if (wire.size() > protocol::MAX_DATAGRAM_PAYLOAD) {
            ++failures; csv << clientId << ',' << i << ',' << requestId << ',' << command
                            << ",0,REQUEST_TOO_LARGE,0,0,0\n"; continue;
        }
        bool gotResponse = false;
        std::string status = "TIMEOUT";
        double rtt = 0.0;
        int responseSize = 0;
        int attempts = 0;
        for (int attempt = 0; attempt <= retries; ++attempt) {
            ++attempts; ++attemptsTotal;
            LARGE_INTEGER t0{}, t1{};
            QueryPerformanceCounter(&t0);
            int n = sendto(sock, wire.data(), static_cast<int>(wire.size()), 0,
                           reinterpret_cast<sockaddr*>(&server), sizeof(server));
            if (n == SOCKET_ERROR) {
                int e = WSAGetLastError();
                status = "SEND_ERROR_" + std::to_string(e);
                net::logLine("CLIENT", "ERROR function=sendto code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
                break;
            }
            sentBytes += static_cast<std::uint64_t>(n);
            fd_set readSet;
            FD_ZERO(&readSet); FD_SET(sock, &readSet);
            timeval tv{};
            tv.tv_sec = timeoutMs / 1000;
            tv.tv_usec = (timeoutMs % 1000) * 1000;
            int ready = select(0, &readSet, nullptr, nullptr, &tv);
            if (ready == SOCKET_ERROR) {
                int e = WSAGetLastError();
                status = "SELECT_ERROR_" + std::to_string(e);
                net::logLine("CLIENT", "ERROR function=select code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
                break;
            }
            if (ready == 0) {
                status = "TIMEOUT";
                net::logLine("CLIENT", "TIMEOUT requestId=" + requestId + " attempt=" + std::to_string(attempt + 1));
                continue;
            }
            char buffer[protocol::MAX_DATAGRAM_PAYLOAD + 1]{};
            sockaddr_in from{};
            int fromLen = sizeof(from);
            int received = recvfrom(sock, buffer, protocol::MAX_DATAGRAM_PAYLOAD + 1, 0,
                                    reinterpret_cast<sockaddr*>(&from), &fromLen);
            QueryPerformanceCounter(&t1);
            if (received == SOCKET_ERROR) {
                int e = WSAGetLastError();
                status = "RECV_ERROR_" + std::to_string(e);
                net::logLine("CLIENT", "ERROR function=recvfrom code=" + std::to_string(e) + " text=" + net::wsaErrorText(e));
                break;
            }
            if (from.sin_addr.s_addr != server.sin_addr.s_addr || from.sin_port != server.sin_port) {
                status = "UNEXPECTED_SENDER";
                continue;
            }
            receivedBytes += static_cast<std::uint64_t>(received);
            responseSize = received;
            protocol::Message response;
            std::string decodeError;
            if (!protocol::decode(buffer, static_cast<std::size_t>(received), response, decodeError) ||
                response.type != "RESPONSE" || response.requestId != requestId ||
                response.clientId != clientId) {
                status = "INVALID_RESPONSE";
                continue;
            }
            rtt = elapsedMs(t0, t1, freq);
            status = response.payload;
            gotResponse = true;
            net::logLine("CLIENT", "RESPONSE requestId=" + requestId + " result=" + response.payload +
                         " rttMs=" + std::to_string(rtt));
            break;
        }
        if (gotResponse) ++success; else ++failures;
        csv << clientId << ',' << i << ',' << requestId << ',' << '"' << command << '"' << ','
            << attempts << ',' << '"' << status << '"' << ',' << std::fixed << std::setprecision(3) << rtt
            << ',' << wire.size() << ',' << (gotResponse ? 1 : 0) << "\n";
    }
    QueryPerformanceCounter(&totalEnd);
    double totalMs = elapsedMs(totalStart, totalEnd, freq);
    csv.close();
    net::logLine("CLIENT", "SUMMARY success=" + std::to_string(success) + " failures=" +
        std::to_string(failures) + " attempts=" + std::to_string(attemptsTotal) +
        " sentBytes=" + std::to_string(sentBytes) + " receivedBytes=" +
        std::to_string(receivedBytes) + " totalMs=" + std::to_string(totalMs) +
        " csv=" + csvPath);
    shutdown(sock, SD_BOTH);
    closesocket(sock);
    return failures == 0 ? 0 : 3;
}
