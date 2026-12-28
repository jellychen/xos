/**
 * @file attachment.h
 * @brief Validate and retain a user-selected reference image without storing a file path.
 */

#ifndef APP_SR3D_AI_ATTACHMENT_H
#define APP_SR3D_AI_ATTACHMENT_H

#include "include/core/SkImage.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief Move a validated draft into a single turn and retain only its preview after completion.
 */
struct Attachment {
    /**
     * @brief Small, orientation-correct raster independent of the file and transport bytes.
     */
    sk_sp<SkImage> thumbnail_;

    /**
     * @brief Original dimensions after applying the image orientation, in pixels.
     */
    SkISize size_{};

    /**
     * @brief Standard media type determined from the encoded contents.
     */
    std::string_view mime_;

    /**
     * @brief Encoded input owned until the associated turn terminates.
     */
    std::vector<std::uint8_t> bytes_;

    /**
     * @brief Decode a PNG or JPEG chosen in the native picker.
     * @param path Local path borrowed only during the read.
     * @return Validated attachment or no value on I/O, format or size failure.
     */
    [[nodiscard]] static std::optional<Attachment> Read(const std::filesystem::path& path);

    /**
     * @brief Build an inline image for the current request.
     * @return Owned data URL, empty after original bytes have been released.
     */
    [[nodiscard]] std::string DataUrl() const;
};

}

#endif
