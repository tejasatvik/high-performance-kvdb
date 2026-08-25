# KVDB — High-Performance In-Memory Key-Value Database

A Redis-compatible, high-throughput in-memory key-value store written from scratch in C++17. Designed for highly concurrent data access with an event-driven architecture.

## ✨ Features

### 🔌 Event-Driven TCP Server
- **Epoll-based I/O multiplexing** with edge-triggered mode for maximum efficiency
- **`EPOLLONESHOT`** for thread-safe file descriptor handling
- Non-blocking sockets with `accept4(SOCK_NONBLOCK)` for atomic socket creation
- **`eventfd`** for zero-copy cross-thread wakeup notifications
- `TCP_NODELAY` for low-latency responses
- `SO_REUSEADDR` / `SO_REUSEPORT` for fast restarts

### 🧵 Custom Thread Pool
- Fixed-size pool with `std::condition_variable` synchronization
- Exception-safe task execution with statistics tracking
- Graceful shutdown with task queue draining
- Configurable worker count (defaults to `hardware_concurrency()`)

### 🔒 Concurrent Storage Engine
- **16-shard architecture** — operations on different shards never block each other
- **`std::shared_mutex` per shard** — concurrent readers, exclusive writers
- Minimized lock contention through shard-based key partitioning
- Deadlock-safe cross-shard operations (consistent lock ordering)

### 📦 RESP Protocol
- Full **RESP v2** parser with incremental (streaming) parsing
- Handles TCP fragmentation — partial messages are buffered until complete
- Supports: Simple Strings, Errors, Integers, Bulk Strings, Arrays (including nested)
- Inline command support for telnet/raw TCP debugging

### 🗑️ LRU Cache Eviction
- **O(1)** operations via doubly-linked list + hash map
- **Per-shard LRU tracking** — no global lock bottleneck
- Configurable capacity per shard
- Automatic eviction on insert when capacity is exceeded

### ⏰ TTL Support
- Per-key expiration with second-level precision
- **Lazy expiry** — expired keys are removed on access
- **Periodic background sweep** — batch cleanup of expired keys every second

## 📋 Supported Commands

| Category | Commands |
|----------|----------|
| **Strings** | `SET` (EX/PX/NX/XX), `GET`, `MGET`, `MSET`, `APPEND`, `STRLEN`, `INCR`, `DECR`, `INCRBY`, `DECRBY` |
| **Keys** | `DEL`, `EXISTS`, `EXPIRE`, `TTL`, `KEYS`, `TYPE`, `RENAME` |
| **Lists** | `LPUSH`, `RPUSH`, `LPOP`, `RPOP`, `LRANGE`, `LLEN` |
| **Server** | `PING`, `ECHO`, `INFO`, `DBSIZE`, `FLUSHDB`, `SELECT`, `COMMAND` |

## 🏗️ Architecture

```
┌──────────────────────────────────────────────────────────────┐
│                        Client Connections                     │
│                   (redis-cli, application, etc.)              │
└────────────────────────────┬─────────────────────────────────┘
                             │ TCP :6379
┌────────────────────────────▼─────────────────────────────────┐
│                     Event Loop (Main Thread)                  │
│  ┌─────────┐  ┌───────────────┐  ┌────────────────────────┐ │
│  │  epoll   │  │  Connection   │  │     RESP Parser        │ │
│  │  (ET +   │──│  Manager      │──│  (incremental/         │ │
│  │ ONESHOT) │  │  (per-client  │  │   streaming)           │ │
│  │          │  │   state)      │  │                        │ │
│  └─────────┘  └───────────────┘  └────────────────────────┘ │
└────────────────────────────┬─────────────────────────────────┘
                             │ dispatch
┌────────────────────────────▼─────────────────────────────────┐
│                      Thread Pool (N workers)                  │
│  ┌──────────┐  ┌──────────┐  ┌──────────┐  ┌──────────┐    │
│  │ Worker 1 │  │ Worker 2 │  │ Worker 3 │  │ Worker N │    │
│  └────┬─────┘  └────┬─────┘  └────┬─────┘  └────┬─────┘    │
└───────┼──────────────┼──────────────┼──────────────┼─────────┘
        │              │              │              │
┌───────▼──────────────▼──────────────▼──────────────▼─────────┐
│                      KV Store (Sharded)                       │
│  ┌─────────────┐  ┌─────────────┐       ┌─────────────┐     │
│  │   Shard 0   │  │   Shard 1   │  ...  │  Shard 15   │     │
│  │ shared_mutex│  │ shared_mutex│       │ shared_mutex│     │
│  │ + LRU cache │  │ + LRU cache │       │ + LRU cache │     │
│  │ + TTL mgmt  │  │ + TTL mgmt  │       │ + TTL mgmt  │     │
│  └─────────────┘  └─────────────┘       └─────────────┘     │
└──────────────────────────────────────────────────────────────┘
```

## 🚀 Building

### Prerequisites
- Linux (epoll is Linux-specific) or WSL on Windows
- GCC 8+ or Clang 7+ with C++17 support
- CMake 3.16+

### Build

```bash
# Clone and build
cd Key-Value
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

### Build Targets

| Target | Description |
|--------|-------------|
| `kvdb` | Main server binary |
| `kvdb_tests` | Unit test suite |
| `kvdb_bench` | Performance benchmarks |

## 🖥️ Usage

### Start the Server

```bash
./kvdb --port 6379 --threads 4 --shards 16
```

### CLI Options

| Option | Default | Description |
|--------|---------|-------------|
| `--port` | `6379` | Port to listen on |
| `--bind` | `0.0.0.0` | Bind address |
| `--threads` | auto | Worker thread count |
| `--shards` | `16` | Number of lock shards |
| `--max-keys` | unlimited | Max keys per shard (LRU eviction) |
| `--max-clients` | `10000` | Max concurrent connections |
| `--timeout` | `300` | Client idle timeout (seconds) |

### Connect with redis-cli

```bash
redis-cli -p 6379

127.0.0.1:6379> SET hello world
OK
127.0.0.1:6379> GET hello
"world"
127.0.0.1:6379> INCR counter
(integer) 1
127.0.0.1:6379> LPUSH mylist a b c
(integer) 3
127.0.0.1:6379> LRANGE mylist 0 -1
1) "c"
2) "b"
3) "a"
127.0.0.1:6379> INFO
# Server
kvdb_version:1.0.0
...
```

## 🧪 Testing

```bash
cd build

# Run all tests
./kvdb_tests

# Run filtered tests
./kvdb_tests kv_      # Only KV store tests
./kvdb_tests lru_     # Only LRU tests
./kvdb_tests pool_    # Only thread pool tests
```

### Test Coverage

| Module | Tests |
|--------|-------|
| RESP Parser | Simple strings, errors, integers, bulk strings, arrays, nested arrays, null values, inline commands, incremental parsing, round-trip serialization |
| LRU Cache | Insert, touch/promotion, eviction order, removal, unlimited capacity, concurrent access (8 threads) |
| KV Store | SET/GET, NX/XX flags, DEL, EXISTS, TTL, EXPIRE, KEYS pattern, TYPE, INCR/DECR, APPEND, STRLEN, MGET/MSET, RENAME, LPUSH/RPUSH, LPOP/RPOP, LRANGE, LLEN, DBSIZE, FLUSHDB, LRU eviction, concurrent read/write (8 threads) |
| Thread Pool | Basic submission, 100K task load, exception safety, statistics, concurrent submission (8 threads × 1K tasks) |
| Command Handler | PING, SET/GET integration, unknown commands, wrong argument counts |

## 📊 Benchmarks

```bash
cd build
./kvdb_bench
```

Benchmarks included:
- **Single-thread SET/GET** — baseline throughput
- **Multi-thread concurrent SET** — write contention measurement
- **Mixed workload (80% read / 20% write)** — realistic access pattern
- **Thread pool throughput** — task dispatch overhead
- **LRU eviction under pressure** — eviction cost measurement

Reports: ops/sec, P50/P95/P99 latency in microseconds.

## 📁 Project Structure

```
Key-Value/
├── CMakeLists.txt                  # Build configuration
├── README.md                       # This file
├── include/
│   ├── server/
│   │   ├── tcp_server.h            # Server orchestrator
│   │   ├── event_loop.h            # Epoll event loop
│   │   └── connection.h            # Per-connection state
│   ├── core/
│   │   ├── kv_store.h              # Sharded key-value store
│   │   ├── lru_cache.h             # LRU eviction tracker
│   │   └── command_handler.h       # Command dispatch
│   ├── protocol/
│   │   ├── resp_parser.h           # RESP v2 parser
│   │   └── resp_serializer.h       # RESP v2 serializer
│   └── threading/
│       └── thread_pool.h           # Thread pool
├── src/
│   ├── main.cpp                    # Entry point
│   ├── server/                     # Network layer implementations
│   ├── core/                       # Storage engine implementations
│   ├── protocol/                   # Protocol implementations
│   └── threading/                  # Threading implementations
├── tests/                          # Unit tests
└── benchmarks/                     # Performance benchmarks
```

## 🔧 Design Decisions

| Decision | Rationale |
|----------|-----------|
| **Sharded locks (16 shards)** | Drastically reduces lock contention vs. a single global mutex. Concurrent operations on different keys in different shards never block each other. |
| **`std::shared_mutex` per shard** | Allows multiple concurrent readers with exclusive writers — ideal for read-heavy workloads (80%+ reads in typical KV usage). |
| **Edge-triggered epoll + EPOLLONESHOT** | Maximum efficiency with no redundant notifications. ONESHOT prevents multi-thread races on the same file descriptor. |
| **Per-shard LRU** | Avoids a global LRU lock bottleneck. Each shard manages eviction independently. |
| **Incremental RESP parsing** | Handles TCP fragmentation gracefully — partial messages are buffered until complete. |
| **`eventfd` for cross-thread wakeup** | Zero-copy notification for worker threads to signal the event loop that responses are ready. |
| **Lazy TTL expiry + sweep** | Amortizes expiry cost. Most expired keys are caught on access; the background sweep handles the rest. |

## 📜 License

MIT License
