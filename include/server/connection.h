#pragma once

#include "protocol/resp_parser.h"

#include <chrono>
#include <cstddef>
#include <mutex>
#include <string>

namespace kvdb {
namespace server {

// ============================================================================
// Connection State
// ============================================================================

enum class ConnectionState {
    READING,     // Waiting for / actively reading data
    PROCESSING,  // Command dispatched to thread pool
    WRITING,     // Sending response back to client
    CLOSED       // Connection closed
};

// ============================================================================
// Connection
// ============================================================================

/// Represents a single client connection.
/// Manages read/write buffers, parsing state, and connection lifecycle.
class Connection {
public:
    explicit Connection(int fd);
    ~Connection();

    // Non-copyable
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    /// Get the file descriptor.
    int fd() const { return fd_; }

    /// Get/set connection state.
    ConnectionState state() const { return state_; }
    void set_state(ConnectionState s) { state_ = s; }

    // ---- Read Operations ----

    /// Read data from the socket into the read buffer.
    /// Returns: >0 bytes read, 0 = connection closed, -1 = EAGAIN, -2 = error.
    int read_from_socket();

    /// Try to parse a complete RESP command from the read buffer.
    /// Returns true if a command was parsed (available via last_parsed_command()).
    bool try_parse();

    /// Get the last parsed command.
    const protocol::RespValue& last_parsed_command() const { return last_command_; }

    // ---- Write Operations ----

    /// Queue response data for writing.
    void queue_response(const std::string& data);

    /// Flush the write buffer to the socket.
    /// Returns: true if all data was written, false if EAGAIN (more to write).
    bool flush_write_buffer();

    /// Check if there is pending data to write.
    bool has_pending_writes() const { return write_offset_ < write_buffer_.size(); }

    // ---- Lifecycle ----

    /// Update the last activity timestamp.
    void touch();

    /// Get seconds since last activity.
    double idle_seconds() const;

    /// Mark connection as closed.
    void close();

    /// Check if connection is closed.
    bool is_closed() const { return state_ == ConnectionState::CLOSED; }

    /// Get the mutex for thread-safe access to this connection's write buffer.
    std::mutex& write_mutex() { return write_mutex_; }

private:
    int fd_;
    ConnectionState state_ = ConnectionState::READING;

    // Read buffer
    std::string read_buffer_;
    static constexpr size_t READ_BUFFER_SIZE = 65536;

    // Write buffer
    std::string write_buffer_;
    size_t write_offset_ = 0;
    std::mutex write_mutex_;

    // Parser
    protocol::RespParser parser_;
    protocol::RespValue last_command_;

    // Timing
    std::chrono::steady_clock::time_point last_activity_;
};

}  // namespace server
}  // namespace kvdb
