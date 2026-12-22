/**
 * @file descriptor.cc
 * @brief Implements descriptor operations through the Windows Universal CRT.
 */

#include "../../descriptor.h"
#include "../../descriptor-options.h"
#include "../detail/native-path.h"
#include "crt-descriptor.h"

#include <climits>
#include <cstdlib>

#include <fcntl.h>
#include <io.h>
#include <share.h>
#include <sys/stat.h>
#include <windows.h>

namespace XOS::OS {
namespace {

using Detail::WithInvalidParameterHandler;

}  // namespace

/**
 * @brief Open a non-inheritable descriptor for a UTF-16 path.
 * @param path Native path or UTF-8 text.
 * @param flags Native CRT O_* flags.
 * @param mode Creation mode. Owner read and write bits map to the CRT file mode.
 * @return Caller-owned descriptor or an error.
 */
Result<int> Open(XOS::Common::Path::PathView path, int flags, unsigned mode) {
    return Detail::WithPath<int>(path, [flags, mode](const auto& native) {
        int           fd                = -1;
        constexpr int kTranslationFlags = _O_TEXT | _O_WTEXT | _O_U16TEXT | _O_U8TEXT | _O_BINARY;
        const int     translation       = (flags & kTranslationFlags) ? 0 : _O_BINARY;
#if defined(__MINGW32__) && !defined(_UCRT)
        fd = ::_wsopen(
            native.c_str(),
            flags | _O_NOINHERIT | translation,
            _SH_DENYNO,
            static_cast<int>(mode & (_S_IREAD | _S_IWRITE)));
        return fd < 0 ? Result<int>::Failure(Detail::ErrnoError()) : Result<int>::Success(fd);
#else
        const int     error             = WithInvalidParameterHandler([&] {
            return ::_wsopen_s(
                &fd,
                native.c_str(),
                flags | _O_NOINHERIT | translation,
                _SH_DENYNO,
                static_cast<int>(mode & (_S_IREAD | _S_IWRITE)));
        });
        return error == 0 ? Result<int>::Success(fd)
                          : Result<int>::Failure(std::error_code(error, std::generic_category()));
#endif
    });
}

/**
 * @brief Release a CRT descriptor.
 * @param fd Descriptor owned by the caller until this call.
 * @return Success or a CRT error.
 */
Result<void> Close(int fd) {
    return Detail::CheckStatus(WithInvalidParameterHandler([fd] { return ::_close(fd); }));
}

/**
 * @brief Duplicate a CRT descriptor and clear inheritance from the duplicate.
 * @param fd Borrowed CRT descriptor.
 * @return Caller-owned duplicate or a CRT or Win32 error.
 */
Result<int> Dup(int fd) {
    const int duplicate = WithInvalidParameterHandler([fd] { return ::_dup(fd); });
    if (duplicate < 0) {
        return Result<int>::Failure(Detail::ErrnoError());
    }
    const auto status = SetInheritable(duplicate, false);
    if (!status) {
        static_cast<void>(Close(duplicate));
        return Result<int>::Failure(status.GetError());
    }
    return Result<int>::Success(duplicate);
}

/**
 * @brief Read one CRT chunk.
 * @param fd Borrowed CRT descriptor.
 * @param size Maximum byte count. One native read is limited to INT_MAX bytes.
 * @return Owned bytes, empty at EOF, or a CRT error.
 */
Result<std::vector<std::byte>> Read(int fd, std::size_t size) {
    using Return = Result<std::vector<std::byte>>;
    if (size > INT_MAX) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    std::vector<std::byte> bytes(size);
    const auto             count = ReadInto(fd, bytes);
    if (!count) {
        return Return::Failure(count.GetError());
    }
    bytes.resize(count.GetValue());
    return Return::Success(std::move(bytes));
}

/**
 * @brief Write one CRT chunk.
 * @param fd Borrowed CRT descriptor.
 * @param bytes Bytes to write. One native write is limited to INT_MAX bytes.
 * @return Number of bytes written or a CRT error.
 */
Result<std::size_t> Write(int fd, std::span<const std::byte> bytes) {
    using Return = Result<std::size_t>;
    if (bytes.size() > INT_MAX) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    const std::byte empty{};
    const int       count = WithInvalidParameterHandler([&] {
        return ::_write(
            fd, bytes.empty() ? &empty : bytes.data(), static_cast<unsigned>(bytes.size()));
    });
    return count < 0 ? Return::Failure(Detail::ErrnoError())
                     : Return::Success(static_cast<std::size_t>(count));
}

/**
 * @brief Seek using the CRT's 64-bit offset API.
 * @param fd Borrowed CRT descriptor.
 * @param offset Offset in bytes.
 * @param whence Native SEEK_* origin.
 * @return New offset or a CRT error.
 */
Result<std::int64_t> LSeek(int fd, std::int64_t offset, int whence) {
    using Return = Result<std::int64_t>;
    const auto position =
        WithInvalidParameterHandler([=] { return ::_lseeki64(fd, offset, whence); });
    return position < 0 ? Return::Failure(Detail::ErrnoError()) : Return::Success(position);
}

/**
 * @brief Flush the descriptor to storage through the CRT.
 * @param fd Borrowed CRT descriptor.
 * @return Success or a CRT error.
 */
Result<void> FSync(int fd) {
    return Detail::CheckStatus(WithInvalidParameterHandler([fd] { return ::_commit(fd); }));
}

/**
 * @brief Resize a CRT file with a 64-bit length.
 * @param fd Borrowed writable CRT descriptor.
 * @param size New byte length.
 * @return Success or a CRT error.
 */
Result<void> FTruncate(int fd, std::int64_t size) {
    if (size < 0) {
        return Result<void>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#if defined(__MINGW32__) && !defined(_UCRT)
    if (size > LONG_MAX) {
        return Result<void>::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Detail::CheckStatus(::_chsize(fd, static_cast<long>(size)));
#else
    const int error = WithInvalidParameterHandler([=] { return ::_chsize_s(fd, size); });
    return error == 0 ? Result<void>::Success()
                      : Result<void>::Failure(std::error_code(error, std::generic_category()));
#endif
}

/**
 * @brief Test whether a CRT descriptor refers to a character device.
 * @param fd Borrowed CRT descriptor.
 * @return True for a character device or false otherwise.
 */
Result<bool> IsATty(int fd) {
    return Result<bool>::Success(WithInvalidParameterHandler([fd] { return ::_isatty(fd); }) != 0);
}

/**
 * @brief Query the underlying Win32 handle's inheritance flag.
 * @param fd Borrowed CRT descriptor.
 * @return Inheritance flag or a CRT or Win32 error.
 */
Result<bool> GetInheritable(int fd) {
    const auto handle = Detail::GetDescriptorHandle(fd);
    if (!handle) {
        return Result<bool>::Failure(handle.GetError());
    }
    DWORD flags = 0;
    return GetHandleInformation(handle.GetValue(), &flags)
               ? Result<bool>::Success((flags & HANDLE_FLAG_INHERIT) != 0)
               : Result<bool>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
}

/**
 * @brief Set the underlying Win32 handle's inheritance flag.
 * @param fd Borrowed CRT descriptor.
 * @param inheritable Whether child processes may inherit the handle.
 * @return Success or a CRT or Win32 error.
 */
Result<void> SetInheritable(int fd, bool inheritable) {
    const auto handle = Detail::GetDescriptorHandle(fd);
    if (!handle) {
        return Result<void>::Failure(handle.GetError());
    }
    return SetHandleInformation(
               handle.GetValue(), HANDLE_FLAG_INHERIT, inheritable ? HANDLE_FLAG_INHERIT : 0)
               ? Result<void>::Success()
               : Result<void>::Failure(XOS::Common::Path::Detail::WinError(GetLastError()));
}

}  // namespace XOS::OS
