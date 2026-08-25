#include "test_framework.h"
#include "protocol/resp_parser.h"
#include "protocol/resp_serializer.h"

#include <cstring>
#include <string>

using namespace kvdb::protocol;

// ============================================================================
// RESP Parser Tests
// ============================================================================

TEST(simple_string) {
    RespParser parser;
    std::string input = "+OK\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::SimpleString);
    ASSERT_EQ(result.value.as_string(), "OK");
    ASSERT_EQ(result.bytes_consumed, 5u);
}

TEST(error) {
    RespParser parser;
    std::string input = "-ERR unknown command\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Error);
    ASSERT_EQ(result.value.as_string(), "ERR unknown command");
}

TEST(integer) {
    RespParser parser;
    std::string input = ":42\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Integer);
    ASSERT_EQ(result.value.as_integer(), 42);
}

TEST(negative_integer) {
    RespParser parser;
    std::string input = ":-100\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.as_integer(), -100);
}

TEST(bulk_string) {
    RespParser parser;
    std::string input = "$6\r\nfoobar\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::BulkString);
    ASSERT_EQ(result.value.as_string(), "foobar");
}

TEST(empty_bulk_string) {
    RespParser parser;
    std::string input = "$0\r\n\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::BulkString);
    ASSERT_EQ(result.value.as_string(), "");
}

TEST(null_bulk_string) {
    RespParser parser;
    std::string input = "$-1\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_TRUE(result.value.is_null());
}

TEST(array) {
    RespParser parser;
    std::string input = "*2\r\n$3\r\nfoo\r\n$3\r\nbar\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Array);
    ASSERT_EQ(result.value.as_array().size(), 2u);
    ASSERT_EQ(result.value.as_array()[0].as_string(), "foo");
    ASSERT_EQ(result.value.as_array()[1].as_string(), "bar");
}

TEST(empty_array) {
    RespParser parser;
    std::string input = "*0\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Array);
    ASSERT_EQ(result.value.as_array().size(), 0u);
}

TEST(null_array) {
    RespParser parser;
    std::string input = "*-1\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_TRUE(result.value.is_null());
}

TEST(nested_array) {
    RespParser parser;
    std::string input = "*2\r\n*2\r\n:1\r\n:2\r\n*2\r\n:3\r\n:4\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Array);
    ASSERT_EQ(result.value.as_array().size(), 2u);
    ASSERT_EQ(result.value.as_array()[0].as_array()[0].as_integer(), 1);
    ASSERT_EQ(result.value.as_array()[1].as_array()[1].as_integer(), 4);
}

TEST(set_command) {
    RespParser parser;
    std::string input = "*3\r\n$3\r\nSET\r\n$5\r\nmykey\r\n$7\r\nmyvalue\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Array);
    ASSERT_EQ(result.value.as_array().size(), 3u);
    ASSERT_EQ(result.value.as_array()[0].as_string(), "SET");
    ASSERT_EQ(result.value.as_array()[1].as_string(), "mykey");
    ASSERT_EQ(result.value.as_array()[2].as_string(), "myvalue");
}

TEST(incomplete_simple_string) {
    RespParser parser;
    std::string input = "+OK";
    auto result = parser.parse(input.data(), input.size());
    ASSERT_EQ(result.status, ParseStatus::INCOMPLETE);
}

TEST(incomplete_bulk_string) {
    RespParser parser;
    std::string input = "$6\r\nfoo";
    auto result = parser.parse(input.data(), input.size());
    ASSERT_EQ(result.status, ParseStatus::INCOMPLETE);
}

TEST(incomplete_array) {
    RespParser parser;
    std::string input = "*2\r\n$3\r\nfoo\r\n";
    auto result = parser.parse(input.data(), input.size());
    ASSERT_EQ(result.status, ParseStatus::INCOMPLETE);
}

TEST(inline_command) {
    RespParser parser;
    std::string input = "PING\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.type, RespType::Array);
    ASSERT_EQ(result.value.as_array().size(), 1u);
    ASSERT_EQ(result.value.as_array()[0].as_string(), "PING");
}

TEST(inline_command_with_args) {
    RespParser parser;
    std::string input = "SET key value\r\n";
    auto result = parser.parse(input.data(), input.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.as_array().size(), 3u);
    ASSERT_EQ(result.value.as_array()[0].as_string(), "SET");
    ASSERT_EQ(result.value.as_array()[1].as_string(), "key");
    ASSERT_EQ(result.value.as_array()[2].as_string(), "value");
}

TEST(serializer_ok) {
    ASSERT_EQ(RespSerializer::ok(), "+OK\r\n");
}

TEST(serializer_pong) {
    ASSERT_EQ(RespSerializer::pong(), "+PONG\r\n");
}

TEST(serializer_error) {
    ASSERT_EQ(RespSerializer::error("ERR test"), "-ERR test\r\n");
}

TEST(serializer_integer) {
    ASSERT_EQ(RespSerializer::integer(42), ":42\r\n");
}

TEST(serializer_bulk_string) {
    ASSERT_EQ(RespSerializer::bulk_string("hello"), "$5\r\nhello\r\n");
}

TEST(serializer_null) {
    ASSERT_EQ(RespSerializer::null_bulk_string(), "$-1\r\n");
}

TEST(serializer_array) {
    std::vector<RespValue> arr = {
        RespValue::bulk_string("foo"),
        RespValue::bulk_string("bar")
    };
    std::string expected = "*2\r\n$3\r\nfoo\r\n$3\r\nbar\r\n";
    ASSERT_EQ(RespSerializer::array(arr), expected);
}

TEST(serializer_roundtrip) {
    RespParser parser;
    std::string wire = RespSerializer::bulk_string("hello world");
    auto result = parser.parse(wire.data(), wire.size());

    ASSERT_EQ(result.status, ParseStatus::OK);
    ASSERT_EQ(result.value.as_string(), "hello world");
}

TEST(multiple_commands_in_buffer) {
    RespParser parser;
    std::string input = "+OK\r\n:42\r\n";

    auto r1 = parser.parse(input.data(), input.size());
    ASSERT_EQ(r1.status, ParseStatus::OK);
    ASSERT_EQ(r1.value.as_string(), "OK");

    auto r2 = parser.parse(input.data() + r1.bytes_consumed,
                           input.size() - r1.bytes_consumed);
    ASSERT_EQ(r2.status, ParseStatus::OK);
    ASSERT_EQ(r2.value.as_integer(), 42);
}
