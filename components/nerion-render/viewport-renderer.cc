/**
 * @file viewport-renderer.cc
 * @brief Route an offscreen frame to native shading, inspection or tracing.
 */

#include "viewport-renderer.h"
#include "postprocess/post-effect.h"

#include <stdexcept>
#include <utility>

namespace XOS::Nerion {
namespace {

/**
 * @brief Run the color graph in linear space before display encoding.
 * @param renderer Render device shared by the two raster modes.
 * @param grade Optional frozen lookup table.
 */
void ApplyGrade(Isolated& renderer, const std::shared_ptr<const ColorLut>& grade) {
    if (grade) {
        renderer.SetPostEffects({PostEffect::Lut(grade), PostEffect::OUTPUT});
    } else {
        renderer.SetPostEffects({});
    }
}

}  // namespace

/**
 * @brief Store preferences without opening a raster device.
 * @param width Output width.
 * @param height Output height.
 * @param options Raster backend and cache preferences.
 */
ViewportRenderer::ViewportRenderer(int width, int height, IsolatedOptions options)
    : options_(std::move(options)) {
    SetSize(width, height);
}

/**
 * @brief Resize a previously opened device and subsequent trace jobs together.
 * @param width Output columns.
 * @param height Output rows.
 */
void ViewportRenderer::SetSize(int width, int height) {
    if (width <= 0 || height <= 0) {
        throw std::invalid_argument("Viewport dimensions must be positive");
    }
    if (raster_) {
        raster_->SetSize(width, height);
    }
    size_ = {width, height};
#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    trace_.SetSize(width, height);
#endif
}

/**
 * @brief Share the same immutable RGB table with both display paths.
 * @param grade Post-graph transform or null to disable it.
 */
void ViewportRenderer::SetColorGrade(std::shared_ptr<const ColorLut> grade) {
    if (raster_) {
        ApplyGrade(*raster_, grade);
    }
    grade_ = std::move(grade);
#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    trace_.options_.color_grade_ = grade_;
#endif
}

/**
 * @brief Keep the camera and scene live while switching rendering strategies.
 * @param scene Borrowed scene with published material snapshots.
 * @param camera Current projection and world pose.
 * @return Display-ready premultiplied pixels.
 */
Image ViewportRenderer::Render(const Scene& scene, const Camera& camera) {
#if !defined(NXR_RENDER_DISABLE_PATH_TRACING)
    if (mode_ == RenderMode::PATH_TRACING) {
        auto result = trace_.Render(scene, camera);
        if (!result) {
            throw std::runtime_error(
                result.error_.empty() ? "Path tracing cancelled" : result.error_);
        }
        auto& pixels = result.image_.pixels_;
        for (std::size_t i = 0; i < pixels.size(); i += 4) {
            const auto alpha = pixels[i + 3];
            if (alpha != 255) {
                for (unsigned c = 0; c < 3; ++c) {
                    pixels[i + c] = static_cast<std::uint8_t>((pixels[i + c] * alpha + 127) / 255);
                }
            }
        }
        return std::move(result.image_);
    }

#endif
    const auto size = size_;
    if (!raster_) {
        raster_.emplace(size.width_, size.height_, options_);
        try {
            raster_->SetOutputTransform({.srgb_ = true, .linear_hdr_ = true});
            ApplyGrade(*raster_, grade_);
        } catch (...) {
            raster_.reset();
            throw;
        }
    }
    if (mode_ == RenderMode::REALTIME) {
        return raster_->RenderToImage(scene, camera);
    }

    /*
     * Inspection has its own surface and post stack. Never publish a
     * replacement to the model or alter a caller's scene override.
     */
    if (!inspection_) {
        inspection_.emplace(scene, camera);
        inspection_->SetPostEffects({});
        inspection_->SetScreenSpaceReflections(std::nullopt);
        inspection_->SetScreenSpaceIndirectLight(std::nullopt);
        inspection_->SetScreenSpaceAmbientOcclusion(std::nullopt);
        inspection_->SetTaa(std::nullopt);
    } else {
        inspection_->Bind(scene, camera);
    }
    inspection_->workbench_material_ = Detail::WorkbenchMaterial(style_);
    return raster_->RenderToImage(*inspection_, size);
}

}  // namespace XOS::Nerion
