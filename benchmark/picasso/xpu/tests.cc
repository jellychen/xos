/**
 * @file tests.cc
 * @brief Exercise the default hardware adapter.
 */

#include "pixel-tests.h"

#include <cstdio>
#include <exception>

/**
 * @brief Run regression checks on the preferred hardware.
 * @return Nonzero on failure.
 */
int main() {
    try {
        XOS::Picasso::Benchmark::CheckDevice({});
        std::puts("Picasso Xpu pixels passed");
        return 0;
    } catch (const std::exception& error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
