#pragma once
#include "atlasdb/engine.hpp"

#include <atomic>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iosfwd>

namespace atlasdb {
struct ServerOptions {
    std::uint16_t port=6380; // 0 selects an ephemeral port.
    std::size_t max_clients=8;
    std::chrono::milliseconds idle_timeout{30000};
    std::chrono::milliseconds request_timeout{5000}; // from first byte, absolute deadline
};
// One loopback-only listener. Returns when stop is set; all workers are joined.
int run_server(Engine& engine, const ServerOptions& options, const std::atomic<bool>& stop,
               std::ostream& output);
} // namespace atlasdb
