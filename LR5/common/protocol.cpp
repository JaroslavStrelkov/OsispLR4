#include "protocol.h"
#include <sstream>
#include <cctype>

namespace protocol {
std::string escapeField(const std::string& value) {
    std::string out;
    out.reserve(value.size());
    for (unsigned char c : value) {
        if (c == '%' || c == '|' || c == '\n' || c == '\r') {
            const char* hex = "0123456789ABCDEF";
            out.push_back('%');
            out.push_back(hex[c >> 4]);
            out.push_back(hex[c & 15]);
        } else {
            out.push_back(static_cast<char>(c));
        }
    }
    return out;
}

bool unescapeField(const std::string& value, std::string& output) {
    output.clear();
    for (std::size_t i = 0; i < value.size(); ++i) {
        if (value[i] != '%') {
            output.push_back(value[i]);
            continue;
        }
        if (i + 2 >= value.size()) return false;
        auto hexValue = [](char c) -> int {
            if (c >= '0' && c <= '9') return c - '0';
            if (c >= 'A' && c <= 'F') return c - 'A' + 10;
            if (c >= 'a' && c <= 'f') return c - 'a' + 10;
            return -1;
        };
        int hi = hexValue(value[i + 1]), lo = hexValue(value[i + 2]);
        if (hi < 0 || lo < 0) return false;
        output.push_back(static_cast<char>((hi << 4) | lo));
        i += 2;
    }
    return true;
}

std::string encode(const Message& m) {
    return m.version + "|" + m.type + "|" + escapeField(m.requestId) + "|" +
           escapeField(m.clientId) + "|" + escapeField(m.payload);
}

bool decode(const char* data, std::size_t size, Message& m, std::string& error) {
    if (!data || size == 0 || size > MAX_DATAGRAM_PAYLOAD) {
        error = "INVALID_DATAGRAM_SIZE";
        return false;
    }
    std::string s(data, size);
    std::vector<std::string> parts;
    std::size_t start = 0;
    for (;;) {
        std::size_t pos = s.find('|', start);
        if (pos == std::string::npos) {
            parts.push_back(s.substr(start));
            break;
        }
        parts.push_back(s.substr(start, pos - start));
        start = pos + 1;
        if (parts.size() > 4) break;
    }
    if (parts.size() != 5) {
        error = "INVALID_FIELD_COUNT";
        return false;
    }
    if (parts[0] != VERSION) {
        error = "UNSUPPORTED_VERSION";
        return false;
    }
    if (parts[1].empty() || parts[1].size() > 20) {
        error = "INVALID_MESSAGE_TYPE";
        return false;
    }
    m.version = parts[0];
    m.type = parts[1];
    if (!unescapeField(parts[2], m.requestId) ||
        !unescapeField(parts[3], m.clientId) ||
        !unescapeField(parts[4], m.payload)) {
        error = "INVALID_ESCAPE";
        return false;
    }
    if (m.requestId.size() > 64 || m.clientId.size() > 64 ||
        m.payload.size() > MAX_FIELD_SIZE) {
        error = "FIELD_TOO_LARGE";
        return false;
    }
    return true;
}

bool isValidRequestId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id)
        if (!(std::isalnum(c) || c == '-' || c == '_' || c == '.')) return false;
    return true;
}

bool isValidClientId(const std::string& id) {
    if (id.empty() || id.size() > 64) return false;
    for (unsigned char c : id)
        if (!(std::isalnum(c) || c == '-' || c == '_')) return false;
    return true;
}
}
