/**
 * @file surface-smoke.cc
 * @brief Check a shared renderer and retained layers across native window operations.
 */

#include "surface-smoke.h"

#if defined(NXR_HAS_SKIA)
#include "include/core/SkCanvas.h"
#include "include/core/SkPaint.h"
#endif

#include <array>
#include <cmath>
#include <stdexcept>
#include <string>

namespace XOS::Nerion::Benchmark {
namespace {

/**
 * @brief Match an interior pixel without depending on primitive edge placement.
 * @param image Offscreen composite with top-down RGBA pixels.
 * @param x Physical horizontal coordinate.
 * @param y Physical vertical coordinate.
 * @param expected Expected color in bytes, with one byte of rounding tolerance.
 * @param label Surface being checked.
 */
void ExpectPixel(
    const Image&              image,
    int                       x,
    int                       y,
    const std::array<int, 4>& expected,
    const char*               label) {
    const auto offset = static_cast<std::size_t>((y * image.size_.width_ + x) * 4);
    for (std::size_t channel = 0; channel < expected.size(); ++channel) {
        const int value = image.pixels_.at(offset + channel);
        if (std::abs(value - expected[channel]) > 1) {
            throw std::runtime_error(
                std::string{label} + " channel " + std::to_string(channel) + " expected " +
                std::to_string(expected[channel]) + " got " + std::to_string(value));
        }
    }
}

}  // namespace

/**
 * @brief Author MSAA geometry over the requested background and keep the HUD in a separate View.
 * @param options Device configuration provided by the host.
 * @param skia Request a manual GPU Skia layer instead of the Canvas2D fixture.
 * @param surface Optional native window supplied at device creation.
 */
SurfaceSmoke::SurfaceSmoke(const IsolatedOptions& options, bool skia, std::optional<Surface> surface)
    : renderer_([&]() -> Isolated {
          if (surface) {
              return Isolated(std::move(*surface), options);
          }
          return Isolated(options);
      }()),
      attached_(surface.has_value()) {
    if (!options.transparent_background_) {
        scene_.background_ = Color{0.125f, 0.1875f, 0.25f, 1};
    }
    scene_.SetMsaaSamples(4);
    mesh_ = std::make_shared<Mesh>(
        Geometry::Box(1.36f, 1.10f, 0.4f),
        MeshBasicMaterial{
            Color{1, 0.25f, 0.0625f, 1}
    });
    mesh_->rotation_.z_ = 0.15f;
    scene_.Add(mesh_);
    camera_.position_.z_ = 4;
    scene_view_          = &renderer_.CreateView<SceneView>(scene_, camera_);
    if (skia) {
        if (!renderer_.SupportsSkia()) {
            throw std::runtime_error("Surface smoke requested a renderer with GPU Skia");
        }
        skia_view_ = &renderer_.CreateView<SkiaView>();
        skia_view_->SetBounds({8, 8, 30, 22});
    } else {
        canvas_.FillRect({8, 8, 20, 12}, {0, 1, 1, 1});
        renderer_.CreateView<CanvasView>(canvas_);
    }
}

/**
 * @brief Install a native presentation object on the same renderer.
 * @param surface Live window or layer provided by the app.
 */
void SurfaceSmoke::Attach(const Surface& surface) {
    renderer_.AttachSurface(surface);
    attached_ = true;
}

/**
 * @brief Resize the native drawable and bake the logical HUD again only if scale changes.
 * @param size Host-measured physical framebuffer dimensions.
 * @param scale Backing pixels per logical point.
 */
void SurfaceSmoke::Resize(PixelSize size, float scale) {
    renderer_.Resize(size, scale);
    extent_ = size;
    scale_  = scale;
#if defined(NXR_HAS_SKIA)
    if (skia_view_ && scale_ != hud_scale_) {
        renderer_.Draw(*skia_view_, [](SkCanvas& canvas) {
            SkPaint ink;
            ink.setColor(SK_ColorCYAN);
            canvas.drawRect(SkRect::MakeXYWH(0, 0, 20, 12), ink);
            ink.setColor(SK_ColorWHITE);
            canvas.drawCircle(24, 16, 3, ink);
        });
        hud_scale_ = scale_;
    }
#endif
}

/**
 * @brief Submit one frame into the host's native drawable.
 * @param paintScene Whether the scene should be refreshed before submitting.
 * @return True after the backend accepts the presentation.
 */
bool SurfaceSmoke::Present(bool paintScene) {
    return (paintScene ? renderer_.Render() : renderer_.Compose()) == FrameStatus::RENDERED;
}

/**
 * @brief Exercise the display-space MSAA resolve against a native drawable.
 * @return True when the backend accepted the standalone frame.
 */
bool SurfaceSmoke::PresentStandalone() {
    renderer_.SetOutputTransform({
        .tone_mapping_ = ToneMapping::NEUTRAL, .srgb_ = true, .srgb_before_resolve_ = true});
    const auto status = renderer_.Render(scene_, camera_);
    renderer_.UseAutomaticOutput();
    return status == FrameStatus::RENDERED;
}

/**
 * @brief Exercise a retained MSAA output as the source of native presentation.
 * @param paintScene Whether to paint the View before sending its image to the drawable.
 * @return True when the target accepted the retained image.
 */
bool SurfaceSmoke::PresentRetainedScene(bool paintScene) {
    renderer_.SetOutputTransform({.srgb_ = true, .srgb_before_resolve_ = true});
    const auto status = paintScene ? renderer_.Render(*scene_view_) : renderer_.Compose(*scene_view_);
    renderer_.UseAutomaticOutput();
    return status == FrameStatus::RENDERED;
}

/**
 * @brief Mutate the source scene to distinguish repaint from retained composition.
 */
void SurfaceSmoke::ChangeSceneColor() {
    mesh_->material_.color_ = {0.125f, 0.875f, 0.25f, 1};
}

/**
 * @brief Update the geometry image without asking the HUD to repaint.
 */
void SurfaceSmoke::UpdateScene() {
    renderer_.UpdateView(*scene_view_);
}

/**
 * @brief Read the existing View color images without traversing the scene again.
 * @param updated Whether the expected geometry was repainted since the initial frame.
 */
void SurfaceSmoke::VerifyRetained(bool updated) {
    /*
     * The same retained targets must yield display bytes while attached and linear bytes
     * after detach. Midtones distinguish omission and double application of the transfer.
     */
    if (renderer_.GetOutputTransform().srgb_ != attached_) {
        throw std::runtime_error("Automatic output did not follow the native drawable");
    }
    const auto image = renderer_.ComposeToImage(extent_, scale_);
    if (image.size_ != extent_) {
        throw std::runtime_error("Surface smoke readback returned an incorrect extent");
    }
    const auto backdrop = attached_ ? std::array{99, 120, 137, 255} : std::array{32, 48, 64, 255};
    const auto original = attached_ ? std::array{255, 137, 71, 255} : std::array{255, 64, 16, 255};
    const auto modified = attached_ ? std::array{99, 240, 137, 255} : std::array{32, 223, 64, 255};
    ExpectPixel(image, 1, 1, scene_.background_ ? backdrop : std::array{0, 0, 0, 0}, "background");
    const auto hud = static_cast<int>(12 * scale_);
    ExpectPixel(image, hud, hud, {0, 255, 255, 255}, "retained HUD");
    ExpectPixel(
        image,
        extent_.width_ / 2,
        extent_.height_ / 2,
        updated ? modified : original,
        "retained geometry");
}

/**
 * @brief Release the current drawable while keeping the compositor usable offscreen.
 */
void SurfaceSmoke::Detach() {
    renderer_.DetachSurface();
    renderer_.DetachSurface();
    attached_ = false;
    if (Present(false)) {
        throw std::runtime_error("Detached surface still accepted a present");
    }
}

/**
 * @brief Minimize the drawable logically and check that no rendering is submitted.
 */
void SurfaceSmoke::VerifyEmptyExtent() {
    renderer_.Resize({0, 0}, scale_);
    if (Present(true)) {
        throw std::runtime_error("Empty surface still accepted a present");
    }
    renderer_.Resize(extent_, scale_);
}

/**
 * @brief Borrow the selected adapter's native driver description.
 * @return Driver name valid while the fixture lives.
 */
std::string_view SurfaceSmoke::Driver() const noexcept {
    return renderer_.GetDriverName();
}

}  // namespace XOS::Nerion::Benchmark
