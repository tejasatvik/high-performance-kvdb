#pragma once

#include "protocol/resp_parser.h"

#include <string>
#include <vector>

namespace kvdb {
namespace protocol {

// ============================================================================
// RESP Serializer - Converts RespValue objects to RESP wire format
// ============================================================================

class RespSerializer {
public:
    /// Serialize a RespValue to RESP wire format
    static std::string serialize(const RespValue& value);

    // Convenience serializers
    static std::string ok();
    static std::string pong();
    static std::string simple_string(const std::string& s);
    static std::string error(const std::string& msg);
    static std::string integer(int64_t val);
    static std::string bulk_string(const std::string& s);
    static std::string null_bulk_string();
    static std::string null_array();

    /// Serialize an array of RespValue objects
    static std::string array(const std::vector<RespValue>& elements);

    /// Serialize a vector of strings as a RESP array of bulk strings
    static std::string string_array(const std::vector<std::string>& strings);

private:
    static constexpr const char* CRLF = "\r\n";
};

}  // namespace protocol
}  // namespace kvdb
