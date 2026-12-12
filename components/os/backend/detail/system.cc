/**
 * @file system.cc
 * @brief Implements platform identity and CPU queries.
 */

#include "../../system.h"
#include "result.h"

#include "common/numerics/secure-random.h"

#include <thread>

#if defined(NXR_OS_HAS_NATIVE) && defined(_WIN32)
#include <windows.h>
#elif defined(NXR_OS_HAS_POSIX)
#include <unistd.h>
#endif

namespace XOS::OS {

/**
 * @brief Report the platform's operating system module family.
 * @return Name or unsupported.
 */
Result<std::string_view> GetName() noexcept {
#if defined(NXR_OS_HAS_NATIVE) && defined(_WIN32)
    return Result<std::string_view>::Success("nt");
#elif defined(NXR_OS_HAS_POSIX)
    return Result<std::string_view>::Success("posix");
#else
    return Detail::Unsupported<std::string_view>();
#endif
}

/**
 * @brief Return the current process identifier.
 * @return Current PID or unsupported.
 */
Result<std::int64_t> GetPid() noexcept {
#if defined(NXR_OS_HAS_NATIVE) && defined(_WIN32)
    return Result<std::int64_t>::Success(::GetCurrentProcessId());
#elif defined(NXR_OS_HAS_POSIX)
    return Result<std::int64_t>::Success(::getpid());
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

#ifndef NXR_OS_HAS_WINDOWS_CRT
/**
 * @brief Read the current parent process identifier.
 * @return Parent PID or unsupported.
 */
Result<std::int64_t> GetPpid() noexcept {
#ifdef NXR_OS_HAS_POSIX
    return Result<std::int64_t>::Success(::getppid());
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}
#endif

/**
 * @brief Read the logical processor count from the C++ runtime.
 * @return CPU count, an empty optional, or unsupported.
 */
Result<std::optional<unsigned>> GetCpuCount() noexcept {
#ifdef NXR_OS_HAS_NATIVE
    const auto count = std::thread::hardware_concurrency();
    return Result<std::optional<unsigned>>::Success(count ? std::optional(count) : std::nullopt);
#else
    return Detail::Unsupported<std::optional<unsigned>>();
#endif
}

/**
 * @brief Fill newly allocated storage with operating system entropy.
 * @param size Number of requested bytes.
 * @return Owned bytes, unsupported, or a random source error.
 */
Result<std::vector<std::byte>> Urandom([[maybe_unused]] std::size_t size) {
#if defined(NXR_OS_HAS_NATIVE) &&                                                           \
    (defined(_WIN32) || defined(__APPLE__) || defined(__linux__) || defined(__FreeBSD__) || \
     defined(__NetBSD__) || defined(__OpenBSD__) || defined(__DragonFly__))
    using Return = Result<std::vector<std::byte>>;
    std::vector<std::byte> bytes;
    if (size > bytes.max_size()) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    bytes.resize(size);
    const auto error = XOS::Common::FillRandomBytes(bytes);
    return error ? Return::Failure(error) : Return::Success(std::move(bytes));
#else
    return Detail::Unsupported<std::vector<std::byte>>();
#endif
}

}  // namespace XOS::OS
