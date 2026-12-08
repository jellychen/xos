/**
 * @file indirect-history-fixture.cc
 * @brief Measure diffuse reprojected samples on known world surfaces across camera updates.
 */

#include "indirect-history-fixture.h"

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Render at 64 pixels per world unit, using an odd extent for the final guide cell.
 */
constexpr PixelSize kExtent{257, 161};

/**
 * @brief Pan by whole pixels in each direction without changing the camera orientation.
 */
constexpr std::array kShifts{0, 1, 2, 3, 4, 5, 6, 7, 8, 7, 6, 5, 4, 3, 2, 1};

/**
 * @brief Sample the linear red channel at a fixed screen position.
 * @param image Owning RGBA image captured by the renderer.
 * @param column Top-down pixel column.
 * @param row Top-down pixel row.
 * @return Red channel value in [0, 255].
 */
int Red(const Image& image, int column, int row) {
    return image.pixels_[4 * (row * kExtent.width_ + column)];
}

/**
 * @brief Compute the mean per-pixel change on the same receiving wall across camera poses.
 * @param frames Rendered sequence in the order of kShifts.
 * @return Mean absolute red-channel change after two warm-up frames.
 */
double WallVariation(const std::array<Image, kShifts.size()>& frames) {
    double      sum   = 0;
    std::size_t count = 0;
    for (std::size_t frame = 3; frame < frames.size(); ++frame) {
        // Shift the lookup by the exact raster translation, so image drift is not noise.
        for (int row = 40; row < 120; ++row) {
            for (int column = 87; column < 162; ++column) {
                sum += std::abs(
                    Red(frames[frame], column - kShifts[frame], row) -
                    Red(frames[frame - 1], column - kShifts[frame - 1], row));
                ++count;
            }
        }
    }
    return sum / double(count);
}

}  // namespace

/**
 * @brief Compare diffuse motion noise, a revealed surface and an explicitly reset camera shot.
 * @param renderer Device with sampleable opaque depth and half-float lighting targets.
 * @return Paired spatial and temporal renders from the same pose.
 */
Image CaptureIndirectHistory(Isolated& renderer) {
    if (!renderer.SupportsScreenSpaceIndirectLight()) {
        throw std::runtime_error("Temporal diffuse regression requires native screen-space GI");
    }
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    MeshStandardMaterial plaster;
    plaster.color_     = {0.85f, 0.85f, 0.85f, 1};
    plaster.roughness_ = 1;
    scene.Add(std::make_shared<Mesh>(Geometry::Plane(6, 4), plaster));

    // Rotate the luminous panel toward the receiver so its visible face contributes radiance.
    MeshStandardMaterial warm;
    warm.color_              = {0.1f, 0.1f, 0.1f, 1};
    warm.emissive_           = {1, 0.09f, 0.025f, 1};
    warm.emissive_intensity_ = 3;
    warm.roughness_          = 1;
    const auto panel         = std::make_shared<Mesh>(Geometry::Plane(1.0f, 1.85f), warm);
    panel->position_.Set(-0.95f, 0, 0.55f);
    panel->rotation_.y_ = 1.0f;
    scene.Add(panel);
    const auto blocker    = std::make_shared<Mesh>(Geometry::Plane(6, 4), plaster);
    blocker->position_.z_ = 1.25f;
    blocker->visible_     = false;
    scene.Add(blocker);

    constexpr float    kPixel      = 1.0f / 64;
    constexpr float    kHalfWidth  = kExtent.width_ * kPixel * 0.5f;
    constexpr float    kHalfHeight = kExtent.height_ * kPixel * 0.5f;
    OrthographicCamera camera{-kHalfWidth, kHalfWidth, kHalfHeight, -kHalfHeight, 0.1f, 10};
    const SceneView    view{scene, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    const auto aim = [&](int shift) {
        const float x = float(shift) * kPixel;
        camera.position_.Set(x, 0, 4);
        camera.LookAt(x, 0, 0);
    };
    const auto render = [&](int shift) {
        aim(shift);
        return renderer.RenderToImage(view, kExtent);
    };

    ScreenSpaceIndirectLightOptions options{
        .max_distance_ = 2.4f, .thickness_ = 0.24f, .strength_ = 2, .mesh_emitters_ = false};
    scene.SetScreenSpaceIndirectLight(options);
    std::array<Image, kShifts.size()> spatial;
    std::array<Image, kShifts.size()> temporal;
    for (std::size_t i = 0; i < kShifts.size(); ++i) {
        spatial[i] = render(kShifts[i]);
    }
    options.history_weight_ = 0.85f;
    scene.SetScreenSpaceIndirectLight(options);
    for (std::size_t i = 0; i < kShifts.size(); ++i) {
        // Exercise both the full-frame path and independent View updates on the same history.
        if (i % 2 == 0) {
            temporal[i] = render(kShifts[i]);
        } else {
            aim(kShifts[i]);
            renderer.UpdateView(view, kExtent, 1);
            temporal[i] = renderer.ComposeToImage(view, kExtent, 1);
        }
    }
    if (temporal.front().pixels_ != spatial.front().pixels_) {
        throw std::runtime_error("The first temporal diffuse frame changed the spatial resolve");
    }
    const double rawVariation      = WallVariation(spatial);
    const double temporalVariation = WallVariation(temporal);
    std::cout << "Diffuse wall variation under pan: spatial " << rawVariation << "/255, temporal "
              << temporalVariation << "/255\n";
    if (!(rawVariation > 0.2 && temporalVariation < rawVariation * 0.85)) {
        throw std::runtime_error("Reprojected diffuse lighting did not reduce motion variance");
    }

    // A newly exposed foreground covers the source and the previously lit wall.
    blocker->visible_  = true;
    const auto covered = render(kShifts.back());
    if (Red(covered, kExtent.width_ / 2, kExtent.height_ / 2) != 0) {
        throw std::runtime_error("Disocclusion retained diffuse lighting from the hidden wall");
    }
    blocker->visible_ = false;
    renderer.ResetPostProcessingHistory();
    if (render(kShifts.front()).pixels_ != spatial.front().pixels_) {
        throw std::runtime_error(
            "ResetPostProcessingHistory kept diffuse samples from another shot");
    }
    // Changing downsample ladders forces a new atlas even when the same View stays mounted.
    options.downsample_ = 4;
    scene.SetScreenSpaceIndirectLight(options);
    const auto quarter      = render(0);
    options.history_weight_ = 0;
    scene.SetScreenSpaceIndirectLight(options);
    if (render(0).pixels_ != quarter.pixels_) {
        throw std::runtime_error("Quarter-resolution GI sampled an incompatible history");
    }

    // Double-sided glass consumes another opaque capture before the beauty pass. Both captures
    // must see the same GI on the first frame and leave one usable history for the next update.
    MeshStandardMaterial glass;
    glass.color_        = {0.72f, 0.92f, 1, 1};
    glass.transmission_ = 1;
    glass.roughness_    = 0.16f;
    glass.thickness_    = 0.18f;
    glass.double_sided_ = true;
    const auto shell    = std::make_shared<Mesh>(Geometry::Box(), glass);
    shell->position_.Set(-0.25f, 0, 0.74f);
    shell->scale_.Set(0.8f, 1.1f, 0.26f);
    scene.Add(shell);
    options.downsample_ = 2;
    scene.SetScreenSpaceIndirectLight(options);
    const auto spatialGlass = render(0);
    options.history_weight_ = 0.85f;
    scene.SetScreenSpaceIndirectLight(options);
    const auto temporalGlass = render(0);
    if (spatialGlass.pixels_ == spatial.front().pixels_ ||
        temporalGlass.pixels_ != spatialGlass.pixels_) {
        throw std::runtime_error("Diffuse history changed the initial double-sided glass capture");
    }
    const auto movedGlass = render(3);
    for (std::size_t alpha = 3; alpha < movedGlass.pixels_.size(); alpha += 4) {
        if (movedGlass.pixels_[alpha] != 255) {
            throw std::runtime_error("A glass history update changed opaque scene coverage");
        }
    }

    Image comparison{
        .size_ = {2 * kExtent.width_, kExtent.height_}
    };
    const int rowBytes = 4 * kExtent.width_;
    comparison.pixels_.resize(std::size_t(rowBytes) * 2 * kExtent.height_);
    constexpr std::size_t kPose = 8;
    for (int row = 0; row < kExtent.height_; ++row) {
        auto      output = comparison.pixels_.begin() + 2 * row * rowBytes;
        const int start  = row * rowBytes;
        std::copy_n(spatial[kPose].pixels_.begin() + start, rowBytes, output);
        std::copy_n(temporal[kPose].pixels_.begin() + start, rowBytes, output + rowBytes);
    }
    return comparison;
}

}  // namespace XOS::Nerion::test
