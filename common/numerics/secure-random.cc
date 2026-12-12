/**
 * @file secure-random.cc
 * @brief Connects native entropy sources to unbiased numeric sampling.
 */

#include "../files/large-file-offsets.h"

#include "secure-random.h"

#include <algorithm>
#include <limits>

#if defined(__EMSCRIPTEN__)
#include <cerrno>
#include <unistd.h>
#elif defined(__wasi__)
#include <wasi/api.h>
#elif defined(_WIN32) && !defined(__CYGWIN__)
#include <windows.h>
#include <bcrypt.h>
#elif defined(__APPLE__)
#include <CommonCrypto/CommonRandom.h>
#elif defined(__linux__)
#include "../functional/scope-exit.h"

#include <atomic>
#include <cerrno>
#include <fcntl.h>
#include <poll.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/sysmacros.h>
#include <unistd.h>
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
#include <stdlib.h>
#elif defined(__sun) || defined(_AIX) || defined(__HAIKU__) || defined(__CYGWIN__) || \
    defined(__BSD__)
#define XOS_RANDOM_POSIX_DEVICE
#include "../functional/scope-exit.h"

#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::Common {
namespace {

#if defined(__linux__) || defined(XOS_RANDOM_POSIX_DEVICE)
/**
 * @brief Bound the count passed to kernel read operations.
 */
constexpr std::size_t kReadChunk = 256 * 1024;

#if defined(__linux__)
/**
 * @brief Open and verify a Linux kernel random device without following a symlink.
 * @param path Native device node path.
 * @param deviceMinor Expected minor number under Linux memory-device major 1.
 * @return Owned close-on-exec descriptor or a system error.
 */
Result<int, std::error_code> OpenRandomDevice(const char* path, unsigned int deviceMinor) noexcept {
    using Opened = Result<int, std::error_code>;
    int descriptor;
    do {
        descriptor = open(path, O_RDONLY | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) {
        const auto error = errno;
        if (error == ENOENT || error == ENODEV || error == ENXIO || error == ELOOP) {
            return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
        return Opened::Failure(std::error_code(error, std::generic_category()));
    }
    ScopeExit closeDevice([descriptor]() noexcept { close(descriptor); });

    struct stat status{};
    int         verified;
    do {
        verified = fstat(descriptor, &status);
    } while (verified < 0 && errno == EINTR);
    if (verified < 0) {
        return Opened::Failure(std::error_code(errno, std::generic_category()));
    }
    if (!S_ISCHR(status.st_mode) || major(status.st_rdev) != 1 ||
        minor(status.st_rdev) != deviceMinor) {
        return Opened::Failure(std::make_error_code(std::errc::operation_not_supported));
    }
    closeDevice.Release();
    return Opened::Success(descriptor);
}

/**
 * @brief Wait for the kernel to accumulate entropy before reading the legacy urandom device.
 * @return Empty status when ready or the OS error.
 */
std::error_code WaitForEntropy() noexcept {
    // Only cache success. An interrupted or failed caller must not prevent a later retry.
    static std::atomic<bool> ready{false};
    if (ready.load(std::memory_order_relaxed)) {
        return {};
    }
    const auto device = OpenRandomDevice("/dev/random", 8);
    if (!device) {
        return device.GetError();
    }
    const auto      descriptor = device.GetValue();
    const ScopeExit closeDevice([descriptor]() noexcept { close(descriptor); });
    pollfd          event{descriptor, POLLIN, 0};
    int             count;
    do {
        count = poll(&event, 1, -1);
    } while (count < 0 && errno == EINTR);
    if (count < 0) {
        return {errno, std::generic_category()};
    }
    if (count != 1 || (event.revents & POLLIN) == 0) {
        return std::make_error_code(std::errc::io_error);
    }
    ready.store(true, std::memory_order_relaxed);
    return {};
}

#endif

/**
 * @brief Read a complete buffer from the system random device.
 * @param output Pending destination bytes.
 * @return Empty status on success or a system error.
 */
std::error_code ReadRandomDevice(std::span<std::byte> output) noexcept {
#if defined(__linux__)
    const auto device = OpenRandomDevice("/dev/urandom", 9);
    if (!device) {
        return device.GetError();
    }
    const auto      descriptor = device.GetValue();
    const ScopeExit closeDevice([descriptor]() noexcept { close(descriptor); });
    if (const auto status = WaitForEntropy(); status) {
        return status;
    }
#else
    // System device paths may be symlinks. Verify the opened descriptor before reading it.
    int flags = O_RDONLY | O_NONBLOCK;
#ifdef O_CLOEXEC
    flags |= O_CLOEXEC;
#endif
    int descriptor;
    do {
        descriptor = open("/dev/urandom", flags);
    } while (descriptor < 0 && errno == EINTR);
    if (descriptor < 0) {
        return std::error_code(errno, std::generic_category());
    }
    const ScopeExit closeDevice([descriptor]() noexcept { close(descriptor); });
    struct stat     status{};
    int             verified;
    do {
        verified = fstat(descriptor, &status);
    } while (verified < 0 && errno == EINTR);
    if (verified < 0) {
        return std::error_code(errno, std::generic_category());
    }
    if (!S_ISCHR(status.st_mode)) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
#endif

    while (!output.empty()) {
        const auto count = read(descriptor, output.data(), std::min(output.size(), kReadChunk));
        if (count < 0 && errno == EINTR) {
            continue;
        }
        if (count <= 0) {
            return count < 0 ? std::error_code(errno, std::generic_category())
                             : std::make_error_code(std::errc::io_error);
        }
        output = output.subspan(static_cast<std::size_t>(count));
    }
    return {};
}
#endif

}  // namespace

/**
 * @brief Fill every destination byte using the native cryptographic random source.
 * @param output Destination range, possibly empty.
 * @return Empty status or a system error. The destination may be partially written on failure.
 */
std::error_code FillRandomBytes(std::span<std::byte> output) noexcept {
    if (output.empty()) {
        return {};
    }
#if defined(__EMSCRIPTEN__)
    // getentropy accepts at most 256 bytes per call, including on the Node.js runtime.
    while (!output.empty()) {
        const auto chunk = std::min(output.size(), std::size_t{256});
        if (getentropy(output.data(), chunk) != 0) {
            return {errno, std::generic_category()};
        }
        output = output.subspan(chunk);
    }
    return {};
#elif defined(__wasi__)
    const auto error = __wasi_random_get(reinterpret_cast<std::uint8_t*>(output.data()), output.size());
    return {static_cast<int>(error), std::generic_category()};
#elif defined(_WIN32) && !defined(__CYGWIN__)
    while (!output.empty()) {
        const auto chunk = std::min(output.size(), std::size_t{std::numeric_limits<ULONG>::max()});
        if (BCryptGenRandom(
                nullptr,
                reinterpret_cast<PUCHAR>(output.data()),
                static_cast<ULONG>(chunk),
                BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
            return std::make_error_code(std::errc::io_error);
        }
        output = output.subspan(chunk);
    }
    return {};
#elif defined(__APPLE__)
    return CCRandomGenerateBytes(output.data(), output.size()) == kCCSuccess
               ? std::error_code{}
               : std::make_error_code(std::errc::io_error);
#elif defined(__linux__)
#ifdef SYS_getrandom
    // The syscall also works with older Android and Linux libc versions that lack a wrapper.
    while (!output.empty()) {
        const auto count =
            syscall(SYS_getrandom, output.data(), std::min(output.size(), kReadChunk), 0U);
        if (count > 0) {
            output = output.subspan(static_cast<std::size_t>(count));
            continue;
        }
        if (count == 0) {
            return std::make_error_code(std::errc::io_error);
        }
        const auto error = errno;
        if (error == EINTR) {
            continue;
        }
        if (error == ENOSYS || error == EPERM || error == EACCES || error == ENOTSUP) {
            return ReadRandomDevice(output);
        }
        return {error, std::generic_category()};
    }
    return {};
#else
    return ReadRandomDevice(output);
#endif
#elif defined(__FreeBSD__) || defined(__OpenBSD__) || defined(__NetBSD__) || defined(__DragonFly__)
    arc4random_buf(output.data(), output.size());
    return {};
#elif defined(XOS_RANDOM_POSIX_DEVICE)
    return ReadRandomDevice(output);
#else
    return std::make_error_code(std::errc::operation_not_supported);
#endif
}

/**
 * @brief Use every bit of a native unsigned 64-bit word as a random sample.
 * @return Full-range sample or a random-source error.
 */
Result<std::uint64_t, std::error_code> RandomUint64() noexcept {
    using Sample = Result<std::uint64_t, std::error_code>;
    std::uint64_t word;
    const auto    error = FillRandomBytes(std::as_writable_bytes(std::span(&word, 1)));
    return error ? Sample::Failure(error) : Sample::Success(word);
}

/**
 * @brief Discard the incomplete cycle before reducing a sample modulo the bound.
 * @param limit Positive exclusive upper bound.
 * @return Uniform reduced sample or an error.
 */
Result<std::uint64_t, std::error_code> RandomBelow(std::uint64_t limit) noexcept {
    using Sample = Result<std::uint64_t, std::error_code>;
    if (limit == 0) {
        return Sample::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (limit == 1) {
        return Sample::Success(0);
    }
    // Unsigned subtraction makes the threshold equal to 2^64 modulo limit.
    const auto threshold = (std::uint64_t{0} - limit) % limit;
    for (;;) {
        const auto draw = RandomUint64();
        if (!draw) {
            return draw;
        }
        if (draw.GetValue() >= threshold) {
            return Sample::Success(draw.GetValue() % limit);
        }
    }
}

/**
 * @brief Offset an unsigned sample using wide intermediates for the inclusive interval.
 * @param minimum Inclusive lower bound.
 * @param maximum Inclusive upper bound.
 * @return Signed sample or an error.
 */
Result<std::int32_t, std::error_code> RandomIntInclusive(
    std::int32_t minimum,
    std::int32_t maximum) noexcept {
    using Sample = Result<std::int32_t, std::error_code>;
    if (minimum > maximum) {
        return Sample::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto width = static_cast<std::uint64_t>(static_cast<std::int64_t>(maximum) - minimum) + 1;
    const auto draw  = RandomBelow(width);
    return draw ? Sample::Success(static_cast<std::int32_t>(
                      minimum + static_cast<std::int64_t>(draw.GetValue())))
                : Sample::Failure(draw.GetError());
}

/**
 * @brief Use the upper 53 bits to represent an exact fraction strictly less than one.
 * @return Binary64 sample or a random-source error.
 */
Result<double, std::error_code> RandomDouble() noexcept {
    using Sample    = Result<double, std::error_code>;
    const auto draw = RandomUint64();
    return draw ? Sample::Success(static_cast<double>(draw.GetValue() >> 11) * 0x1p-53)
                : Sample::Failure(draw.GetError());
}

/**
 * @brief Use the upper 24 bits to represent an exact fraction strictly less than one.
 * @return Binary32 sample or a random-source error.
 */
Result<float, std::error_code> RandomFloat() noexcept {
    using Sample    = Result<float, std::error_code>;
    const auto draw = RandomUint64();
    return draw ? Sample::Success(static_cast<float>(draw.GetValue() >> 40) * 0x1p-24f)
                : Sample::Failure(draw.GetError());
}

/**
 * @brief Read one unbiased bit from the operating-system generator.
 * @return Boolean sample or a random-source error.
 */
Result<bool, std::error_code> RandomBool() noexcept {
    using Sample = Result<bool, std::error_code>;
    std::byte  byte;
    const auto error = FillRandomBytes(std::span(&byte, 1));
    return error ? Sample::Failure(error) : Sample::Success((byte & std::byte{1}) != std::byte{0});
}

}  // namespace XOS::Common
