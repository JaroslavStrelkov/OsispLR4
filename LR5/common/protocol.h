#pragma once
#include <cstdint>
#include <string>
#include <vector>

namespace protocol {
constexpr std::size_t MAX_DATAGRAM_PAYLOAD = 1200;
constexpr std::size_t MAX_FIELD_SIZE = 900;
constexpr const char* VERSION = "V1";

struct Message {
    std::string version;
    std::string type;
    std::string requestId;
    std::string clientId;
    std::string payload;
};

std::string escapeField(const std::string& value);
bool unescapeField(const std::string& value, std::string& output);
std::string encode(const Message& message);
bool decode(const char* data, std::size_t size, Message& message, std::string& error);
bool isValidRequestId(const std::string& id);
bool isValidClientId(const std::string& id);
}
