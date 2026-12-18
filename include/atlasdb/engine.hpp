#pragma once

#include "atlasdb/storage.hpp"
#include "atlasdb/sstable.hpp"
#include "atlasdb/wal_codec.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>

namespace atlasdb {
enum class Status { ok, not_found, invalid_request, limit_exceeded, internal_error, io_error };
[[nodiscard]] const char* status_name(Status status) noexcept;
[[nodiscard]] bool parse_ttl_seconds(std::string_view text, std::uint64_t& seconds) noexcept;

struct Limits {
    std::size_t max_key_bytes = 1024;
    std::size_t max_value_bytes = 1024 * 1024;
    std::size_t max_keys = 100000;
    std::size_t max_payload_bytes = 32 * 1024 * 1024;
};
struct GetResult { Status status; std::string value; };
struct ExistsResult { Status status; bool exists; };
struct TtlResult { Status status; std::int64_t seconds; }; // -1 = no expiry
class Wal;
struct Stats {
    std::size_t keys = 0;
    std::size_t payload_bytes = 0;
    std::uint64_t read_ops = 0;
    std::uint64_t write_ops = 0;
    bool persistent = false;
    bool healthy = true;
    std::uint64_t wal_bytes = 0;
    std::uint64_t repaired_bytes = 0;
    Durability durability = Durability::sync;
    std::size_t expiry_entries = 0; // C++ diagnostics; wire STATS schema unchanged.
    std::uint64_t expired_keys = 0;
};
using WallClock = std::function<std::uint64_t()>; // Unix milliseconds; must not reenter Engine.
[[nodiscard]] std::uint64_t unix_ms() noexcept;
class Engine {
public:
    explicit Engine(Limits limits = {}, WallClock clock = {});
    Engine(Limits limits, StorageOptions storage, WallClock clock = {});
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    [[nodiscard]] Status set(const std::string& key, const std::string& value);
    [[nodiscard]] GetResult get(const std::string& key);
    [[nodiscard]] Status erase(const std::string& key);
    [[nodiscard]] ExistsResult exists(const std::string& key);
    [[nodiscard]] Status expire(const std::string& key, std::uint64_t seconds);
    [[nodiscard]] TtlResult ttl(const std::string& key);
    [[nodiscard]] Stats stats();
    [[nodiscard]] bool healthy() const;
    // At most budget expired keys; server invokes this even when idle.
    std::size_t sweep_expired(std::size_t budget = 64);
    [[nodiscard]] sst::CheckpointInfo checkpoint(bool compact = false);
    [[nodiscard]] sst::CheckpointLookup checkpoint_get(const std::string& key);
private:
    using ExpiryIndex = std::multimap<std::uint64_t,std::string>;
    struct Value { std::string bytes; std::optional<ExpiryIndex::iterator> expiry; };
    using Entries = std::unordered_map<std::string,Value>;
    [[nodiscard]] Status validate_key(const std::string& key) const noexcept;
    std::uint64_t now_locked();
    void clear_expiry(Value& v);
    void remove(Entries::iterator it);
    std::size_t sweep(std::uint64_t at, std::size_t budget);
    Entries::iterator find_live(const std::string& key,std::uint64_t at);
    Status set_locked(const std::string& key,const std::string& value,std::uint64_t at);
    Status erase_locked(const std::string& key,std::uint64_t at);
    Status expire_locked(const std::string& key,std::uint64_t at,std::uint64_t deadline);
    void replay(const wal::Record& record);
    const Limits limits_;
    mutable std::mutex mutex_;
    WallClock clock_;
    std::uint64_t last_now_=0;
    bool timed_=false;
    ExpiryIndex expiry_;
    Entries entries_;
    std::size_t payload_bytes_ = 0;
    std::uint64_t read_ops_ = 0, write_ops_ = 0, expired_keys_ = 0;
    std::unique_ptr<Wal> wal_;
    std::filesystem::path storage_directory_;
};
} // namespace atlasdb
