/**
 * @file runtime-tests.cc
 * @brief Exercise a native SDK whose interface API fails at runtime.
 */

#include <lanhello/lanhello.h>

#include <atomic>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <ifaddrs.h>

namespace {

/**
 * @brief Failure injected into the test executable's interface list implementation.
 */
std::atomic<int> failure = ENOTSUP;

}  // namespace

/**
 * @brief Stand in for the linked system API without opening network sockets.
 * @param addresses Output list, unused when enumeration fails.
 * @return The POSIX failure sentinel with the selected error in errno.
 */
extern "C" int getifaddrs([[maybe_unused]] ifaddrs** addresses) noexcept(
    noexcept(::getifaddrs(addresses))) {
    errno = failure.load();
    return -1;
}

/**
 * @brief Pair the test symbols so static libc need not link its combined implementation.
 * @param addresses An unexpected list since the test never returns a successful inventory.
 */
extern "C" void freeifaddrs(ifaddrs* addresses) noexcept(noexcept(::freeifaddrs(addresses))) {
    if (addresses) {
        std::abort();
    }
}

/**
 * @brief Verify unsupported stays distinct from a recoverable permission failure.
 * @return Zero if both the synchronous and asynchronous paths preserve the error.
 */
int main() {
    using namespace std::chrono_literals;
    using namespace XOS::LanHello;

    /*
     * The capability query must not open sockets or enumerate interfaces. Only an actual
     * publication encounters the missing operation and becomes inactive.
     */
    if (!IsSupported()) {
        std::fprintf(stderr, "Expected the linked native backend\n");
        return 1;
    }
    for (const int code : {ENOTSUP, ENOSYS}) {
        failure.store(code);
        const Discovery local("Unavailable runtime", 8080);
        constexpr auto  unsupported = std::errc::operation_not_supported;
        auto            task        = local.ScanAsync(60s);
        if (!local.Id().empty() || local.PublicationError() != unsupported || !task.IsReady() ||
            task.GetResult().error_ != unsupported || local.TryScan(60s).error_ != unsupported) {
            std::fprintf(stderr, "An unsupported runtime left a scan or publication active\n");
            return 1;
        }
        unsigned calls = 0;
        local.ScanAsync(
            [&](ScanResult result) {
                if (result.error_ == unsupported && !result.canceled_) {
                    ++calls;
                }
            },
            60s);
        if (calls != 1) {
            std::fprintf(stderr, "Expected one immediate unsupported callback\n");
            return 1;
        }
    }

    /*
     * A permission failure should leave a recoverable publication on the same I/O loop.
     */
    failure.store(EACCES);
    const Discovery restricted("Restricted runtime", 8081);
    if (restricted.Id().empty() || restricted.PublicationError() != std::errc::permission_denied ||
        restricted.TryScan(50ms).error_ != std::errc::permission_denied) {
        std::fprintf(stderr, "A permission failure was mistaken for an unsupported platform\n");
        return 1;
    }
    return 0;
}
