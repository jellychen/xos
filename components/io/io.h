/**
 * @file io.h
 * @brief Exposes native raw, buffered binary, Unicode text, and memory streams.
 */

#ifndef NXR_IO_IO_H
#define NXR_IO_IO_H

#include "system-support.h"
#include "buffered-rw-pair.h"
#include "bytes-io.h"
#include "incremental-newline-decoder.h"
#include "open-options.h"
#include "string-io.h"
#include "text-io-wrapper.h"

#include <concepts>

namespace XOS::IO {

/**
 * @brief Native code-file opener supplied by the application when additional checks are needed.
 */
using CodeOpener = Result<std::unique_ptr<BinaryIOBase>> (*)(const std::filesystem::path&);

/**
 * @brief A stream that provides size-limited reads of the specified owned type.
 * @tparam Stream Stream type.
 * @tparam Value Owned result type, typically Bytes or std::u32string.
 */
template <class Stream, class Value>
concept Reader = requires(Stream& stream, std::size_t size) {
    { stream.Read(size) } -> std::same_as<Result<Value>>;
};

/**
 * @brief A stream that reports progress and errors for a supplied write view.
 * @tparam Stream Stream type.
 * @tparam View Borrowed input type.
 */
template <class Stream, class View>
concept Writer = requires(Stream& stream, View input) {
    { stream.Write(input) } -> std::same_as<Transfer>;
};

/**
 * @brief Open a path in text or binary mode.
 * @param path Native filesystem path.
 * @param mode Access string. Use b to expose the binary interface.
 * @param options Buffering and opening policy.
 * @return Owned stream or an error. Prefer the typed helpers when the mode is known.
 */
[[nodiscard]] Result<std::unique_ptr<IOBase>> Open(
    const std::filesystem::path& path,
    std::string_view             mode    = "r",
    const OpenOptions&           options = {});

/**
 * @brief Wrap an existing descriptor in text or binary mode.
 * @param descriptor Live native descriptor.
 * @param mode Access string. Use b to expose the binary interface.
 * @param options Buffering and ownership policy.
 * @return Owned stream wrapper or an error.
 */
[[nodiscard]] Result<std::unique_ptr<IOBase>>
Open(int descriptor, std::string_view mode = "r", const OpenOptions& options = {});

/**
 * @brief Open a path as a raw or buffered binary stream.
 * @param path Native filesystem path.
 * @param mode Access string containing b.
 * @param options Buffering and opening policy.
 * @return Owned binary stream or an error.
 */
[[nodiscard]] Result<std::unique_ptr<BinaryIOBase>> OpenBinary(
    const std::filesystem::path& path,
    std::string_view             mode    = "rb",
    const OpenOptions&           options = {});

/**
 * @brief Wrap a descriptor as a raw or buffered binary stream.
 * @param descriptor Live native descriptor.
 * @param mode Access string containing b.
 * @param options Buffering and ownership policy.
 * @return Owned binary wrapper or an error.
 */
[[nodiscard]] Result<std::unique_ptr<BinaryIOBase>>
OpenBinary(int descriptor, std::string_view mode = "rb", const OpenOptions& options = {});

/**
 * @brief Open a path as an encoded Unicode stream.
 * @param path Native filesystem path.
 * @param mode Text access string without b.
 * @param options Buffering and text conversion policy.
 * @return Owned text stream or an error.
 */
[[nodiscard]] Result<std::unique_ptr<TextIOWrapper>> OpenText(
    const std::filesystem::path& path,
    std::string_view             mode    = "r",
    const OpenOptions&           options = {});

/**
 * @brief Wrap an existing descriptor as an encoded Unicode stream.
 * @param descriptor Live native descriptor.
 * @param mode Text access string without b.
 * @param options Buffering, ownership, and text conversion policy.
 * @return Owned text stream or an error.
 */
[[nodiscard]] Result<std::unique_ptr<TextIOWrapper>>
OpenText(int descriptor, std::string_view mode = "r", const OpenOptions& options = {});

/**
 * @brief Open an absolute path for reading code as bytes, optionally through a host hook.
 * @param path Absolute native path.
 * @param opener Optional hook to validate or supply the contents.
 * @return Owned readable binary stream or an error.
 */
[[nodiscard]] Result<std::unique_ptr<BinaryIOBase>> OpenCode(
    const std::filesystem::path& path,
    CodeOpener                   opener = nullptr);

/**
 * @brief Resolve an encoding name using the portable UTF-8 default.
 * @param name ASCII codec spelling or empty to select UTF-8.
 * @return Encoding or an unsupported-codec error.
 */
[[nodiscard]] Result<Encoding> TextEncoding(std::string_view name = {});

}  // namespace XOS::IO

#endif  // NXR_IO_IO_H
