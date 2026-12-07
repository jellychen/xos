/**
 * @file text-io-base.cc
 * @brief Implements common text line-list operations.
 */

#include "text-io-base.h"

#include <algorithm>

namespace XOS::IO {

/**
 * @brief Report the default newline set.
 * @return NONE for a stream without newline tracking.
 */
NewlineKind TextIOBase::GetNewlines() const noexcept {
    return NewlineKind::NONE;
}

/**
 * @brief Read complete lines until the requested approximate total or EOF.
 * @param hint Maximum approximate code point count, zero for no limit.
 * @return Owned lines or a terminal error.
 */
Result<std::vector<std::u32string>> TextIOBase::ReadLines(std::size_t hint) {
    std::vector<std::u32string> lines;
    auto                        remaining = hint;
    for (;;) {
        auto line = ReadLine();
        if (!line) {
            if (WouldBlock(line.GetError()) && !lines.empty()) {
                break;
            }
            return Result<std::vector<std::u32string>>::Failure(line.GetError());
        }
        const auto count = line.GetValue().size();
        if (count == 0) {
            break;
        }
        lines.push_back(std::move(line).GetValue());
        if (hint && count >= remaining) {
            break;
        }
        remaining -= std::min(remaining, count);
    }
    return Result<std::vector<std::u32string>>::Success(std::move(lines));
}

/**
 * @brief Write each supplied line, retaining progress if a later write fails.
 * @param lines Borrowed text lines.
 * @return Code points consumed and terminal status.
 */
Transfer TextIOBase::WriteLines(std::span<const std::u32string_view> lines) {
    Transfer total;
    for (auto line : lines) {
        while (!line.empty()) {
            const auto step = Write(line);
            total.count_ += step.count_;
            if (step.error_ || step.count_ == 0) {
                total.error_ =
                    step.error_ ? step.error_ : std::make_error_code(std::errc::io_error);
                return total;
            }
            line.remove_prefix(step.count_);
        }
    }
    return total;
}

}  // namespace XOS::IO
