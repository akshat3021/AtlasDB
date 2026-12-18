#pragma once

#include "atlasdb/engine.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace atlasdb::wire {
inline constexpr std::uint32_t max_payload = 1052672;
enum class Command : std::uint8_t { get=1, set=2, erase=3, exists=4, ping=5, stats=6, expire=7, ttl=8 };
enum class Code : std::uint8_t { ok=0, not_found=1, invalid_request=2, limit_exceeded=3,
                                 io_error=4, internal_error=5, server_busy=6 };
struct Request { Command command; std::vector<std::string> args; };
struct Response { Code code; std::vector<std::string> fields; };

// A decoder returns false on malformed payload; out is unchanged on failure.
[[nodiscard]] bool decode_request(std::string_view payload, Request& out);
[[nodiscard]] std::string encode_response(const Response& response);
[[nodiscard]] std::uint32_t read_length(std::string_view four_bytes);
[[nodiscard]] Response dispatch(Engine& engine, const Request& request);
} // namespace atlasdb::wire
