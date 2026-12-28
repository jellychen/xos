/**
 * @file stream.cc
 * @brief Stream lifetime, locking, buffering and positioning across storage types.
 */

#include "user/file-stream.h"
#include "user/format-output.h"
#include "user/locked-stream.h"
#if MINIOS_MODULE_memstream
#include "user/memstream.h"
#endif

#include "kernel/placement.h"
#include "user/include/errno.h"
#include "user/include/fcntl.h"
#include "user/include/limits.h"
#include "user/include/pthread.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/sys/stat.h"
#include "user/include/unistd.h"

namespace {

using XOS::MiniOS::Detail::Locked;

/*
 * Standard streams need no heap allocation until their first buffered transfer.
 * The diagnostic stream always writes directly unless explicitly reconfigured.
 */
constinit FILE g_input{.fd_ = STDIN_FILENO, .flags_ = O_RDONLY, .policy_ = _IOLBF};
constinit FILE g_output{.fd_ = STDOUT_FILENO, .flags_ = O_WRONLY, .policy_ = _IOLBF};
constinit FILE g_diagnostic{.fd_ = STDERR_FILENO, .flags_ = O_WRONLY, .policy_ = _IONBF};

/*
 * New handles prepend to the registry. A traversal pins the older chain without
 * retaining a global lock during a blocking read, write or stream acquisition.
 */
constinit pthread_mutex_t g_registry = PTHREAD_MUTEX_INITIALIZER;
constinit FILE*           g_head{};
constinit size_t          g_walkers{};

/**
 * @brief Decodes the access letter and order-independent stream modifiers.
 * @param mode Null-terminated mode supplied by the caller.
 * @return Open flags or -1 for an unsupported combination.
 */
int Mode(const char* mode) noexcept {
    int flags;
    switch (*mode) {
    case 'r': flags = O_RDONLY; break;
    case 'w': flags = O_WRONLY | O_TRUNC | O_CREAT; break;
    case 'a': flags = O_WRONLY | O_APPEND | O_CREAT; break;
    default:  errno = EINVAL; return -1;
    }
    for (const char* p = mode + 1; *p; ++p) {
        switch (*p) {
        case '+': flags = (flags & ~O_ACCMODE) | O_RDWR; break;
        case 'b': break;
        case 'e': flags |= O_CLOEXEC; break;
        case 'x': flags |= O_EXCL; break;
        default:  errno = EINVAL; return -1;
        }
    }
    return flags;
}

/**
 * @brief Prepares an existing descriptor without truncating or repositioning it.
 * @param fd Borrowed descriptor, retained on failure.
 * @param flags Requested mode, updated to include any existing append flag.
 * @return True after applying append and close-on-exec changes.
 */
bool Associate(int fd, int& flags) noexcept {
    const int status = fcntl(fd, F_GETFL);
    if (status < 0) {
        return false;
    }
    if ((status & O_ACCMODE) != O_RDWR && (status & O_ACCMODE) != (flags & O_ACCMODE)) {
        errno = EINVAL;
        return false;
    }

    flags |= status & O_APPEND;
    const bool append = (flags & O_APPEND) && !(status & O_APPEND);
    if (append && fcntl(fd, F_SETFL, status | O_APPEND) < 0) {
        return false;
    }
    if (flags & O_CLOEXEC) {
        const int prior = fcntl(fd, F_GETFD);
        if (prior < 0 || fcntl(fd, F_SETFD, prior | FD_CLOEXEC) < 0) {
            const int error = errno;
            if (append) {
                fcntl(fd, F_SETFL, status);
            }
            errno = error;
            return false;
        }
    }
    return true;
}

/**
 * @brief Publishes a complete stream only after all fallible setup is finished.
 * @param stream New dynamic handle with no registry membership.
 * @return The same handle for the opening operation.
 */
FILE* Register(FILE* stream) noexcept {
    pthread_mutex_lock(&g_registry);
    stream->next_ = g_head;
    g_head        = stream;
    pthread_mutex_unlock(&g_registry);
    return stream;
}

/**
 * @brief Allocates before opening so exhaustion leaves an existing file intact.
 * @param path Optional new file name, null for descriptor adoption.
 * @param fd Existing descriptor for fdopen.
 * @param mode Requested stream mode.
 * @return Registered handle or null, leaving the caller's descriptor intact on error.
 */
FILE* CreateStream(const char* path, int fd, const char* mode) noexcept {
    int flags = Mode(mode);
    if (flags < 0) {
        return nullptr;
    }
    void* storage = malloc(sizeof(FILE));
    if (!storage) {
        errno = ENOMEM;
        return nullptr;
    }
    if (path) {
        if (*mode == 'r') {
            flags &= ~O_EXCL;
        }
        fd = open(path, flags, 0666u);
    } else if (!Associate(fd, flags)) {
        fd = -1;
    }
    if (fd < 0) {
        const int error = errno;
        free(storage);
        errno = error;
        return nullptr;
    }
    return Register(new (storage) FILE{.fd_ = fd, .flags_ = flags});
}

/**
 * @brief Sweeps retired dynamic streams when no traversal can still see them.
 * @param unused Reserved for the thread cancellation hook.
 */
void FinishWalk(void* unused) noexcept {
    static_cast<void>(unused);
    pthread_mutex_lock(&g_registry);
    if (!--g_walkers) {
        FILE** link = &g_head;
        while (*link) {
            FILE* file = *link;
            if (file->retired_) {
                *link = file->next_;
                free(file);
            } else {
                link = &file->next_;
            }
        }
    }
    pthread_mutex_unlock(&g_registry);
}

/**
 * @brief Removes a closed handle or defers reclamation until the last active flush.
 * @param stream Disassociated handle with no application users remaining.
 */
void Retire(FILE* stream) noexcept {
    if (stream == &g_input || stream == &g_output || stream == &g_diagnostic) {
        return;
    }
    pthread_mutex_lock(&g_registry);
    if (g_walkers) {
        stream->retired_ = true;
    } else {
        FILE** link = &g_head;
        while (*link != stream) {
            link = &(*link)->next_;
        }
        *link = stream->next_;
        free(stream);
    }
    pthread_mutex_unlock(&g_registry);
}

/**
 * @brief Marks a sticky error and publishes its descriptor or library cause.
 * @param file Stream affected by the failure.
 * @param error Positive error number.
 * @return EOF.
 */
int Fail(FILE& file, int error) noexcept {
    file.error_ = true;
    errno       = error;
    return EOF;
}

/**
 * @brief Returns unread bytes, including a complete character returned by formatted input.
 */
off_t Unread(const FILE& file) noexcept {
    return static_cast<off_t>(file.end_ - file.first_) + file.push_count_;
}

/**
 * @brief Commits raw bytes to the selected backing store.
 * @param file Locked write stream.
 * @param source Contiguous bytes to commit.
 * @param count Available bytes.
 * @return Transferred byte count or -1 on failure.
 */
ssize_t Send(FILE& file, const char* source, size_t count) noexcept {
#if MINIOS_MODULE_memstream
    if (file.memory_) {
        const auto used = file.memory_->Write(source, count);
        return used ? static_cast<ssize_t>(used) : -1;
    }
#endif
    return write(file.fd_, source, count);
}

/**
 * @brief Flushes pending bytes or restores the visible position after read-ahead.
 * @param file Locked stream.
 * @param switching Require an actual seek before switching to output.
 * @return Zero or EOF, retaining unsent bytes after a short write.
 */
int Sync(FILE& file, bool switching = false) noexcept {
    if (file.writing_) {
        while (file.first_ < file.end_) {
            const auto sent = Send(file, file.buffer_ + file.first_, file.end_ - file.first_);
            if (sent <= 0) {
                return Fail(file, sent ? errno : EIO);
            }
            file.first_ += static_cast<size_t>(sent);
        }
#if MINIOS_MODULE_memstream
    } else if (file.memory_) {
        if (file.push_count_ && file.memory_->Seek(0, SEEK_CUR)) {
            return Fail(file, errno);
        }
#endif
    } else if (const auto pending = Unread(file)) {
        const int saved = errno;
        if (lseek(file.fd_, -pending, SEEK_CUR) < 0) {
            if (errno == ESPIPE && !switching) {
#if MINIOS_MODULE_wide_io
                /*
                 * Keep unread pipe bytes that cannot be fetched twice.
                 * A pushed wide character lives outside that read window.
                 */
                file.wide_push_ = WEOF;
#endif
                errno = saved;
                return 0;
            }
            return Fail(file, errno);
        }
    }
    file.first_ = file.end_ = 0;
    file.push_count_        = 0;
#if MINIOS_MODULE_wide_io
    file.wide_push_ = WEOF;
#endif
    return 0;
}

/**
 * @brief Flushes one live entry, tolerating handles closed during a traversal.
 */
int FlushEntry(FILE* file) noexcept {
    return Locked(file, [&] {
#if MINIOS_MODULE_memstream
        if (file->memory_) {
            const int result = Sync(*file);
            if (!result) {
                file->memory_->Publish();
            }
            return result;
        }
#endif
        return file->fd_ < 0 ? 0 : Sync(*file);
    });
}

/**
 * @brief Flushes every stream even if a previous one failed.
 * @return EOF with the first error, or zero after all transfers succeed.
 */
int FlushAll() noexcept {
    pthread_mutex_lock(&g_registry);
    FILE* first = g_head;
    ++g_walkers;
    pthread_mutex_unlock(&g_registry);
    MiniOSCleanup cleanup{FinishWalk, nullptr, nullptr};
    MiniOSPushCleanup(&cleanup);
    int   error      = 0;
    FILE* standard[] = {&g_input, &g_output, &g_diagnostic};
    for (auto* file : standard) {
        if (FlushEntry(file) && !error) {
            error = errno;
        }
    }
    for (auto* file = first; file; file = file->next_) {
        if (FlushEntry(file) && !error) {
            error = errno;
        }
    }
    MiniOSPopCleanup(1);
    if (error) {
        errno = error;
        return EOF;
    }
    return 0;
}

/**
 * @brief Closes the underlying descriptor even after a delayed output failure.
 * @return Zero or EOF, preserving the first reported failure.
 */
int Disconnect(FILE& file) noexcept {
    const int flush  = Sync(file);
    const int error  = errno;
    int       result = 0;
#if MINIOS_MODULE_memstream
    if (file.memory_) {
        file.memory_->Publish();
        if (file.memory_->private_) {
            free(file.memory_->data_);
        }
        file.memory_ = nullptr;
    } else
#endif
    {
        result = close(file.fd_);
    }
    file.fd_ = -1;
    if (file.owned_) {
        free(file.buffer_);
    }
    file.owned_  = false;
    file.buffer_ = nullptr;
    if (flush) {
        errno = error;
        return EOF;
    }
    return result;
}

/**
 * @brief Prepares a direction, obtaining a buffer lazily or falling back to direct I/O.
 * @param file Stream under the caller's lock.
 * @param output True for a write operation.
 * @return True if the transfer may proceed.
 */
bool PrepareTransfer(FILE& file, bool output) noexcept {
    if ((file.flags_ & O_ACCMODE) == (output ? O_RDONLY : O_WRONLY)) {
        Fail(file, EBADF);
        return false;
    }
    if (file.writing_ != output) {
        if (Sync(file, true)) {
            return false;
        }
        file.writing_ = output;
    }
    if (!file.buffer_ && file.policy_ != _IONBF) {
        const int saved = errno;
        file.buffer_    = static_cast<char*>(malloc(file.capacity_));
        file.owned_     = file.buffer_ != nullptr;
        if (!file.owned_) {
            file.policy_ = _IONBF;
        }
        errno = saved;
    }
    return true;
}

/**
 * @brief Establishes byte orientation and the requested transfer direction.
 * @param file Locked stream.
 * @param output True for output.
 * @return True when a byte transfer can begin.
 */
bool Prepare(FILE& file, bool output) noexcept {
    return file.BeginBytes() && PrepareTransfer(file, output);
}

/**
 * @brief Refills the read window only when all prefetched bytes are consumed.
 * @return Unsigned input byte or EOF with the appropriate indicator set.
 */
int NextByte(FILE& file) noexcept {
    if (file.push_count_) {
        return file.pushed_[--file.push_count_];
    }
#if MINIOS_MODULE_memstream
    if (file.memory_) {
        char byte;
        return !file.eof_ && file.memory_->Read(&byte, 1) ? static_cast<unsigned char>(byte) : EOF;
    }
#endif
    if (file.first_ == file.end_) {
        if (file.eof_) {
            return EOF;
        }
        unsigned char single;
        const auto    count = file.buffer_ ? read(file.fd_, file.buffer_, file.capacity_)
                                           : read(file.fd_, &single, 1);
        if (count < 0) {
            return Fail(file, errno);
        }
        if (!count) {
            file.eof_ = true;
            return EOF;
        }
        if (!file.buffer_) {
            return single;
        }
        file.first_ = 0;
        file.end_   = static_cast<size_t>(count);
    }
    return static_cast<unsigned char>(file.buffer_[file.first_++]);
}

/**
 * @brief Reads whole spans when possible, without exposing prefetched data twice.
 * @param file Stream already prepared for reading.
 * @param output Writable destination for length bytes.
 * @param length Maximum number of bytes.
 * @return Bytes copied before the limit, EOF or an I/O error.
 */
size_t ReadBytes(FILE& file, char* output, size_t length) noexcept {
    size_t done = 0;
    while (done < length && !file.eof_) {
        const size_t left = length - done;
        if (file.push_count_) {
            output[done++] = static_cast<char>(NextByte(file));
#if MINIOS_MODULE_memstream
        } else if (file.memory_) {
            done += file.memory_->Read(output + done, left);
#endif
        } else if (file.first_ < file.end_) {
            const size_t ready = file.end_ - file.first_;
            const size_t count = left < ready ? left : ready;
            memcpy(output + done, file.buffer_ + file.first_, count);
            file.first_ += count;
            done += count;
        } else if (!file.buffer_ || left >= file.capacity_) {
            const auto count = read(file.fd_, output + done, left);
            if (count < 0) {
                Fail(file, errno);
                break;
            }
            file.eof_ = !count;
            done += static_cast<size_t>(count);
        } else {
            const int value = NextByte(file);
            if (value == EOF) {
                break;
            }
            output[done++] = static_cast<char>(value);
        }
    }
    return done;
}

/**
 * @brief Buffers complete spans and commits each line ending before proceeding.
 * @param file Locked destination.
 * @param bytes Borrowed source.
 * @param length Number of bytes to accept.
 * @return Bytes accepted, excluding a chunk whose mandatory flush failed.
 */
size_t WriteRaw(FILE& file, const char* bytes, size_t length) noexcept {
    size_t done = 0;
    while (done < length) {
        const size_t left = length - done;
        if (!file.buffer_ || (!file.end_ && file.policy_ == _IOFBF && left >= file.capacity_)) {
            const auto count = Send(file, bytes + done, left);
            if (count <= 0) {
                Fail(file, count ? errno : EIO);
                break;
            }
            done += static_cast<size_t>(count);
            continue;
        }
        if (file.end_ == file.capacity_ && Sync(file)) {
            break;
        }
        const size_t space = file.capacity_ - file.end_;
        size_t       count = left < space ? left : space;
        bool         line  = false;
        if (file.policy_ == _IOLBF) {
#if MINIOS_MODULE_memstream && MINIOS_MODULE_wide_io
            if (file.memory_ && file.memory_->wide_) {
                /*
                 * Native wide output is submitted one element at a time.
                 * A newline byte inside another scalar is not a line boundary.
                 */
                wchar_t value;
                memcpy(&value, bytes + done, sizeof(value));
                line = value == L'\n';
            } else
#endif
                if (auto* end = static_cast<const char*>(memchr(bytes + done, '\n', count))) {
                line  = true;
                count = static_cast<size_t>(end - (bytes + done)) + 1;
            }
        }
        memcpy(file.buffer_ + file.end_, bytes + done, count);
        file.end_ += count;
        if ((line || file.end_ == file.capacity_) && Sync(file)) {
            break;
        }
        done += count;
    }
    return done;
}

/**
 * @brief Writes byte-oriented output under the caller's stream lock.
 * @param file Destination stream.
 * @param bytes Input byte sequence.
 * @param length Size of the sequence.
 * @return Number of bytes accepted.
 */
size_t WriteBytes(FILE& file, const char* bytes, size_t length) noexcept {
    return Prepare(file, true) ? WriteRaw(file, bytes, length) : 0;
}

/**
 * @brief Counts completed elements without requiring division helpers on ARMv6.
 * @param transferred Actual number of transferred bytes.
 * @param size Nonzero element size.
 * @param count Requested element count with representable product.
 * @return Whole elements only.
 */
size_t Elements(size_t transferred, size_t size, size_t count) noexcept {
    if (transferred == size * count || size == 1) {
        return size == 1 ? transferred : count;
    }
    size_t low = 0;
    while (low + 1 < count) {
        const size_t middle = low + (count - low) / 2;
        if (middle * size <= transferred) {
            low = middle;
        } else {
            count = middle;
        }
    }
    return low;
}

/**
 * @brief Computes the application position without moving a shared descriptor.
 * @return Logical offset or -1 on failure.
 */
off_t Position(FILE& file) noexcept {
#if MINIOS_MODULE_memstream
    if (file.memory_) {
        return file.memory_->Position();
    }
#endif
    off_t position = lseek(file.fd_, 0, SEEK_CUR);
    if (position < 0) {
        return -1;
    }
    if (!file.writing_) {
        return position - Unread(file);
    }
    const size_t pending = file.end_ - file.first_;
    if (pending && (file.flags_ & O_APPEND)) {
        struct stat info{};
        if (fstat(file.fd_, &info)) {
            return -1;
        }
        position = info.st_size;
    }
    if (pending > static_cast<size_t>(LONG_MAX - position)) {
        errno = EOVERFLOW;
        return -1;
    }
    return position + static_cast<off_t>(pending);
}

/**
 * @brief Applies a seek relative to the logical cursor, losing pushback only on success.
 * @param file Locked stream.
 * @param offset Signed movement in bytes.
 * @param whence Origin of the movement.
 * @return Zero on success or -1 on error.
 */
int Seek(FILE& file, off_t offset, int whence) noexcept {
    if (whence != SEEK_SET && whence != SEEK_CUR && whence != SEEK_END) {
        errno = EINVAL;
        return -1;
    }
    if (file.writing_ && Sync(file)) {
        return -1;
    }
#if MINIOS_MODULE_memstream
    if (file.memory_) {
        if (file.memory_->Seek(offset, whence)) {
            return -1;
        }
    } else
#endif
    {
        if (whence == SEEK_CUR && __builtin_sub_overflow(offset, Unread(file), &offset)) {
            errno = EOVERFLOW;
            return -1;
        }
        if (lseek(file.fd_, offset, whence) < 0) {
            return -1;
        }
    }
#if MINIOS_MODULE_wide_io
    file.decoder_ = {};
#endif
    file.first_ = file.end_ = 0;
    file.eof_               = false;
    file.push_count_        = 0;
#if MINIOS_MODULE_wide_io
    file.wide_push_ = WEOF;
#endif
    return 0;
}

/**
 * @brief Grows caller-owned storage before consuming a byte that may need it.
 * @param line Pointer updated only after successful allocation.
 * @param capacity Allocated bytes including room for a terminator.
 * @param delimiter Inclusive final unsigned byte.
 * @param file Locked input stream.
 * @return Number of bytes stored, or -1 on empty EOF or error.
 */
ssize_t Delimited(char** line, size_t* capacity, int delimiter, FILE& file) noexcept {
    if (!line || !capacity) {
        return Fail(file, EINVAL);
    }
    if (!Prepare(file, false)) {
        return -1;
    }
    size_t used = 0;
    for (;;) {
        if (!*line || used + 1 >= *capacity) {
            const size_t next = used < 32               ? 64
                                : used >= SSIZE_MAX / 2 ? static_cast<size_t>(SSIZE_MAX) + 1
                                                        : (used + 1) * 2;
            auto*        data = static_cast<char*>(realloc(*line, next));
            if (!data) {
                return Fail(file, ENOMEM);
            }
            *line     = data;
            *capacity = next;
        }
        const int value = NextByte(file);
        if (value == EOF) {
            if (!used || !file.eof_) {
                return -1;
            }
            break;
        }
        if (used == SSIZE_MAX) {
            return Fail(file, EOVERFLOW);
        }
        (*line)[used++] = static_cast<char>(value);
        if (value == delimiter) {
            break;
        }
    }
    (*line)[used] = '\0';
    return static_cast<ssize_t>(used);
}

}  // namespace

#if MINIOS_MODULE_memstream
/**
 * @brief Adds the fully initialized memory handle to the global flush registry.
 * @return The public stream pointer.
 */
FILE* XOS::MiniOS::Detail::MemoryStream::Attach() noexcept {
    return Register(&file_);
}
#endif

#if MINIOS_MODULE_wide_io
/**
 * @brief Selects a direction without changing established wide orientation.
 * @param output True for writing, false for reading.
 * @return True when the stream is ready.
 */
bool MiniOSFile::PrepareWide(bool output) noexcept {
    return PrepareTransfer(*this, output);
}

/**
 * @brief Reads raw input without invoking byte orientation.
 * @return Next unsigned byte or EOF.
 */
int MiniOSFile::WideByte() noexcept {
    return NextByte(*this);
}

/**
 * @brief Submits a single encoded character or a native wide memory element.
 * @param data Complete encoded character bytes.
 * @param length Size of this character in bytes.
 * @return True if all bytes were accepted.
 */
bool MiniOSFile::WideWrite(const char* data, size_t length) noexcept {
    return WriteRaw(*this, data, length) == length;
}
#endif

extern "C" {
constinit FILE* const MiniOSInput      = &g_input;
constinit FILE* const MiniOSOutput     = &g_output;
constinit FILE* const MiniOSDiagnostic = &g_diagnostic;
}

/**
 * @brief Opens a new stream or returns null with errno set.
 */
extern "C" FILE* fopen(const char* path, const char* mode) noexcept {
    return CreateStream(path, -1, mode);
}

/**
 * @brief Adopts the descriptor only on success, preserving contents and offset.
 */
extern "C" FILE* fdopen(int fd, const char* mode) noexcept {
    return CreateStream(nullptr, fd, mode);
}

/**
 * @brief Flushes and consumes the stream even when the descriptor reports an error.
 */
extern "C" int fclose(FILE* stream) noexcept {
    const int result = Locked(stream, [&] { return Disconnect(*stream); });
    Retire(stream);
    return result;
}

/**
 * @brief Replaces the descriptor, closing the original even if the new path fails.
 */
extern "C" FILE* freopen(const char* path, const char* mode, FILE* stream) noexcept {
    const bool success = Locked(stream, [&] {
        Disconnect(*stream);
        int flags = Mode(mode);
        if (!path || flags < 0) {
            errno = EINVAL;
            return false;
        }
        if (*mode == 'r') {
            flags &= ~O_EXCL;
        }
        const int fd = open(path, flags, 0666u);
        if (fd < 0) {
            return false;
        }
        stream->fd_    = fd;
        stream->flags_ = flags;
        stream->error_ = stream->eof_ = stream->writing_ = false;
        stream->first_ = stream->end_ = 0;
        stream->capacity_             = BUFSIZ;
        stream->policy_               = _IOFBF;
        stream->push_count_           = 0;
#if MINIOS_MODULE_wide_io
        stream->orientation_ = 0;
        stream->utf8_        = false;
        stream->decoder_     = {};
        stream->wide_push_   = WEOF;
#endif
        return true;
    });
    if (!success) {
        Retire(stream);
        return nullptr;
    }
    return stream;
}

/**
 * @brief Synchronizes a stream or all open streams when given null.
 */
extern "C" int fflush(FILE* stream) noexcept {
    return stream ? FlushEntry(stream) : FlushAll();
}

/**
 * @brief Borrows the descriptor without transferring ownership.
 */
extern "C" int fileno(FILE* stream) noexcept {
    return Locked(stream, [&] {
        if (stream->fd_ < 0) {
            errno = EBADF;
        }
        return stream->fd_;
    });
}

/**
 * @brief Acquires recursive ownership for a group of operations.
 */
extern "C" void flockfile(FILE* stream) noexcept {
    pthread_mutex_lock(&stream->mutex_);
}

/**
 * @brief Attempts recursive ownership and returns nonzero on contention.
 */
extern "C" int ftrylockfile(FILE* stream) noexcept {
    return pthread_mutex_trylock(&stream->mutex_);
}

/**
 * @brief Releases one acquisition by the owning thread.
 */
extern "C" void funlockfile(FILE* stream) noexcept {
    pthread_mutex_unlock(&stream->mutex_);
}

/**
 * @brief Selects buffering before I/O, borrowing supplied storage until close.
 */
extern "C" int setvbuf(FILE* stream, char* buffer, int mode, size_t size) noexcept {
    return Locked(stream, [&] {
        if ((mode != _IONBF && mode != _IOFBF && mode != _IOLBF) ||
            (mode != _IONBF && buffer && !size) || size >= SSIZE_MAX) {
            errno = EINVAL;
            return -1;
        }
#if MINIOS_MODULE_memstream && MINIOS_MODULE_wide_io
        if (mode != _IONBF && stream->memory_ && stream->memory_->wide_ && size) {
            size -= size % sizeof(wchar_t);
            if (!size) {
                errno = EINVAL;
                return -1;
            }
        }
#endif
        if (stream->owned_) {
            free(stream->buffer_);
        }
        stream->owned_    = false;
        stream->policy_   = mode;
        stream->buffer_   = mode == _IONBF ? nullptr : buffer;
        stream->capacity_ = size ? size : BUFSIZ;
        return 0;
    });
}

/**
 * @brief Borrows BUFSIZ bytes or disables buffering for null.
 */
extern "C" void setbuf(FILE* stream, char* buffer) noexcept {
    setvbuf(stream, buffer, buffer ? _IOFBF : _IONBF, BUFSIZ);
}

/**
 * @brief Reports the sticky end-of-file indicator.
 */
extern "C" int feof(FILE* stream) noexcept {
    return Locked(stream, [&] { return stream->eof_; });
}

/**
 * @brief Reports the sticky error indicator.
 */
extern "C" int ferror(FILE* stream) noexcept {
    return Locked(stream, [&] { return stream->error_; });
}

/**
 * @brief Clears both sticky indicators without changing position.
 */
extern "C" void clearerr(FILE* stream) noexcept {
    flockfile(stream);
    stream->eof_ = stream->error_ = false;
    funlockfile(stream);
}

/**
 * @brief Moves by a signed byte offset and clears EOF on success.
 */
extern "C" int fseeko(FILE* stream, off_t offset, int whence) noexcept {
    return Locked(stream, [&] { return Seek(*stream, offset, whence); });
}

/**
 * @brief Positions the stream relative to the specified origin.
 */
extern "C" int fseek(FILE* stream, long offset, int whence) noexcept {
    return fseeko(stream, offset, whence);
}

/**
 * @brief Returns the logical byte position or -1 with errno set.
 */
extern "C" off_t ftello(FILE* stream) noexcept {
    return Locked(stream, [&] { return Position(*stream); });
}

/**
 * @brief Reports the logical offset including pending output.
 */
extern "C" long ftell(FILE* stream) noexcept {
    return ftello(stream);
}

/**
 * @brief Stores the current position only on success.
 */
extern "C" int fgetpos(FILE* stream, fpos_t* position) noexcept {
    return Locked(stream, [&] {
        const auto where = Position(*stream);
        if (where < 0) {
            return -1;
        }
        *position = {.offset_ = where, .decoder_ = {}};
#if MINIOS_MODULE_wide_io
        position->decoder_ = stream->decoder_;
#endif
        return 0;
    });
}

/**
 * @brief Restores the logical position and its decoder state atomically.
 */
extern "C" int fsetpos(FILE* stream, const fpos_t* position) noexcept {
    return Locked(stream, [&] {
        if (Seek(*stream, position->offset_, SEEK_SET)) {
            return -1;
        }
#if MINIOS_MODULE_wide_io
        stream->decoder_ = position->decoder_;
#endif
        return 0;
    });
}

/**
 * @brief Returns to the beginning and clears the error indicator.
 */
extern "C" void rewind(FILE* stream) noexcept {
    Locked(stream, [&] {
        const int result = Seek(*stream, 0, SEEK_SET);
        stream->error_   = false;
        return result;
    });
}

/**
 * @brief Reads an unsigned byte or EOF under caller synchronization.
 */
extern "C" int getc_unlocked(FILE* stream) noexcept {
    return Prepare(*stream, false) ? NextByte(*stream) : EOF;
}

/**
 * @brief Reads an unsigned byte or EOF.
 */
extern "C" int fgetc(FILE* stream) noexcept {
    return Locked(stream, [&] { return getc_unlocked(stream); });
}

/**
 * @brief Reads one byte with implicit locking.
 */
extern "C" int getc(FILE* stream) noexcept {
    return fgetc(stream);
}

/**
 * @brief Reads one byte from standard input.
 */
extern "C" int getchar() noexcept {
    return fgetc(stdin);
}

/**
 * @brief Reads standard input with caller synchronization.
 */
extern "C" int getchar_unlocked() noexcept {
    return getc_unlocked(stdin);
}

/**
 * @brief Pushes back one unsigned byte and clears EOF on success.
 */
extern "C" int ungetc(int byte, FILE* stream) noexcept {
    return Locked(stream, [&] {
        if (byte == EOF || stream->push_count_ == sizeof(stream->pushed_) ||
            !Prepare(*stream, false)) {
            return EOF;
        }
        stream->eof_                           = false;
        const auto value                       = static_cast<unsigned char>(byte);
        stream->pushed_[stream->push_count_++] = value;
        return static_cast<int>(value);
    });
}

/**
 * @brief Writes one byte under caller synchronization.
 */
extern "C" int putc_unlocked(int byte, FILE* stream) noexcept {
    const char value = static_cast<char>(byte);
    return WriteBytes(*stream, &value, 1) ? static_cast<unsigned char>(value) : EOF;
}

/**
 * @brief Writes one byte and returns its unsigned value or EOF.
 */
extern "C" int fputc(int byte, FILE* stream) noexcept {
    return Locked(stream, [&] { return putc_unlocked(byte, stream); });
}

/**
 * @brief Writes one byte with implicit locking.
 */
extern "C" int putc(int byte, FILE* stream) noexcept {
    return fputc(byte, stream);
}

/**
 * @brief Writes one byte to standard output.
 */
extern "C" int putchar(int byte) noexcept {
    return fputc(byte, stdout);
}

/**
 * @brief Writes standard output with caller synchronization.
 */
extern "C" int putchar_unlocked(int byte) noexcept {
    return putc_unlocked(byte, stdout);
}

/**
 * @brief Reads an array and returns the number of complete elements.
 */
extern "C" size_t fread(void* data, size_t size, size_t count, FILE* stream) noexcept {
    if (!size || !count) {
        return 0;
    }
    return Locked(stream, [&] {
        size_t length;
        if (__builtin_mul_overflow(size, count, &length)) {
            Fail(*stream, EOVERFLOW);
            return size_t{0};
        }
        if (!Prepare(*stream, false)) {
            return size_t{0};
        }
        const size_t done = ReadBytes(*stream, static_cast<char*>(data), length);
        return Elements(done, size, count);
    });
}

/**
 * @brief Writes an array and returns the number of complete elements.
 */
extern "C" size_t fwrite(const void* data, size_t size, size_t count, FILE* stream) noexcept {
    if (!size || !count) {
        return 0;
    }
    return Locked(stream, [&] {
        size_t length;
        if (__builtin_mul_overflow(size, count, &length)) {
            Fail(*stream, EOVERFLOW);
            return size_t{0};
        }
        const size_t done = WriteBytes(*stream, static_cast<const char*>(data), length);
        return Elements(done, size, count);
    });
}

/**
 * @brief Reads through newline or size minus one, preserving the destination on empty EOF.
 */
extern "C" char* fgets(char* text, int size, FILE* stream) noexcept {
    return Locked(stream, [&]() -> char* {
        if (size <= 0 || !Prepare(*stream, false)) {
            return nullptr;
        }
        int used = 0;
        while (used < size - 1) {
            const int byte = NextByte(*stream);
            if (byte == EOF) {
                if (!used || !stream->eof_) {
                    return nullptr;
                }
                break;
            }
            text[used++] = static_cast<char>(byte);
            if (byte == '\n') {
                break;
            }
        }
        text[used] = '\0';
        return text;
    });
}

/**
 * @brief Writes a string excluding the terminator and returns EOF on error.
 */
extern "C" int fputs(const char* text, FILE* stream) noexcept {
    const size_t length = strlen(text);
    return Locked(stream, [&] { return WriteBytes(*stream, text, length) == length ? 0 : EOF; });
}

/**
 * @brief Writes the string and newline under one standard output acquisition.
 */
extern "C" int puts(const char* text) noexcept {
    return Locked(stdout, [&] {
        const size_t length = strlen(text);
        return WriteBytes(*stdout, text, length) == length ? putc_unlocked('\n', stdout) : EOF;
    });
}

/**
 * @brief Grows a caller-owned string and returns its byte length including a delimiter.
 */
extern "C" ssize_t getdelim(char** line, size_t* capacity, int delimiter, FILE* stream) noexcept {
    return Locked(stream, [&] { return Delimited(line, capacity, delimiter, *stream); });
}

/**
 * @brief Reads through a newline and returns the byte length excluding the final NUL.
 */
extern "C" ssize_t getline(char** line, size_t* capacity, FILE* stream) noexcept {
    return getdelim(line, capacity, '\n', stream);
}

namespace XOS::MiniOS::Detail {

size_t WriteFormatted(FILE& stream, const char* data, size_t size) noexcept {
    return WriteBytes(stream, data, size);
}

}  // namespace XOS::MiniOS::Detail

extern "C" int vfprintf(FILE* stream, const char* format, va_list arguments) noexcept {
    return Locked(stream, [&] {
        if (!stream->BeginBytes()) {
            return -1;
        }
        XOS::MiniOS::Detail::FormatOutput out{.stream_ = stream};
        return XOS::MiniOS::Detail::RenderFormat(out, format, arguments);
    });
}

extern "C" int vdprintf(int fd, const char* format, va_list arguments) noexcept {
    char buffer[256];
    FILE file{.buffer_ = buffer, .capacity_ = sizeof(buffer), .fd_ = fd, .flags_ = O_WRONLY};
    XOS::MiniOS::Detail::FormatOutput out{.stream_ = &file};
    const int result = XOS::MiniOS::Detail::RenderFormat(out, format, arguments);
    return result < 0 || Sync(file) ? -1 : result;
}
