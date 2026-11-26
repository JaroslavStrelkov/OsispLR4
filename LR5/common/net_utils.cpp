#include "net_utils.h"
#include <windows.h>
#include <iostream>
#include <iomanip>
#include <chrono>
#include <ctime>
#include <sstream>
#include <mutex>
#include <cstdlib>

namespace {
std::mutex logMutex;
}

namespace net {
WinsockSession::WinsockSession() {
    WSADATA data{};
    int rc = WSAStartup(MAKEWORD(2, 2), &data);
    if (rc != 0) {
        std::cerr << "WSAStartup() failed, code=" << rc << " (" << wsaErrorText(rc) << ")\n";
        return;
    }
    if (LOBYTE(data.wVersion) != 2 || HIBYTE(data.wVersion) != 2) {
        std::cerr << "Winsock 2.2 is not available\n";
        WSACleanup();
        return;
    }
    ok_ = true;
}
WinsockSession::~WinsockSession() {
    if (ok_) WSACleanup();
}

std::string wsaErrorText(int code) {
    char* buffer = nullptr;
    DWORD flags = FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                  FORMAT_MESSAGE_IGNORE_INSERTS;
    DWORD n = FormatMessageA(flags, nullptr, static_cast<DWORD>(code), 0,
                             reinterpret_cast<LPSTR>(&buffer), 0, nullptr);
    std::string result = n && buffer ? std::string(buffer, n) : "Unknown Winsock error";
    if (buffer) LocalFree(buffer);
    while (!result.empty() && (result.back() == '\r' || result.back() == '\n' || result.back() == ' '))
        result.pop_back();
    return result;
}

void logLine(const std::string& role, const std::string& message) {
    using namespace std::chrono;
    auto now = system_clock::now();
    auto ms = duration_cast<milliseconds>(now.time_since_epoch()) % 1000;
    std::time_t t = system_clock::to_time_t(now);
    std::tm tm{};
    localtime_s(&tm, &t);
    std::lock_guard<std::mutex> lock(logMutex);
    std::cout << '[' << std::put_time(&tm, "%H:%M:%S") << '.'
              << std::setw(3) << std::setfill('0') << ms.count()
              << "] " << role << ' ' << message << std::endl;
}

bool parsePort(const std::string& text, unsigned short& port) {
    try {
        std::size_t used = 0;
        unsigned long value = std::stoul(text, &used);
        if (used != text.size() || value < 1 || value > 65535) return false;
        port = static_cast<unsigned short>(value);
        return true;
    } catch (...) { return false; }
}
}
