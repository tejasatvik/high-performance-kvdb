#pragma once

#include <cstdint>
#include <string>
#include <variant>
#include <vector>

namespace kvdb {
namespace protocol {

// ============================================================================
// RESP Value Types
// ============================================================================

enum class RespType {
    SimpleString,  // +OK\r\n
    Error,         // -ERR message\r\n
    Integer,       // :1000\r\n
    BulkString,    // $6\r\nfoobar\r\n
    Array,         // *2\r\n...
    Null           // $-1\r\n or *-1\r\n
};

struct RespValue;

using RespArray = std::vector<RespValue>;

struct RespValue {
    RespType type;
    std::string str_val;     // For SimpleString, Error, BulkString
    int64_t int_val = 0;     // For Integer
    RespArray array_val;     // For Array

    RespValue() : type(RespType::Null) {}
    explicit RespValue(RespType t) : type(t) {}

    // Convenience constructors
    static RespValue simple_string(const std::string& s);
    static RespValue error(const std::string& s);
    static RespValue integer(int64_t i);
    static RespValue bulk_string(const std::string& s);
    static RespValue null();
    static RespValue array(RespArray arr);

    bool is_null() const { return type == RespType::Null; }
    bool is_error() const { return type == RespType::Error; }

    // Get string representation (works for SimpleString, Error, BulkString)
    const std::string& as_string() const { return str_val; }
    int64_t as_integer() const { return int_val; }
    const RespArray& as_array() const { return array_val; }
};

// ============================================================================
// Parse Result
// ============================================================================

enum class ParseStatus {
    OK,         // Successfully parsed a complete value
    INCOMPLETE, // Need more data
    ERROR       // Malformed input
};

struct ParseResult {
    ParseStatus status;
    RespValue value;
    size_t bytes_consumed = 0;
    std::string error_msg;

    static ParseResult ok(RespValue val, size_t consumed);
    static ParseResult incomplete();
    static ParseResult error(const std::string& msg);
};

// ============================================================================
// RESP Parser
// ============================================================================

class RespParser {
public:
    RespParser() = default;

    /// Parse a single RESP value from the buffer.
    /// Returns the parse result including how many bytes were consumed.
    ParseResult parse(const char* data, size_t len);

    /// Parse an inline command (space-separated, newline-terminated).
    /// Used for raw telnet/TCP connections.
    ParseResult parse_inline(const char* data, size_t len);

private:
    ParseResult parse_simple_string(const char* data, size_t len);
    ParseResult parse_error(const char* data, size_t len);
    ParseResult parse_integer(const char* data, size_t len);
    ParseResult parse_bulk_string(const char* data, size_t len);
    ParseResult parse_array(const char* data, size_t len);

    /// Find \r\n in the buffer starting from offset.
    /// Returns the index of \r, or -1 if not found.
    static ssize_t find_crlf(const char* data, size_t len, size_t offset = 0);
};

}  // namespace protocol
}  // namespace kvdb
