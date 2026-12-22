/**
 * @file file-io.cc
 * @brief Implements native raw I/O using POSIX and Windows CRT descriptors.
 */

#include "file-io.h"
#include "native-platform.h"

#ifndef NXR_IO_GENERIC
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <limits>
#include <sys/stat.h>

#ifdef NXR_IO_WINDOWS_CRT
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <io.h>
#include <windows.h>
#if defined(_MSC_VER) && defined(_DEBUG)
#include <crtdbg.h>
#endif
#else
#ifdef NXR_IO_POSIX_SIGNALS
#include <pthread.h>
#include <signal.h>
#endif
#include <unistd.h>
#endif

#if defined(NXR_IO_WINDOWS_CRT) && defined(__MINGW32__) && defined(_UCRT)
// Some MinGW SDKs omit this declaration even though UCRT exports it.
extern "C" __declspec(dllimport)
_invalid_parameter_handler __cdecl _set_thread_local_invalid_parameter_handler(
    _invalid_parameter_handler);
#endif
#endif

namespace XOS::IO {

#ifndef NXR_IO_GENERIC
namespace {

#if defined(NXR_IO_WINDOWS_CRT) && (!defined(__MINGW32__) || defined(_UCRT))
/**
 * @brief Convert invalid CRT descriptor arguments to errno without altering other threads.
 */
class ScopedInvalidParameter {
public:

    /**
     * @brief Install an errno-compatible handler for the current thread.
     */
    ScopedInvalidParameter() noexcept
        : previous_(::_set_thread_local_invalid_parameter_handler(Ignore)) {
    }

    /**
     * @brief Restore the caller's handler for this thread.
     */
    ~ScopedInvalidParameter() {
        const int error = errno;
        ::_set_thread_local_invalid_parameter_handler(previous_);
        errno = error;
    }

private:

    /**
     * @brief Allow the CRT to return its documented status for invalid arguments.
     * @param expression Unused failed expression.
     * @param function Unused CRT function name.
     * @param file Unused CRT source path.
     * @param line Unused source line.
     * @param reserved Unused runtime data.
     */
    static void Ignore(
        const wchar_t* /*expression*/,
        const wchar_t* /*function*/,
        const wchar_t* /*file*/,
        unsigned /*line*/,
        std::uintptr_t /*reserved*/) noexcept {
    }

    /**
     * @brief Handler that was active on entry.
     */
    _invalid_parameter_handler previous_;
};
#endif

#ifdef NXR_IO_WINDOWS_CRT
#if defined(_MSC_VER) && defined(_DEBUG)
// Debug UCRT reports the validation assertion before calling the invalid-parameter
// handler. Only consume reports from this thread's descriptor probe.
thread_local bool probingDescriptor = false;

int __cdecl HandleDescriptorReport(int type, wchar_t*, int* result) noexcept {
    if (!probingDescriptor || type != _CRT_ASSERT) {
        return FALSE;
    }
    *result = 0;
    return TRUE;
}
#endif

std::intptr_t NativeHandle(int descriptor) noexcept {
#if defined(_MSC_VER) && defined(_DEBUG)
    const bool installed = ::_CrtSetReportHookW2(_CRT_RPTHOOK_INSTALL, HandleDescriptorReport) >= 0;
    probingDescriptor = true;
    const auto handle = ::_get_osfhandle(descriptor);
    probingDescriptor = false;
    if (installed) {
        ::_CrtSetReportHookW2(_CRT_RPTHOOK_REMOVE, HandleDescriptorReport);
    }
    return handle;
#else
    return ::_get_osfhandle(descriptor);
#endif
}
#endif

/**
 * @brief Normalize missing system operations while preserving other native failures.
 * @param error Native status captured at the point of failure.
 * @return Portable unsupported status or the original error.
 */
std::error_code GetError(std::error_code error = {errno, std::generic_category()}) noexcept {
    if (IsUnsupported(error)) {
        return std::make_error_code(std::errc::operation_not_supported);
    }
    return error ? error : std::make_error_code(std::errc::io_error);
}

/**
 * @brief Close a descriptor once, even if an interrupted close reports failure.
 * @param descriptor Owned native descriptor.
 * @return Native return code.
 */
int CloseDescriptor(int descriptor) noexcept {
#ifdef NXR_IO_WINDOWS_CRT
#if !defined(__MINGW32__) || defined(_UCRT)
    const ScopedInvalidParameter scope;
#endif
    return ::_close(descriptor);
#else
    return ::close(descriptor);
#endif
}

/**
 * @brief Prevent a newly owned path descriptor from leaking to child processes.
 * @param descriptor Live descriptor returned from an opener.
 * @return Empty status or a platform error.
 */
std::error_code SetNonInheritable(int descriptor) noexcept {
#ifdef NXR_IO_WINDOWS_CRT
#if !defined(__MINGW32__) || defined(_UCRT)
    const ScopedInvalidParameter scope;
#endif
    const auto native = NativeHandle(descriptor);
    if (native == -1 || native == -2) {
        return std::make_error_code(std::errc::bad_file_descriptor);
    }
    if (!::SetHandleInformation(reinterpret_cast<HANDLE>(native), HANDLE_FLAG_INHERIT, 0)) {
        return GetError({static_cast<int>(::GetLastError()), std::system_category()});
    }
#elif defined(NXR_IO_WASM_FILES)
    // WebAssembly descriptors cannot be inherited by an exec'd process.
    static_cast<void>(descriptor);
#else
    int flags;
    do {
        flags = ::fcntl(descriptor, F_GETFD);
    } while (flags < 0 && errno == EINTR);
    if (flags < 0) {
        return GetError();
    }
    if (!(flags & FD_CLOEXEC)) {
        int status;
        do {
            status = ::fcntl(descriptor, F_SETFD, flags | FD_CLOEXEC);
        } while (status < 0 && errno == EINTR);
        if (status < 0) {
            return GetError();
        }
    }
#endif
    return {};
}

/**
 * @brief Convert validated access fields to native open flags.
 * @param mode Access and creation policy.
 * @return Native flags, including non-inheritance when available.
 */
int GetFlags(Mode mode) noexcept {
    // The Windows CRT can hide the unprefixed POSIX aliases in strict builds.
#ifdef NXR_IO_WINDOWS_CRT
    constexpr int kRead      = _O_RDONLY;
    constexpr int kWrite     = _O_WRONLY;
    constexpr int kUpdate    = _O_RDWR;
    constexpr int kCreate    = _O_CREAT;
    constexpr int kTruncate  = _O_TRUNC;
    constexpr int kAppend    = _O_APPEND;
    constexpr int kExclusive = _O_EXCL;
#else
    constexpr int kRead      = O_RDONLY;
    constexpr int kWrite     = O_WRONLY;
    constexpr int kUpdate    = O_RDWR;
    constexpr int kCreate    = O_CREAT;
    constexpr int kTruncate  = O_TRUNC;
    constexpr int kAppend    = O_APPEND;
    constexpr int kExclusive = O_EXCL;
#endif
    int flags = mode.update_ ? kUpdate : (mode.action_ == 'r' ? kRead : kWrite);
    switch (mode.action_) {
    case 'w': flags |= kCreate | kTruncate; break;
    case 'a': flags |= kCreate | kAppend; break;
    case 'x': flags |= kCreate | kExclusive; break;
    default:  break;
    }
#ifdef NXR_IO_WINDOWS_CRT
    flags |= _O_BINARY | _O_NOINHERIT;
#elif defined(O_CLOEXEC)
    flags |= O_CLOEXEC;
#endif
    return flags;
}

/**
 * @brief Issue a platform seek using the widest supported offset.
 * @param descriptor Borrowed native descriptor.
 * @param offset Signed offset in bytes.
 * @param origin Native seek origin.
 * @return Updated byte cursor or a negative value on failure.
 */
std::int64_t SeekDescriptor(int descriptor, std::int64_t offset, int origin) noexcept {
#ifdef NXR_IO_WINDOWS_CRT
    return ::_lseeki64(descriptor, offset, origin);
#else
    if (!std::in_range<off_t>(offset)) {
        errno = EOVERFLOW;
        return -1;
    }
    return ::lseek(descriptor, static_cast<off_t>(offset), origin);
#endif
}

#ifdef NXR_IO_POSIX_SIGNALS
/**
 * @brief Write a POSIX stream without changing the host's process-wide SIGPIPE policy.
 * @param descriptor Borrowed native descriptor.
 * @param data Borrowed source buffer.
 * @param size Number of bytes to write.
 * @param sequential Whether the descriptor may be a pipe or socket.
 * @return Native write count or -1 with errno set.
 */
ssize_t
WriteDescriptor(int descriptor, const void* data, std::size_t size, bool sequential) noexcept {
    if (!sequential) {
        return ::write(descriptor, data, size);
    }

    // Block SIGPIPE only for this thread while writing to a pipe or socket.
    sigset_t signals;
    sigset_t previous;
    static_cast<void>(sigemptyset(&signals));
    static_cast<void>(sigaddset(&signals, SIGPIPE));
    if (const int status = ::pthread_sigmask(SIG_BLOCK, &signals, &previous)) {
        errno = status;
        return -1;
    }

    sigset_t   pending;
    const bool consume = sigismember(&previous, SIGPIPE) == 0 && ::sigpending(&pending) == 0 &&
                         sigismember(&pending, SIGPIPE) == 0;
    const auto count = ::write(descriptor, data, size);
    const int  saved = errno;
    if (count < 0 && saved == EPIPE && consume && ::sigpending(&pending) == 0 &&
        sigismember(&pending, SIGPIPE) == 1) {
        // Discard only the signal generated by this failed call. The host may already ignore it.
        int signal = 0;
        static_cast<void>(::sigwait(&signals, &signal));
    }
    static_cast<void>(::pthread_sigmask(SIG_SETMASK, &previous, nullptr));
    errno = saved;
    return count;
}
#endif

}  // namespace
#endif

/**
 * @brief Store a validated descriptor and its ownership policy.
 * @param descriptor Live native descriptor.
 * @param mode Access mode.
 * @param closeDescriptor Whether to close the descriptor.
 * @param seekable Whether seeking is supported.
 */
FileIO::FileIO(int descriptor, Mode mode, bool closeDescriptor, bool seekable) noexcept
    : descriptor_(descriptor), mode_(mode), owns_descriptor_(closeDescriptor), seekable_(seekable),
      seek_before_write_(seekable && mode.action_ == 'a') {
}

/**
 * @brief Release the native descriptor if this stream owns it.
 */
FileIO::~FileIO() {
    static_cast<void>(Close());
}

/**
 * @brief Open the requested path, then transfer descriptor ownership to a raw stream.
 * @param path Native path.
 * @param mode Requested access and creation policy.
 * @param opener Optional application opener.
 * @return Owned stream or the opening error.
 */
Result<std::unique_ptr<FileIO>>
FileIO::Open(const std::filesystem::path& path, Mode mode, FileOpener opener) {
    using Return = Result<std::unique_ptr<FileIO>>;
    if (path.empty() ||
        path.native().find(std::filesystem::path::value_type{}) != path.native().npos ||
        std::string_view("rwax").find(mode.action_) == std::string_view::npos) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }

#ifdef NXR_IO_GENERIC
    static_cast<void>(opener);
    return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
    const int flags      = GetFlags(mode);
    int       descriptor = -1;
    if (opener) {
        const auto opened = opener(path, flags);
        if (!opened) {
            return Return::Failure(opened.GetError());
        }
        descriptor = opened.GetValue();
    } else {
        do {
#ifdef NXR_IO_WINDOWS_CRT
            descriptor = ::_wopen(path.c_str(), flags, _S_IREAD | _S_IWRITE);
#else
            descriptor = ::open(path.c_str(), flags, 0666);
#endif
        } while (descriptor < 0 && errno == EINTR);
        if (descriptor < 0) {
            return Return::Failure(GetError());
        }
    }

    // Disarm only after stream construction so validation and allocation failures cannot leak.
    const auto closer = [](int* value) { static_cast<void>(CloseDescriptor(*value)); };
    std::unique_ptr<int, decltype(closer)> guard(descriptor < 0 ? nullptr : &descriptor, closer);
    if (descriptor < 0) {
        return Return::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    if (const auto error = SetNonInheritable(descriptor)) {
#ifdef NXR_IO_WINDOWS_CRT
        // A custom opener can return a stale descriptor. It cannot be closed a second time.
        if (opener && error == std::errc::bad_file_descriptor) {
            static_cast<void>(guard.release());
        }
#endif
        return Return::Failure(error);
    }
    auto stream = FromDescriptor(descriptor, mode, true);
    if (stream) {
        if (!opener) {
            // GetFlags already requested atomic append where supported by the OS.
            stream.GetValue()->seek_before_write_ = false;
        }
        static_cast<void>(guard.release());
    }
    return stream;
#endif
}

/**
 * @brief Validate and wrap a descriptor without truncating it.
 * @param descriptor Borrowed native descriptor during validation.
 * @param mode Stream access.
 * @param closeDescriptor Whether to adopt the descriptor on success.
 * @return Stream or an error.
 */
Result<std::unique_ptr<FileIO>>
FileIO::FromDescriptor(int descriptor, Mode mode, bool closeDescriptor) {
    using Return = Result<std::unique_ptr<FileIO>>;
    if (descriptor < 0 || std::string_view("rwax").find(mode.action_) == std::string_view::npos) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_IO_GENERIC
    static_cast<void>(closeDescriptor);
    return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
#else
#ifdef NXR_IO_WINDOWS_CRT
#if !defined(__MINGW32__) || defined(_UCRT)
    const ScopedInvalidParameter scope;
#endif
    // Validate the handle before querying metadata, which may fail without setting errno.
    const auto native = NativeHandle(descriptor);
    if (native == -1 || native == -2) {
        return Return::Failure(std::make_error_code(std::errc::bad_file_descriptor));
    }
    struct _stat64 info{};
    if (::_fstat64(descriptor, &info) != 0) {
        return Return::Failure(GetError());
    }
    if ((info.st_mode & _S_IFMT) == _S_IFDIR) {
        return Return::Failure(std::make_error_code(std::errc::is_a_directory));
    }
    if (::_setmode(descriptor, _O_BINARY) < 0) {
        return Return::Failure(GetError());
    }
#else
    struct stat info{};
    if (::fstat(descriptor, &info) != 0) {
        return Return::Failure(GetError());
    }
    if (S_ISDIR(info.st_mode)) {
        return Return::Failure(std::make_error_code(std::errc::is_a_directory));
    }
#endif

    const bool seekable = SeekDescriptor(descriptor, 0, SEEK_CUR) >= 0;
    if (mode.action_ == 'a' && seekable && SeekDescriptor(descriptor, 0, SEEK_END) < 0) {
        return Return::Failure(GetError());
    }
    return Return::Success(
        std::unique_ptr<FileIO>(new FileIO(descriptor, mode, closeDescriptor, seekable)));
#endif
}

/**
 * @brief Make an open stream responsible for descriptor lifetime.
 */
void FileIO::AdoptDescriptor() noexcept {
    owns_descriptor_ = true;
}

/**
 * @brief Check declared read access while open.
 * @return True when readable.
 */
bool FileIO::IsReadable() const noexcept {
    return !IsClosed() && (mode_.update_ || mode_.action_ == 'r');
}

/**
 * @brief Check declared write access while open.
 * @return True when writable.
 */
bool FileIO::IsWritable() const noexcept {
    return !IsClosed() && (mode_.update_ || mode_.action_ != 'r');
}

/**
 * @brief Check the availability of the descriptor cursor.
 * @return True for an open seekable descriptor.
 */
bool FileIO::IsSeekable() const noexcept {
    return !IsClosed() && seekable_;
}

/**
 * @brief Query the descriptor terminal status.
 * @return Native terminal status or a closed-stream error.
 */
Result<bool> FileIO::IsTTY() const {
    if (IsClosed()) {
        return Result<bool>::Failure(Unavailable());
    }
#ifdef NXR_IO_GENERIC
    return Result<bool>::Failure(Unavailable());
#else
    errno = 0;
#ifdef NXR_IO_WINDOWS_CRT
    const bool terminal = ::_isatty(descriptor_) != 0;
#else
    const bool terminal = ::isatty(descriptor_) != 0;
#endif
    if (!terminal && errno != 0 && errno != ENOTTY) {
        return Result<bool>::Failure(GetError());
    }
    return Result<bool>::Success(terminal);
#endif
}

/**
 * @brief Borrow the current descriptor.
 * @return Descriptor or a closed-stream error.
 */
Result<int> FileIO::GetDescriptor() const {
    return IsClosed() ? Result<int>::Failure(Unavailable()) : Result<int>::Success(descriptor_);
}

/**
 * @brief Read once, retrying interruptions with no reported progress.
 * @param output Writable destination.
 * @return Single native transfer count and status.
 */
Transfer FileIO::ReadInto(std::span<std::byte> output) {
#ifdef NXR_IO_GENERIC
    return BinaryIOBase::ReadInto(output);
#else
    if (!IsReadable()) {
        return {0, Unavailable()};
    }
    if (output.empty()) {
        return {};
    }
#ifdef NXR_IO_WINDOWS_CRT
    constexpr auto kLimit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    int            count;
    do {
        count = ::_read(
            descriptor_, output.data(), static_cast<unsigned>(std::min(output.size(), kLimit)));
    } while (count < 0 && errno == EINTR);
#else
    constexpr auto kLimit = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());
    ssize_t        count;
    do {
        count = ::read(descriptor_, output.data(), std::min(output.size(), kLimit));
    } while (count < 0 && errno == EINTR);
#endif
    return count < 0 ? Transfer{0, GetError()} : Transfer{static_cast<std::size_t>(count), {}};
#endif
}

/**
 * @brief Write once, retrying interruptions with no reported progress.
 * @param input Borrowed bytes.
 * @return Single native transfer count and status.
 */
Transfer FileIO::Write(std::span<const std::byte> input) {
#ifdef NXR_IO_GENERIC
    return BinaryIOBase::Write(input);
#else
    if (!IsWritable()) {
        return {0, Unavailable()};
    }
    if (input.empty()) {
        return {};
    }
    if (seek_before_write_ && SeekDescriptor(descriptor_, 0, SEEK_END) < 0) {
        return {0, GetError()};
    }
#ifdef NXR_IO_WINDOWS_CRT
    constexpr auto kLimit = static_cast<std::size_t>(std::numeric_limits<int>::max());
    int            count;
    do {
        count = ::_write(
            descriptor_, input.data(), static_cast<unsigned>(std::min(input.size(), kLimit)));
    } while (count < 0 && errno == EINTR);
#else
    constexpr auto kLimit = static_cast<std::size_t>(std::numeric_limits<ssize_t>::max());
    ssize_t        count;
    do {
#ifdef NXR_IO_WASM_FILES
        // The filesystem runtime reports a write error directly, without delivering SIGPIPE.
        count = ::write(descriptor_, input.data(), std::min(input.size(), kLimit));
#else
        count =
            WriteDescriptor(descriptor_, input.data(), std::min(input.size(), kLimit), !seekable_);
#endif
    } while (count < 0 && errno == EINTR);
#endif
    return count < 0 ? Transfer{0, GetError()} : Transfer{static_cast<std::size_t>(count), {}};
#endif
}

/**
 * @brief Reposition the native descriptor.
 * @param offset Signed byte offset.
 * @param origin Base for the move.
 * @return Native cursor or a reported error.
 */
Result<std::int64_t> FileIO::Seek(std::int64_t offset, SeekOrigin origin) {
#ifdef NXR_IO_GENERIC
    return IOBase::Seek(offset, origin);
#else
    if (!IsSeekable()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    int nativeOrigin;
    switch (origin) {
    case SeekOrigin::BEGIN:   nativeOrigin = SEEK_SET; break;
    case SeekOrigin::CURRENT: nativeOrigin = SEEK_CUR; break;
    case SeekOrigin::END:     nativeOrigin = SEEK_END; break;
    default:
        return Result<std::int64_t>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto position = SeekDescriptor(descriptor_, offset, nativeOrigin);
    return position < 0 ? Result<std::int64_t>::Failure(GetError())
                        : Result<std::int64_t>::Success(position);
#endif
}

/**
 * @brief Set native length independently of the cursor.
 * @param size New byte length or the current position.
 * @return The requested length or a stream error.
 */
Result<std::int64_t> FileIO::Truncate(std::optional<std::int64_t> size) {
#ifdef NXR_IO_GENERIC
    return IOBase::Truncate(size);
#else
    using Return = Result<std::int64_t>;
    if (!IsWritable() || !IsSeekable()) {
        return Return::Failure(Unavailable());
    }
    if (!size) {
        const auto position = Tell();
        if (!position) {
            return position;
        }
        size = position.GetValue();
    }
    if (*size < 0) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
#ifdef NXR_IO_WINDOWS_CRT
    if (const auto error = ::_chsize_s(descriptor_, *size)) {
        return Return::Failure(GetError({error, std::generic_category()}));
    }
#else
    if (!std::in_range<off_t>(*size)) {
        return Return::Failure(std::make_error_code(std::errc::value_too_large));
    }
    int status;
    do {
        status = ::ftruncate(descriptor_, static_cast<off_t>(*size));
    } while (status < 0 && errno == EINTR);
    if (status < 0) {
        return Return::Failure(GetError());
    }
#endif
    return Return::Success(*size);
#endif
}

/**
 * @brief Invalidate the wrapper and close an owned descriptor exactly once.
 * @return Empty status or a native error.
 */
std::error_code FileIO::Close() {
    if (IsClosed()) {
        return {};
    }
    MarkClosed();
#ifdef NXR_IO_GENERIC
    return {};
#else
    return owns_descriptor_ && CloseDescriptor(descriptor_) != 0 ? GetError() : std::error_code{};
#endif
}

}  // namespace XOS::IO
