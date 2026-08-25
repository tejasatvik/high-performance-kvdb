#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>

namespace kvdb {
namespace server {

// ============================================================================
// Event Types
// ============================================================================

enum class EventType : uint32_t {
    READABLE  = 0x001,  // EPOLLIN
    WRITABLE  = 0x004,  // EPOLLOUT
    ERROR     = 0x008,  // EPOLLERR
    HANGUP    = 0x010,  // EPOLLHUP | EPOLLRDHUP
};

// ============================================================================
// Event Callback
// ============================================================================

using EventCallback = std::function<void(int fd, uint32_t events)>;

// ============================================================================
// Event Loop (epoll-based)
// ============================================================================

class EventLoop {
public:
    /// Create an event loop.
    /// max_events: maximum number of events to process per epoll_wait call.
    explicit EventLoop(int max_events = 1024);
    ~EventLoop();

    // Non-copyable
    EventLoop(const EventLoop&) = delete;
    EventLoop& operator=(const EventLoop&) = delete;

    /// Add a file descriptor with the given events and edge-triggered mode.
    /// If oneshot is true, the fd must be re-armed after each event.
    bool add_fd(int fd, uint32_t events, bool edge_triggered = true, bool oneshot = false);

    /// Modify the events monitored for a file descriptor.
    bool modify_fd(int fd, uint32_t events, bool edge_triggered = true, bool oneshot = false);

    /// Remove a file descriptor from the event loop.
    bool remove_fd(int fd);

    /// Re-arm a ONESHOT file descriptor.
    bool rearm_fd(int fd, uint32_t events, bool edge_triggered = true);

    /// Set the event callback.
    void set_callback(EventCallback cb) { callback_ = std::move(cb); }

    /// Run the event loop. Blocks until stop() is called.
    void run();

    /// Run a single iteration of the event loop.
    /// Returns the number of events processed.
    int poll(int timeout_ms = 100);

    /// Stop the event loop.
    void stop();

    /// Check if the event loop is running.
    bool is_running() const { return running_; }

    /// Get the eventfd for cross-thread wakeup.
    int wakeup_fd() const { return wakeup_fd_; }

    /// Signal the event loop to wake up (thread-safe).
    void wakeup();

private:
    int epoll_fd_ = -1;
    int wakeup_fd_ = -1;  // eventfd for cross-thread notification
    bool running_ = false;
    int max_events_;

    EventCallback callback_;
};

}  // namespace server
}  // namespace kvdb
