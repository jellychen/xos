/**
 * @file attachment.cc
 * @brief Bound encoded and decoded image sizes before adding a reference to a conversation.
 */

#include "attachment.h"

#include "common/files/util.h"
#include "common/strings/base64.h"
#include "components/ui/renderer/image-asset.h"

namespace XOS::Sr3d::Detail::Ai {

/**
 * @brief Verify the signature and require successful decoding before exposing an attachment.
 * @param path Native local file chosen by the user.
 * @return A preview and the matching bytes, or no value for unsupported input.
 */
std::optional<Attachment> Attachment::Read(const std::filesystem::path& path) {
    /*
     * Bound both allocations. A highly compressed file can expand to a very large raster.
     */
    constexpr std::size_t kFileLimit  = 4 * 1024 * 1024;
    constexpr int         kPixelLimit = 12'000'000;
    auto                  data        = Common::ReadFile(path, kFileLimit);
    if (!data || data.GetValue().empty()) {
        return {};
    }

    /*
     * The extension is only a picker filter. Never infer the MIME type from its spelling.
     */
    Attachment image;
    image.bytes_ = std::move(data).GetValue();
    const std::string_view bytes(
        reinterpret_cast<const char*>(image.bytes_.data()), image.bytes_.size());
    if (bytes.starts_with("\x89PNG\r\n\x1a\n")) {
        image.mime_ = "image/png";
    } else if (bytes.starts_with("\xff\xd8\xff")) {
        image.mime_ = "image/jpeg";
    } else {
        return {};
    }

    /*
     * The retained thumbnail fits the largest history bubble at double density.
     */
    image.thumbnail_ = UI::Detail::DecodePreview(bytes, kPixelLimit, 256, &image.size_);
    if (!image.thumbnail_) {
        return {};
    }
    return image;
}

/**
 * @brief Serialize only the media type and payload, excluding local file metadata such as its path.
 * @return Owned URL or empty text if the turn has ended.
 */
std::string Attachment::DataUrl() const {
    if (bytes_.empty()) {
        return {};
    }
    return "data:" + std::string(mime_) + ";base64," + Common::EncodeBase64(bytes_);
}

}
