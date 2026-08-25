#include "server/tcp_server.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <iostream>
#include <netinet/tcp.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace kvdb {
namespace server {

// ============================================================================
// Constructor / Destructor
// ============================================================================

TcpServer::TcpServer(const ServerConfig& config)
    : config_(config),
      event_loop_(1024),
      store_(core::KVStoreConfig{config.num_shards, config.max_keys_per_shard}),
      cmd_handler_(store_),
      thread_pool_(config.num_threads) {

    event_loop_.set_callback([this](int fd, uint32_t events) {
        on_event(fd, events);
    });
}

TcpServer::~TcpServer() {
    stop();
}

// ============================================================================
// Server Lifecycle
// ============================================================================

void TcpServer::start() {
    listen_fd_ = create_listen_socket();
    if (listen_fd_ < 0) {
        throw std::runtime_error("Failed to create listening socket");
    }

    // Register listening socket with epoll (level-triggered for accept)
    if (!event_loop_.add_fd(listen_fd_, EPOLLIN, false, false)) {
        throw std::runtime_error("Failed to register listening socket with epoll");
    }

    running_.store(true, std::memory_order_relaxed);

    std::cout << "╔══════════════════════════════════════════╗" << std::endl;
    std::cout << "║       KVDB Server v1.0.0 Started         ║" << std::endl;
    std::cout << "╠══════════════════════════════════════════╣" << std::endl;
    std::cout << "║  Listening on: " << config_.bind_address << ":" << config_.port;
    // Pad to align
    int pad = 26 - static_cast<int>(config_.bind_address.size()) -
              static_cast<int>(std::to_string(config_.port).size());
    for (int i = 0; i < pad; ++i) std::cout << " ";
    std::cout << "║" << std::endl;
    std::cout << "║  Worker threads: " << thread_pool_.num_workers();
    pad = 23 - static_cast<int>(std::to_string(thread_pool_.num_workers()).size());
    for (int i = 0; i < pad; ++i) std::cout << " ";
    std::cout << "║" << std::endl;
    std::cout << "║  Shards: " << config_.num_shards;
    pad = 31 - static_cast<int>(std::to_string(config_.num_shards).size());
    for (int i = 0; i < pad; ++i) std::cout << " ";
    std::cout << "║" << std::endl;
    std::cout << "╚══════════════════════════════════════════╝" << std::endl;
    std::cout << "Ready to accept connections." << std::endl;

    // Main event loop
    auto last_maintenance = std::chrono::steady_clock::now();
    while (running_.load(std::memory_order_relaxed)) {
        // Process pending writes from worker threads
        {
            std::lock_guard<std::mutex> lock(pending_writes_mutex_);
            for (int fd : pending_writes_) {
                handle_write(fd);
            }
            pending_writes_.clear();
        }

        event_loop_.poll(100);

        // Periodic maintenance every 1 second
        auto now = std::chrono::steady_clock::now();
        if (std::chrono::duration_cast<std::chrono::seconds>(now - last_maintenance).count() >= 1) {
            maintenance_tick();
            last_maintenance = now;
        }
    }
}

void TcpServer::stop() {
    bool expected = true;
    if (!running_.compare_exchange_strong(expected, false)) {
        return;
    }

    std::cout << "\nShutting down server..." << std::endl;

    event_loop_.stop();

    // Close all connections
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        connections_.clear();
    }

    // Close listening socket
    if (listen_fd_ >= 0) {
        ::close(listen_fd_);
        listen_fd_ = -1;
    }

    // Thread pool auto-shuts down in destructor

    std::cout << "Server stopped." << std::endl;
}

size_t TcpServer::num_connections() const {
    std::lock_guard<std::mutex> lock(connections_mutex_);
    return connections_.size();
}

// ============================================================================
// Socket Setup
// ============================================================================

int TcpServer::create_listen_socket() {
    int fd = ::socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        std::cerr << "Failed to create socket: " << std::strerror(errno) << std::endl;
        return -1;
    }

    // SO_REUSEADDR — allow immediate port reuse after restart
    int opt = 1;
    if (::setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt)) < 0) {
        std::cerr << "Failed to set SO_REUSEADDR: " << std::strerror(errno) << std::endl;
        ::close(fd);
        return -1;
    }

    // SO_REUSEPORT — allow multiple processes to bind to the same port
    if (::setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &opt, sizeof(opt)) < 0) {
        // Not fatal — just a performance optimization
        std::cerr << "Warning: SO_REUSEPORT not available" << std::endl;
    }

    // TCP_NODELAY — disable Nagle's algorithm for low-latency
    if (::setsockopt(fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt)) < 0) {
        std::cerr << "Warning: Failed to set TCP_NODELAY" << std::endl;
    }

    struct sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(config_.port);
    if (::inet_pton(AF_INET, config_.bind_address.c_str(), &addr.sin_addr) <= 0) {
        std::cerr << "Invalid bind address: " << config_.bind_address << std::endl;
        ::close(fd);
        return -1;
    }

    if (::bind(fd, reinterpret_cast<struct sockaddr*>(&addr), sizeof(addr)) < 0) {
        std::cerr << "Failed to bind to " << config_.bind_address << ":"
                  << config_.port << ": " << std::strerror(errno) << std::endl;
        ::close(fd);
        return -1;
    }

    if (::listen(fd, SOMAXCONN) < 0) {
        std::cerr << "Failed to listen: " << std::strerror(errno) << std::endl;
        ::close(fd);
        return -1;
    }

    return fd;
}

bool TcpServer::set_non_blocking(int fd) {
    int flags = ::fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    return ::fcntl(fd, F_SETFL, flags | O_NONBLOCK) >= 0;
}

// ============================================================================
// Event Handling
// ============================================================================

void TcpServer::on_event(int fd, uint32_t events) {
    if (fd == listen_fd_) {
        accept_connections();
        return;
    }

    // Error or hangup
    if (events & (EPOLLERR | EPOLLHUP | EPOLLRDHUP)) {
        close_connection(fd);
        return;
    }

    if (events & EPOLLIN) {
        handle_read(fd);
    }

    if (events & EPOLLOUT) {
        handle_write(fd);
    }
}

// ============================================================================
// Accept Connections
// ============================================================================

void TcpServer::accept_connections() {
    while (true) {
        struct sockaddr_in client_addr{};
        socklen_t addr_len = sizeof(client_addr);

        // accept4 with SOCK_NONBLOCK — atomic non-blocking socket creation
        int client_fd = ::accept4(listen_fd_,
                                   reinterpret_cast<struct sockaddr*>(&client_addr),
                                   &addr_len,
                                   SOCK_NONBLOCK | SOCK_CLOEXEC);

        if (client_fd < 0) {
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                break; // No more pending connections
            }
            std::cerr << "[Server] Accept error: " << std::strerror(errno) << std::endl;
            break;
        }

        // Check connection limit
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            if (connections_.size() >= config_.max_clients) {
                std::cerr << "[Server] Max clients reached, rejecting connection" << std::endl;
                ::close(client_fd);
                continue;
            }
        }

        // TCP_NODELAY for client socket
        int opt = 1;
        ::setsockopt(client_fd, IPPROTO_TCP, TCP_NODELAY, &opt, sizeof(opt));

        // Create connection object
        auto conn = std::make_unique<Connection>(client_fd);

        // Register with epoll: edge-triggered + ONESHOT for thread safety
        if (!event_loop_.add_fd(client_fd, EPOLLIN, true, true)) {
            std::cerr << "[Server] Failed to register client fd " << client_fd << std::endl;
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            connections_[client_fd] = std::move(conn);
        }
    }
}

// ============================================================================
// Read Handling
// ============================================================================

void TcpServer::handle_read(int fd) {
    Connection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        auto it = connections_.find(fd);
        if (it == connections_.end()) return;
        conn = it->second.get();
    }

    // Read data from socket
    int bytes = conn->read_from_socket();
    if (bytes == 0) {
        // Client disconnected
        close_connection(fd);
        return;
    }
    if (bytes == -2) {
        // Read error
        close_connection(fd);
        return;
    }

    // Try to parse and process commands
    while (conn->try_parse()) {
        // Copy the parsed command for the thread pool
        protocol::RespValue cmd = conn->last_parsed_command();
        conn->set_state(ConnectionState::PROCESSING);

        // Dispatch to thread pool
        process_command(fd, std::move(cmd));
    }

    // Re-arm the fd for EPOLLIN (ONESHOT requires re-arming)
    if (!conn->is_closed()) {
        event_loop_.rearm_fd(fd, EPOLLIN);
    }
}

// ============================================================================
// Write Handling
// ============================================================================

void TcpServer::handle_write(int fd) {
    Connection* conn = nullptr;
    {
        std::lock_guard<std::mutex> lock(connections_mutex_);
        auto it = connections_.find(fd);
        if (it == connections_.end()) return;
        conn = it->second.get();
    }

    std::lock_guard<std::mutex> wlock(conn->write_mutex());

    if (!conn->has_pending_writes()) {
        // Nothing to write — re-arm for reading
        event_loop_.rearm_fd(fd, EPOLLIN);
        return;
    }

    bool complete = conn->flush_write_buffer();

    if (conn->is_closed()) {
        close_connection(fd);
        return;
    }

    if (complete) {
        // All written — go back to reading
        conn->set_state(ConnectionState::READING);
        event_loop_.rearm_fd(fd, EPOLLIN);
    } else {
        // More data to write
        event_loop_.rearm_fd(fd, EPOLLIN | EPOLLOUT);
    }
}

// ============================================================================
// Command Processing (on worker thread)
// ============================================================================

void TcpServer::process_command(int fd, protocol::RespValue command) {
    thread_pool_.submit([this, fd, cmd = std::move(command)]() {
        // Execute command
        std::string response = cmd_handler_.execute(cmd);

        // Queue response to connection's write buffer
        Connection* conn = nullptr;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            auto it = connections_.find(fd);
            if (it == connections_.end()) return;
            conn = it->second.get();
        }

        {
            std::lock_guard<std::mutex> wlock(conn->write_mutex());
            conn->queue_response(response);
            conn->set_state(ConnectionState::WRITING);
        }

        // Notify the event loop that this connection has data to write
        {
            std::lock_guard<std::mutex> lock(pending_writes_mutex_);
            pending_writes_.push_back(fd);
        }
        event_loop_.wakeup();
    });
}

// ============================================================================
// Connection Cleanup
// ============================================================================

void TcpServer::close_connection(int fd) {
    event_loop_.remove_fd(fd);

    std::lock_guard<std::mutex> lock(connections_mutex_);
    connections_.erase(fd);
}

// ============================================================================
// Maintenance
// ============================================================================

void TcpServer::maintenance_tick() {
    // 1. Expire sweep
    store_.expire_sweep(20);

    // 2. Close idle connections
    if (config_.idle_timeout_seconds > 0) {
        std::vector<int> to_close;
        {
            std::lock_guard<std::mutex> lock(connections_mutex_);
            for (const auto& [fd, conn] : connections_) {
                if (conn->idle_seconds() > config_.idle_timeout_seconds) {
                    to_close.push_back(fd);
                }
            }
        }
        for (int fd : to_close) {
            close_connection(fd);
        }
    }
}

}  // namespace server
}  // namespace kvdb
