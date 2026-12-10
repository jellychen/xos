/**
 * @file media-source.h
 * @brief Defines owned inputs for native video reading and playback.
 */

#ifndef XOS_AV_VIDEO_MEDIA_SOURCE_H
#define XOS_AV_VIDEO_MEDIA_SOURCE_H

#include <chrono>
#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace XOS::AV {

/**
 * @brief A local file, immutable encoded byte buffer, or HTTP(S) media URL.
 */
class MediaSource final {
public:

    using SharedBytes =
        std::shared_ptr<const std::vector<std::byte>>;  ///< Immutable encoded bytes.
    using Value =
        std::variant<std::filesystem::path, SharedBytes, std::string>;  ///< Input storage.

    /**
     * @brief Use a seekable local file.
     * @param path Local file path, copied into the source.
     * @return Owned source description.
     */
    [[nodiscard]] static MediaSource File(const std::filesystem::path& path);

    /**
     * @brief Adopt encoded bytes without copying the vector's storage.
     * @param bytes Encoded media with ownership transferred to the source.
     * @return Source whose audio and video can share these bytes.
     */
    [[nodiscard]] static MediaSource Memory(std::vector<std::byte>&& bytes);

    /**
     * @brief Retain already shared encoded bytes without copying them.
     * @param bytes Shared immutable storage kept alive by this source.
     * @return Source that shares the existing buffer.
     */
    [[nodiscard]] static MediaSource Memory(const SharedBytes& bytes);

    /**
     * @brief Copy borrowed bytes into one owned buffer for asynchronous playback.
     * @param bytes Encoded media borrowed until the call returns.
     * @return Source owning the copy.
     */
    [[nodiscard]] static MediaSource Memory(std::span<const std::byte> bytes);

    /**
     * @brief Use an HTTP or HTTPS URL for a single, seekable media resource.
     * @param url Absolute HTTP(S) URL.
     * @param requestTimeout Deadline for one HTTP request, or the network backend default.
     * @return Source description validated when opened.
     */
    [[nodiscard]] static MediaSource Url(
        std::string_view                         url,
        std::optional<std::chrono::milliseconds> requestTimeout = {});

    /** @brief Deadline to use for each HTTP request made by this media source. */
    [[nodiscard]] std::optional<std::chrono::milliseconds> RequestTimeout() const noexcept;

    /**
     * @brief Inspect the source selected by the caller.
     * @return Borrowed input storage.
     */
    [[nodiscard]] const Value& Get() const noexcept;

private:

    /**
     * @brief Adopt one source description.
     * @param value Storage or location owned by the source.
     */
    explicit MediaSource(Value value);

    Value                                    value_;  ///< Source location or shared encoded data.
    std::optional<std::chrono::milliseconds> request_timeout_;  ///< HTTP range request deadline.
};

}  // namespace XOS::AV

#endif
