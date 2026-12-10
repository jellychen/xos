/**
 * @file media-source.cc
 * @brief Implements source factories and immutable byte ownership.
 */

#include "media-source.h"

#include <utility>

namespace XOS::AV {

/**
 * @brief Adopt one input alternative.
 * @param value Owned input.
 */
MediaSource::MediaSource(Value value) : value_(std::move(value)) {
}

/**
 * @brief Store a file location.
 * @param path Local source path.
 * @return File-backed input.
 */
MediaSource MediaSource::File(const std::filesystem::path& path) {
    return MediaSource(path);
}

/**
 * @brief Transfer a vector allocation into shared immutable storage.
 * @param bytes Owned encoded data.
 * @return Memory-backed input.
 */
MediaSource MediaSource::Memory(std::vector<std::byte>&& bytes) {
    return MediaSource(std::make_shared<const std::vector<std::byte>>(std::move(bytes)));
}

/**
 * @brief Retain shared bytes.
 * @param bytes Existing immutable storage.
 * @return Memory-backed input.
 */
MediaSource MediaSource::Memory(const SharedBytes& bytes) {
    return MediaSource(bytes);
}

/**
 * @brief Own a single copy of borrowed encoded data.
 * @param bytes Borrowed source buffer.
 * @return Memory-backed input.
 */
MediaSource MediaSource::Memory(std::span<const std::byte> bytes) {
    return Memory(std::vector<std::byte>(bytes.begin(), bytes.end()));
}

/**
 * @brief Store a remote source address.
 * @param url Absolute HTTP(S) address.
 * @return URL-backed input.
 */
MediaSource MediaSource::Url(
    std::string_view                         url,
    std::optional<std::chrono::milliseconds> requestTimeout) {
    auto source             = MediaSource(std::string(url));
    source.request_timeout_ = requestTimeout;
    return source;
}

/** @brief Return the configured HTTP timeout to audio and video readers. */
std::optional<std::chrono::milliseconds> MediaSource::RequestTimeout() const noexcept {
    return request_timeout_;
}

/**
 * @brief Borrow the underlying input alternative.
 * @return Source storage or location.
 */
const MediaSource::Value& MediaSource::Get() const noexcept {
    return value_;
}

}  // namespace XOS::AV
