#pragma once

#include "atlasdb/storage.hpp"
#include "atlasdb/sstable.hpp"

#include <cstddef>
#include <cstdint>
#include <mutex>
#include <memory>
#include <string>
#include <unordered_map>

namespace atlasdb {

enum class Status { ok, not_found, invalid_request, limit_exceeded, internal_error, io_error };
[[nodiscard]] const char* status_name(Status status) noexcept;

struct Limits {
    std::size_t max_key_bytes = 1024;
    std::size_t max_value_bytes = 1024 * 1024;
    std::size_t max_keys = 100000;
    std::size_t max_payload_bytes = 32 * 1024 * 1024;
};

struct GetResult {
    Status status;
    std::string value; // Owned bytes; distinguish an empty value from a missing key by status.
};

struct ExistsResult {
    Status status;
    bool exists;
};

class Wal;

struct Stats {
    std::size_t keys = 0;
    std::size_t payload_bytes = 0;
    std::uint64_t read_ops = 0;  // All calls to GET/EXISTS, including rejected calls.
    std::uint64_t write_ops = 0; // All calls to SET/DELETE, including rejected calls.
    bool persistent = false;
    bool healthy = true;
    std::uint64_t wal_bytes = 0; // Last confirmed frame boundary, not uncertain physical bytes.
    std::uint64_t repaired_bytes = 0;
    Durability durability = Durability::sync;
};

class Engine {
public:
    explicit Engine(Limits limits = {});
    Engine(Limits limits, StorageOptions storage);
    ~Engine();
    Engine(const Engine&) = delete;
    Engine& operator=(const Engine&) = delete;

    [[nodiscard]] Status set(const std::string& key, const std::string& value);
    [[nodiscard]] GetResult get(const std::string& key);
    [[nodiscard]] Status erase(const std::string& key);
    [[nodiscard]] ExistsResult exists(const std::string& key);
    [[nodiscard]] Stats stats() const;
    // Offline derived checkpoints. Normal operations and recovery still use WAL.
    [[nodiscard]] sst::CheckpointInfo checkpoint(bool compact = false);
    [[nodiscard]] sst::CheckpointLookup checkpoint_get(const std::string& key);

private:
    [[nodiscard]] Status validate_key(const std::string& key) const noexcept;
    const Limits limits_;
    mutable std::mutex mutex_;
    std::unordered_map<std::string, std::string> entries_;
    std::size_t payload_bytes_ = 0;
    std::uint64_t read_ops_ = 0;
    std::uint64_t write_ops_ = 0;
    std::unique_ptr<Wal> wal_;
    std::filesystem::path storage_directory_;
};

} // namespace atlasdb
