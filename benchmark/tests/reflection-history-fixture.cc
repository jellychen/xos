/**
 * @file reflection-history-fixture.cc
 * @brief Measures aligned reflection variation and rejects stale screen-space hits.
 */

#include "reflection-history-fixture.h"

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/readback-profile.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/material/basic.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/texture.h"
#include "../../components/nerion/view/view-group.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <numbers>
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

/**
 * @brief Verify that static world emitters persist offscreen and update when visibility changes.
 * @param options Device and backend used for the captures and completion timing.
 * @return Four reference columns at a shared camera projection and output extent.
 */
Image CaptureWorldReflections(const IsolatedOptions& options) {
    constexpr PixelSize kRaster{240, 160};
    constexpr int       kSamples = 100;
    constexpr int       kWarmup  = 12;
    Scene scene;
    scene.background_ = Color{0.035f, 0.045f, 0.06f, 1};

    MeshStandardMaterial receiver;
    receiver.color_     = {0.85f, 0.85f, 0.85f, 1};
    receiver.metalness_ = 1;
    // The tilted receiver sends parallel rays toward a panel beyond the right camera edge.
    const auto mirror = Geometry::Plane(2.75f, 0.82f);
    for (unsigned index = 0; index < 2; ++index) {
        receiver.roughness_ = index == 0 ? 0.04f : 0.45f;
        auto sheet = scene.CreateChild<Mesh>(mirror, receiver);
        sheet->rotation_.y_ = std::numbers::pi_v<float> / 6;
        sheet->position_.y_ = index == 0 ? 0.45f : -0.45f;
    }
    MeshStandardMaterial radiance;
    radiance.emissive_           = {1, 0.09f, 0.04f, 1};
    radiance.emissive_intensity_ = 0.9f;
    radiance.double_sided_       = true;
    const auto source = scene.CreateChild<Mesh>(Geometry::Plane(0.56f, 1.64f), radiance);
    source->position_.Set(2.08f, 0, 1.2f);

    // The blocker sits outside the camera between the reflected receiver and the emitter.
    const auto blocker = scene.CreateChild<Mesh>(
        Geometry::Box(0.29f, 1.5f, 0.14f), MeshStandardMaterial{});
    blocker->position_.Set(1.78f, 2.0f, 1.03f);

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    camera.position_.z_ = 4;
    const auto pan = [&](float x) {
        camera.position_.x_ = x;
        camera.LookAt(x, 0, 0);
    };
    const SceneView view{scene, camera};
    const auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{device->MaxSampledTextureExtent(),
                                 device->SupportsScreenSpaceAmbientOcclusion()};
    ScreenSpaceReflectionOptions settings{.max_distance_ = 4, .downsample_ = 2};
    const auto capture = [&] {
        const auto& frame = compositor.Build(view, kRaster, 1, {}, {});
        auto image       = device->Readback(frame);
        compositor.Finish(true);
        return image;
    };
    const auto red = [&](const Image& image, int column, int row) {
        return int(image.pixels_[4 * (row * kRaster.width_ + column)]);
    };
    const auto averageRed = [&](const Image& image, int left, int right, int top, int bottom) {
        unsigned sum = 0;
        for (int row = top; row < bottom; ++row) {
            for (int column = left; column < right; ++column) {
                sum += red(image, column, row);
            }
        }
        return static_cast<double>(sum) / ((right - left) * (bottom - top));
    };
    scene.SetScreenSpaceReflections(settings);
    const auto screen = capture();
    settings.world_space_emitters_ = true;
    scene.SetScreenSpaceReflections(settings);
    const auto reflected = capture();
    const double mirrorCenter = averageRed(reflected, 115, 125, 36, 53);
    const double roughCenter  = averageRed(reflected, 115, 125, 107, 124);
    const double mirrorTail   = averageRed(reflected, 139, 153, 36, 53);
    const double roughTail    = averageRed(reflected, 139, 153, 107, 124);
    const double screenCenter = averageRed(screen, 115, 125, 36, 53);
    std::cout << "Reflection receiver red, off " << screenCenter << ", mirror " << mirrorCenter
              << ", rough " << roughCenter << ", mirror tail " << mirrorTail
              << ", rough tail " << roughTail << "/255\n";
    if (!(mirrorCenter > screenCenter + 30 && roughCenter > screenCenter + 15 &&
          roughTail > mirrorTail + 3)) {
        throw std::runtime_error("The offscreen emitter did not provide a wider rough reflection");
    }

    // Keep the same world-space receiver in view as the panel enters the right camera edge.
    Image visible;
    double edgeDrift = 0;
    for (float x : {0.3f, 0.55f, 0.68f, 0.8f, 0.95f}) {
        pan(x);
        visible = capture();
        const auto shift = static_cast<int>(std::lround(x * (kRaster.width_ / 3.0)));
        const double signal = averageRed(visible, 115 - shift, 125 - shift, 36, 53);
        edgeDrift = std::max(edgeDrift, std::abs(signal - mirrorCenter));
    }
    std::cout << "Reflection crossing the screen boundary, maximum receiver change "
              << edgeDrift << "/255\n";
    if (edgeDrift > mirrorCenter * 0.20) {
        throw std::runtime_error("World and screen reflection had an exposure jump at the border");
    }

    pan(0);
    settings.history_weight_ = 0.86f;
    scene.SetScreenSpaceReflections(settings);
    // Build a readable history before moving a completely offscreen blocker into the ray.
    static_cast<void>(capture());
    static_cast<void>(capture());
    blocker->position_.y_ = 0;
    const auto blocked = capture();
    const double occluded = averageRed(blocked, 115, 125, 36, 53);
    std::cout << "Reflection behind the moving offscreen blocker " << occluded << "/255\n";
    if (!(occluded < mirrorCenter * 0.25)) {
        throw std::runtime_error("An offscreen blocker left a stale mirror reflection");
    }

    // Keep a nonzero morph in both positions while the node transform stays fixed. This
    // makes the closed pose depend on deformed visibility instead of the rigid path.
    const auto rigidGeometry = blocker->GetGeometry();
    const auto vertices      = rigidGeometry->Vertices();
    const auto indices       = rigidGeometry->Indices();
    MorphTarget move;
    move.positions_.assign(vertices.size(), {0, 2, 0});
    blocker->SetGeometry(std::make_shared<Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>{}, std::vector{std::move(move)}));
    blocker->position_.y_ = -2;
    blocker->SetMorphWeight(0, 2);
    const auto morphOpen = capture();
    static_cast<void>(capture());
    blocker->SetMorphWeight(0, 1);
    const auto morphClosed = capture();
    unsigned error = 0;
    for (std::size_t byte = 0; byte < reflected.pixels_.size(); ++byte) {
        error = std::max({error,
            unsigned(std::abs(int(morphOpen.pixels_[byte]) - reflected.pixels_[byte])),
            unsigned(std::abs(int(morphClosed.pixels_[byte]) - blocked.pixels_[byte]))});
    }
    std::cout << "Deformed world reflection blocker error " << error << "/255\n";
    if (error > 2) {
        throw std::runtime_error("Morphing blocker diverged from the rigid reflection reference");
    }

    // Reuse the same two receiver patches and animate an equivalent high-tessellation mesh.
    // The original visibility budget skipped this entire draw although its outline is identical.
    blocker->SetGeometry(Geometry::Box(0.29f, 1.5f, 0.14f, 8, 10, 12));
    blocker->position_.y_ = 2;
    const auto denseOpen = capture();
    static_cast<void>(capture());
    blocker->position_.y_ = 0;
    const auto denseClosed = capture();
    unsigned denseError = 0;
    for (std::size_t byte = 0; byte < reflected.pixels_.size(); ++byte) {
        denseError = std::max({denseError,
            unsigned(std::abs(int(denseOpen.pixels_[byte]) - reflected.pixels_[byte])),
            unsigned(std::abs(int(denseClosed.pixels_[byte]) - blocked.pixels_[byte]))});
    }
    std::cout << "Dense world reflection blocker error " << denseError << "/255\n";
    if (denseError > 2) {
        throw std::runtime_error("Dense blocker diverged from the sparse reflection reference");
    }

    blocker->SetGeometry(rigidGeometry);
    blocker->position_.y_    = 2;
    settings.history_weight_ = 0;
    std::array<std::array<double, kSamples>, 2> timings{};
    for (int index = -kWarmup; index < kSamples; ++index) {
        pan(0.015f * float((index + kWarmup) % 8));
        // Alternate ordering at each pan step so both modes see the same camera and warm-up.
        const bool first = (index + kWarmup) % 2 != 0;
        for (bool enabled : {first, !first}) {
            settings.world_space_emitters_ = enabled;
            scene.SetScreenSpaceReflections(settings);
            const auto start  = Detail::ReadbackProfile::Clock::now();
            const auto& frame = compositor.Build(view, kRaster, 1, {}, {});
            device->RenderOffscreenAndWait(frame);
            compositor.Finish(true);
            if (index >= 0) {
                timings[enabled][index] = Detail::ReadbackProfile::Elapsed(start);
            }
        }
    }
    for (bool enabled : {false, true}) {
        auto& samples = timings[enabled];
        std::ranges::sort(samples);
        std::cout << "Reflection world fallback " << (enabled ? "on" : "off")
                  << ", complete p50 " << samples[kSamples / 2 - 1]
                  << " ms, p95 " << samples[(95 * kSamples + 99) / 100 - 1] << " ms\n";
    }

    // Exercise differently sized native records in one submission. No world geometry
    // should leak into the neighboring View that only requests screen traces.
    pan(0);
    ViewGroup root;
    auto& screenView = root.Add(SceneView{scene, camera});
    auto& worldView  = root.Add(SceneView{scene, camera});
    screenView.SetBounds({0, 0, kRaster.width_, kRaster.height_});
    worldView.SetBounds({kRaster.width_, 0, kRaster.width_, kRaster.height_});
    settings.world_space_emitters_ = false;
    screenView.SetScreenSpaceReflections(settings);
    settings.world_space_emitters_ = true;
    worldView.SetScreenSpaceReflections(settings);
    const auto& pairFrame = compositor.Build(root, {2 * kRaster.width_, kRaster.height_}, 1, {}, {});
    const auto pair       = device->Readback(pairFrame);
    compositor.Finish(true);
    const auto left  = pair.pixels_[4 * (44 * pair.size_.width_ + 120)];
    const auto right = pair.pixels_[4 * (44 * pair.size_.width_ + 120 + kRaster.width_)];
    if (left > screenCenter + 3 || right < mirrorCenter - 15) {
        throw std::runtime_error("A reflection View bound the wrong world geometry records");
    }

    Image comparison{.size_ = {4 * kRaster.width_, kRaster.height_}};
    const std::array<const Image*, 4> views{&screen, &reflected, &visible, &blocked};
    const auto rowBytes = 4 * kRaster.width_;
    comparison.pixels_.resize(std::size_t(rowBytes) * views.size() * kRaster.height_);
    for (int row = 0; row < kRaster.height_; ++row) {
        auto output = comparison.pixels_.begin() + views.size() * row * rowBytes;
        for (const auto* image : views) {
            output = std::copy_n(image->pixels_.begin() + row * rowBytes, rowBytes, output);
        }
    }
    return comparison;
}

}  // namespace XOS::Nerion::test
