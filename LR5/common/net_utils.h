#pragma once
#include <string>
#include <winsock2.h>

namespace net {
class WinsockSession {
public:
    WinsockSession();
    ~WinsockSession();
    WinsockSession(const WinsockSession&) = delete;
    WinsockSession& operator=(const WinsockSession&) = delete;
    bool ok() const { return ok_; }
private:
    bool ok_ = false;
};

std::string wsaErrorText(int code);
void logLine(const std::string& role, const std::string& message);
bool parsePort(const std::string& text, unsigned short& port);
}
