/**
 * @file format-output.cc
 * @brief Bounded, allocating and stream destinations for the formatted output family.
 */

#include "user/format-output.h"

#include "user/file-stream.h"
#include "user/include/errno.h"
#include "user/include/limits.h"
#include "user/include/stdlib.h"
#include "user/include/string.h"

namespace XOS::MiniOS::Detail {

bool FormatOutput::Fail(int error) noexcept {
    if (stream_) {
        stream_->error_ = true;
    }
    errno = error;
    return false;
}

bool FormatOutput::Reserve(size_t length) noexcept {
    if (length > static_cast<size_t>(INT_MAX - count_)) {
        return Fail(EOVERFLOW);
    }

    const size_t required = count_ + length + 1;
    if (dynamic_ && required > capacity_) {
        size_t next = capacity_ ? capacity_ : 32;
        while (next < required) {
            next *= 2;
        }
        auto* replacement = static_cast<char*>(realloc(data_, next));
        if (!replacement) {
            return Fail(ENOMEM);
        }
        data_     = replacement;
        capacity_ = next;
    }

    return true;
}

bool FormatOutput::Append(const char* bytes, size_t length) noexcept {
    if (!length) {
        return true;
    }
    if (!Reserve(length)) {
        return false;
    }
    if (stream_) {
        if (WriteFormatted(*stream_, bytes, length) != length) {
            return false;
        }
    } else if (capacity_ > static_cast<size_t>(count_) + 1) {
        const size_t space = capacity_ - count_ - 1;
        memcpy(data_ + count_, bytes, length < space ? length : space);
    }
    count_ += static_cast<int>(length);
    return true;
}

bool FormatOutput::Pad(char byte, size_t length) noexcept {
    if (!length) {
        return true;
    }
    if (!Reserve(length)) {
        return false;
    }
    if (stream_) {
        char block[64];
        memset(block, byte, sizeof(block));
        while (length) {
            const auto part = length < sizeof(block) ? length : sizeof(block);
            if (!Append(block, part)) {
                return false;
            }
            length -= part;
        }
    } else {
        if (capacity_ > static_cast<size_t>(count_) + 1) {
            const size_t space = capacity_ - count_ - 1;
            memset(data_ + count_, byte, length < space ? length : space);
        }
        count_ += static_cast<int>(length);
    }
    return true;
}

}  // namespace XOS::MiniOS::Detail

extern "C" int
vsnprintf(char* data, size_t capacity, const char* format, va_list arguments) noexcept {
    XOS::MiniOS::Detail::FormatOutput out{.data_ = data, .capacity_ = capacity};
    const int status = XOS::MiniOS::Detail::RenderFormat(out, format, arguments);
    if (capacity) {
        const size_t length                             = out.count_;
        data[length < capacity ? length : capacity - 1] = '\0';
    }
    return status;
}

extern "C" int vsprintf(char* data, const char* format, va_list arguments) noexcept {
    return vsnprintf(data, static_cast<size_t>(INT_MAX) + 1, format, arguments);
}

extern "C" int vasprintf(char** result, const char* format, va_list arguments) noexcept {
    XOS::MiniOS::Detail::FormatOutput out{.dynamic_ = true};
    const int status = XOS::MiniOS::Detail::RenderFormat(out, format, arguments);
    if (status < 0 || !out.Reserve(0)) {
        const int error = errno;
        free(out.data_);
        *result = nullptr;
        errno   = error;
        return -1;
    }
    out.data_[status] = '\0';
    *result           = out.data_;
    return status;
}

extern "C" int vprintf(const char* format, va_list arguments) noexcept {
    return vfprintf(stdout, format, arguments);
}

extern "C" int printf(const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vprintf(format, arguments);
    va_end(arguments);
    return status;
}

extern "C" int fprintf(FILE* stream, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vfprintf(stream, format, arguments);
    va_end(arguments);
    return status;
}

extern "C" int dprintf(int fd, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vdprintf(fd, format, arguments);
    va_end(arguments);
    return status;
}

extern "C" int sprintf(char* data, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vsprintf(data, format, arguments);
    va_end(arguments);
    return status;
}

extern "C" int snprintf(char* data, size_t capacity, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vsnprintf(data, capacity, format, arguments);
    va_end(arguments);
    return status;
}

extern "C" int asprintf(char** result, const char* format, ...) noexcept {
    va_list arguments;
    va_start(arguments, format);
    const int status = vasprintf(result, format, arguments);
    va_end(arguments);
    return status;
}
