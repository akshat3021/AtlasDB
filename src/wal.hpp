#pragma once

#include "atlasdb/storage.hpp"
#include "atlasdb/wal_codec.hpp"

#include <memory>

namespace atlasdb {
enum class AppendResult { ok, full, failed, allocation_failed };
class Wal {
public:
    using Replay = std::function<void(const wal::Record&)>;
    Wal(StorageOptions options, const Replay& replay);
    ~Wal();
    Wal(const Wal&) = delete;
    Wal& operator=(const Wal&) = delete;
    AppendResult append(wal::Op op, std::string_view key, std::string_view value, std::uint64_t at_ms = 0);
    [[nodiscard]] bool healthy() const noexcept { return healthy_; }
    [[nodiscard]] std::uint64_t bytes() const noexcept { return bytes_; }
    [[nodiscard]] std::uint64_t repaired_bytes() const noexcept { return repaired_; }
    [[nodiscard]] Durability durability() const noexcept { return options_.durability; }
private:
    class File;
    StorageOptions options_;
    std::unique_ptr<File> file_;
    std::uint64_t bytes_ = 0;
    std::uint64_t sequence_ = 0;
    std::uint64_t repaired_ = 0;
    bool healthy_ = true;
};
} // namespace atlasdb
