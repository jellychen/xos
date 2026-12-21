/**
 * @file ram-geometry.cc
 * @brief Checks high memory arithmetic without allocating terabytes on the host.
 */

#include "arch/arm64/high-memory.h"

#include <cstdio>

namespace {

using namespace XOS::MiniOS::Detail;
using namespace XOS::MiniOS::Detail::HighMemory;

/**
 * @brief Computes the actual direct-map capacity after aperture and metadata reservations.
 * @param limit Exclusive firmware limit.
 * @return Data pages or zero if any block would overwrite its own counter storage.
 */
constexpr size_t Capacity(uintptr_t limit) noexcept {
    size_t total = 0;
    for (uintptr_t base = kFirst; base < limit; base += kBlock) {
        const auto pages = Payload(base, limit);
        if (pages) {
            const auto end   = limit - base < kBlock ? limit : base + kBlock;
            const auto first = end - pages * kUserPage;
            if (first < base + (end - base) / kUserPage * sizeof(uint32_t) ||
                ((end - kUserPage) & kFrameMask) != end - kUserPage) {
                return 0;
            }
            total += pages;
        }
    }
    return total;
}

static_assert(Limit(UINTPTR_MAX, 0) == (1ull << 32));
static_assert(Limit(UINTPTR_MAX, 2) == (1ull << 40));
static_assert(Limit(UINTPTR_MAX, 3) == kLimit);
static_assert(Limit(kFirst + 4095, 5) == kFirst);
static_assert(Payload(kFirst, kFirst + kUserPage) == 0);
static_assert(Payload(kFirst, kFirst + 2 * kUserPage) == 1);
static_assert(Capacity(kFirst) == 0);
static_assert(Capacity(kLimit) == (2048 - 1 - 4) * 261888ull);

}  // namespace

/**
 * @brief Prints checked geometry separately from machine boot results.
 */
int main() {
    std::printf(
        "2 TiB geometry only, high data pages %zu, address range and metadata PASS\n",
        Capacity(kLimit));
}
