/**
 * @file frame.h
 * @brief Share a display-encoded Nerion image with Skia without copying its pixel storage.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_BASE_FRAME_H
#define APP_SR3D_COMPONENTS_MODULE_BASE_FRAME_H

#include "components/nerion/core/image.h"
#include "include/core/SkData.h"
#include "include/core/SkImage.h"
#include <memory>

namespace XOS::Sr3d::Detail {

/**
 * @brief Keep the image alive until the last canvas using it has retired.
 * @param frame Immutable RGBA8 image returned by the renderer.
 * @return A drawable image, or null for an incomplete capture.
 */
[[nodiscard]] inline sk_sp<SkImage> DisplayFrame(
    const std::shared_ptr<const Nerion::Image>& frame) {
    if (!frame || frame->pixels_.empty()) {
        return {};
    }
    const auto [w, h] = frame->size_;
    const auto info   = SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
    using Owner       = std::shared_ptr<const Nerion::Image>;
    auto pixels       = SkData::MakeWithProc(
        frame->pixels_.data(),
        frame->pixels_.size(),
        [](const void*, void* data) { delete static_cast<Owner*>(data); },
        new Owner(frame));
    return SkImages::RasterFromData(info, std::move(pixels), info.minRowBytes());
}

}
#endif
