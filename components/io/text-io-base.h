/**
 * @file text-io-base.h
 * @brief Declares native text I/O over Unicode code points.
 */

#ifndef NXR_IO_TEXT_IO_BASE_H
#define NXR_IO_TEXT_IO_BASE_H

#include "io-base.h"
#include "text-options.h"

#include <span>
#include <string>
#include <string_view>

namespace XOS::IO {

/**
 * @brief Base for Unicode text streams. Sizes and write counts use code points.
 */
class TextIOBase : public IOBase {
public:

    /**
     * @brief Read up to the requested number of code points.
     * @param size Maximum code points or kReadAll.
     * @return Owned text or an error.
     */
    [[nodiscard]] virtual Result<std::u32string> Read(std::size_t size = kReadAll) = 0;

    /**
     * @brief Read one line through its terminator when present.
     * @param size Maximum code points, including the terminator.
     * @return Owned text or an error.
     */
    [[nodiscard]] virtual Result<std::u32string> ReadLine(std::size_t size = kReadAll) = 0;

    /**
     * @brief Write Unicode text.
     * @param text Borrowed source code points.
     * @return Code points accepted and terminal status.
     */
    [[nodiscard]] virtual Transfer Write(std::u32string_view text) = 0;

    /**
     * @brief Report newline spellings observed under a universal newline policy.
     * @return Bit set of recognized spellings, or NONE.
     */
    [[nodiscard]] virtual NewlineKind GetNewlines() const noexcept;

    /**
     * @brief Read lines without splitting the final line to satisfy the hint.
     * @param hint Approximate code point limit, zero for all lines.
     * @return Owned lines or an error.
     */
    [[nodiscard]] Result<std::vector<std::u32string>> ReadLines(std::size_t hint = 0);

    /**
     * @brief Write each line without adding line terminators.
     * @param lines Borrowed list of Unicode lines.
     * @return Code points accepted and terminal status.
     */
    [[nodiscard]] Transfer WriteLines(std::span<const std::u32string_view> lines);
};

}  // namespace XOS::IO

#endif  // NXR_IO_TEXT_IO_BASE_H
