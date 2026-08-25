#include "protocol/resp_parser.h"

#include <algorithm>
#include <cstring>

namespace kvdb {
namespace protocol {

// ============================================================================
// RespValue Factory Methods
// ============================================================================

RespValue RespValue::simple_string(const std::string& s) {
    RespValue v(RespType::SimpleString);
    v.str_val = s;
    return v;
}

RespValue RespValue::error(const std::string& s) {
    RespValue v(RespType::Error);
    v.str_val = s;
    return v;
}

RespValue RespValue::integer(int64_t i) {
    RespValue v(RespType::Integer);
    v.int_val = i;
    return v;
}

RespValue RespValue::bulk_string(const std::string& s) {
    RespValue v(RespType::BulkString);
    v.str_val = s;
    return v;
}

RespValue RespValue::null() {
    return RespValue(RespType::Null);
}

RespValue RespValue::array(RespArray arr) {
    RespValue v(RespType::Array);
    v.array_val = std::move(arr);
    return v;
}

// ============================================================================
// ParseResult Factory Methods
// ============================================================================

ParseResult ParseResult::ok(RespValue val, size_t consumed) {
    ParseResult r;
    r.status = ParseStatus::OK;
    r.value = std::move(val);
    r.bytes_consumed = consumed;
    return r;
}

ParseResult ParseResult::incomplete() {
    ParseResult r;
    r.status = ParseStatus::INCOMPLETE;
    return r;
}

ParseResult ParseResult::error(const std::string& msg) {
    ParseResult r;
    r.status = ParseStatus::ERROR;
    r.error_msg = msg;
    return r;
}

// ============================================================================
// RespParser Implementation
// ============================================================================

ssize_t RespParser::find_crlf(const char* data, size_t len, size_t offset) {
    for (size_t i = offset; i + 1 < len; ++i) {
        if (data[i] == '\r' && data[i + 1] == '\n') {
            return static_cast<ssize_t>(i);
        }
    }
    return -1;
}

ParseResult RespParser::parse(const char* data, size_t len) {
    if (len == 0) {
        return ParseResult::incomplete();
    }

    switch (data[0]) {
        case '+': return parse_simple_string(data, len);
        case '-': return parse_error(data, len);
        case ':': return parse_integer(data, len);
        case '$': return parse_bulk_string(data, len);
        case '*': return parse_array(data, len);
        default:
            // Try inline command parsing
            return parse_inline(data, len);
    }
}

ParseResult RespParser::parse_inline(const char* data, size_t len) {
    // Inline commands are space-separated and terminated by \r\n or \n
    ssize_t newline_pos = -1;
    for (size_t i = 0; i < len; ++i) {
        if (data[i] == '\n') {
            newline_pos = static_cast<ssize_t>(i);
            break;
        }
    }

    if (newline_pos < 0) {
        return ParseResult::incomplete();
    }

    // Determine the end of content (strip \r if present)
    size_t end = static_cast<size_t>(newline_pos);
    if (end > 0 && data[end - 1] == '\r') {
        --end;
    }

    std::string line(data, end);
    size_t consumed = static_cast<size_t>(newline_pos) + 1;

    // Split by spaces
    RespArray parts;
    size_t pos = 0;
    while (pos < line.size()) {
        // Skip whitespace
        while (pos < line.size() && line[pos] == ' ') ++pos;
        if (pos >= line.size()) break;

        size_t start = pos;
        // Handle quoted strings
        if (line[pos] == '"') {
            ++start;
            ++pos;
            while (pos < line.size() && line[pos] != '"') ++pos;
            parts.push_back(RespValue::bulk_string(line.substr(start, pos - start)));
            if (pos < line.size()) ++pos; // skip closing quote
        } else {
            while (pos < line.size() && line[pos] != ' ') ++pos;
            parts.push_back(RespValue::bulk_string(line.substr(start, pos - start)));
        }
    }

    if (parts.empty()) {
        return ParseResult::incomplete();
    }

    return ParseResult::ok(RespValue::array(std::move(parts)), consumed);
}

ParseResult RespParser::parse_simple_string(const char* data, size_t len) {
    ssize_t crlf = find_crlf(data, len, 1);
    if (crlf < 0) return ParseResult::incomplete();

    std::string str(data + 1, static_cast<size_t>(crlf) - 1);
    size_t consumed = static_cast<size_t>(crlf) + 2;
    return ParseResult::ok(RespValue::simple_string(str), consumed);
}

ParseResult RespParser::parse_error(const char* data, size_t len) {
    ssize_t crlf = find_crlf(data, len, 1);
    if (crlf < 0) return ParseResult::incomplete();

    std::string str(data + 1, static_cast<size_t>(crlf) - 1);
    size_t consumed = static_cast<size_t>(crlf) + 2;
    return ParseResult::ok(RespValue::error(str), consumed);
}

ParseResult RespParser::parse_integer(const char* data, size_t len) {
    ssize_t crlf = find_crlf(data, len, 1);
    if (crlf < 0) return ParseResult::incomplete();

    std::string num_str(data + 1, static_cast<size_t>(crlf) - 1);
    size_t consumed = static_cast<size_t>(crlf) + 2;

    try {
        int64_t val = std::stoll(num_str);
        return ParseResult::ok(RespValue::integer(val), consumed);
    } catch (...) {
        return ParseResult::error("Invalid integer: " + num_str);
    }
}

ParseResult RespParser::parse_bulk_string(const char* data, size_t len) {
    ssize_t crlf = find_crlf(data, len, 1);
    if (crlf < 0) return ParseResult::incomplete();

    std::string len_str(data + 1, static_cast<size_t>(crlf) - 1);
    int64_t str_len;
    try {
        str_len = std::stoll(len_str);
    } catch (...) {
        return ParseResult::error("Invalid bulk string length: " + len_str);
    }

    // Null bulk string
    if (str_len < 0) {
        size_t consumed = static_cast<size_t>(crlf) + 2;
        return ParseResult::ok(RespValue::null(), consumed);
    }

    size_t header_end = static_cast<size_t>(crlf) + 2;
    size_t total_needed = header_end + static_cast<size_t>(str_len) + 2; // +2 for trailing CRLF

    if (len < total_needed) {
        return ParseResult::incomplete();
    }

    // Verify trailing CRLF
    if (data[total_needed - 2] != '\r' || data[total_needed - 1] != '\n') {
        return ParseResult::error("Missing CRLF after bulk string data");
    }

    std::string str(data + header_end, static_cast<size_t>(str_len));
    return ParseResult::ok(RespValue::bulk_string(str), total_needed);
}

ParseResult RespParser::parse_array(const char* data, size_t len) {
    ssize_t crlf = find_crlf(data, len, 1);
    if (crlf < 0) return ParseResult::incomplete();

    std::string count_str(data + 1, static_cast<size_t>(crlf) - 1);
    int64_t count;
    try {
        count = std::stoll(count_str);
    } catch (...) {
        return ParseResult::error("Invalid array count: " + count_str);
    }

    // Null array
    if (count < 0) {
        size_t consumed = static_cast<size_t>(crlf) + 2;
        return ParseResult::ok(RespValue::null(), consumed);
    }

    size_t offset = static_cast<size_t>(crlf) + 2;
    RespArray elements;
    elements.reserve(static_cast<size_t>(count));

    for (int64_t i = 0; i < count; ++i) {
        if (offset >= len) {
            return ParseResult::incomplete();
        }

        ParseResult elem_result = parse(data + offset, len - offset);
        if (elem_result.status != ParseStatus::OK) {
            return elem_result; // Propagate INCOMPLETE or ERROR
        }

        elements.push_back(std::move(elem_result.value));
        offset += elem_result.bytes_consumed;
    }

    return ParseResult::ok(RespValue::array(std::move(elements)), offset);
}

}  // namespace protocol
}  // namespace kvdb
