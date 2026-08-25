#include "core/command_handler.h"
#include "protocol/resp_serializer.h"

#include <algorithm>
#include <cctype>
#include <sstream>

namespace kvdb {
namespace core {

using protocol::RespSerializer;
using protocol::RespValue;
using protocol::RespType;

// ============================================================================
// Constructor & Registration
// ============================================================================

CommandHandler::CommandHandler(KVStore& store) : store_(store) {
    register_commands();
}

void CommandHandler::register_commands() {
    // String commands
    handlers_["SET"]     = [this](const auto& a) { return cmd_set(a); };
    handlers_["GET"]     = [this](const auto& a) { return cmd_get(a); };
    handlers_["MGET"]    = [this](const auto& a) { return cmd_mget(a); };
    handlers_["MSET"]    = [this](const auto& a) { return cmd_mset(a); };
    handlers_["APPEND"]  = [this](const auto& a) { return cmd_append(a); };
    handlers_["STRLEN"]  = [this](const auto& a) { return cmd_strlen(a); };
    handlers_["INCR"]    = [this](const auto& a) { return cmd_incr(a); };
    handlers_["DECR"]    = [this](const auto& a) { return cmd_decr(a); };
    handlers_["INCRBY"]  = [this](const auto& a) { return cmd_incrby(a); };
    handlers_["DECRBY"]  = [this](const auto& a) { return cmd_decrby(a); };

    // Key commands
    handlers_["DEL"]     = [this](const auto& a) { return cmd_del(a); };
    handlers_["EXISTS"]  = [this](const auto& a) { return cmd_exists(a); };
    handlers_["EXPIRE"]  = [this](const auto& a) { return cmd_expire(a); };
    handlers_["TTL"]     = [this](const auto& a) { return cmd_ttl(a); };
    handlers_["KEYS"]    = [this](const auto& a) { return cmd_keys(a); };
    handlers_["TYPE"]    = [this](const auto& a) { return cmd_type(a); };
    handlers_["RENAME"]  = [this](const auto& a) { return cmd_rename(a); };

    // List commands
    handlers_["LPUSH"]   = [this](const auto& a) { return cmd_lpush(a); };
    handlers_["RPUSH"]   = [this](const auto& a) { return cmd_rpush(a); };
    handlers_["LPOP"]    = [this](const auto& a) { return cmd_lpop(a); };
    handlers_["RPOP"]    = [this](const auto& a) { return cmd_rpop(a); };
    handlers_["LRANGE"]  = [this](const auto& a) { return cmd_lrange(a); };
    handlers_["LLEN"]    = [this](const auto& a) { return cmd_llen(a); };

    // Server commands
    handlers_["PING"]    = [this](const auto& a) { return cmd_ping(a); };
    handlers_["ECHO"]    = [this](const auto& a) { return cmd_echo(a); };
    handlers_["INFO"]    = [this](const auto& a) { return cmd_info(a); };
    handlers_["DBSIZE"]  = [this](const auto& a) { return cmd_dbsize(a); };
    handlers_["FLUSHDB"] = [this](const auto& a) { return cmd_flushdb(a); };
    handlers_["COMMAND"] = [this](const auto& a) { return cmd_command(a); };
    handlers_["SELECT"]  = [this](const auto& a) { return cmd_select(a); };
}

// ============================================================================
// Execute
// ============================================================================

std::string CommandHandler::execute(const RespValue& command) {
    if (command.type != RespType::Array || command.array_val.empty()) {
        return RespSerializer::error("ERR invalid command format");
    }

    const auto& args = command.array_val;
    std::string cmd_name = args[0].as_string();

    // Uppercase the command name
    std::transform(cmd_name.begin(), cmd_name.end(), cmd_name.begin(),
                   [](unsigned char c) { return std::toupper(c); });

    auto it = handlers_.find(cmd_name);
    if (it == handlers_.end()) {
        return RespSerializer::error("ERR unknown command '" + cmd_name + "'");
    }

    try {
        return it->second(args);
    } catch (const std::exception& e) {
        return RespSerializer::error(std::string("ERR ") + e.what());
    }
}

// ============================================================================
// String Command Implementations
// ============================================================================

std::string CommandHandler::cmd_set(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'set' command");
    }

    const std::string& key = args[1].as_string();
    const std::string& value = args[2].as_string();
    int64_t expire_seconds = -1;
    bool nx = false, xx = false;

    // Parse optional arguments: EX seconds, PX milliseconds, NX, XX
    for (size_t i = 3; i < args.size(); ++i) {
        std::string opt = args[i].as_string();
        std::transform(opt.begin(), opt.end(), opt.begin(),
                       [](unsigned char c) { return std::toupper(c); });

        if (opt == "EX" && i + 1 < args.size()) {
            expire_seconds = std::stoll(args[++i].as_string());
        } else if (opt == "PX" && i + 1 < args.size()) {
            int64_t ms = std::stoll(args[++i].as_string());
            expire_seconds = (ms + 999) / 1000; // Round up to seconds
        } else if (opt == "NX") {
            nx = true;
        } else if (opt == "XX") {
            xx = true;
        }
    }

    bool ok = store_.set(key, value, expire_seconds, nx, xx);
    if (!ok) {
        return RespSerializer::null_bulk_string();
    }
    return RespSerializer::ok();
}

std::string CommandHandler::cmd_get(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'get' command");
    }

    auto val = store_.get(args[1].as_string());
    if (!val.has_value()) {
        return RespSerializer::null_bulk_string();
    }
    return RespSerializer::bulk_string(val.value());
}

std::string CommandHandler::cmd_mget(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'mget' command");
    }

    std::vector<std::string> keys;
    for (size_t i = 1; i < args.size(); ++i) {
        keys.push_back(args[i].as_string());
    }

    auto results = store_.mget(keys);
    std::vector<RespValue> resp_arr;
    for (const auto& r : results) {
        if (r.has_value()) {
            resp_arr.push_back(RespValue::bulk_string(r.value()));
        } else {
            resp_arr.push_back(RespValue::null());
        }
    }
    return RespSerializer::array(resp_arr);
}

std::string CommandHandler::cmd_mset(const std::vector<RespValue>& args) {
    if (args.size() < 3 || (args.size() - 1) % 2 != 0) {
        return RespSerializer::error("ERR wrong number of arguments for 'mset' command");
    }

    std::vector<std::pair<std::string, std::string>> kvs;
    for (size_t i = 1; i + 1 < args.size(); i += 2) {
        kvs.emplace_back(args[i].as_string(), args[i + 1].as_string());
    }

    store_.mset(kvs);
    return RespSerializer::ok();
}

std::string CommandHandler::cmd_append(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'append' command");
    }

    int64_t len = store_.append(args[1].as_string(), args[2].as_string());
    if (len < 0) {
        return RespSerializer::error("WRONGTYPE Operation against a key holding the wrong kind of value");
    }
    return RespSerializer::integer(len);
}

std::string CommandHandler::cmd_strlen(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'strlen' command");
    }

    int64_t len = store_.strlen(args[1].as_string());
    if (len < 0) {
        return RespSerializer::error("WRONGTYPE Operation against a key holding the wrong kind of value");
    }
    return RespSerializer::integer(len);
}

std::string CommandHandler::cmd_incr(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'incr' command");
    }

    auto result = store_.incr(args[1].as_string(), 1);
    if (!result.has_value()) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }
    return RespSerializer::integer(result.value());
}

std::string CommandHandler::cmd_decr(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'decr' command");
    }

    auto result = store_.incr(args[1].as_string(), -1);
    if (!result.has_value()) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }
    return RespSerializer::integer(result.value());
}

std::string CommandHandler::cmd_incrby(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'incrby' command");
    }

    int64_t delta;
    try {
        delta = std::stoll(args[2].as_string());
    } catch (...) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }

    auto result = store_.incr(args[1].as_string(), delta);
    if (!result.has_value()) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }
    return RespSerializer::integer(result.value());
}

std::string CommandHandler::cmd_decrby(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'decrby' command");
    }

    int64_t delta;
    try {
        delta = std::stoll(args[2].as_string());
    } catch (...) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }

    auto result = store_.incr(args[1].as_string(), -delta);
    if (!result.has_value()) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }
    return RespSerializer::integer(result.value());
}

// ============================================================================
// Key Command Implementations
// ============================================================================

std::string CommandHandler::cmd_del(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'del' command");
    }

    std::vector<std::string> keys;
    for (size_t i = 1; i < args.size(); ++i) {
        keys.push_back(args[i].as_string());
    }

    int64_t count = store_.del(keys);
    return RespSerializer::integer(count);
}

std::string CommandHandler::cmd_exists(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'exists' command");
    }

    bool exists = store_.exists(args[1].as_string());
    return RespSerializer::integer(exists ? 1 : 0);
}

std::string CommandHandler::cmd_expire(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'expire' command");
    }

    int64_t seconds;
    try {
        seconds = std::stoll(args[2].as_string());
    } catch (...) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }

    bool ok = store_.expire(args[1].as_string(), seconds);
    return RespSerializer::integer(ok ? 1 : 0);
}

std::string CommandHandler::cmd_ttl(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'ttl' command");
    }

    int64_t ttl = store_.ttl(args[1].as_string());
    return RespSerializer::integer(ttl);
}

std::string CommandHandler::cmd_keys(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'keys' command");
    }

    auto keys = store_.keys(args[1].as_string());

    std::vector<RespValue> resp_arr;
    for (const auto& k : keys) {
        resp_arr.push_back(RespValue::bulk_string(k));
    }
    return RespSerializer::array(resp_arr);
}

std::string CommandHandler::cmd_type(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'type' command");
    }

    std::string t = store_.type(args[1].as_string());
    return RespSerializer::simple_string(t);
}

std::string CommandHandler::cmd_rename(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'rename' command");
    }

    bool ok = store_.rename(args[1].as_string(), args[2].as_string());
    if (!ok) {
        return RespSerializer::error("ERR no such key");
    }
    return RespSerializer::ok();
}

// ============================================================================
// List Command Implementations
// ============================================================================

std::string CommandHandler::cmd_lpush(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'lpush' command");
    }

    int64_t len = 0;
    for (size_t i = 2; i < args.size(); ++i) {
        len = store_.lpush(args[1].as_string(), args[i].as_string());
        if (len < 0) {
            return RespSerializer::error("WRONGTYPE Operation against a key holding the wrong kind of value");
        }
    }
    return RespSerializer::integer(len);
}

std::string CommandHandler::cmd_rpush(const std::vector<RespValue>& args) {
    if (args.size() < 3) {
        return RespSerializer::error("ERR wrong number of arguments for 'rpush' command");
    }

    int64_t len = 0;
    for (size_t i = 2; i < args.size(); ++i) {
        len = store_.rpush(args[1].as_string(), args[i].as_string());
        if (len < 0) {
            return RespSerializer::error("WRONGTYPE Operation against a key holding the wrong kind of value");
        }
    }
    return RespSerializer::integer(len);
}

std::string CommandHandler::cmd_lpop(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'lpop' command");
    }

    auto val = store_.lpop(args[1].as_string());
    if (!val.has_value()) {
        return RespSerializer::null_bulk_string();
    }
    return RespSerializer::bulk_string(val.value());
}

std::string CommandHandler::cmd_rpop(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'rpop' command");
    }

    auto val = store_.rpop(args[1].as_string());
    if (!val.has_value()) {
        return RespSerializer::null_bulk_string();
    }
    return RespSerializer::bulk_string(val.value());
}

std::string CommandHandler::cmd_lrange(const std::vector<RespValue>& args) {
    if (args.size() < 4) {
        return RespSerializer::error("ERR wrong number of arguments for 'lrange' command");
    }

    int64_t start, stop;
    try {
        start = std::stoll(args[2].as_string());
        stop = std::stoll(args[3].as_string());
    } catch (...) {
        return RespSerializer::error("ERR value is not an integer or out of range");
    }

    auto elements = store_.lrange(args[1].as_string(), start, stop);

    std::vector<RespValue> resp_arr;
    for (const auto& e : elements) {
        resp_arr.push_back(RespValue::bulk_string(e));
    }
    return RespSerializer::array(resp_arr);
}

std::string CommandHandler::cmd_llen(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'llen' command");
    }

    int64_t len = store_.llen(args[1].as_string());
    if (len < 0) {
        return RespSerializer::error("WRONGTYPE Operation against a key holding the wrong kind of value");
    }
    return RespSerializer::integer(len);
}

// ============================================================================
// Server Command Implementations
// ============================================================================

std::string CommandHandler::cmd_ping(const std::vector<RespValue>& args) {
    if (args.size() > 1) {
        return RespSerializer::bulk_string(args[1].as_string());
    }
    return RespSerializer::pong();
}

std::string CommandHandler::cmd_echo(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'echo' command");
    }
    return RespSerializer::bulk_string(args[1].as_string());
}

std::string CommandHandler::cmd_info(const std::vector<RespValue>& args) {
    (void)args;

    auto stats = store_.get_stats();

    std::ostringstream oss;
    oss << "# Server\r\n";
    oss << "kvdb_version:1.0.0\r\n";
    oss << "tcp_port:6379\r\n";
    oss << "\r\n";
    oss << "# Keyspace\r\n";
    oss << "db0:keys=" << stats.total_keys
        << ",expires=" << stats.total_expires << "\r\n";
    oss << "\r\n";
    oss << "# Stats\r\n";
    oss << "keyspace_hits:" << stats.hits << "\r\n";
    oss << "keyspace_misses:" << stats.misses << "\r\n";
    oss << "evicted_keys:" << stats.evictions << "\r\n";

    return RespSerializer::bulk_string(oss.str());
}

std::string CommandHandler::cmd_dbsize(const std::vector<RespValue>& args) {
    (void)args;
    return RespSerializer::integer(store_.dbsize());
}

std::string CommandHandler::cmd_flushdb(const std::vector<RespValue>& args) {
    (void)args;
    store_.flushdb();
    return RespSerializer::ok();
}

std::string CommandHandler::cmd_command(const std::vector<RespValue>& args) {
    (void)args;
    // Return count of supported commands
    return RespSerializer::integer(static_cast<int64_t>(handlers_.size()));
}

std::string CommandHandler::cmd_select(const std::vector<RespValue>& args) {
    if (args.size() < 2) {
        return RespSerializer::error("ERR wrong number of arguments for 'select' command");
    }

    // We only support db 0
    if (args[1].as_string() != "0") {
        return RespSerializer::error("ERR DB index is out of range");
    }
    return RespSerializer::ok();
}

}  // namespace core
}  // namespace kvdb
