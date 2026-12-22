/**
 * @file descriptor-options.cc
 * @brief Implements native descriptor controls and additional I/O operations.
 */

#include "../../descriptor-options.h"
#include "../../descriptor.h"
#include "result.h"
#include "retry.h"

#include <algorithm>
#include <climits>
#include <utility>

#ifdef NXR_OS_HAS_POSIX
#include <fcntl.h>
#include <unistd.h>
#if defined(__linux__) && !defined(__ANDROID__) && !defined(__OHOS__)
#include <sys/syscall.h>
#endif
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
#include "../windows/crt-descriptor.h"

#include <fcntl.h>
#include <io.h>
#endif

namespace XOS::OS {

/**
 * @brief Create a pair of non-inheritable I/O descriptors.
 * @return Caller-owned read and write descriptors or an error.
 */
Result<PipeEnds> Pipe() {
#ifdef NXR_OS_HAS_POSIX
#if defined(__linux__) && defined(O_CLOEXEC)
    const auto atomic = Pipe2(O_CLOEXEC);
    if (atomic || !IsUnsupported(atomic.GetError())) {
        return atomic;
    }
#endif
    PipeEnds ends{};
    if (Detail::RetryInterrupted([&] { return ::pipe(ends.data()); }) < 0) {
        return Result<PipeEnds>::Failure(Detail::ErrnoError());
    }
    // Platforms without atomic pipe flags require marking the ends before returning them.
    for (int fd : ends) {
        const auto status = SetInheritable(fd, false);
        if (!status) {
            static_cast<void>(Close(ends[0]));
            static_cast<void>(Close(ends[1]));
            return Result<PipeEnds>::Failure(status.GetError());
        }
    }
    return Result<PipeEnds>::Success(ends);
#elif defined(NXR_OS_HAS_WINDOWS_CRT)
    PipeEnds  ends{};
    const int status = ::_pipe(ends.data(), 4096, _O_BINARY | _O_NOINHERIT);
    return status < 0 ? Result<PipeEnds>::Failure(Detail::ErrnoError())
                      : Result<PipeEnds>::Success(ends);
#else
    return Detail::Unsupported<PipeEnds>();
#endif
}

/**
 * @brief Create a pipe using the kernel's flag-aware entry point.
 * @param flags Native pipe flags.
 * @return Caller-owned read and write descriptors or an error.
 */
Result<PipeEnds> Pipe2([[maybe_unused]] int flags) {
#if defined(NXR_OS_HAS_POSIX) && defined(__linux__)
    PipeEnds  ends{};
    const int status = Detail::RetryInterrupted([&] { return ::pipe2(ends.data(), flags); });
    return status < 0 ? Result<PipeEnds>::Failure(Detail::ErrnoError())
                      : Result<PipeEnds>::Success(ends);
#else
    return Detail::Unsupported<PipeEnds>();
#endif
}

/**
 * @brief Duplicate a descriptor and apply the requested inheritance semantics.
 * @param fd Open source descriptor.
 * @param destination Destination descriptor number.
 * @param inheritable Whether the destination should be inherited by a child.
 * @return Destination descriptor or an error.
 */
Result<int>
Dup2([[maybe_unused]] int fd, [[maybe_unused]] int destination, [[maybe_unused]] bool inheritable) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
#if defined(NXR_OS_HAS_POSIX) && defined(__linux__) && defined(O_CLOEXEC)
    if (!inheritable && fd != destination) {
        const int duplicate =
            Detail::RetryInterrupted([=] { return ::dup3(fd, destination, O_CLOEXEC); });
        if (duplicate >= 0) {
            return Result<int>::Success(duplicate);
        }
        if (errno != ENOSYS) {
            return Result<int>::Failure(Detail::ErrnoError());
        }
    }
#endif
#ifdef NXR_OS_HAS_POSIX
    const int duplicate = Detail::RetryInterrupted([=] { return ::dup2(fd, destination); });
#else
    const int duplicate =
        Detail::WithInvalidParameterHandler([=] { return ::_dup2(fd, destination); });
#endif
    if (duplicate < 0) {
        return Result<int>::Failure(Detail::ErrnoError());
    }
    const auto status = SetInheritable(destination, inheritable);
    if (!status) {
        if (fd != destination) {
            static_cast<void>(Close(destination));
        }
        return Result<int>::Failure(status.GetError());
    }
    return Result<int>::Success(destination);
#else
    return Detail::Unsupported<int>();
#endif
}

/**
 * @brief Close each descriptor in a half-open range.
 * @param first First descriptor number, clamped at zero.
 * @param end Exclusive end of the range.
 * @return Success or unsupported.
 */
Result<void> CloseRange([[maybe_unused]] int first, [[maybe_unused]] int end) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    first = std::max(0, first);
#if defined(NXR_OS_HAS_WINDOWS_CRT) && (defined(_MSC_VER) || defined(_UCRT))
    // UCRT low-level descriptors occupy 128 blocks of 64 slots. Avoid billions
    // of invalid CRT calls when the caller supplies INT_MAX as the upper bound.
    constexpr int kDescriptorLimit = 8192;
    end = std::min(end, kDescriptorLimit);
#endif
    if (first >= end) {
        return Result<void>::Success();
    }
#if defined(NXR_OS_HAS_POSIX) && defined(__linux__) && defined(SYS_close_range) && \
    !defined(__ANDROID__) && !defined(__OHOS__)
    /*
     * The kernel uses an inclusive last descriptor. Older kernels and restricted runtimes
     * can reject the bulk operation, in which case individual closes retain their semantics.
     */
    if (::syscall(
            SYS_close_range, static_cast<unsigned>(first), static_cast<unsigned>(end - 1), 0U) ==
        0) {
        return Result<void>::Success();
    }
#endif
    for (int fd = first; fd < end; ++fd) {
        static_cast<void>(Close(fd));
    }
    return Result<void>::Success();
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Read one chunk directly into borrowed output storage.
 * @param fd Borrowed descriptor.
 * @param output Destination buffer.
 * @return Bytes read or an error.
 */
Result<std::size_t> ReadInto(
    [[maybe_unused]] int                  fd,
    [[maybe_unused]] std::span<std::byte> output) {
#if defined(NXR_OS_HAS_POSIX) || defined(NXR_OS_HAS_WINDOWS_CRT)
    using Return = Result<std::size_t>;
#ifdef NXR_OS_HAS_POSIX
    if (!std::in_range<ssize_t>(output.size())) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    const auto count =
        Detail::RetryInterrupted([&] { return ::read(fd, output.data(), output.size()); });
#else
    if (output.size() > INT_MAX) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    std::byte empty{};
    const int count = Detail::WithInvalidParameterHandler([&] {
        return ::_read(
            fd, output.empty() ? &empty : output.data(), static_cast<unsigned>(output.size()));
    });
#endif
    return count < 0 ? Return::Failure(Detail::ErrnoError())
                     : Return::Success(static_cast<std::size_t>(count));
#else
    return Detail::Unsupported<std::size_t>();
#endif
}

/**
 * @brief Read from an absolute offset without changing the descriptor's cursor.
 * @param fd Borrowed descriptor.
 * @param size Maximum byte count.
 * @param offset Absolute offset in bytes.
 * @return Owned bytes or a read error.
 */
Result<std::vector<std::byte>> PRead(
    [[maybe_unused]] int          fd,
    [[maybe_unused]] std::size_t  size,
    [[maybe_unused]] std::int64_t offset) {
#ifdef NXR_OS_HAS_POSIX
    using Return = Result<std::vector<std::byte>>;
    std::vector<std::byte> bytes;
    if (size > bytes.max_size() || !std::in_range<ssize_t>(size) || !std::in_range<off_t>(offset)) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    bytes.resize(size);
    const auto count = Detail::RetryInterrupted(
        [&] { return ::pread(fd, bytes.data(), size, static_cast<off_t>(offset)); });
    if (count < 0) {
        return Return::Failure(Detail::ErrnoError());
    }
    bytes.resize(static_cast<std::size_t>(count));
    return Return::Success(std::move(bytes));
#else
    return Detail::Unsupported<std::vector<std::byte>>();
#endif
}

/**
 * @brief Write at an absolute offset without changing the descriptor's cursor.
 * @param fd Borrowed descriptor.
 * @param bytes Borrowed source data.
 * @param offset Absolute offset in bytes.
 * @return Written count or a write error.
 */
Result<std::size_t> PWrite(
    [[maybe_unused]] int                        fd,
    [[maybe_unused]] std::span<const std::byte> bytes,
    [[maybe_unused]] std::int64_t               offset) {
#ifdef NXR_OS_HAS_POSIX
    using Return = Result<std::size_t>;
    if (!std::in_range<ssize_t>(bytes.size()) || !std::in_range<off_t>(offset)) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    const auto count = Detail::RetryInterrupted(
        [&] { return ::pwrite(fd, bytes.data(), bytes.size(), static_cast<off_t>(offset)); });
    return count < 0 ? Return::Failure(Detail::ErrnoError())
                     : Return::Success(static_cast<std::size_t>(count));
#else
    return Detail::Unsupported<std::size_t>();
#endif
}

/**
 * @brief Read the native nonblocking flag.
 * @param fd Borrowed descriptor.
 * @return True for blocking mode or an error.
 */
Result<bool> GetBlocking([[maybe_unused]] int fd) {
#ifdef NXR_OS_HAS_POSIX
    const int flags = Detail::RetryInterrupted([=] { return ::fcntl(fd, F_GETFL); });
    return flags < 0 ? Result<bool>::Failure(Detail::ErrnoError())
                     : Result<bool>::Success((flags & O_NONBLOCK) == 0);
#else
    return Detail::Unsupported<bool>();
#endif
}

/**
 * @brief Toggle nonblocking mode while retaining other mutable flags.
 * @param fd Borrowed descriptor.
 * @param blocking True to perform blocking I/O.
 * @return Success or an error.
 */
Result<void> SetBlocking([[maybe_unused]] int fd, [[maybe_unused]] bool blocking) {
#ifdef NXR_OS_HAS_POSIX
    const int flags = Detail::RetryInterrupted([=] { return ::fcntl(fd, F_GETFL); });
    if (flags < 0) {
        return Result<void>::Failure(Detail::ErrnoError());
    }
    const int updated = blocking ? flags & ~O_NONBLOCK : flags | O_NONBLOCK;
    if (updated == flags) {
        return Result<void>::Success();
    }
    return Detail::CheckStatus(
        Detail::RetryInterrupted([=] { return ::fcntl(fd, F_SETFL, updated); }));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Switch the working directory to an open directory descriptor.
 * @param fd Borrowed directory descriptor.
 * @return Success or an error.
 */
Result<void> FChdir([[maybe_unused]] int fd) {
#ifdef NXR_OS_HAS_POSIX
    return Detail::CheckStatus(Detail::RetryInterrupted([=] { return ::fchdir(fd); }));
#else
    return Detail::Unsupported<void>();
#endif
}

}  // namespace XOS::OS
