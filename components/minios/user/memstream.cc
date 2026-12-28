/**
 * @file memstream.cc
 * @brief Fixed-capacity update streams and growable byte and wide output streams.
 */

#include "user/memstream.h"

#include "kernel/placement.h"
#include "user/include/fcntl.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"
#include "user/include/wchar.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Transfers input without interpreting embedded null bytes.
 * @param output Destination array.
 * @param count Maximum bytes to copy.
 * @return Bytes copied, zero at the end of the readable range.
 */
size_t MemoryStream::Read(char* output, size_t count) noexcept {
    const auto available = cursor_ < length_ ? length_ - cursor_ : 0;
    const auto amount    = count < available ? count : available;
    if (amount) {
        memcpy(output, data_ + cursor_, amount);
        cursor_ += amount;
    }
    if (amount < count) {
        file_.eof_ = true;
    }
    return amount;
}

/**
 * @brief Writes complete backing elements and fills any gap after a forward seek.
 * @param source Bytes from an output call or a pending flush.
 * @param count Number of bytes, always a multiple of Unit().
 * @return Bytes accepted, or zero with errno set on failure.
 */
size_t MemoryStream::Write(const char* source, size_t count) noexcept {
    const auto unit     = Unit();
    const auto start    = file_.flags_ & O_APPEND ? length_ : cursor_;
    size_t     accepted = count;
    if (!size_) {
        const auto space = capacity_ - start;
        if (!space) {
            errno = ENOSPC;
            return 0;
        }
        if (accepted > space) {
            accepted = space;
        }
    } else {
        /*
         * The position may be far beyond the previous end. Check both
         * element arithmetic and the terminator before growing or filling.
         */
        const auto amount  = (unit == 1 ? count : count / sizeof(wchar_t));
        const auto ceiling = (unit == 1 ? SIZE_MAX : SIZE_MAX / sizeof(wchar_t)) - 1;
        if (start > ceiling || amount > ceiling - start ||
            amount > static_cast<size_t>(LONG_MAX) - start) {
            errno = EOVERFLOW;
            return 0;
        }
        const auto required = (start + amount + 1) * unit;
        if (required > capacity_) {
            /*
             * Reserve space for repeated writes when possible. A tight heap
             * may still fit the exact request including its terminator.
             */
            const size_t growth = capacity_ <= SIZE_MAX / 2 ? capacity_ * 2 : capacity_;
            const size_t target = growth > required ? growth : required;
            auto*        next   = static_cast<char*>(realloc(data_, target));
            if (!next && target != required) {
                next = static_cast<char*>(realloc(data_, required));
                if (next) {
                    capacity_ = required;
                }
            } else if (next) {
                capacity_ = target;
            }
            if (!next) {
                errno = ENOMEM;
                return 0;
            }
            data_ = next;
        }
    }

    /*
     * Defer filling holes until allocation has succeeded. A failed resize
     * must preserve the previously published contents and both offsets.
     */
    if (start > length_) {
        memset(data_ + length_ * unit, 0, (start - length_) * unit);
    }
    memcpy(data_ + start * unit, source, accepted);
    cursor_ = start + (unit == 1 ? accepted : accepted / sizeof(wchar_t));
    if (cursor_ > length_) {
        length_ = cursor_;
        if (length_ * unit < capacity_) {
            memset(data_ + length_ * unit, 0, unit);
        }
    }
    return accepted;
}

/**
 * @brief Calculates the position including pending output and byte pushback.
 * @return Current element position or -1 on arithmetic overflow.
 */
off_t MemoryStream::Position() const noexcept {
    if (!file_.writing_) {
        return static_cast<off_t>(cursor_) - file_.push_count_;
    }
    const auto bytes   = file_.end_ - file_.first_;
    const auto pending = Unit() == 1 ? bytes : bytes / sizeof(wchar_t);
    const auto start   = pending && (file_.flags_ & O_APPEND) ? length_ : cursor_;
    if (pending > static_cast<size_t>(LONG_MAX) - start) {
        errno = EOVERFLOW;
        return -1;
    }
    return static_cast<off_t>(start + pending);
}

/**
 * @brief Seeks relative to the start, current position or high-water mark.
 * @param offset Signed displacement in backing elements.
 * @param whence One of the standard seek origins.
 * @return Zero on success or -1 without changing the cursor on error.
 */
int MemoryStream::Seek(off_t offset, int whence) noexcept {
    const off_t base = whence == SEEK_END   ? static_cast<off_t>(length_)
                       : whence == SEEK_CUR ? Position()
                                            : 0;
    off_t       target;
    if (__builtin_add_overflow(base, offset, &target)) {
        errno = EOVERFLOW;
        return -1;
    }
    if (target < 0 || (!size_ && static_cast<size_t>(target) > capacity_)) {
        errno = EINVAL;
        return -1;
    }
    cursor_ = static_cast<size_t>(target);
    return 0;
}

/**
 * @brief Publishes the current prefix of a growable output stream.
 */
void MemoryStream::Publish() const noexcept {
    if (!size_) {
        return;
    }
    if (bytes_) {
        *bytes_ = data_;
    }
#if MINIOS_MODULE_wide_io
    if (wide_) {
        *wide_ = reinterpret_cast<wchar_t*>(data_);
    }
#endif
    /*
     * A backward seek publishes a shorter prefix without destroying the
     * tail. A later SEEK_END can still expose the full sequence.
     */
    *size_ = cursor_ < length_ ? cursor_ : length_;
}

}  // namespace XOS::MiniOS::Detail

namespace {

using XOS::MiniOS::Detail::MemoryStream;

/**
 * @brief Creates the public handle and the memory-specific cursor in one allocation.
 * @param buffer Borrowed storage, null to allocate it.
 * @param capacity Initial buffer size in bytes.
 * @param flags Effective access and append flags.
 * @return Private handle before registration, or null with no allocations retained.
 */
[[nodiscard]] MemoryStream* Allocate(void* buffer, size_t capacity, int flags) noexcept {
    auto* storage = malloc(sizeof(MemoryStream));
    if (!storage) {
        errno = ENOMEM;
        return nullptr;
    }
    auto* data = static_cast<char*>(buffer ? buffer : calloc(1, capacity));
    if (!data) {
        free(storage);
        errno = ENOMEM;
        return nullptr;
    }

    auto* memory      = new (storage) MemoryStream{};
    memory->data_     = data;
    memory->capacity_ = capacity;
    auto& file        = memory->file_;
    file.fd_          = -1;
    file.flags_       = flags;
    file.policy_      = _IONBF;
    file.memory_      = memory;
    return memory;
}

/**
 * @brief Parses the portable fixed-stream modes with either placement of the binary flag.
 * @param mode Null-terminated mode string.
 * @return Effective access flags or -1 for an unsupported spelling.
 */
[[nodiscard]] int Access(const char* mode) noexcept {
    if (!mode || (*mode != 'r' && *mode != 'w' && *mode != 'a')) {
        return -1;
    }
    const char* suffix = mode + 1;
    int         flags  = *mode == 'r' ? O_RDONLY : O_WRONLY;
    if (!strcmp(suffix, "+") || !strcmp(suffix, "b+") || !strcmp(suffix, "+b")) {
        flags = O_RDWR;
    } else if (*suffix && strcmp(suffix, "b")) {
        return -1;
    }
    return flags | (*mode == 'a' ? O_APPEND : 0);
}

}  // namespace

/**
 * @brief Opens a bounded byte buffer without a file descriptor.
 * @param buffer Borrowed storage, or null for an internally owned update buffer.
 * @param capacity Buffer size in bytes.
 * @param mode Read, write or append mode with optional update and binary flags.
 * @return New stream or null on error.
 */
extern "C" FILE* fmemopen(void* buffer, size_t capacity, const char* mode) noexcept {
    const auto flags = Access(mode);
    if (!capacity || flags < 0 || (!buffer && (flags & O_ACCMODE) != O_RDWR)) {
        errno = EINVAL;
        return nullptr;
    }
    if (capacity > static_cast<size_t>(LONG_MAX)) {
        errno = EOVERFLOW;
        return nullptr;
    }
    auto* memory = Allocate(buffer, capacity, flags);
    if (!memory) {
        return nullptr;
    }
    memory->private_ = !buffer;
    if (*mode == 'r') {
        memory->length_ = capacity;
    } else if (*mode == 'w') {
        memory->data_[0] = 0;
    } else if (buffer) {
        memory->cursor_ = memory->length_ = strnlen(memory->data_, capacity);
    }
    return memory->Attach();
}

/**
 * @brief Opens a growable byte output stream.
 * @param output Receives the buffer after flush or close. Free it after closing.
 * @param size Receives the published length excluding the final null.
 * @return New stream or null, leaving both outputs unchanged on failure.
 */
extern "C" FILE* open_memstream(char** output, size_t* size) noexcept {
    if (!output || !size) {
        errno = EINVAL;
        return nullptr;
    }
    auto* memory = Allocate(nullptr, 1, O_WRONLY);
    if (!memory) {
        return nullptr;
    }
    memory->bytes_ = output;
    memory->size_  = size;
    static_cast<void>(memory->file_.BeginBytes());
    return memory->Attach();
}

#if MINIOS_MODULE_wide_io

/**
 * @brief Opens a growable wide character output stream.
 * @param output Receives the buffer after flush or close. Free it after closing.
 * @param size Receives the published length excluding the final null.
 * @return New stream or null, leaving both outputs unchanged on failure.
 */
extern "C" FILE* open_wmemstream(wchar_t** output, size_t* size) noexcept {
    if (!output || !size) {
        errno = EINVAL;
        return nullptr;
    }
    auto* memory = Allocate(nullptr, sizeof(wchar_t), O_WRONLY);
    if (!memory) {
        return nullptr;
    }
    memory->wide_              = output;
    memory->size_              = size;
    memory->file_.orientation_ = 1;
    return memory->Attach();
}
#endif
