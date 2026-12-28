/**
 * @file reference-image.cc
 * @brief Share an immutable sRGB reference between the viewport, history and project.
 */
#include "loader.h"
#include "components/nerion/asset/image/decode-raster.h"
#include "components/nerion/scene/primitive/plane.h"
#include "components/nerion/scene/texture.h"
#include <algorithm>
#include <exception>

namespace XOS::Sr3d::Detail {

/**
 * @brief Build a centered XY guide with top-down UVs. Its display triangles are not printable.
 * @param image Top-down pixels decoded from a local file or restored from a project.
 * @return A reference whose long side is 100 document millimeters.
 */
ModelImport MakeReference(const std::shared_ptr<const Nerion::Texture>& image) {
    if (!image) {
        return {};
    }
    const auto size = image->GetImage().size_;
    if (size.width_ <= 0 || size.height_ <= 0 || size.width_ > kReferenceLimit ||
        size.height_ > kReferenceLimit) {
        return {};
    }
    const float longest = static_cast<float>(std::max(size.width_, size.height_));
    ModelImport data;
    data.extents_   = {100.f * size.width_ / longest, 100.f * size.height_ / longest, 0.f};
    data.geometry_  = std::make_shared<Nerion::PlaneGeometry>(data.extents_[0], data.extents_[1]);
    data.reference_ = image;
    return data;
}

/**
 * @brief Decode the selected image off the UI thread without changing the current scene.
 * @param path Native path returned by FileSelector.
 * @return A complete reference or an error with no geometry.
 */
ModelImport LoadReference(const std::filesystem::path& path) {
    try {
        auto data = MakeReference(
            Nerion::Detail::DecodeRasterImage(path, {kReferenceLimit, kReferenceLimit}));
        const auto name = path.filename().u8string();
        data.name_.assign(name.begin(), name.end());
        data.filename_   = data.name_;
        data.file_bytes_ = std::filesystem::file_size(path);
        return data;
    } catch (const std::exception& error) {
        ModelImport failed;
        failed.error_            = error.what();
        failed.reference_failed_ = true;
        return failed;
    }
}

}
