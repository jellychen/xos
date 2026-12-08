/**
 * @file reflection-history-fixture.cc
 * @brief Measures aligned reflection variation and rejects stale screen-space hits.
 */

#include "reflection-history-fixture.h"

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/material/basic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Include the final partial cell of the half-resolution trace on both axes.
 */
constexpr PixelSize kExtent{257, 161};

/**
 * @brief Move the camera by whole pixels over the stationary striped reflector.
 */
constexpr std::array kShifts{0, 1, 2, 3, 4, 5, 6, 7, 8, 7, 6, 5, 4, 3, 2, 1};

/**
 * @brief Evaluate frame-to-frame variation on the same world cells of the mirror.
 * @param frames Rendered sequence ordered by kShifts.
 * @return Mean absolute RGB channel variation after two warm-up updates.
 */
double Variation(const std::array<Image, kShifts.size()>& frames) {
    double      sum   = 0;
    std::size_t count = 0;
    for (std::size_t i = 3; i < frames.size(); ++i) {
        for (int y = 45; y < 114; ++y) {
            const int nextRow     = y - kShifts[i];
            const int previousRow = y - kShifts[i - 1];
            for (int x = 80; x < 104; ++x) {
                const auto current  = 4 * (nextRow * kExtent.width_ + x);
                const auto previous = 4 * (previousRow * kExtent.width_ + x);
                for (unsigned channel = 0; channel < 3; ++channel) {
                    sum += std::abs(
                        int(frames[i].pixels_[current + channel]) -
                        int(frames[i - 1].pixels_[previous + channel]));
                    ++count;
                }
            }
        }
    }
    return sum / double(count);
}

}  // namespace

/**
 * @brief Probe a striped specular hit, then remove the source while history is still live.
 * @param renderer Device that can trace the opaque depth and native radiance.
 * @return Paired comparison at a representative position along the camera trajectory.
 */
Image CaptureReflectionHistory(Isolated& renderer) {
    if (!renderer.SupportsScreenSpaceReflections()) {
        throw std::runtime_error("Reflection history requires native screen-space reflections");
    }
    Scene scene;
    scene.background_            = Color{0.02f, 0.025f, 0.04f, 1};
    scene.environment_           = Environment::Studio();
    scene.environment_intensity_ = 0.08f;
    MeshStandardMaterial chrome;
    chrome.color_        = {0.9f, 0.9f, 0.9f, 1};
    chrome.metalness_    = 1;
    chrome.roughness_    = 0.16f;
    const auto mirror    = std::make_shared<Mesh>(Geometry::Plane(2.2f, 1.65f), chrome);
    mirror->position_.x_ = -0.65f;
    mirror->rotation_.y_ = 0.94f;
    scene.Add(mirror);

    // Draw one continuous emitter so shared triangle edges cannot affect the stripe transitions.
    constexpr int kStripeRows = 8;
    Image         stripes{
                {4, 12 * kStripeRows},
                {}
    };
    stripes.pixels_.reserve(4 * stripes.size_.width_ * stripes.size_.height_);
    for (int y = 0; y < stripes.size_.height_; ++y) {
        const std::array<std::uint8_t, 4> color =
            (y / kStripeRows) % 2 ? std::array<std::uint8_t, 4>{224, 51, 10, 255}
                                  : std::array<std::uint8_t, 4>{20, 110, 191, 255};
        for (int x = 0; x < stripes.size_.width_; ++x) {
            stripes.pixels_.insert(stripes.pixels_.end(), color.begin(), color.end());
        }
    }
    MeshBasicMaterial emitter;
    emitter.map_       = std::make_shared<Texture>(std::move(stripes));
    const auto pattern = std::make_shared<Mesh>(Geometry::Plane(0.72f, 1.536f), emitter);
    pattern->position_.Set(0.92f, 0, -0.52f);
    scene.Add(pattern);

    constexpr float    kPixel      = 1.0f / 64;
    constexpr float    kHalfWidth  = kExtent.width_ * kPixel * 0.5f;
    constexpr float    kHalfHeight = kExtent.height_ * kPixel * 0.5f;
    OrthographicCamera camera{-kHalfWidth, kHalfWidth, kHalfHeight, -kHalfHeight, 0.1f, 10};
    const SceneView    view{scene, camera};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    const auto aim = [&](int shift) {
        const float y = -float(shift) * kPixel;
        camera.position_.Set(0, y, 4);
        camera.LookAt(0, y, 0);
    };
    const auto render = [&](int shift) {
        aim(shift);
        return renderer.RenderToImage(view, kExtent);
    };

    ScreenSpaceReflectionOptions options{.max_distance_ = 4, .downsample_ = 2};
    scene.SetScreenSpaceReflections(options);
    std::array<Image, kShifts.size()> spatial;
    std::array<Image, kShifts.size()> temporal;
    for (std::size_t i = 0; i < kShifts.size(); ++i) {
        spatial[i] = render(kShifts[i]);
    }
    options.history_weight_ = 0.86f;
    scene.SetScreenSpaceReflections(options);
    for (std::size_t i = 0; i < kShifts.size(); ++i) {
        if (i % 2 == 0) {
            temporal[i] = render(kShifts[i]);
        } else {
            aim(kShifts[i]);
            renderer.UpdateView(view, kExtent, 1);
            temporal[i] = renderer.ComposeToImage(view, kExtent, 1);
        }
    }
    if (spatial.front().pixels_ != temporal.front().pixels_) {
        throw std::runtime_error("The first SSR history frame changed the spatial resolve");
    }
    const double raw    = Variation(spatial);
    const double stable = Variation(temporal);
    std::cout << "Reflection variation under pan: spatial " << raw << "/255, temporal " << stable
              << "/255\n";
    if (!(raw > 0.2 && stable < raw * 0.9)) {
        throw std::runtime_error("Reflection reprojection did not reduce the camera-pan variation");
    }
    pattern->visible_       = false;
    const auto afterRemoval = render(0);
    scene.SetScreenSpaceReflections(std::nullopt);
    if (render(0).pixels_ != afterRemoval.pixels_) {
        throw std::runtime_error("A removed reflection source left a stale correction");
    }
    pattern->visible_ = true;
    scene.SetScreenSpaceReflections(options);
    renderer.ResetPostProcessingHistory();
    if (render(0).pixels_ != spatial.front().pixels_) {
        throw std::runtime_error("The cut retained reflection history from the previous shot");
    }

    // Full-resolution history also starts from the direct, environment-corrected reflection.
    options.downsample_     = 1;
    options.history_weight_ = 0;
    scene.SetScreenSpaceReflections(options);
    const auto direct       = render(0);
    options.history_weight_ = 0.86f;
    scene.SetScreenSpaceReflections(options);
    const auto full = render(0);
    for (std::size_t i = 0; i < direct.pixels_.size(); ++i) {
        if (std::abs(int(direct.pixels_[i]) - int(full.pixels_[i])) > 1) {
            throw std::runtime_error("Full-resolution history changed the first specular result");
        }
    }

    Image comparison{
        .size_ = {2 * kExtent.width_, kExtent.height_}
    };
    const int rowBytes = 4 * kExtent.width_;
    comparison.pixels_.resize(std::size_t(rowBytes) * 2 * kExtent.height_);
    constexpr std::size_t kPose = 7;
    for (int row = 0; row < kExtent.height_; ++row) {
        const auto start  = row * rowBytes;
        auto       output = comparison.pixels_.begin() + 2 * start;
        std::copy_n(spatial[kPose].pixels_.begin() + start, rowBytes, output);
        std::copy_n(temporal[kPose].pixels_.begin() + start, rowBytes, output + rowBytes);
    }
    return comparison;
}

}  // namespace XOS::Nerion::test
