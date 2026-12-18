#pragma once

#include "atlasdb/engine.hpp"

#include <array>
#include <cstddef>
#include <iosfwd>
#include <string>
#include <string_view>

namespace atlasdb {

enum class Command { blank, invalid, too_long, get, set, erase, exists, expire, ttl, ping, stats, help, quit };
struct ParsedCommand {
    Command command = Command::invalid;
    std::array<std::string, 2> arguments{};
};

// Room for maximum default key/value with every byte escaped, plus syntax.
inline constexpr std::size_t max_cli_line_bytes = 2 * (1024 + 1024 * 1024) + 32;

[[nodiscard]] ParsedCommand parse_command(std::string_view line);
// One session, one engine. Interactive mode emits prompts; batch mode does not.
int run_cli(Engine& engine, std::istream& input, std::ostream& output, bool interactive);

} // namespace atlasdb
