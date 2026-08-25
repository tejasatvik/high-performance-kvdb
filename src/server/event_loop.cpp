#include "server/event_loop.h"

#include <cstring>
#include <iostream>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <unistd.h>

namespace kvdb {
namespace server {

EventLoop::EventLoop(int max_events)
    : max_events_(max_events) {
    // Create the epoll instance
    epoll_fd_ = ::epoll_create1(EPOLL_CLOEXEC);
    if (epoll_fd_ < 0) {
        throw std::runtime_error("Failed to create epoll instance: " +
                                 std::string(std::strerror(errno)));
    }

    // Create eventfd for cross-thread wakeup
    wakeup_fd_ = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
    if (wakeup_fd_ < 0) {
        ::close(epoll_fd_);
        throw std::runtime_error("Failed to create eventfd: " +
                                 std::string(std::strerror(errno)));
    }

    // Register the wakeup fd with the epoll instance (level-triggered)
    add_fd(wakeup_fd_, EPOLLIN, false, false);
}

EventLoop::~EventLoop() {
    stop();
    if (wakeup_fd_ >= 0) ::close(wakeup_fd_);
    if (epoll_fd_ >= 0) ::close(epoll_fd_);
}

bool EventLoop::add_fd(int fd, uint32_t events, bool edge_triggered, bool oneshot) {
    struct epoll_event ev{};
    ev.events = events;
    if (edge_triggered) ev.events |= EPOLLET;
    if (oneshot) ev.events |= EPOLLONESHOT;
    ev.events |= EPOLLRDHUP; // Detect peer shutdown
    ev.data.fd = fd;

    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_ADD, fd, &ev) < 0) {
        std::cerr << "[EventLoop] Failed to add fd " << fd << ": "
                  << std::strerror(errno) << std::endl;
        return false;
    }
    return true;
}

bool EventLoop::modify_fd(int fd, uint32_t events, bool edge_triggered, bool oneshot) {
    struct epoll_event ev{};
    ev.events = events;
    if (edge_triggered) ev.events |= EPOLLET;
    if (oneshot) ev.events |= EPOLLONESHOT;
    ev.events |= EPOLLRDHUP;
    ev.data.fd = fd;

    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_MOD, fd, &ev) < 0) {
        std::cerr << "[EventLoop] Failed to modify fd " << fd << ": "
                  << std::strerror(errno) << std::endl;
        return false;
    }
    return true;
}

bool EventLoop::remove_fd(int fd) {
    if (::epoll_ctl(epoll_fd_, EPOLL_CTL_DEL, fd, nullptr) < 0) {
        // ENOENT is fine — fd might already be removed
        if (errno != ENOENT) {
            std::cerr << "[EventLoop] Failed to remove fd " << fd << ": "
                      << std::strerror(errno) << std::endl;
            return false;
        }
    }
    return true;
}

bool EventLoop::rearm_fd(int fd, uint32_t events, bool edge_triggered) {
    return modify_fd(fd, events, edge_triggered, true);
}

void EventLoop::run() {
    running_ = true;
    while (running_) {
        poll(100); // 100ms timeout for periodic maintenance
    }
}

int EventLoop::poll(int timeout_ms) {
    struct epoll_event events[1024];
    int n = max_events_ < 1024 ? max_events_ : 1024;

    int num_events = ::epoll_wait(epoll_fd_, events, n, timeout_ms);

    if (num_events < 0) {
        if (errno == EINTR) return 0; // Interrupted by signal
        std::cerr << "[EventLoop] epoll_wait error: "
                  << std::strerror(errno) << std::endl;
        return -1;
    }

    for (int i = 0; i < num_events; ++i) {
        int fd = events[i].data.fd;
        uint32_t ev = events[i].events;

        if (fd == wakeup_fd_) {
            // Drain the eventfd
            uint64_t val;
            ::read(wakeup_fd_, &val, sizeof(val));
            continue;
        }

        if (callback_) {
            callback_(fd, ev);
        }
    }

    return num_events;
}

void EventLoop::stop() {
    running_ = false;
    wakeup();
}

void EventLoop::wakeup() {
    uint64_t val = 1;
    ::write(wakeup_fd_, &val, sizeof(val));
}

}  // namespace server
}  // namespace kvdb
