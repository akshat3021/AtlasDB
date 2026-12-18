#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <stdexcept>

namespace atlasdb {
enum class Durability { sync, buffered };

// Injection seam for deterministic storage failure tests; never exposed via CLI.
enum class StorageFaultPoint { after_length_write, before_sync };
struct StorageOptions {
    std::filesystem::path directory;
    Durability durability = Durability::sync;
    std::uint64_t max_wal_bytes = 256ull * 1024 * 1024;
    std::function<void(StorageFaultPoint)> test_fault{};
};
class StorageError : public std::runtime_error {
public:
    using std::runtime_error::runtime_error;
};
} // namespace atlasdb
