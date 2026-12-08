/**
 * @file entropy.cc
 * @brief POSIX system entropy for memberlist authentication nonces.
 */

#include "../entropy.h"

#include <cerrno>
#include <fcntl.h>
#include <unistd.h>

namespace XOS::Memberlist::Detail {

/**
 * @brief Reads cryptographic randomness from the kernel source.
 * @param bytes Required output bytes.
 * @return True only when the entire buffer was filled.
 */
bool FillEntropy(std::span<std::uint8_t> bytes) {
    const int source = open("/dev/urandom", O_RDONLY | O_CLOEXEC);
    if (source < 0) {
        return false;
    }
    while (!bytes.empty()) {
        const auto count = read(source, bytes.data(), bytes.size());
        if (count > 0) {
            bytes = bytes.subspan(static_cast<std::size_t>(count));
        } else if (count == 0 || errno != EINTR) {
            break;
        }
    }
    close(source);
    return bytes.empty();
}

}
