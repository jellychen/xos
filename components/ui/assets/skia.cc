/**
 * @file skia.cc
 * @brief Share the UI resource lookup path with Skia document decoders.
 */

#include "skia.h"

#include "assets.h"

#include <memory>
#include <utility>

namespace XOS::UI::Assets {
namespace {

/**
 * @brief Preserve Skia's native file handling while adding mounted references.
 */
class Provider final : public skresources::ResourceProvider {
public:

    /**
     * @brief Remember the document base and preserve Skia lookup for native directories.
     * @param directory Base path of the document, or empty for an unresolved relative reference.
     */
    explicit Provider(std::string_view directory) : directory_(FromUtf8(directory)) {
        /*
         * Mounted paths cannot be opened by the native filesystem provider.
         */
        if (!directory.empty() && !IsAsset(directory_)) {
            native_ = skresources::FileResourceProvider::Make(
                SkString(directory.data(), directory.size()));
        }
    }

    /**
     * @brief Resolve the document directory, resource subdirectory and file name in order.
     * @param path Optional subdirectory supplied by the document.
     * @param name UTF-8 file reference. Null and empty names are rejected.
     * @return Shared encoded bytes, or null for an empty name or unavailable file.
     */
    sk_sp<SkData> load(const char* path, const char* name) const override {
        if (!name || !*name) {
            return {};
        }

        /*
         * An explicit asset URL in either component overrides its parent directory.
         */
        const auto base = Resolve(directory_, FromUtf8(path ? path : ""));
        const auto file = Resolve(base, FromUtf8(name));
        if (IsAsset(file)) {
            return LoadData(ToUtf8(file));
        }
        return native_ ? native_->load(path ? path : "", name) : nullptr;
    }

    /**
     * @brief Wrap encoded image data for static or animated playback.
     * @param path Optional subdirectory supplied by the document.
     * @param name UTF-8 file reference. Null and empty names are rejected.
     * @param resourceId Optional Skia identifier. Lookup uses the file name.
     * @return An image retaining its data, or null if loading or decoding fails.
     */
    sk_sp<skresources::ImageAsset> loadImageAsset(
        const char*                  path,
        const char*                  name,
        [[maybe_unused]] const char* resourceId) const override {
        /*
         * Pass ownership to the image so later frames can be decoded after unmount.
         */
        auto data = load(path, name);
        return data ? skresources::MultiFrameImageAsset::Make(std::move(data)) : nullptr;
    }

    /**
     * @brief Resolve mounted font URLs and fonts relative to a mounted document.
     * @param family Optional font family. Only the URL selects the resource.
     * @param url Optional UTF-8 font reference supplied by Skia.
     * @return Encoded font bytes, or null to let Skia try its other font sources.
     */
    sk_sp<SkData> loadFont([[maybe_unused]] const char* family, const char* url) const override {
        return url && (IsAsset(directory_) || IsUrl(url)) ? load("", url) : nullptr;
    }

private:

    /**
     * @brief Owned base for relative document references.
     */
    std::filesystem::path directory_;

    /**
     * @brief Native fallback, absent for mounted documents.
     */
    sk_sp<skresources::ResourceProvider> native_;
};

}  // namespace

/**
 * @brief Load encoded bytes for deferred decoding, independent of the mount lifetime.
 * @param path UTF-8 file name or asset URL borrowed for this call.
 * @return Reference-counted data, or null if the file cannot be loaded.
 */
sk_sp<SkData> LoadData(std::string_view path) {
    if (!IsUrl(path)) {
        return SkData::MakeFromFileName(std::string(path).c_str());
    }

    /*
     * A mounted source may disappear before a deferred decoder requests its pixels.
     */
    auto bytes = ReadFile(FromUtf8(path));
    if (!bytes || bytes.GetValue().empty()) {
        return {};
    }

    /*
     * Keep the vector allocation stable. Only transfer its owner once SkData accepts the release
     * callback.
     */
    using Buffer = std::vector<std::uint8_t>;
    auto buffer  = std::make_unique<Buffer>(std::move(bytes).GetValue());
    auto data    = SkData::MakeWithProc(
        buffer->data(),
        buffer->size(),
        [](const void*, void* context) { delete static_cast<Buffer*>(context); },
        buffer.get());
    if (data) {
        static_cast<void>(buffer.release());
    }
    return data;
}

/**
 * @brief Create a provider for nested SVG and Lottie resources.
 * @param directory Base path of the document, or empty for an unresolved relative reference.
 * @return A reference-counted provider that owns a copy of the base path.
 */
sk_sp<skresources::ResourceProvider> Resources(std::string_view directory) {
    return sk_make_sp<Provider>(directory);
}

}  // namespace XOS::UI::Assets
