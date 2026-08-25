#pragma once

#include "core/command_handler.h"
#include "core/kv_store.h"
#include "server/connection.h"
#include "server/event_loop.h"
#include "threading/thread_pool.h"

#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace kvdb {
namespace server {

// ============================================================================
// Server Configuration
// ============================================================================

struct ServerConfig {
    std::string bind_address = "0.0.0.0";
    uint16_t port = 6379;
    size_t num_threads = 0;           // 0 = auto (hardware_concurrency)
    size_t max_clients = 10000;
    size_t num_shards = 16;
    size_t max_keys_per_shard = 0;    // 0 = unlimited
    int idle_timeout_seconds = 300;   // Client idle timeout
};

// ============================================================================
// TCP Server
// ============================================================================

class TcpServer {
public:
    explicit TcpServer(const ServerConfig& config = ServerConfig{});
    ~TcpServer();

    // Non-copyable
    TcpServer(const TcpServer&) = delete;
    TcpServer& operator=(const TcpServer&) = delete;

    /// Start the server. Blocks until stop() is called.
    void start();

    /// Stop the server gracefully.
    void stop();

    /// Check if the server is running.
    bool is_running() const { return running_.load(std::memory_order_relaxed); }

    /// Get the number of active connections.
    size_t num_connections() const;

private:
    /// Create and bind the listening socket.
    int create_listen_socket();

    /// Set a socket to non-blocking mode.
    static bool set_non_blocking(int fd);

    /// Handle events from the event loop.
    void on_event(int fd, uint32_t events);

    /// Accept new connections.
    void accept_connections();

    /// Handle readable data on a client connection.
    void handle_read(int fd);

    /// Handle writable event on a client connection.
    void handle_write(int fd);

    /// Process a parsed command on a worker thread.
    void process_command(int fd, protocol::RespValue command);

    /// Close a client connection.
    void close_connection(int fd);

    /// Run periodic maintenance (expire sweep, idle cleanup).
    void maintenance_tick();

    // ---- Members ----
    ServerConfig config_;
    std::atomic<bool> running_{false};

    // Network
    int listen_fd_ = -1;
    EventLoop event_loop_;

    // Connections
    std::unordered_map<int, std::unique_ptr<Connection>> connections_;
    mutable std::mutex connections_mutex_;

    // Storage & Command handling
    core::KVStore store_;
    core::CommandHandler cmd_handler_;

    // Thread pool
    threading::ThreadPool thread_pool_;

    // Pending write notifications (fd list for wakeup)
    std::vector<int> pending_writes_;
    std::mutex pending_writes_mutex_;
};

}  // namespace server
}  // namespace kvdb
