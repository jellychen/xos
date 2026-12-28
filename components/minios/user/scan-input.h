/**
 * @file scan-input.h
 * @brief Byte cursor shared by string and descriptor-backed scanning.
 */

#ifndef MINIOS_USER_SCAN_INPUT_H
#define MINIOS_USER_SCAN_INPUT_H

#include "user/file-stream.h"
#include "user/include/ctype.h"
#include "user/include/errno.h"
#include "user/include/stdlib.h"

namespace XOS::MiniOS::Detail {

/**
 * @brief Result of a directive, independent of any earlier assignments.
 */
enum class ScanResult {
    /**
     * @brief Matched input or a successfully stored byte count.
     */
    MATCH,

    /**
     * @brief Input does not satisfy the conversion grammar.
     */
    MISMATCH,

    /**
     * @brief No input was available, or a transfer or allocation failed.
     */
    FAILURE
};

/**
 * @brief Holds one call's cursor while the caller owns the entire stream lock.
 */
struct ScanInput {
    /**
     * @brief Locked byte stream, null for a string source.
     */
    FILE* stream_;

    /**
     * @brief Next unconsumed string byte, null for a stream source.
     */
    const char* text_;

    /**
     * @brief Bytes consumed so far, excluding the lookahead byte.
     */
    size_t count_{};

    /**
     * @brief One buffered unsigned byte, EOF or the empty sentinel.
     */
    int next_{-2};

    /**
     * @brief In-progress allocation owned here until an assignment commits.
     */
    void* pending_{};

    /**
     * @brief Looks ahead at most one byte, even on a nonseekable stream.
     * @return Unsigned next byte, or EOF at a string terminator or failed read.
     */
    [[nodiscard]] int Peek() noexcept {
        if (next_ == -2) {
            next_ = stream_  ? getc_unlocked(stream_)
                    : *text_ ? static_cast<unsigned char>(*text_)
                             : EOF;
        }
        return next_;
    }

    /**
     * @brief Commits the previously matched byte without prefetching beyond a field width.
     */
    void Consume() noexcept {
        if (text_) {
            ++text_;
        }
        ++count_;
        next_ = -2;
    }

#if MINIOS_MODULE_utf8
    /**
     * @brief Undoes a complete lookahead character without seeking a descriptor.
     * @param bytes Exact bytes just consumed from the source.
     * @param size Length of this character, at most MB_LEN_MAX.
     */
    void Reject(const unsigned char* bytes, size_t size) noexcept {
        count_ -= size;
        if (text_) {
            text_ -= size;
            return;
        }

        /*
         * Previous pushback is drained first. Restoring the last character
         * takes at most the greater of its length and the original depth.
         */
        while (size) {
            stream_->pushed_[stream_->push_count_++] = bytes[--size];
        }
    }
#endif

    /**
     * @brief Skips leading white space without charging it to the next field.
     */
    void SkipSpace() noexcept {
        while (isspace(Peek())) {
            Consume();
        }
    }

    /**
     * @brief Records an encoding or storage error at the current input position.
     * @param error Nonzero runtime error code.
     * @return Input failure for the current directive.
     */
    [[nodiscard]] ScanResult Fail(int error) const noexcept {
        if (stream_) {
            stream_->error_ = true;
        }
        errno = error;
        return ScanResult::FAILURE;
    }

    /**
     * @brief Returns an unread byte and any uncommitted allocation on exit or cancellation.
     * @param object Scan cursor owned by the active call.
     */
    static void Release(void* object) noexcept {
        auto&     input = *static_cast<ScanInput*>(object);
        const int saved = errno;
        if (input.pending_) {
            free(input.pending_);
        }
        if (input.stream_) {
            if (input.next_ >= 0) {
                input.stream_->pushed_[input.stream_->push_count_++] =
                    static_cast<unsigned char>(input.next_);
                input.stream_->eof_ = false;
            }
            funlockfile(input.stream_);
        }
        errno = saved;
    }
};

}  // namespace XOS::MiniOS::Detail

#endif
