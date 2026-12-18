#pragma once

#include <string_view>

namespace atlasdb {

// A build identifier, not a claim that a database release exists.
[[nodiscard]] std::string_view version() noexcept;

}  // namespace atlasdb
