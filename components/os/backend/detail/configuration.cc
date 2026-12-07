/**
 * @file configuration.cc
 * @brief Queries native system configuration and terminal sizes.
 */

#include "../../configuration.h"
#include "native-path.h"
#include "retry.h"

#if defined(NXR_OS_HAS_POSIX)
#include <sys/ioctl.h>
#include <unistd.h>
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
#include "../windows/crt-descriptor.h"

#include <io.h>
#include <windows.h>
#endif

namespace XOS::OS {
namespace {

#ifdef NXR_OS_HAS_POSIX
/**
 * @brief Separate an indeterminate POSIX numeric setting from an actual error.
 * @tparam Operation Native configuration call returning a long.
 * @param operation Query that uses errno to report errors.
 * @return Numeric configuration value or an error.
 */
template <class Operation>
Result<long> ReadNumber(Operation&& operation) {
    errno            = 0;
    const long value = operation();
    return value == -1 && errno != 0 ? Result<long>::Failure(Detail::ErrnoError())
                                     : Result<long>::Success(value);
}
#endif

}  // namespace

/**
 * @brief Query a native system-wide numeric setting.
 * @param name Native _SC_* selector.
 * @return Numeric setting or an error.
 */
Result<long> SysConf([[maybe_unused]] int name) {
#ifdef NXR_OS_HAS_POSIX
    return ReadNumber([=] { return ::sysconf(name); });
#else
    return Detail::Unsupported<long>();
#endif
}

/**
 * @brief Query a string setting, growing the buffer when the result changes size.
 * @param name Native _CS_* selector.
 * @return Owned string, empty optional, or an error.
 */
Result<std::optional<std::string>> ConfStr([[maybe_unused]] int name) {
#if defined(NXR_OS_HAS_POSIX) && defined(_CS_PATH)
    using Return = Result<std::optional<std::string>>;
    std::string value(64, '\0');
    for (;;) {
        errno           = 0;
        const auto size = ::confstr(name, value.data(), value.size());
        if (size == 0) {
            return errno ? Return::Failure(Detail::ErrnoError()) : Return::Success(std::nullopt);
        }
        if (size <= value.size()) {
            value.resize(size - 1);
            return Return::Success(std::optional<std::string>(std::move(value)));
        }
        if (size > value.max_size()) {
            return Return::Failure(std::make_error_code(std::errc::value_too_large));
        }
        value.resize(size);
    }
#else
    return Detail::Unsupported<std::optional<std::string>>();
#endif
}

/**
 * @brief Query a filesystem configuration setting for a path.
 * @param path Borrowed path.
 * @param name Native _PC_* selector.
 * @return Numeric value or an error.
 */
Result<long> PathConf([[maybe_unused]] XOS::Common::Path::PathView path, [[maybe_unused]] int name) {
#ifdef NXR_OS_HAS_POSIX
    return Detail::WithPath<long>(path, [name](const auto& native) {
        return ReadNumber([&] { return ::pathconf(native.c_str(), name); });
    });
#else
    return Detail::Unsupported<long>();
#endif
}

/**
 * @brief Query a filesystem configuration setting through a descriptor.
 * @param fd Borrowed descriptor.
 * @param name Native _PC_* selector.
 * @return Numeric value or an error.
 */
Result<long> FPathConf([[maybe_unused]] int fd, [[maybe_unused]] int name) {
#ifdef NXR_OS_HAS_POSIX
    return ReadNumber([=] { return ::fpathconf(fd, name); });
#else
    return Detail::Unsupported<long>();
#endif
}

/**
 * @brief Read the active terminal window associated with a descriptor.
 * @param fd Borrowed descriptor.
 * @return Visible columns and lines or an error.
 */
Result<TerminalSize> GetTerminalSize([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX) && defined(TIOCGWINSZ)
    struct winsize size{};
    if (Detail::RetryInterrupted([&] { return ::ioctl(fd, TIOCGWINSZ, &size); }) < 0) {
        return Result<TerminalSize>::Failure(Detail::ErrnoError());
    }
    return Result<TerminalSize>::Success(TerminalSize{size.ws_col, size.ws_row});
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
    const auto handle = Detail::GetDescriptorHandle(fd);
    if (!handle) {
        return Result<TerminalSize>::Failure(handle.GetError());
    }
    CONSOLE_SCREEN_BUFFER_INFO size{};
    if (!GetConsoleScreenBufferInfo(handle.GetValue(), &size)) {
        return Result<TerminalSize>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
    }
    return Result<TerminalSize>::Success(TerminalSize{
        static_cast<unsigned>(size.srWindow.Right - size.srWindow.Left + 1),
        static_cast<unsigned>(size.srWindow.Bottom - size.srWindow.Top + 1),
    });
#else
    return Detail::Unsupported<TerminalSize>();
#endif
}

}  // namespace XOS::OS
