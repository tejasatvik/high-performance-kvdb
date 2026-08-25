#include "protocol/resp_serializer.h"

#include <sstream>

namespace kvdb {
namespace protocol {

std::string RespSerializer::serialize(const RespValue& value) {
    switch (value.type) {
        case RespType::SimpleString:
            return simple_string(value.str_val);
        case RespType::Error:
            return error(value.str_val);
        case RespType::Integer:
            return integer(value.int_val);
        case RespType::BulkString:
            return bulk_string(value.str_val);
        case RespType::Array:
            return array(value.array_val);
        case RespType::Null:
            return null_bulk_string();
        default:
            return null_bulk_string();
    }
}

std::string RespSerializer::ok() {
    return "+OK\r\n";
}

std::string RespSerializer::pong() {
    return "+PONG\r\n";
}

std::string RespSerializer::simple_string(const std::string& s) {
    std::string result;
    result.reserve(1 + s.size() + 2);
    result += '+';
    result += s;
    result += CRLF;
    return result;
}

std::string RespSerializer::error(const std::string& msg) {
    std::string result;
    result.reserve(1 + msg.size() + 2);
    result += '-';
    result += msg;
    result += CRLF;
    return result;
}

std::string RespSerializer::integer(int64_t val) {
    std::string result;
    result += ':';
    result += std::to_string(val);
    result += CRLF;
    return result;
}

std::string RespSerializer::bulk_string(const std::string& s) {
    std::string result;
    result += '$';
    result += std::to_string(s.size());
    result += CRLF;
    result += s;
    result += CRLF;
    return result;
}

std::string RespSerializer::null_bulk_string() {
    return "$-1\r\n";
}

std::string RespSerializer::null_array() {
    return "*-1\r\n";
}

std::string RespSerializer::array(const std::vector<RespValue>& elements) {
    std::string result;
    result += '*';
    result += std::to_string(elements.size());
    result += CRLF;
    for (const auto& elem : elements) {
        result += serialize(elem);
    }
    return result;
}

std::string RespSerializer::string_array(const std::vector<std::string>& strings) {
    std::string result;
    result += '*';
    result += std::to_string(strings.size());
    result += CRLF;
    for (const auto& s : strings) {
        result += bulk_string(s);
    }
    return result;
}

}  // namespace protocol
}  // namespace kvdb
