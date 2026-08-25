#include "server/connection.h"

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <unistd.h>

namespace kvdb {
namespace server {

Connection::Connection(int fd)
    : fd_(fd),
      last_activity_(std::chrono::steady_clock::now()) {
    read_buffer_.reserve(READ_BUFFER_SIZE);
}

Connection::~Connection() {
    close();
}

// ============================================================================
// Read Operations
// ============================================================================

int Connection::read_from_socket() {
    char buf[READ_BUFFER_SIZE];
    int total_read = 0;

    // Edge-triggered: drain until EAGAIN
    while (true) {
        ssize_t n = ::recv(fd_, buf, sizeof(buf), 0);

        if (n > 0) {
            read_buffer_.append(buf, static_cast<size_t>(n));
            total_read += static_cast<int>(n);
        } else if (n == 0) {
            // Connection closed by peer
            return 0;
        } else {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                // Buffer drained
                break;
            }
            // Real error
            return -2;
        }
    }

    if (total_read > 0) {
        touch();
    }

    return total_read > 0 ? total_read : -1; // -1 = EAGAIN with no data
}

bool Connection::try_parse() {
    if (read_buffer_.empty()) return false;

    protocol::ParseResult result = parser_.parse(read_buffer_.data(), read_buffer_.size());

    if (result.status == protocol::ParseStatus::OK) {
        last_command_ = std::move(result.value);
        // Remove consumed bytes from read buffer
        read_buffer_.erase(0, result.bytes_consumed);
        return true;
    }

    return false;
}

// ============================================================================
// Write Operations
// ============================================================================

void Connection::queue_response(const std::string& data) {
    // Caller should hold write_mutex_ if calling from worker thread
    write_buffer_ += data;
}

bool Connection::flush_write_buffer() {
    while (write_offset_ < write_buffer_.size()) {
        ssize_t n = ::send(fd_,
                           write_buffer_.data() + write_offset_,
                           write_buffer_.size() - write_offset_,
                           MSG_NOSIGNAL);

        if (n > 0) {
            write_offset_ += static_cast<size_t>(n);
        } else if (n < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                return false; // Can't write more right now
            }
            // Real error — mark connection for closing
            state_ = ConnectionState::CLOSED;
            return false;
        }
    }

    // All data written — reset buffers
    write_buffer_.clear();
    write_offset_ = 0;
    return true;
}

// ============================================================================
// Lifecycle
// ============================================================================

void Connection::touch() {
    last_activity_ = std::chrono::steady_clock::now();
}

double Connection::idle_seconds() const {
    auto now = std::chrono::steady_clock::now();
    return std::chrono::duration<double>(now - last_activity_).count();
}

void Connection::close() {
    if (fd_ >= 0 && state_ != ConnectionState::CLOSED) {
        ::close(fd_);
        state_ = ConnectionState::CLOSED;
        fd_ = -1;
    }
}

}  // namespace server
}  // namespace kvdb
