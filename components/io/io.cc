/**
 * @file io.cc
 * @brief Selects native stream layers and portable encoding names.
 */

#include "io.h"
#include "native-platform.h"

#include <algorithm>
#include <array>

namespace XOS::IO {

namespace {

/**
 * @brief Validate dispatch and buffering before opening or altering a file.
 * @param mode Borrowed mode spelling.
 * @param options Buffering and ownership policy.
 * @param descriptor Whether the input is an existing descriptor.
 * @param binary Required stream type when a typed entry point is used.
 * @return Parsed access mode or an input error.
 */
Result<Mode> Validate(
    std::string_view    mode,
    const OpenOptions&  options,
    bool                descriptor,
    std::optional<bool> binary = {}) {
    const auto parsed = ParseMode(mode);
    if (!parsed) {
        return parsed;
    }
    const auto actual = parsed.GetValue().binary_;
    if ((binary && *binary != actual) || options.buffering_ < -1 ||
        (!actual && options.buffering_ == 0) ||
        (descriptor ? options.opener_ != nullptr : !options.close_descriptor_) ||
        (options.buffering_ > 1 && !std::in_range<std::size_t>(options.buffering_))) {
        return Result<Mode>::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return parsed;
}

/**
 * @brief Select a raw stream or the matching binary buffer over an already opened descriptor.
 * @param raw File result from path or descriptor opening.
 * @param options Buffering policy.
 * @return Owned binary stream or an error.
 */
Result<std::unique_ptr<BinaryIOBase>> Wrap(
    Result<std::unique_ptr<FileIO>>&& raw,
    const OpenOptions&                options) {
    using Return = Result<std::unique_ptr<BinaryIOBase>>;
    if (!raw) {
        return Return::Failure(raw.GetError());
    }
    auto stream = std::move(raw).GetValue();
    if (options.buffering_ == 0) {
        return Return::Success(std::move(stream));
    }
    const auto capacity =
        options.buffering_ > 1 ? static_cast<std::size_t>(options.buffering_) : kDefaultBufferSize;
    if (stream->IsReadable() && stream->IsWritable()) {
        if (!stream->IsSeekable()) {
            return Return::Failure(std::make_error_code(std::errc::operation_not_supported));
        }
        return Return::Success(std::make_unique<BufferedRandom>(std::move(stream), capacity));
    }
    if (stream->IsReadable()) {
        return Return::Success(std::make_unique<BufferedReader>(std::move(stream), capacity));
    }
    return Return::Success(std::make_unique<BufferedWriter>(std::move(stream), capacity));
}

/**
 * @brief Add text conversion and interactive line buffering.
 * @param binary Owned binary stream or its opening error.
 * @param options Text and buffering settings.
 * @return Owned Unicode stream or an error.
 */
Result<std::unique_ptr<TextIOWrapper>> AsText(
    Result<std::unique_ptr<BinaryIOBase>>&& binary,
    const OpenOptions&                      options) {
    using Return = Result<std::unique_ptr<TextIOWrapper>>;
    if (!binary) {
        return Return::Failure(binary.GetError());
    }
    auto stream = std::move(binary).GetValue();
    auto text   = options.text_;
    if (options.buffering_ == 1) {
        text.line_buffering_ = true;
    } else if (options.buffering_ == -1) {
        const auto tty       = stream->IsTTY();
        text.line_buffering_ = text.line_buffering_ || (tty && tty.GetValue());
    }
    return Return::Success(std::make_unique<TextIOWrapper>(std::move(stream), text));
}

/**
 * @brief Assemble a stream stack and transfer a borrowed descriptor only after construction.
 * @tparam Stream Public type of the resulting stream.
 * @tparam Source Native path or descriptor type.
 * @param source Path or live descriptor.
 * @param mode Borrowed access string.
 * @param options Buffering, ownership, and conversion settings.
 * @param binary Required stream kind, or empty to infer it from the mode.
 * @return Fully constructed stream or an error.
 */
template <class Stream, class Source>
Result<std::unique_ptr<Stream>> OpenStream(
    const Source&       source,
    std::string_view    mode,
    const OpenOptions&  options,
    std::optional<bool> binary) {
    using Return               = Result<std::unique_ptr<Stream>>;
    constexpr bool kDescriptor = std::same_as<Source, int>;
    const auto     parsed      = Validate(mode, options, kDescriptor, binary);
    if (!parsed) {
        return Return::Failure(parsed.GetError());
    }

    // Descriptor-based construction begins with a borrow so failure does not close caller state.
    auto raw = [&] {
        if constexpr (kDescriptor) {
            return FileIO::FromDescriptor(source, parsed.GetValue(), false);
        } else {
            return FileIO::Open(source, parsed.GetValue(), options.opener_);
        }
    }();
    if (!raw) {
        return Return::Failure(raw.GetError());
    }
    auto* const file    = raw.GetValue().get();
    auto        wrapped = Wrap(std::move(raw), options);
    if (!wrapped) {
        return Return::Failure(wrapped.GetError());
    }

    std::unique_ptr<Stream> stream;
    if constexpr (std::same_as<Stream, BinaryIOBase>) {
        stream = std::move(wrapped).GetValue();
    } else {
        if constexpr (std::same_as<Stream, IOBase>) {
            if (parsed.GetValue().binary_) {
                stream = std::move(wrapped).GetValue();
            }
        }
        if (!stream) {
            auto text = AsText(std::move(wrapped), options);
            if (!text) {
                return Return::Failure(text.GetError());
            }
            stream = std::move(text).GetValue();
        }
    }
    if constexpr (kDescriptor) {
        if (options.close_descriptor_) {
            file->AdoptDescriptor();
        }
    }
    return Return::Success(std::move(stream));
}

}  // namespace

/**
 * @brief Select the native stream stack for a filesystem path.
 * @param path Native filesystem path.
 * @param mode Text or binary access.
 * @param options Buffering and opening policy.
 * @return Owned stream or an error.
 */
Result<std::unique_ptr<IOBase>>
Open(const std::filesystem::path& path, std::string_view mode, const OpenOptions& options) {
    return OpenStream<IOBase>(path, mode, options, {});
}

/**
 * @brief Select the native stream stack for an existing descriptor.
 * @param descriptor Live descriptor.
 * @param mode Text or binary access.
 * @param options Buffering and ownership policy.
 * @return Owned stream wrapper or an error.
 */
Result<std::unique_ptr<IOBase>>
Open(int descriptor, std::string_view mode, const OpenOptions& options) {
    return OpenStream<IOBase>(descriptor, mode, options, {});
}

/**
 * @brief Open a native path with binary data as the public interface.
 * @param path Native filesystem path.
 * @param mode Binary access string.
 * @param options Buffering and opening policy.
 * @return Owned stream or an error.
 */
Result<std::unique_ptr<BinaryIOBase>>
OpenBinary(const std::filesystem::path& path, std::string_view mode, const OpenOptions& options) {
    return OpenStream<BinaryIOBase>(path, mode, options, true);
}

/**
 * @brief Wrap an existing descriptor with binary data as the public interface.
 * @param descriptor Live descriptor.
 * @param mode Binary access string.
 * @param options Buffering and ownership policy.
 * @return Owned binary wrapper or an error.
 */
Result<std::unique_ptr<BinaryIOBase>>
OpenBinary(int descriptor, std::string_view mode, const OpenOptions& options) {
    return OpenStream<BinaryIOBase>(descriptor, mode, options, true);
}

/**
 * @brief Open a native path with Unicode text as the public interface.
 * @param path Native filesystem path.
 * @param mode Text access string.
 * @param options Buffering and text conversion policy.
 * @return Owned text stream or an error.
 */
Result<std::unique_ptr<TextIOWrapper>>
OpenText(const std::filesystem::path& path, std::string_view mode, const OpenOptions& options) {
    return OpenStream<TextIOWrapper>(path, mode, options, false);
}

/**
 * @brief Wrap an existing descriptor as a Unicode text stream.
 * @param descriptor Live descriptor.
 * @param mode Text access string.
 * @param options Ownership, buffering, and text conversion policy.
 * @return Owned text wrapper or an error.
 */
Result<std::unique_ptr<TextIOWrapper>>
OpenText(int descriptor, std::string_view mode, const OpenOptions& options) {
    return OpenStream<TextIOWrapper>(descriptor, mode, options, false);
}

/**
 * @brief Open code from an absolute path or dispatch to a validation hook.
 * @param path Absolute filesystem path.
 * @param opener Optional code opener.
 * @return Owned readable binary stream or an error.
 */
Result<std::unique_ptr<BinaryIOBase>> OpenCode(
    const std::filesystem::path& path,
    CodeOpener                   opener) {
    using Return = Result<std::unique_ptr<BinaryIOBase>>;
#if defined(__wasi__) || (defined(NXR_IO_GENERIC) && !defined(_WIN32))
    /*
     * Keep virtual code hooks usable with path storage alone on minimal runtimes.
     */
    const bool absolute = path.native().starts_with('/');
#else
    const bool absolute = path.is_absolute();
#endif
    if (!absolute ||
        path.native().find(std::filesystem::path::value_type{}) != path.native().npos) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    auto stream = opener ? opener(path) : OpenBinary(path);
    if (stream && (!stream.GetValue() || !stream.GetValue()->IsReadable())) {
        return Return::Failure(std::make_error_code(std::errc::invalid_argument));
    }
    return stream;
}

/**
 * @brief Match normalized encoding aliases to built-in native encodings.
 * @param name Borrowed codec name or empty for UTF-8.
 * @return Native encoding or an unsupported-codec error.
 */
Result<Encoding> TextEncoding(std::string_view name) {
    constexpr std::pair<std::string_view, Encoding> kNames[] = {
        {    "utf8",     Encoding::UTF8},
        { "utf8sig", Encoding::UTF8_SIG},
        {   "utf16",    Encoding::UTF16},
        {   "utf32",    Encoding::UTF32},
        { "utf16le", Encoding::UTF16_LE},
        { "utf16be", Encoding::UTF16_BE},
        { "utf32le", Encoding::UTF32_LE},
        { "utf32be", Encoding::UTF32_BE},
        {   "ascii",    Encoding::ASCII},
        { "usascii",    Encoding::ASCII},
        {  "latin1",   Encoding::LATIN1},
        {"iso88591",   Encoding::LATIN1},
    };
    if (name.empty()) {
        return Result<Encoding>::Success(Encoding::UTF8);
    }
    std::array<char, 16> normalized{};
    std::size_t          length = 0;
    for (auto letter : name) {
        if (letter == '-' || letter == '_') {
            continue;
        }
        if (length == normalized.size()) {
            return Result<Encoding>::Failure(
                std::make_error_code(std::errc::operation_not_supported));
        }
        if (letter >= 'A' && letter <= 'Z') {
            letter = static_cast<char>(letter - 'A' + 'a');
        }
        normalized[length++] = letter;
    }
    const auto found = std::ranges::find(
        kNames,
        std::string_view(normalized.data(), length),
        &std::pair<std::string_view, Encoding>::first);
    return found == std::end(kNames)
               ? Result<Encoding>::Failure(std::make_error_code(std::errc::operation_not_supported))
               : Result<Encoding>::Success(found->second);
}

}  // namespace XOS::IO
