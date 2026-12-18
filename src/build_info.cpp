#include "atlasdb/build_info.hpp"

#ifndef ATLASDB_VERSION
#error "ATLASDB_VERSION must be defined by the build system"
#endif

namespace atlasdb {

std::string_view version() noexcept {
    return ATLASDB_VERSION;
}

}  // namespace atlasdb
