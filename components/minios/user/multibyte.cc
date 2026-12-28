/**
 * @file multibyte.cc
 * @brief Restartable POSIX, UTF-8, UTF-16 and UTF-32 character conversions.
 */

#include "user/include/stdlib.h"
#include "user/include/uchar.h"
#include "user/include/wchar.h"

#include "user/character.h"
#include "user/include/stdio.h"
#include "user/include/string.h"

namespace {

using XOS::MiniOS::Detail::ConversionSlot;
using XOS::MiniOS::Detail::DecodeStatus;
using XOS::MiniOS::Detail::Encode;
using XOS::MiniOS::Detail::Feed;
using XOS::MiniOS::Detail::LocalLocale;
using XOS::MiniOS::Detail::UsesUtf8;

/**
 * @brief Distinguishes an unfinished character from a rejected sequence.
 */
constexpr size_t kPartial = static_cast<size_t>(-2);

/**
 * @brief Selects the explicit or internal conversion state without sharing calls.
 * @param state Caller-owned state, null to select private storage.
 * @param slot Function-specific state for the current thread.
 * @return Mutable state for this conversion.
 */
[[nodiscard]] mbstate_t& Select(mbstate_t* state, ConversionSlot slot) noexcept {
    return state ? *state : LocalLocale().states_[static_cast<unsigned>(slot)];
}

/**
 * @brief Resets a failed conversion before reporting an encoding error.
 * @param state Stream prefix to discard, null for stateless conversion.
 * @return The conversion error sentinel.
 */
[[nodiscard]] size_t Invalid(mbstate_t* state) noexcept {
    if (state) {
        *state = {};
    }
    errno = EILSEQ;
    return SIZE_MAX;
}

/**
 * @brief Decodes one scalar from at most count bytes.
 * @param scalar Receives a complete value, including a possible zero.
 * @param text Non-null source bytes.
 * @param count Maximum bytes readable in this invocation.
 * @param state Active prefix, retained for an incomplete sequence.
 * @param utf8 Encoding selected at entry.
 * @return Bytes consumed including a null byte, kPartial or SIZE_MAX.
 */
[[nodiscard]] size_t
Decode(uint32_t& scalar, const char* text, size_t count, mbstate_t& state, bool utf8) noexcept {
    for (size_t i = 0; i < count; ++i) {
        switch (Feed(state, static_cast<unsigned char>(text[i]), utf8, scalar)) {
        case DecodeStatus::READY:   return i + 1;
        case DecodeStatus::INVALID: return Invalid(&state);
        case DecodeStatus::PARTIAL: break;
        }
    }
    return kPartial;
}

/**
 * @brief Decodes one wide or UTF-32 unit without publishing partial data.
 * @param output Optional destination.
 * @param text Byte source, null to process a zero internally.
 * @param count Limit on bytes inspected.
 * @param state Explicit or private state for this interface.
 * @return Bytes consumed, zero for NUL or a negative size code.
 */
template <typename Character>
[[nodiscard]] size_t
ReadUnit(Character* output, const char* text, size_t count, mbstate_t& state) noexcept {
    uint32_t     scalar;
    const size_t used = Decode(scalar, text ? text : "", text ? count : 1, state, UsesUtf8());
    if (used >= kPartial) {
        return used;
    }
    if (text && output) {
        *output = static_cast<Character>(scalar);
    }
    return scalar ? used : 0;
}

/**
 * @brief Writes one scalar or performs the specified internal reset.
 * @param output Destination with MB_CUR_MAX available bytes, null for reset.
 * @param scalar Value to encode.
 * @param state Optional state, always initial after a complete scalar.
 * @return Bytes stored or the encoding error sentinel.
 */
[[nodiscard]] size_t WriteUnit(char* output, uint32_t scalar, mbstate_t* state) noexcept {
    if (state) {
        *state = {};
    }
    if (!output) {
        return 1;
    }
    const unsigned bytes = Encode(output, scalar, UsesUtf8());
    return bytes ? bytes : Invalid(state);
}

/**
 * @brief Converts a byte range without reading past a terminator or destination limit.
 * @param output Optional wide destination. A null buffer measures the entire conversion.
 * @param source Address of the current input position.
 * @param available Readable bytes, SIZE_MAX for a null-terminated string.
 * @param capacity Number of writable wide characters.
 * @param state Decoder state, preserved on a length query.
 * @return Characters excluding the terminator or SIZE_MAX on invalid input.
 */
[[nodiscard]] size_t Widen(
    wchar_t*     output,
    const char** source,
    size_t       available,
    size_t       capacity,
    mbstate_t&   state) noexcept {
    const char* cursor   = *source;
    const bool  utf8     = UsesUtf8();
    size_t      written  = 0;
    mbstate_t   snapshot = state;
    auto&       active   = output ? state : snapshot;
    while (available && (!output || written < capacity)) {
        uint32_t     scalar;
        const size_t used = Decode(scalar, cursor, available, active, utf8);
        if (used == SIZE_MAX) {
            if (output) {
                *source = cursor;
            }
            return SIZE_MAX;
        }
        if (used == kPartial) {
            /*
             * A bounded prefix is consumed even when it produces no scalar.
             * The next call resumes at the first byte of the following chunk.
             */
            cursor += available;
            break;
        }
        if (output) {
            output[written] = static_cast<wchar_t>(scalar);
        }
        if (!scalar) {
            cursor = nullptr;
            break;
        }
        ++written;
        cursor += used;
        available -= used;
    }
    if (output) {
        *source = cursor;
    }
    return written;
}

/**
 * @brief Encodes complete scalars, leaving the next one untouched on a short output buffer.
 * @param output Optional byte destination. A null buffer requests the encoded length.
 * @param source Wide input position, advanced only for a real output buffer.
 * @param available Maximum number of input elements.
 * @param capacity Writable output bytes.
 * @param state Optional conversion state, reset after each complete character.
 * @return Converted bytes excluding a terminator or SIZE_MAX on failure.
 */
[[nodiscard]] size_t Narrow(
    char*           output,
    const wchar_t** source,
    size_t          available,
    size_t          capacity,
    mbstate_t*      state) noexcept {
    const wchar_t* cursor  = *source;
    const bool     utf8    = UsesUtf8();
    size_t         written = 0;
    while (available && (!output || written < capacity)) {
        char           bytes[4];
        const unsigned count = Encode(bytes, static_cast<uint32_t>(*cursor), utf8);
        if (!count) {
            if (output) {
                *source = cursor;
            }
            return Invalid(output ? state : nullptr);
        }
        if (output) {
            if (count > capacity - written) {
                break;
            }
            memcpy(output + written, bytes, count);
            if (state) {
                *state = {};
            }
        }
        if (!*cursor) {
            cursor = nullptr;
            break;
        }
        written += count;
        ++cursor;
        --available;
    }
    if (output) {
        *source = cursor;
    }
    return written;
}

}  // namespace

#if MINIOS_MODULE_utf8
/**
 * @brief Queries the maximum bytes in one character for the current thread.
 * @return One for the POSIX codeset or four for UTF-8.
 */
extern "C" size_t MiniOSCharacterBytes() noexcept {
    return UsesUtf8() ? 4 : 1;
}
#endif

/**
 * @brief Tests whether conversion may begin at a character boundary.
 * @param state Conversion state or null.
 * @return Nonzero for an initial or null state.
 */
extern "C" int mbsinit(const mbstate_t* state) noexcept {
    return !state || (!state->remaining_ && !state->surrogate_);
}

/**
 * @brief Converts a complete single-byte character.
 * @param byte Unsigned input byte or EOF.
 * @return Wide value or WEOF if no single-byte representation exists.
 */
extern "C" wint_t btowc(int byte) noexcept {
    const auto value = static_cast<unsigned>(byte);
    return value <= (UsesUtf8() ? 127U : 255U) ? static_cast<wint_t>(value) : WEOF;
}

/**
 * @brief Selects the single byte encoding a wide character.
 * @param value Wide character or WEOF.
 * @return Unsigned byte or EOF when the encoding needs a different length.
 */
extern "C" int wctob(wint_t value) noexcept {
    return static_cast<uint32_t>(value) <= (UsesUtf8() ? 127U : 255U) ? static_cast<int>(value)
                                                                      : EOF;
}

/**
 * @brief Measures one restartable character.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
extern "C" size_t mbrlen(const char* text, size_t count, mbstate_t* state) noexcept {
    return ReadUnit<wchar_t>(nullptr, text, count, Select(state, ConversionSlot::LENGTH));
}

/**
 * @brief Decodes the next wchar_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
extern "C" size_t
mbrtowc(wchar_t* output, const char* text, size_t count, mbstate_t* state) noexcept {
    return ReadUnit(output, text, count, Select(state, ConversionSlot::CHARACTER));
}

/**
 * @brief Decodes the next char16_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, or negative size codes for error, prefix or low surrogate.
 */
extern "C" size_t
mbrtoc16(char16_t* output, const char* text, size_t count, mbstate_t* state) noexcept {
    auto& active = Select(state, ConversionSlot::FROM_BYTES_16);
    if (active.surrogate_) {
        if (output && text) {
            *output = static_cast<char16_t>(active.surrogate_);
        }
        active = {};
        return static_cast<size_t>(-3);
    }

    uint32_t     scalar;
    const size_t used = ReadUnit(&scalar, text, count, active);
    if (used >= kPartial || !text) {
        return used;
    }
    if (scalar >= 0x10000) {
        /*
         * Emit the high unit now. The following call produces the low unit
         * without consuming bytes from its newly supplied input range.
         */
        scalar -= 0x10000;
        active.surrogate_ = static_cast<uint16_t>(0xdc00 | (scalar & 0x3ff));
        scalar            = 0xd800 | (scalar >> 10);
    }
    if (output) {
        *output = static_cast<char16_t>(scalar);
    }
    return used;
}

/**
 * @brief Decodes the next char32_t unit.
 * @param output Optional destination for a completed unit.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes consumed, zero for NUL, (size_t)-2 for a prefix or (size_t)-1 on error.
 */
extern "C" size_t
mbrtoc32(char32_t* output, const char* text, size_t count, mbstate_t* state) noexcept {
    return ReadUnit(output, text, count, Select(state, ConversionSlot::FROM_BYTES_32));
}

/**
 * @brief Encodes one wchar_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, or (size_t)-1 on an encoding error.
 */
extern "C" size_t wcrtomb(char* output, wchar_t value, mbstate_t* state) noexcept {
    return WriteUnit(output, static_cast<uint32_t>(value), state);
}

/**
 * @brief Encodes one char16_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, zero for a leading surrogate, or (size_t)-1 on failure.
 */
extern "C" size_t c16rtomb(char* output, char16_t value, mbstate_t* state) noexcept {
    auto&          active = Select(state, ConversionSlot::TO_BYTES_16);
    const uint32_t unit   = output ? static_cast<uint32_t>(value) : 0;
    if (active.surrogate_) {
        if (unit < 0xdc00 || unit > 0xdfff) {
            return Invalid(&active);
        }
        const uint32_t scalar = 0x10000 + ((active.surrogate_ - 0xd800U) << 10) + (unit - 0xdc00);
        return WriteUnit(output, scalar, &active);
    }
    if (unit >= 0xd800 && unit <= 0xdbff && UsesUtf8()) {
        active.surrogate_ = static_cast<uint16_t>(unit);
        return 0;
    }
    return WriteUnit(output, unit, &active);
}

/**
 * @brief Encodes one char32_t unit.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Input character unit.
 * @param state Conversion state or null for private state in this thread.
 * @return Bytes written, or (size_t)-1 on an encoding error.
 */
extern "C" size_t c32rtomb(char* output, char32_t value, mbstate_t* state) noexcept {
    return WriteUnit(output, static_cast<uint32_t>(value), state);
}

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t
mbsrtowcs(wchar_t* output, const char** source, size_t capacity, mbstate_t* state) noexcept {
    return Widen(output, source, SIZE_MAX, capacity, Select(state, ConversionSlot::STRING));
}

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param available Maximum input bytes.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t mbsnrtowcs(
    wchar_t*     output,
    const char** source,
    size_t       available,
    size_t       capacity,
    mbstate_t*   state) noexcept {
    return Widen(output, source, available, capacity, Select(state, ConversionSlot::BOUNDED));
}

/**
 * @brief Converts a string into wide characters.
 * @param output Output buffer, or null for a length query.
 * @param text Null-terminated source.
 * @param capacity Maximum output wide characters, ignored for a length query.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t mbstowcs(wchar_t* output, const char* text, size_t capacity) noexcept {
    mbstate_t state{};
    return Widen(output, &text, SIZE_MAX, capacity, state);
}

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t
wcsrtombs(char* output, const wchar_t** source, size_t capacity, mbstate_t* state) noexcept {
    return Narrow(output, source, SIZE_MAX, capacity, state);
}

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param source Input pointer updated after producing output, null on complete conversion.
 * @param available Maximum input wide characters.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @param state Conversion state or null for private state in this thread.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t wcsnrtombs(
    char*           output,
    const wchar_t** source,
    size_t          available,
    size_t          capacity,
    mbstate_t*      state) noexcept {
    return Narrow(output, source, available, capacity, state);
}

/**
 * @brief Converts a string into bytes.
 * @param output Output buffer, or null for a length query.
 * @param text Null-terminated source.
 * @param capacity Maximum output bytes, ignored for a length query.
 * @return Output length excluding the terminator or (size_t)-1 with errno set.
 */
extern "C" size_t wcstombs(char* output, const wchar_t* text, size_t capacity) noexcept {
    return Narrow(output, &text, SIZE_MAX, capacity, nullptr);
}

/**
 * @brief Measures the next complete multibyte character.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @return Bytes consumed, zero for NUL or a reset, or -1 on failure.
 */
extern "C" int mblen(const char* text, size_t count) noexcept {
    return mbtowc(nullptr, text, count);
}

/**
 * @brief Converts one complete multibyte character.
 * @param output Optional wide character destination.
 * @param text Input bytes, or null to process a null character without output.
 * @param count Maximum readable bytes.
 * @return Bytes consumed, zero for NUL or a reset, or -1 on failure.
 */
extern "C" int mbtowc(wchar_t* output, const char* text, size_t count) noexcept {
    if (!text) {
        return 0;
    }
    mbstate_t  state{};
    const auto result = ReadUnit(output, text, count, state);
    if (result == kPartial) {
        errno = EILSEQ;
        return -1;
    }
    return static_cast<int>(result);
}

/**
 * @brief Encodes a wide character using the active codeset.
 * @param output Writable bytes, or null to process a null character internally.
 * @param value Character to encode.
 * @return Bytes stored, zero for a reset or -1 with EILSEQ.
 */
extern "C" int wctomb(char* output, wchar_t value) noexcept {
    return output ? static_cast<int>(WriteUnit(output, static_cast<uint32_t>(value), nullptr)) : 0;
}
