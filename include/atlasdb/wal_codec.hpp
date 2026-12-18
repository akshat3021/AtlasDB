#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

namespace atlasdb::wal {
inline constexpr std::size_t header_size = 16;
inline constexpr std::uint32_t fixed_body_size = 25;
inline constexpr std::uint32_t max_key_size = 1024;
inline constexpr std::uint32_t max_value_size = 1024 * 1024;
inline constexpr std::uint32_t max_body_size = fixed_body_size + max_key_size + max_value_size;

enum class Op : std::uint8_t { set = 1, erase = 2 };
struct Record {
    Op op;
    std::uint64_t sequence;
    std::string key;
    std::string value;
};

[[nodiscard]] std::uint32_t crc32(std::string_view bytes) noexcept;
[[nodiscard]] std::string header();
[[nodiscard]] std::uint32_t read_u32(std::string_view bytes, std::size_t offset);
[[nodiscard]] bool valid_body_size(std::uint32_t size) noexcept;
[[nodiscard]] std::string encode(Op op, std::uint64_t sequence, std::string_view key, std::string_view value);
// Validate even a partial frame's available structural fields before permitting tail repair.
// Input starts with the 4-byte length and includes at most one frame.
void validate_prefix(std::string_view bytes, std::uint64_t expected_sequence);
[[nodiscard]] Record decode(std::string_view frame, std::uint64_t expected_sequence);
} // namespace atlasdb::wal
