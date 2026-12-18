#pragma once
#include "atlasdb/storage.hpp"

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

namespace atlasdb::sst {
struct Entry {
    std::string key;
    // nullopt is a tombstone, an empty string is a live value.
    std::optional<std::string> value;
};
using Snapshot = std::map<std::string, std::string>;
inline constexpr std::size_t index_stride = 32;
inline constexpr std::size_t max_rows = 200000;
inline constexpr std::uint64_t max_table_bytes = 80ull * 1024 * 1024;

// The destination must be a new, private temporary file.
void write_table(const std::filesystem::path& path, const std::vector<Entry>& rows);
class Table {
public:
    explicit Table(const std::filesystem::path& path);
    // Outer optional distinguishes no row from an explicit tombstone.
    [[nodiscard]] std::optional<Entry> find(const std::string& key);
    void visit(const std::function<void(const Entry&)>& visitor);
    [[nodiscard]] std::size_t rows() const noexcept { return count_; }
    [[nodiscard]] std::size_t index_entries() const noexcept { return index_.size(); }
private:
    struct Anchor { std::string key; std::uint64_t offset; std::size_t ordinal; };
    Entry read(std::uint64_t& offset, std::size_t ordinal);
    std::ifstream file_;
    std::uint64_t bytes_ = 0;
    std::size_t count_ = 0;
    std::vector<Anchor> index_;
    std::mutex mutex_;
};
enum class Fault { table_ready, before_publish, after_publish };
struct CheckpointInfo { std::uint64_t generation; std::size_t tables; std::uint64_t wal_bytes; };
struct CheckpointLookup { CheckpointInfo info; std::optional<std::string> value; };

// Caller MUST hold the exclusive WAL directory lock for the whole operation.
// These are derived snapshots, never authoritative recovery data.
CheckpointInfo publish(const std::filesystem::path& directory, const Snapshot& snapshot,
                       std::uint64_t wal_bytes, bool compact,
                       const std::function<void(Fault)>& fault = {});
CheckpointLookup lookup(const std::filesystem::path& directory, const std::string& key);
} // namespace atlasdb::sst
