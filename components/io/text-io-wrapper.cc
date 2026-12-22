/**
 * @file text-io-wrapper.cc
 * @brief Implements buffered Unicode decoding and encoding without an interpreter.
 */

#include "text-io-wrapper.h"
#include "codec.h"
#include "native-platform.h"

#include <algorithm>
#include <bit>
#include <cstring>
#include <exception>
#include <stdexcept>

namespace XOS::IO {

namespace {

constexpr bool UsesSignature(Encoding encoding) noexcept {
    return encoding == Encoding::UTF8_SIG || encoding == Encoding::UTF16 ||
           encoding == Encoding::UTF32;
}

/**
 * @brief Create a seek cookie that also represents a split preserved CRLF.
 * @param bytePosition Nonnegative binary position.
 * @param crlfTail Whether the current position is before the LF of a CRLF.
 * @return Opaque cookie or a range error.
 */
Result<std::int64_t> MakeCookie(std::int64_t bytePosition, bool crlfTail) noexcept {
    if (bytePosition < 0 || bytePosition > std::numeric_limits<std::int64_t>::max() / 2) {
        return Result<std::int64_t>::Failure(std::make_error_code(std::errc::value_too_large));
    }
    return Result<std::int64_t>::Success(bytePosition * 2 + crlfTail);
}

/**
 * @brief Resolve the output line terminator for the selected policy.
 * @param newline Current newline option.
 * @return Unicode sequence to write for an input LF.
 */
std::u32string_view OutputNewline(Newline newline) noexcept {
    switch (newline) {
    case Newline::CR:   return U"\r";
    case Newline::CRLF: return U"\r\n";
#ifdef NXR_IO_WINDOWS_CRT
    case Newline::UNIVERSAL: return U"\r\n";
#endif
    default: return U"\n";
    }
}

}  // namespace

/**
 * @brief Construct the text wrapper and reserve staging for one encoded chunk.
 * @param buffer Owned binary stream.
 * @param options Text interpretation and buffering policy.
 * @throws std::invalid_argument If the supplied binary stream is missing or closed.
 */
TextIOWrapper::TextIOWrapper(std::unique_ptr<BinaryIOBase> buffer, TextOptions options)
    : buffer_(std::move(buffer)), options_(options) {
    if (!buffer_ || buffer_->IsClosed()) {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
        throw std::invalid_argument("text wrapper requires an open binary stream");
#else
        std::terminate();
#endif
    }
    const auto position = buffer_->Tell();
    ConfigureEncoding(!position || position.GetValue() == 0);
    write_buffer_.reserve(read_buffer_.size() + 8);
}

/**
 * @brief Flush and close the wrapped binary stream.
 */
TextIOWrapper::~TextIOWrapper() {
#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
    try {
        static_cast<void>(Close());
    } catch (...) {
        // An exception from a caller-supplied stream cannot escape the destructor.
    }
#else
    static_cast<void>(Close());
#endif
}

/**
 * @brief Report open read capability.
 * @return True when the binary stream is readable.
 */
bool TextIOWrapper::IsReadable() const noexcept {
    return !IsClosed() && buffer_->IsReadable();
}

/**
 * @brief Report open write capability.
 * @return True when the binary stream is writable.
 */
bool TextIOWrapper::IsWritable() const noexcept {
    return !IsClosed() && buffer_->IsWritable();
}

/**
 * @brief Report open seek capability.
 * @return True when the binary stream has a cursor.
 */
bool TextIOWrapper::IsSeekable() const noexcept {
    return !IsClosed() && buffer_->IsSeekable();
}

/**
 * @brief Forward terminal detection.
 * @return Terminal status or an error.
 */
Result<bool> TextIOWrapper::IsTTY() const {
    return IsClosed() ? Result<bool>::Failure(Unavailable()) : buffer_->IsTTY();
}

/**
 * @brief Forward descriptor access.
 * @return Borrowed descriptor or an error.
 */
Result<int> TextIOWrapper::GetDescriptor() const {
    return IsClosed() ? Result<int>::Failure(Unavailable()) : buffer_->GetDescriptor();
}

/**
 * @brief Borrow the binary layer.
 * @return Wrapped stream or null after detach.
 */
BinaryIOBase* TextIOWrapper::GetBuffer() noexcept {
    return buffer_.get();
}

/**
 * @brief Transfer the binary layer after flushing pending writes.
 * @return Owned binary stream or a flush error.
 */
Result<std::unique_ptr<BinaryIOBase>> TextIOWrapper::Detach() {
    using Return = Result<std::unique_ptr<BinaryIOBase>>;
    if (const auto error = Flush()) {
        return Return::Failure(error);
    }
    ResetRead();
    MarkClosed();
    return Return::Success(std::move(buffer_));
}

/**
 * @brief Copy the current text settings.
 * @return Current text policy.
 */
TextOptions TextIOWrapper::GetOptions() const noexcept {
    return options_;
}

/**
 * @brief Change the settings without dropping pending output or undecoded bytes.
 * @param options New settings.
 * @return Empty status or an error.
 */
std::error_code TextIOWrapper::Reconfigure(TextOptions options) {
    if (IsClosed()) {
        return Unavailable();
    }
    if (read_started_ &&
        (options.encoding_ != options_.encoding_ || options.errors_ != options_.errors_ ||
         options.newline_ != options_.newline_)) {
        return Unavailable();
    }
    if (const auto error = Flush()) {
        return error;
    }
    const bool changedEncoding = options.encoding_ != options_.encoding_;
    options_                   = options;
    if (changedEncoding) {
        const auto position = buffer_->Tell();
        ConfigureEncoding(!position || position.GetValue() == 0);
    }
    return {};
}

/**
 * @brief Decode up to the requested character count.
 * @param size Maximum characters.
 * @return Text or an error.
 */
Result<std::u32string> TextIOWrapper::Read(std::size_t size) {
    return ReadText(size, false);
}

/**
 * @brief Decode one line.
 * @param size Maximum characters.
 * @return Line or an error.
 */
Result<std::u32string> TextIOWrapper::ReadLine(std::size_t size) {
    return ReadText(size, true);
}

/**
 * @brief Stage complete encoded characters and report their accepted source count.
 * @param text Borrowed Unicode source.
 * @return Accepted source characters and terminal status.
 */
Transfer TextIOWrapper::Write(std::u32string_view text) {
    if (!IsWritable()) {
        return {0, Unavailable()};
    }
    if (text.empty()) {
        return {};
    }
    if (IsSeekable()) {
        if (const auto error = RewindRead()) {
            return {0, error};
        }
    }

    Transfer result;
    bool     sawNewline = false;
    for (const auto point : text) {
        if (write_buffer_.size() >= read_buffer_.size()) {
            if (const auto error = Drain()) {
                return {result.count_, error};
            }
        }
        sawNewline = sawNewline || point == U'\n' || point == U'\r';
        const auto converted =
            point == U'\n' ? OutputNewline(options_.newline_) : std::u32string_view(&point, 1);
        for (const auto replacement : converted) {
            const auto bytes = Detail::EncodePoint(replacement, write_encoding_, options_.errors_);
            if (!bytes) {
                return {result.count_, bytes.GetError()};
            }
            StageSignature();
            const auto& encoded = bytes.GetValue();
            write_buffer_.insert(
                write_buffer_.end(),
                encoded.bytes_.begin(),
                encoded.bytes_.begin() + encoded.count_);
        }
        ++result.count_;
    }
    if (options_.line_buffering_ && sawNewline) {
        result.error_ = Flush();
    } else if (options_.write_through_) {
        result.error_ = Drain();
    }
    return result;
}

/**
 * @brief Return newline spellings observed by the decoder.
 * @return Observed spellings.
 */
NewlineKind TextIOWrapper::GetNewlines() const noexcept {
    return newlines_;
}

/**
 * @brief Flush encoded output and the underlying binary layer.
 * @return Empty status or terminal error.
 */
std::error_code TextIOWrapper::Flush() {
    if (IsClosed()) {
        return Unavailable();
    }
    if (const auto error = Drain()) {
        return error;
    }
    return buffer_->Flush();
}

/**
 * @brief Flush and close the owned binary stream.
 * @return First error, if any.
 */
std::error_code TextIOWrapper::Close() {
    if (IsClosed()) {
        return {};
    }
    const auto flushError = Flush();
    const auto closeError = buffer_->Close();
    MarkClosed();
    return flushError ? flushError : closeError;
}

/**
 * @brief Restore a saved text cookie or a supported endpoint.
 * @param offset Cookie or zero as required by the origin.
 * @param origin Seek origin.
 * @return Updated cookie or an error.
 */
Result<std::int64_t> TextIOWrapper::Seek(std::int64_t offset, SeekOrigin origin) {
    using Return = Result<std::int64_t>;
    if (!IsSeekable()) {
        return Return::Failure(Unavailable());
    }
    if (offset < 0 || (origin != SeekOrigin::BEGIN && offset != 0)) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    if (origin == SeekOrigin::CURRENT) {
        return Tell();
    }
    if (const auto error = Flush()) {
        return Return::Failure(error);
    }
    const auto position = buffer_->Seek(offset / 2, origin);
    if (!position) {
        return position;
    }
    ResetRead();
    read_started_ = position.GetValue() != 0;
    // Re-arm BOM detection on rewind without forgetting the byte order of saved cookies.
    read_signature_  = !read_started_ && UsesSignature(options_.encoding_);
    write_signature_ = read_signature_;
    crlf_tail_ = offset % 2 != 0;
    return MakeCookie(position.GetValue(), crlf_tail_);
}

/**
 * @brief Save the byte cursor after subtracting queued read-ahead.
 * @return Cookie or a stream error.
 */
Result<std::int64_t> TextIOWrapper::Tell() {
    if (!IsSeekable()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    if (const auto error = Flush()) {
        return Result<std::int64_t>::Failure(error);
    }
    const auto position = buffer_->Tell();
    if (!position) {
        return position;
    }
    return MakeCookie(
        position.GetValue() - static_cast<std::int64_t>(read_end_ - read_start_), crlf_tail_);
}

/**
 * @brief Synchronize output and input before resizing the backing stream.
 * @param size Desired byte length or the logical byte cursor.
 * @return New byte length or a stream error.
 */
Result<std::int64_t> TextIOWrapper::Truncate(std::optional<std::int64_t> size) {
    if (!IsWritable()) {
        return Result<std::int64_t>::Failure(Unavailable());
    }
    if (const auto error = Flush()) {
        return Result<std::int64_t>::Failure(error);
    }
    if (const auto error = RewindRead()) {
        return Result<std::int64_t>::Failure(error);
    }
    return buffer_->Truncate(size);
}

/**
 * @brief Decode scalars with lookahead for CRLF and apply line and character limits.
 * @param size Maximum output code points.
 * @param line Whether a line ending terminates the read.
 * @return Text, EOF as empty text, or a stream error.
 */
Result<std::u32string> TextIOWrapper::ReadText(std::size_t size, bool line) {
    using Return = Result<std::u32string>;
    if (!IsReadable()) {
        return Return::Failure(Unavailable());
    }
    if (const auto error = Drain()) {
        return Return::Failure(error);
    }

    std::u32string text;
    at_end_ = false;
    if (size == 0) {
        return Return::Success(std::move(text));
    }
    if (const auto error = ResolveSignature()) {
        return Return::Failure(error);
    }
    const bool universal = IsUniversal(options_.newline_);
    while (text.size() < size) {
        const auto decoded = DecodeAt(0);
        if (!decoded) {
            if (WouldBlock(decoded.GetError()) && !text.empty()) {
                break;
            }
            return Return::Failure(decoded.GetError());
        }
        const auto unit = decoded.GetValue();
        if (unit.count_ == 0) {
            break;
        }
        read_started_ = true;
        if (!unit.point_) {
            read_start_ += unit.count_;
            continue;
        }

        auto point   = *unit.point_;
        auto bytes   = unit.count_;
        bool endLine = crlf_tail_ ||
                       (point == U'\n' && (universal || options_.newline_ == Newline::LF)) ||
                       (point == U'\r' && options_.newline_ == Newline::CR);
        bool nextIsTail = false;
        if (crlf_tail_) {
            // The preceding CR already recorded this line ending.
        } else if (point == U'\r' && (universal || options_.newline_ == Newline::CRLF)) {
            const auto next = DecodeAt(bytes);
            if (!next) {
                if (WouldBlock(next.GetError()) && !text.empty()) {
                    break;
                }
                return Return::Failure(next.GetError());
            }
            const bool pair = next.GetValue().point_ == U'\n';
            if (universal) {
                newlines_ = newlines_ | (pair ? NewlineKind::CRLF : NewlineKind::CR);
            }
            if (options_.newline_ == Newline::UNIVERSAL) {
                point   = U'\n';
                endLine = true;
                if (pair) {
                    bytes += next.GetValue().count_;
                }
            } else {
                endLine    = universal && !pair;
                nextIsTail = pair;
            }
        } else if (universal && point == U'\n') {
            newlines_ = newlines_ | NewlineKind::LF;
        }

        text.push_back(point);
        read_start_ += bytes;
        crlf_tail_ = nextIsTail;
        if (line && endLine) {
            break;
        }
    }
    // A fixed CRLF delimiter starts anew at the next call after a limited read splits it.
    if (options_.newline_ == Newline::CRLF) {
        crlf_tail_ = false;
    }
    return Return::Success(std::move(text));
}

/**
 * @brief Decode a character from the staging buffer, filling it only when needed.
 * @param skip Offset relative to the unread range.
 * @return Decoded scalar, EOF, or error.
 */
Result<Detail::DecodedPoint> TextIOWrapper::DecodeAt(std::size_t skip) {
    using Return = Result<Detail::DecodedPoint>;
    for (;;) {
        const auto available =
            std::span(read_buffer_).subspan(read_start_ + skip, read_end_ - read_start_ - skip);
        const auto unit = Detail::DecodePoint(available, read_encoding_, options_.errors_, at_end_);
        if (!unit || unit.GetValue().count_ || at_end_) {
            return unit;
        }
        if (const auto error = FillRead()) {
            return Return::Failure(error);
        }
    }
}

/**
 * @brief Inspect an optional UTF-8 signature or a required Unicode byte-order mark.
 * @return Empty status or a native or codec error.
 */
std::error_code TextIOWrapper::ResolveSignature() {
    if (!read_signature_) {
        return {};
    }

    // An unmatched UTF-8 prefix remains in the buffer as ordinary input.
    constexpr std::byte kUtf8[]{std::byte{0xef}, std::byte{0xbb}, std::byte{0xbf}};
    constexpr std::byte kUtf16Le[]{std::byte{0xff}, std::byte{0xfe}};
    constexpr std::byte kUtf16Be[]{std::byte{0xfe}, std::byte{0xff}};
    constexpr std::byte kUtf32Le[]{std::byte{0xff}, std::byte{0xfe}, std::byte{0}, std::byte{0}};
    constexpr std::byte kUtf32Be[]{std::byte{0}, std::byte{0}, std::byte{0xfe}, std::byte{0xff}};
    const bool          utf8   = options_.encoding_ == Encoding::UTF8_SIG;
    const bool          wide   = options_.encoding_ == Encoding::UTF32;
    const auto          little = utf8   ? std::span<const std::byte>(kUtf8)
                                 : wide ? std::span<const std::byte>(kUtf32Le)
                                        : std::span<const std::byte>(kUtf16Le);
    const auto          big =
        wide ? std::span<const std::byte>(kUtf32Be) : std::span<const std::byte>(kUtf16Be);
    for (;;) {
        const auto unread = std::span(read_buffer_).subspan(read_start_, read_end_ - read_start_);
        const auto prefix = unread.first(std::min(unread.size(), little.size()));
        const bool matchesLittle = std::ranges::equal(prefix, little.first(prefix.size()));
        const bool matchesBig    = !utf8 && std::ranges::equal(prefix, big.first(prefix.size()));
        if (prefix.size() == little.size() && (matchesLittle || matchesBig)) {
            read_start_ += prefix.size();
            if (!utf8) {
                read_encoding_ = wide ? (matchesLittle ? Encoding::UTF32_LE : Encoding::UTF32_BE)
                                      : (matchesLittle ? Encoding::UTF16_LE : Encoding::UTF16_BE);
            }
            break;
        }
        if ((!matchesLittle && !matchesBig) || at_end_) {
            if (unread.empty()) {
                // An empty stream can later grow or receive its first write.
                return {};
            }
            if (!utf8) {
                return std::make_error_code(std::errc::illegal_byte_sequence);
            }
            break;
        }
        if (const auto error = FillRead()) {
            return error;
        }
    }
    read_signature_ = false;
    if (IsSeekable()) {
        write_signature_ = false;
        write_encoding_  = read_encoding_;
    }
    return {};
}

/**
 * @brief Compact the unread bytes and request one raw transfer into the available suffix.
 * @return Empty status or a deferred native error.
 */
std::error_code TextIOWrapper::FillRead() {
    if (read_error_) {
        return std::exchange(read_error_, {});
    }
    // Keep split Unicode sequences and undecided CRLF prefixes across raw calls.
    const auto unread = read_end_ - read_start_;
    if (unread && read_start_) {
        std::memmove(read_buffer_.data(), read_buffer_.data() + read_start_, unread);
    }
    read_start_     = 0;
    read_end_       = unread;
    const auto step = buffer_->Read1Into(std::span(read_buffer_).subspan(unread));
    read_end_ += step.count_;
    read_error_ = step.error_;
    at_end_     = step.count_ == 0 && !step.error_;
    return {};
}

/**
 * @brief Use native byte order for the initial output of a BOM-aware codec.
 * @param atStart Whether the signature is active at this cursor.
 */
void TextIOWrapper::ConfigureEncoding(bool atStart) noexcept {
    constexpr bool kLittle  = std::endian::native == std::endian::little;
    const auto     encoding = options_.encoding_;
    read_signature_  = atStart && UsesSignature(encoding);
    write_signature_ = read_signature_;
    switch (encoding) {
    case Encoding::UTF8_SIG: read_encoding_ = Encoding::UTF8; break;
    case Encoding::UTF16:    read_encoding_ = kLittle ? Encoding::UTF16_LE : Encoding::UTF16_BE; break;
    case Encoding::UTF32:    read_encoding_ = kLittle ? Encoding::UTF32_LE : Encoding::UTF32_BE; break;
    default:                 read_encoding_ = encoding; break;
    }
    write_encoding_ = read_encoding_;
}

/**
 * @brief Queue the signature once before any encoded payload.
 */
void TextIOWrapper::StageSignature() {
    if (write_signature_) {
        const auto signature = Detail::EncodePoint(U'\ufeff', write_encoding_, ErrorPolicy::STRICT);
        const auto& encoded  = signature.GetValue();
        write_buffer_.insert(
            write_buffer_.end(), encoded.bytes_.begin(), encoded.bytes_.begin() + encoded.count_);
        write_signature_ = false;
        if (IsSeekable()) {
            read_signature_ = false;
        }
    }
}

/**
 * @brief Submit staged output and keep its unwritten suffix on error.
 * @return Empty status or terminal error.
 */
std::error_code TextIOWrapper::Drain() {
    std::size_t     sent = 0;
    std::error_code error;
    while (sent < write_buffer_.size()) {
        const auto step = buffer_->Write(std::span<const std::byte>(write_buffer_).subspan(sent));
        sent += step.count_;
        if (step.error_ || step.count_ == 0) {
            error = step.error_ ? step.error_ : std::make_error_code(std::errc::io_error);
            break;
        }
    }
    write_buffer_.erase(write_buffer_.begin(), write_buffer_.begin() + sent);
    return error;
}

/**
 * @brief Rewind the binary layer over unconsumed bytes before a write or truncate.
 * @return Empty status or a seek error.
 */
std::error_code TextIOWrapper::RewindRead() {
    if (read_start_ != read_end_) {
        const auto unread   = static_cast<std::int64_t>(read_end_ - read_start_);
        const auto position = buffer_->Seek(-unread, SeekOrigin::CURRENT);
        if (!position) {
            return position.GetError();
        }
    }
    read_start_ = 0;
    read_end_   = 0;
    read_error_.clear();
    crlf_tail_ = false;
    at_end_    = false;
    return {};
}

/**
 * @brief Reset decoder cursor and newline state when starting a new seek position.
 */
void TextIOWrapper::ResetRead() noexcept {
    read_start_ = 0;
    read_end_   = 0;
    read_error_.clear();
    newlines_  = NewlineKind::NONE;
    crlf_tail_ = false;
    at_end_    = false;
}

}  // namespace XOS::IO
