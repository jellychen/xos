/**
 * @file string-io.cc
 * @brief Implements character-based memory I/O with native newline policies.
 */

#include "string-io.h"
#include "incremental-newline-decoder.h"
#include "position.h"

#include <algorithm>
#include <exception>

namespace XOS::IO {

/**
 * @brief Store initial characters under the chosen newline policy.
 * @param initial Borrowed initial text.
 * @param newline Line recognition and translation.
 * @throws std::system_error If the initial write cannot be represented.
 */
StringIO::StringIO(std::u32string_view initial, Newline newline) : newline_(newline) {
    if (const auto status = Write(initial); status.error_) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::system_error(status.error_);
#else
        std::terminate();
#endif
    }
    position_ = 0;
}

/**
 * @brief Check read capability.
 * @return True while open.
 */
bool StringIO::IsReadable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Check write capability.
 * @return True while open.
 */
bool StringIO::IsWritable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Check seek capability.
 * @return True while open.
 */
bool StringIO::IsSeekable() const noexcept {
    return !IsClosed();
}

/**
 * @brief Copy available text and advance the cursor by its character count.
 * @param size Maximum code points.
 * @return Owned text or a stream error.
 */
Result<std::u32string> StringIO::Read(std::size_t size) {
    if (IsClosed()) {
        return Result<std::u32string>::Failure(Unavailable());
    }
    if (std::cmp_greater_equal(position_, text_.size())) {
        return Result<std::u32string>::Success(std::u32string{});
    }
    auto text = text_.substr(static_cast<std::size_t>(position_), size);
    position_ += static_cast<std::int64_t>(text.size());
    return Result<std::u32string>::Success(std::move(text));
}

/**
 * @brief Find a terminator in the remaining memory and consume no more than the requested size.
 * @param size Maximum code points, including a terminator.
 * @return Owned line or a stream error.
 */
Result<std::u32string> StringIO::ReadLine(std::size_t size) {
    if (IsClosed() || std::cmp_greater_equal(position_, text_.size())) {
        return Read(size);
    }
    const auto  view       = std::u32string_view(text_).substr(static_cast<std::size_t>(position_));
    auto        end        = std::u32string_view::npos;
    std::size_t terminator = 1;
    switch (newline_) {
    case Newline::CR: end = view.find(U'\r'); break;
    case Newline::CRLF:
        end        = view.find(U"\r\n");
        terminator = 2;
        break;
    case Newline::UNIVERSAL_PRESERVE:
        end = view.find_first_of(U"\r\n");
        if (end != view.npos && view.substr(end).starts_with(U"\r\n")) {
            terminator = 2;
        }
        break;
    default: end = view.find(U'\n'); break;
    }
    return Read(end == view.npos ? size : std::min(size, end + terminator));
}

/**
 * @brief Convert newlines, extend as needed, and store the new text.
 * @param text Borrowed Unicode source.
 * @return Source code point count and any error.
 */
Transfer StringIO::Write(std::u32string_view text) {
    if (IsClosed()) {
        return {0, Unavailable()};
    }
    if (text.empty()) {
        return {};
    }
    std::u32string converted;
    auto           seen = newlines_;
    if (IsUniversal(newline_)) {
        IncrementalNewlineDecoder decoder(newline_ == Newline::UNIVERSAL);
        converted = decoder.Decode(text, true);
        seen      = seen | decoder.GetNewlines();
    } else if (newline_ == Newline::CR || newline_ == Newline::CRLF) {
        for (const auto point : text) {
            if (point == U'\n') {
                converted.push_back(U'\r');
                if (newline_ == Newline::CRLF) {
                    converted.push_back(U'\n');
                }
            } else {
                converted.push_back(point);
            }
        }
    }
    const auto stored = newline_ == Newline::LF ? text : std::u32string_view(converted);
    const auto end    = Detail::ResolveWriteEnd(position_, stored.size(), text_.max_size());
    if (!end) {
        return {0, end.GetError()};
    }
    if (end.GetValue() > text_.size()) {
        text_.resize(end.GetValue());
    }
    std::ranges::copy(stored, text_.begin() + static_cast<std::ptrdiff_t>(position_));
    position_ = static_cast<std::int64_t>(end.GetValue());
    newlines_ = seen;
    return {text.size(), {}};
}

/**
 * @brief Apply the restricted memory text seek contract.
 * @param offset Absolute character index or zero for the relative origins.
 * @param origin Base for the movement.
 * @return Cursor or an error.
 */
Result<std::int64_t> StringIO::Seek(std::int64_t offset, SeekOrigin origin) {
    using Return = Result<std::int64_t>;
    if (IsClosed()) {
        return Return::Failure(Unavailable());
    }
    if (origin != SeekOrigin::BEGIN && offset != 0) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    const auto resolved =
        Detail::ResolvePosition(offset, origin, position_, static_cast<std::int64_t>(text_.size()));
    if (resolved) {
        position_ = resolved.GetValue();
    }
    return resolved;
}

/**
 * @brief Shrink the memory buffer without moving the cursor.
 * @param size New logical character length or current position.
 * @return Requested length or an error.
 */
Result<std::int64_t> StringIO::Truncate(std::optional<std::int64_t> size) {
    using Return = Result<std::int64_t>;
    if (IsClosed()) {
        return Return::Failure(Unavailable());
    }
    const auto length = size.value_or(position_);
    if (length < 0) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (std::cmp_less(length, text_.size())) {
        text_.resize(static_cast<std::size_t>(length));
    }
    return Return::Success(length);
}

/**
 * @brief Copy all stored text.
 * @return Owned contents or a stream error.
 */
Result<std::u32string> StringIO::GetValue() const {
    return IsClosed() ? Result<std::u32string>::Failure(Unavailable())
                      : Result<std::u32string>::Success(text_);
}

/**
 * @brief Query line endings observed while storing text.
 * @return Observed spellings.
 */
NewlineKind StringIO::GetNewlines() const noexcept {
    return newlines_;
}

/**
 * @brief Release stored text without throwing.
 * @return Empty status.
 */
std::error_code StringIO::Close() {
    std::u32string{}.swap(text_);
    MarkClosed();
    return {};
}

}  // namespace XOS::IO
