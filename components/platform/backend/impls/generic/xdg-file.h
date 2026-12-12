/**
 * @file xdg-file.h
 * @brief Reads bounded XDG settings and launchers on native and standalone Unix builds.
 */

#ifndef NXR_PLATFORM_BACKEND_GENERIC_XDG_FILE_H
#define NXR_PLATFORM_BACKEND_GENERIC_XDG_FILE_H

#include "common/files/util.h"

#if defined(NXR_PLATFORM_PORTABLE)
#include "common/functional/scope-exit.h"

#include <array>
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace XOS::Platform::Internal {

/**
 * @brief Reads a regular file without blocking on a FIFO or trusting its initial size.
 * @param path Absolute location from the directory or shortcut resolver.
 * @param limit Maximum accepted file size, including growth during the read.
 * @return Complete contents or a filesystem error.
 */
[[nodiscard]] inline Common::Result<std::vector<std::uint8_t>, std::error_code> ReadXdgFile(
    const std::filesystem::path& path,
    std::size_t                  limit) {
#if defined(NXR_PLATFORM_PORTABLE)
    using Contents = Common::Result<std::vector<std::uint8_t>, std::error_code>;
    int flags      = O_RDONLY | O_NONBLOCK;
#if defined(O_CLOEXEC)
    flags |= O_CLOEXEC;
#endif
    const int fd = open(path.c_str(), flags);
    if (fd < 0) {
        return Contents::Failure(std::error_code(errno, std::generic_category()));
    }
    Common::ScopeExit closeFile([fd]() noexcept { close(fd); });
    struct stat       info{};
    if (fstat(fd, &info) != 0) {
        return Contents::Failure(std::error_code(errno, std::generic_category()));
    }
    if (!S_ISREG(info.st_mode)) {
        return Contents::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    std::vector<std::uint8_t>      output;
    std::array<std::uint8_t, 4096> chunk;
    /*
     * Files can change after fstat. Stop at EOF and enforce the bound before each append.
     */
    for (;;) {
        const auto count = read(fd, chunk.data(), chunk.size());
        if (count < 0) {
            if (errno == EINTR) {
                continue;
            }
            return Contents::Failure(std::error_code(errno, std::generic_category()));
        }
        if (count == 0) {
            return Contents::Success(std::move(output));
        }
        if (static_cast<std::size_t>(count) > limit - output.size()) {
            return Contents::Failure(std::make_error_code(std::errc::file_too_large));
        }
        output.insert(output.end(), chunk.begin(), chunk.begin() + count);
    }
#else
    return Common::ReadFile(path, limit);
#endif
}

}  // namespace XOS::Platform::Internal

#endif  // NXR_PLATFORM_BACKEND_GENERIC_XDG_FILE_H
