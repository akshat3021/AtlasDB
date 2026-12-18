#include "atlasdb/build_info.hpp"

#include <iostream>

int main() {
    if (atlasdb::version() != EXPECTED_VERSION) {
        std::cerr << "Version differs from build configuration\n";
        return 1;
    }
    return 0;
}
