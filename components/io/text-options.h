/**
 * @file text-options.h
 * @brief Defines portable native text encodings, error policies, and newline modes.
 */

#ifndef NXR_IO_TEXT_OPTIONS_H
#define NXR_IO_TEXT_OPTIONS_H

namespace XOS::IO {

/**
 * @brief Byte encoding used by TextIOWrapper.
 */
enum class Encoding {
    UTF8,      ///< UTF-8 without special handling of a byte-order mark.
    UTF8_SIG,  ///< UTF-8 with an optional signature on input and an emitted signature on output.
    UTF16,     ///< UTF-16 with a byte-order mark.
    UTF16_LE,  ///< UTF-16 with little-endian code units.
    UTF16_BE,  ///< UTF-16 with big-endian code units.
    UTF32,     ///< UTF-32 with a byte-order mark.
    UTF32_LE,  ///< UTF-32 with little-endian code units.
    UTF32_BE,  ///< UTF-32 with big-endian code units.
    ASCII,     ///< Seven-bit ASCII.
    LATIN1,    ///< ISO-8859-1.
};

// Keep the original names available without changing the caller's Windows SDK macros.
#ifdef _WIN32
#pragma push_macro("STRICT")
#pragma push_macro("IGNORE")
#undef STRICT
#undef IGNORE
#endif

/**
 * @brief Response to bytes or code points the selected codec cannot represent.
 */
enum class ErrorPolicy {
    STRICT,            ///< Return illegal_byte_sequence.
    REPLACE,           ///< Use U+FFFD on read and a question mark on write.
    IGNORE,            ///< Consume illegal input without producing output.
    SURROGATE_ESCAPE,  ///< Round-trip invalid bytes 0x80 to 0xFF in UTF-8 and ASCII.
    STRICT_ERRORS = STRICT,
    IGNORE_ERRORS = IGNORE,
};

#ifdef _WIN32
#pragma pop_macro("IGNORE")
#pragma pop_macro("STRICT")
#endif

/**
 * @brief Newline recognition and translation policy.
 */
enum class Newline {
    UNIVERSAL,           ///< Recognize CR, LF, and CRLF and translate reads to LF.
    UNIVERSAL_PRESERVE,  ///< Recognize all line endings and preserve their spelling.
    LF,                  ///< Recognize LF and leave writes unchanged.
    CR,                  ///< Recognize CR and convert LF to CR on write.
    CRLF,                ///< Recognize CRLF and convert LF to CRLF on write.
};

/**
 * @brief Newline spellings observed so far, encoded as independent bits.
 */
enum class NewlineKind : unsigned {
    NONE = 0,  ///< No recognized newline.
    CR   = 1,  ///< A lone carriage return occurred.
    LF   = 2,  ///< A lone line feed occurred.
    CRLF = 4,  ///< A carriage return followed by a line feed occurred.
};

/**
 * @brief Policies used to wrap a binary stream in text I/O.
 */
struct TextOptions {
    /**
     * @brief Encoding used when reading and writing bytes.
     */
    Encoding encoding_ = Encoding::UTF8;

    /**
     * @brief Error policy used for malformed text or unrepresentable characters.
     */
    ErrorPolicy errors_ = ErrorPolicy::STRICT_ERRORS;

    /**
     * @brief Line recognition and output translation.
     */
    Newline newline_ = Newline::UNIVERSAL;

    /**
     * @brief Flush after a write containing CR or LF.
     */
    bool line_buffering_ = false;

    /**
     * @brief Pass writes immediately to the binary stream without a separate text-layer queue.
     */
    bool write_through_ = false;
};

/**
 * @brief Combine observed newline spellings.
 * @param left First set of spellings.
 * @param right Second set of spellings.
 * @return Union of both sets.
 */
[[nodiscard]] constexpr NewlineKind operator|(NewlineKind left, NewlineKind right) noexcept {
    return static_cast<NewlineKind>(static_cast<unsigned>(left) | static_cast<unsigned>(right));
}

/**
 * @brief Report whether a newline policy recognizes all newline spellings.
 * @param newline Text newline policy.
 * @return True for either universal mode.
 */
[[nodiscard]] constexpr bool IsUniversal(Newline newline) noexcept {
    return newline == Newline::UNIVERSAL || newline == Newline::UNIVERSAL_PRESERVE;
}

}  // namespace XOS::IO

#endif  // NXR_IO_TEXT_OPTIONS_H
