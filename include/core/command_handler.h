#pragma once

#include "core/kv_store.h"
#include "protocol/resp_parser.h"

#include <functional>
#include <string>
#include <unordered_map>

namespace kvdb {
namespace core {

// ============================================================================
// Command Handler
// ============================================================================

/// Maps parsed RESP commands to KVStore operations.
/// Each command is dispatched by name to a handler function.
class CommandHandler {
public:
    explicit CommandHandler(KVStore& store);

    /// Execute a parsed RESP command and return the RESP-serialized response.
    std::string execute(const protocol::RespValue& command);

private:
    using Handler = std::function<std::string(const std::vector<protocol::RespValue>&)>;

    // Register all command handlers
    void register_commands();

    // ---- Command Implementations ----

    // String commands
    std::string cmd_set(const std::vector<protocol::RespValue>& args);
    std::string cmd_get(const std::vector<protocol::RespValue>& args);
    std::string cmd_mget(const std::vector<protocol::RespValue>& args);
    std::string cmd_mset(const std::vector<protocol::RespValue>& args);
    std::string cmd_append(const std::vector<protocol::RespValue>& args);
    std::string cmd_strlen(const std::vector<protocol::RespValue>& args);
    std::string cmd_incr(const std::vector<protocol::RespValue>& args);
    std::string cmd_decr(const std::vector<protocol::RespValue>& args);
    std::string cmd_incrby(const std::vector<protocol::RespValue>& args);
    std::string cmd_decrby(const std::vector<protocol::RespValue>& args);

    // Key commands
    std::string cmd_del(const std::vector<protocol::RespValue>& args);
    std::string cmd_exists(const std::vector<protocol::RespValue>& args);
    std::string cmd_expire(const std::vector<protocol::RespValue>& args);
    std::string cmd_ttl(const std::vector<protocol::RespValue>& args);
    std::string cmd_keys(const std::vector<protocol::RespValue>& args);
    std::string cmd_type(const std::vector<protocol::RespValue>& args);
    std::string cmd_rename(const std::vector<protocol::RespValue>& args);

    // List commands
    std::string cmd_lpush(const std::vector<protocol::RespValue>& args);
    std::string cmd_rpush(const std::vector<protocol::RespValue>& args);
    std::string cmd_lpop(const std::vector<protocol::RespValue>& args);
    std::string cmd_rpop(const std::vector<protocol::RespValue>& args);
    std::string cmd_lrange(const std::vector<protocol::RespValue>& args);
    std::string cmd_llen(const std::vector<protocol::RespValue>& args);

    // Server commands
    std::string cmd_ping(const std::vector<protocol::RespValue>& args);
    std::string cmd_echo(const std::vector<protocol::RespValue>& args);
    std::string cmd_info(const std::vector<protocol::RespValue>& args);
    std::string cmd_dbsize(const std::vector<protocol::RespValue>& args);
    std::string cmd_flushdb(const std::vector<protocol::RespValue>& args);
    std::string cmd_command(const std::vector<protocol::RespValue>& args);
    std::string cmd_select(const std::vector<protocol::RespValue>& args);

    // ---- Members ----
    KVStore& store_;
    std::unordered_map<std::string, Handler> handlers_;
};

}  // namespace core
}  // namespace kvdb
