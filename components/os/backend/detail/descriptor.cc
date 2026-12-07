/**
 * @file descriptor.cc
 * @brief Implements descriptor operations or returns unsupported on other backends.
 */

#include "../../descriptor.h"
#include "../../descriptor-options.h"
#include "native-path.h"
#include "retry.h"

#ifdef NXR_OS_HAS_POSIX
#include <utility>

#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

namespace XOS::OS {

#ifdef NXR_OS_HAS_POSIX
namespace {

using Detail::RetryInterrupted;

/**
 * @brief Deliver EPIPE to the caller without changing the host's signal disposition.
 * @param fd Borrowed file descriptor.
 * @param bytes Borrowed bytes, valid until this call returns.
 * @return Bytes written, or a negative result with errno set.
 */
ssize_t WriteWithoutSigpipe(int fd, std::span<const std::byte> bytes) noexcept {
    sigset_t signals;
    sigset_t original;
    sigemptyset(&signals);
    sigaddset(&signals, SIGPIPE);
    if (const int status = ::pthread_sigmask(SIG_BLOCK, &signals, &original)) {
        errno = status;
        return -1;
    }

    sigset_t   pending;
    const bool consume = sigismember(&original, SIGPIPE) == 0 && ::sigpending(&pending) == 0 &&
                         sigismember(&pending, SIGPIPE) == 0;
    const auto count = RetryInterrupted([&] { return ::write(fd, bytes.data(), bytes.size()); });
    const int  saved = errno;
    if (count < 0 && saved == EPIPE && consume && ::sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == 1) {
        // Consume only the signal from this call and preserve an already pending host signal.
        int signal = 0;
        static_cast<void>(::sigwait(&signals, &signal));
    }
    static_cast<void>(::pthread_sigmask(SIG_SETMASK, &original, nullptr));
    errno = saved;
    return count;
}

/**
 * @brief Wrap an acquired file descriptor.
 * @param fd Nonnegative descriptor or a negative failure value.
 * @return Caller-owned descriptor or the current C runtime error.
 */
[[maybe_unused]] Result<int> FromDescriptor(int fd) noexcept {
    return fd < 0 ? Result<int>::Failure(Detail::ErrnoError()) : Result<int>::Success(fd);
}

}  // namespace
#endif

/**
 * @brief Open a non-inheritable descriptor (Python os.open).
 * @param path Path in UTF-8 on Windows or native bytes on POSIX.
 * @param flags Native O_* access and creation flags.
 * @param mode Creation permission bits before the process umask.
 * @return Caller-owned descriptor or an error.
 */
Result<int> Open(
    [[maybe_unused]] XOS::Common::Path::PathView path,
    [[maybe_unused]] int                    flags,
    [[maybe_unused]] unsigned               mode) {
#if defined(NXR_OS_HAS_POSIX) && defined(O_CLOEXEC)
    return Detail::WithPath<int>(path, [flags, mode](const auto& native) {
        return FromDescriptor(RetryInterrupted(
            [&] { return ::open(native.c_str(), flags | O_CLOEXEC, static_cast<mode_t>(mode)); }));
    });
#else
    return Detail::Unsupported<int>();
#endif
}

/**
 * @brief Close a descriptor (Python os.close).
 * @param fd Borrowed POSIX file descriptor.
 * @return Success or an error.
 */
Result<void> Close([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX)
    // A failed close may already have released the descriptor, so never retry it.
    return Detail::CheckStatus(::close(fd));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Duplicate a descriptor without making it inheritable (Python os.dup).
 * @param fd Borrowed POSIX file descriptor.
 * @return Caller-owned descriptor or an error.
 */
Result<int> Dup([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX) && defined(F_DUPFD_CLOEXEC)
    return FromDescriptor(RetryInterrupted([fd] { return ::fcntl(fd, F_DUPFD_CLOEXEC, 0); }));
#else
    return Detail::Unsupported<int>();
#endif
}

/**
 * @brief Read one chunk from a descriptor (Python os.read).
 * @param fd Borrowed POSIX file descriptor.
 * @param size Maximum number of bytes to read.
 * @return Owned bytes, empty at EOF, or an error.
 */
Result<std::vector<std::byte>> Read([[maybe_unused]] int fd, [[maybe_unused]] std::size_t size) {
#if defined(NXR_OS_HAS_POSIX)
    using Return = Result<std::vector<std::byte>>;
    std::vector<std::byte> bytes;
    if (size > bytes.max_size() || !std::in_range<ssize_t>(size)) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    bytes.resize(size);
    const auto count = ReadInto(fd, bytes);
    if (!count) {
        return Return::Failure(count.GetError());
    }
    bytes.resize(count.GetValue());
    return Return::Success(std::move(bytes));
#else
    return Detail::Unsupported<std::vector<std::byte>>();
#endif
}

/**
 * @brief Write one chunk to a descriptor (Python os.write).
 * @param fd Borrowed POSIX file descriptor.
 * @param bytes Borrowed bytes valid until the call returns.
 * @return Number of bytes written, possibly partial, or an error.
 */
Result<std::size_t> Write(
    [[maybe_unused]] int                        fd,
    [[maybe_unused]] std::span<const std::byte> bytes) {
#if defined(NXR_OS_HAS_POSIX)
    using Return = Result<std::size_t>;
    if (!std::in_range<ssize_t>(bytes.size())) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    const auto count = WriteWithoutSigpipe(fd, bytes);
    return count < 0 ? Return::Failure(Detail::ErrnoError())
                     : Return::Success(static_cast<std::size_t>(count));
#else
    return Detail::Unsupported<std::size_t>();
#endif
}

/**
 * @brief Reposition a descriptor (Python os.lseek).
 * @param fd Borrowed POSIX file descriptor.
 * @param offset Byte offset interpreted according to whence.
 * @param whence Native SEEK_* origin.
 * @return New offset in bytes or an error.
 */
Result<std::int64_t>
LSeek([[maybe_unused]] int fd, [[maybe_unused]] std::int64_t offset, [[maybe_unused]] int whence) {
#if defined(NXR_OS_HAS_POSIX)
    using Return = Result<std::int64_t>;
    if (!std::in_range<off_t>(offset)) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    const auto position = ::lseek(fd, static_cast<off_t>(offset), whence);
    return position < 0 ? Return::Failure(Detail::ErrnoError()) : Return::Success(position);
#else
    return Detail::Unsupported<std::int64_t>();
#endif
}

/**
 * @brief Flush data and metadata to storage (Python os.fsync).
 * @param fd Borrowed POSIX file descriptor.
 * @return Success or an error.
 */
Result<void> FSync([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX)
    return Detail::CheckStatus(RetryInterrupted([fd] { return ::fsync(fd); }));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Resize a file referred to by a descriptor (Python os.ftruncate).
 * @param fd Borrowed POSIX file descriptor.
 * @param size Desired length in bytes.
 * @return Success or an error.
 */
Result<void> FTruncate([[maybe_unused]] int fd, [[maybe_unused]] std::int64_t size) {
#if defined(NXR_OS_HAS_POSIX)
    if (!std::in_range<off_t>(size)) {
        return Result<void>::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Detail::CheckStatus(
        RetryInterrupted([fd, size] { return ::ftruncate(fd, static_cast<off_t>(size)); }));
#else
    return Detail::Unsupported<void>();
#endif
}

/**
 * @brief Test whether a descriptor refers to a terminal (Python os.isatty).
 * @param fd Borrowed POSIX file descriptor.
 * @return True for a terminal, false for other descriptors, or unsupported.
 */
Result<bool> IsATty([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX)
    return Result<bool>::Success(::isatty(fd) == 1);
#else
    return Detail::Unsupported<bool>();
#endif
}

/**
 * @brief Read a descriptor inheritance flag (Python os.get_inheritable).
 * @param fd Borrowed POSIX file descriptor.
 * @return True if inherited across exec, false otherwise, or an error.
 */
Result<bool> GetInheritable([[maybe_unused]] int fd) {
#if defined(NXR_OS_HAS_POSIX)
    const int flags = RetryInterrupted([fd] { return ::fcntl(fd, F_GETFD); });
    return flags < 0 ? Result<bool>::Failure(Detail::ErrnoError())
                     : Result<bool>::Success((flags & FD_CLOEXEC) == 0);
#else
    return Detail::Unsupported<bool>();
#endif
}

/**
 * @brief Change a descriptor inheritance flag (Python os.set_inheritable).
 * @param fd Borrowed POSIX file descriptor.
 * @param inheritable True to retain the descriptor when a child replaces its process image.
 * @return Success or an error.
 */
Result<void> SetInheritable([[maybe_unused]] int fd, [[maybe_unused]] bool inheritable) {
#if defined(NXR_OS_HAS_POSIX)
    const int flags = RetryInterrupted([fd] { return ::fcntl(fd, F_GETFD); });
    if (flags < 0) {
        return Result<void>::Failure(Detail::ErrnoError());
    }
    const int updated = inheritable ? flags & ~FD_CLOEXEC : flags | FD_CLOEXEC;
    if (flags == updated) {
        return Result<void>::Success();
    }
    return Detail::CheckStatus(
        RetryInterrupted([fd, updated] { return ::fcntl(fd, F_SETFD, updated); }));
#else
    return Detail::Unsupported<void>();
#endif
}

}  // namespace XOS::OS
