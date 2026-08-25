#include "server/tcp_server.h"

#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>

// Global server pointer for signal handling
static kvdb::server::TcpServer* g_server = nullptr;

void signal_handler(int signum) {
    if (g_server) {
        std::cout << "\nReceived signal " << signum << ", shutting down..." << std::endl;
        g_server->stop();
    }
}

void print_usage(const char* prog) {
    std::cout << "Usage: " << prog << " [options]\n"
              << "\nOptions:\n"
              << "  --port <port>         Port to listen on (default: 6379)\n"
              << "  --bind <address>      Bind address (default: 0.0.0.0)\n"
              << "  --threads <count>     Worker threads (default: auto)\n"
              << "  --shards <count>      Number of shards (default: 16)\n"
              << "  --max-keys <count>    Max keys per shard (default: unlimited)\n"
              << "  --max-clients <count> Max concurrent clients (default: 10000)\n"
              << "  --timeout <seconds>   Client idle timeout (default: 300)\n"
              << "  --help                Show this help message\n"
              << std::endl;
}

int main(int argc, char* argv[]) {
    kvdb::server::ServerConfig config;

    // Parse command line arguments
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];

        if (arg == "--help" || arg == "-h") {
            print_usage(argv[0]);
            return 0;
        } else if (arg == "--port" && i + 1 < argc) {
            config.port = static_cast<uint16_t>(std::stoi(argv[++i]));
        } else if (arg == "--bind" && i + 1 < argc) {
            config.bind_address = argv[++i];
        } else if (arg == "--threads" && i + 1 < argc) {
            config.num_threads = static_cast<size_t>(std::stoi(argv[++i]));
        } else if (arg == "--shards" && i + 1 < argc) {
            config.num_shards = static_cast<size_t>(std::stoi(argv[++i]));
        } else if (arg == "--max-keys" && i + 1 < argc) {
            config.max_keys_per_shard = static_cast<size_t>(std::stoi(argv[++i]));
        } else if (arg == "--max-clients" && i + 1 < argc) {
            config.max_clients = static_cast<size_t>(std::stoi(argv[++i]));
        } else if (arg == "--timeout" && i + 1 < argc) {
            config.idle_timeout_seconds = std::stoi(argv[++i]);
        } else {
            std::cerr << "Unknown option: " << arg << std::endl;
            print_usage(argv[0]);
            return 1;
        }
    }

    // Set up signal handlers for graceful shutdown
    std::signal(SIGINT, signal_handler);
    std::signal(SIGTERM, signal_handler);

    try {
        kvdb::server::TcpServer server(config);
        g_server = &server;

        server.start();
    } catch (const std::exception& e) {
        std::cerr << "Fatal error: " << e.what() << std::endl;
        return 1;
    }

    return 0;
}
