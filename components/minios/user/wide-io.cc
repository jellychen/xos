/**
 * @file wide-io.cc
 * @brief Wide stream orientation, restartable input and character output.
 */

#include "user/include/wchar.h"

#include "user/character.h"
#include "user/locked-stream.h"
#if MINIOS_MODULE_memstream
#include "user/memstream.h"
#endif

namespace {

using XOS::MiniOS::Detail::DecodeStatus;
using XOS::MiniOS::Detail::Encode;
using XOS::MiniOS::Detail::Feed;
using XOS::MiniOS::Detail::Locked;

/**
 * @brief Captures the encoding once when the stream first becomes wide-oriented.
 * @param file Stream protected by the calling thread.
 * @param mode Requested orientation or zero for a query.
 * @return The established sign, or zero before the first decision.
 */
int Orient(FILE& file, int mode) noexcept {
    if (!file.orientation_ && mode) {
        file.orientation_ = mode > 0 ? 1 : -1;
        file.utf8_        = mode > 0 && XOS::MiniOS::Detail::UsesUtf8();
    }
    return file.orientation_;
}

/**
 * @brief Checks orientation and descriptor access before consuming input or buffering output.
 * @param file Stream protected by the calling thread.
 * @param output True for writing.
 * @return True if this direction is available.
 */
bool Begin(FILE& file, bool output) noexcept {
    if (Orient(file, 1) < 0) {
        file.error_ = true;
        errno       = EINVAL;
        return false;
    }
    return file.PrepareWide(output);
}

/**
 * @brief Reads one scalar, preserving an unfinished prefix across transient errors.
 * @param file Prepared wide input stream.
 * @return One character or WEOF, with distinct end-of-input and error indicators.
 */
wint_t Take(FILE& file) noexcept {
    if (file.wide_push_ != WEOF) {
        const auto value = file.wide_push_;
        file.wide_push_  = WEOF;
        return value;
    }

    for (;;) {
        const int byte = file.WideByte();
        if (byte == EOF) {
            if (!file.eof_ || !file.decoder_.remaining_) {
                return WEOF;
            }

            /*
             * End of input partway through a character is an encoding error.
             * An interrupted descriptor read instead leaves the prefix intact.
             */
            file.decoder_ = {};
            file.eof_     = false;
            break;
        }
        uint32_t   scalar{};
        const auto result = Feed(file.decoder_, byte, file.utf8_, scalar);
        if (result == DecodeStatus::READY) {
            return static_cast<wint_t>(scalar);
        }
        if (result == DecodeStatus::INVALID) {
            break;
        }
    }
    file.error_ = true;
    errno       = EILSEQ;
    return WEOF;
}

/**
 * @brief Stores a native wide element or converts to the encoding fixed by the stream.
 * @param file Prepared wide output stream.
 * @param value Character to write.
 * @return True when all storage for the character was accepted.
 */
bool Put(FILE& file, wchar_t value) noexcept {
#if MINIOS_MODULE_memstream
    /*
     * A native wide array stores full elements even in a single-byte locale.
     * Files and fixed byte buffers instead use the stream conversion rules.
     */
    if (file.memory_ && file.memory_->wide_) {
        return file.WideWrite(reinterpret_cast<const char*>(&value), sizeof(value));
    }
#endif
    char       bytes[MB_LEN_MAX];
    const auto count = Encode(bytes, static_cast<uint32_t>(value), file.utf8_);
    if (!count) {
        file.error_ = true;
        errno       = EILSEQ;
        return false;
    }
    return file.WideWrite(bytes, count);
}

}  // namespace

/**
 * @brief Queries or establishes a stream orientation.
 * @param stream Open stream, locked internally.
 * @param mode Positive for wide, negative for byte, zero to query.
 * @return Sign of the resulting orientation, zero if still undecided.
 */
extern "C" int fwide(FILE* stream, int mode) noexcept {
    const int saved  = errno;
    const int result = Locked(stream, [&] { return Orient(*stream, mode); });
    errno            = saved;
    return result;
}

/**
 * @brief Reads a character from a wide stream.
 * @param stream Open stream, locked internally.
 * @return Next character, or WEOF for end of input or error.
 */
extern "C" wint_t fgetwc(FILE* stream) noexcept {
    const int  saved = errno;
    const auto result =
        Locked(stream, [&] { return Begin(*stream, false) ? Take(*stream) : WEOF; });
    if (result != WEOF) {
        errno = saved;
    }
    return result;
}

/**
 * @brief Reads a character from a wide stream.
 * @param stream Open stream, locked internally.
 * @return Next character, or WEOF for end of input or error.
 */
extern "C" wint_t getwc(FILE* stream) noexcept {
    return fgetwc(stream);
}

/**
 * @brief Reads a character from standard input.
 * @return Next character, or WEOF for end of input or error.
 */
extern "C" wint_t getwchar(void) noexcept {
    return fgetwc(stdin);
}

/**
 * @brief Reads a wide string through a newline or the destination limit.
 * @param output Destination including space for the terminator.
 * @param size Maximum writable wide elements.
 * @param stream Open stream, locked internally.
 * @return The destination, or null on error or empty end of input.
 */
extern "C" wchar_t* fgetws(wchar_t* output, int size, FILE* stream) noexcept {
    return Locked(stream, [&]() -> wchar_t* {
        if (size <= 0) {
            errno = EINVAL;
            return nullptr;
        }
        if (!Begin(*stream, false)) {
            return nullptr;
        }
        /*
         * Count complete characters only. Reserve the last element for the
         * terminator and leave the destination unchanged on immediate EOF.
         */
        int used = 0;
        while (used < size - 1) {
            const auto value = Take(*stream);
            if (value == WEOF) {
                if (!used || !stream->eof_) {
                    return nullptr;
                }
                break;
            }
            output[used++] = static_cast<wchar_t>(value);
            if (value == L'\n') {
                break;
            }
        }
        output[used] = 0;
        return output;
    });
}

/**
 * @brief Writes a character to a wide stream.
 * @param value Character to write.
 * @param stream Open stream, locked internally.
 * @return The written character or WEOF on error.
 */
extern "C" wint_t fputwc(wchar_t value, FILE* stream) noexcept {
    const int  saved = errno;
    const bool success =
        Locked(stream, [&] { return Begin(*stream, true) && Put(*stream, value); });
    if (!success) {
        return WEOF;
    }
    errno = saved;
    return static_cast<wint_t>(value);
}

/**
 * @brief Writes a character to a wide stream.
 * @param value Character to write.
 * @param stream Open stream, locked internally.
 * @return The written character or WEOF on error.
 */
extern "C" wint_t putwc(wchar_t value, FILE* stream) noexcept {
    return fputwc(value, stream);
}

/**
 * @brief Writes a character to standard output.
 * @param value Character to write.
 * @return The written character or WEOF on error.
 */
extern "C" wint_t putwchar(wchar_t value) noexcept {
    return fputwc(value, stdout);
}

/**
 * @brief Writes a wide string without its terminator.
 * @param text Null-terminated input.
 * @param stream Open stream, locked internally.
 * @return Nonnegative on success or -1 on error.
 */
extern "C" int fputws(const wchar_t* text, FILE* stream) noexcept {
    return Locked(stream, [&] {
        if (!Begin(*stream, true)) {
            return -1;
        }
        for (const auto* cursor = text; *cursor; ++cursor) {
            if (!Put(*stream, *cursor)) {
                return -1;
            }
        }
        return 0;
    });
}

/**
 * @brief Returns one character to a wide input stream and clears end of input.
 * @param value Character to push back, excluding WEOF.
 * @param stream Open stream, locked internally.
 * @return The pushed character or WEOF on failure.
 */
extern "C" wint_t ungetwc(wint_t value, FILE* stream) noexcept {
    if (value == WEOF) {
        return WEOF;
    }
    return Locked(stream, [&] {
        if (!Begin(*stream, false) || stream->wide_push_ != WEOF) {
            return WEOF;
        }
        char bytes[MB_LEN_MAX];
        if (!Encode(bytes, static_cast<uint32_t>(value), stream->utf8_)) {
            errno = EILSEQ;
            return WEOF;
        }
        stream->wide_push_ = value;
        stream->eof_       = false;
        return value;
    });
}
