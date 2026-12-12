/**
 * @file cube-camera-fixture.cc
 * @brief Validate live Lambert and Phong reflections against a six-wall scene.
 */

#include "cube-camera-fixture.h"

#include "../../components/nerion/isolated.h"
#include "../../components/nerion/scene/camera/cube.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/camera/perspective.h"
#include "../../components/nerion/scene/cube-layout.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"

#include <glm/geometric.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <iostream>
#include <limits>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Write a two-triangle plate with an explicit shading normal.
 * @param center World position of its center.
 * @param x Half-extent direction used for its columns.
 * @param y Half-extent direction used for its rows.
 * @param normal Normal stored in all four vertices.
 * @return Indexed geometry whose front-facing direction is the cross product of X and Y.
 */
std::shared_ptr<const Geometry> Plate(
    glm::vec3 center, glm::vec3 x, glm::vec3 y, glm::vec3 normal) {
    const auto vertex = [normal](glm::vec3 point) {
        return Vertex{{point.x, point.y, point.z}, {}, {normal.x, normal.y, normal.z}};
    };
    return std::make_shared<const Geometry>(
        std::vector{vertex(center - x - y), vertex(center + x - y),
                    vertex(center + x + y), vertex(center - x + y)},
        std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
}

}  // namespace

/**
 * @brief Compare oriented snapshots and require a rejected refresh to retain the prior cube.
 * @param renderer Device used for the capture and its consuming scene.
 * @return Reflection images used by the independent WebGL renderer.
 */
std::array<Image, 2> CaptureCubeCamera(Isolated& renderer) {
    using Detail::kCubeColumnAxes;
    using Detail::kCubeFaceAxes;
    using Detail::kCubeRowAxes;

    // A separate camera scene keeps both reflective strips out of their own capture.
    Scene room;
    Scene display;
    const auto target = std::make_shared<CubeRenderTarget>(32);
    const auto probe  = std::make_shared<CubeCamera>(0.1f, 20, target);
    const auto mount  = std::make_shared<Group>();
    constexpr glm::vec3 kOrigin{0.13f, 0.07f, -0.10f};
    mount->position_.Set(kOrigin.x, kOrigin.y, kOrigin.z);
    mount->Add(probe);
    room.Add(mount);

    // Each interior wall has a unique face color and an off-axis mark. A second layer
    // of geometry with the wrong mask must not overwrite the desired wall color.
    constexpr std::array kWallColors{
        Color{0.78f, 0.12f, 0.09f, 1}, Color{0.19f, 0.66f, 0.18f, 1},
        Color{0.13f, 0.36f, 0.87f, 1}, Color{0.79f, 0.58f, 0.15f, 1},
        Color{0.65f, 0.20f, 0.73f, 1}, Color{0.08f, 0.67f, 0.69f, 1}};
    constexpr Color kMark{0.92f, 0.85f, 0.72f, 1};
    constexpr Color kBlocked{1, 0, 1, 1};
    constexpr glm::vec3 kViewer{0, 0, 1};
    std::array<std::shared_ptr<Mesh>, kCubeFaceAxes.size()> marks;
    for (std::size_t face = 0; face < marks.size(); ++face) {
        const auto axis   = kCubeFaceAxes[face];
        const auto column = kCubeColumnAxes[face];
        const auto row    = kCubeRowAxes[face];
        const auto center = kOrigin + axis * 4.0f;
        room.Add(std::make_shared<Mesh>(
            Plate(center, column * 4.0f, row * 4.0f, -axis), MeshBasicMaterial{kWallColors[face]}));
        marks[face] = std::make_shared<Mesh>(
            Plate(center - axis * 0.01f + column * 1.12f + row * 1.12f,
                  column * 0.60f, row * 0.60f, -axis),
            MeshBasicMaterial{kMark});
        room.Add(marks[face]);
        auto blocked = std::make_shared<Mesh>(
            Plate(kOrigin + axis * 2.0f, column, row, -axis), MeshBasicMaterial{kBlocked});
        blocked->layers_.Set(1);
        room.Add(std::move(blocked));

        // The same front-facing plate can reflect in any direction with a constant normal.
        MeshLambertMaterial lambert;
        lambert.env_map_ = target->GetTexture();
        lambert.combine_ = MeshEnvironmentParameters::Combine::MIX;
        MeshPhongMaterial phong;
        phong.env_map_ = target->GetTexture();
        phong.combine_ = MeshEnvironmentParameters::Combine::MIX;
        for (unsigned strip = 0; strip < 2; ++strip) {
            const auto ray = strip == 0
                ? axis
                : glm::normalize(axis + 0.28f * (column + row));
            const auto half = ray + kViewer;
            const auto normal = glm::dot(half, half) > 0 ? glm::normalize(half) : glm::vec3{1, 0, 0};
            const auto plate = Plate(
                {float(face) * 2 - 5, strip == 0 ? 1.0f : -1.0f, 0},
                {0.8f, 0, 0}, {0, 0.8f, 0}, normal);
            display.Add(std::make_shared<Mesh>(
                plate, strip == 0 ? MeshMaterial{lambert} : MeshMaterial{phong}));
        }
    }
    OrthographicCamera camera{-6, 6, 2, -2, 0.1f, 20};
    camera.position_.z_ = 5;
    const SceneView view{display, camera};
    constexpr PixelSize kSize{384, 128};
    renderer.SetOutputTransform({});
    renderer.SetPostEffects({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    const auto render = [&] { return renderer.RenderToImage(view, kSize); };

    /*
     * An orthographic Basic plane looking along +Z reads the same cube texel as
     * the classic +Z panel. Before publication it should keep its unlit color.
     */
    Scene             basicDisplay;
    MeshBasicMaterial basic;
    basic.unlit_.environment_.env_map_ = target->GetTexture();
    basic.unlit_.environment_.combine_ = MeshEnvironmentParameters::Combine::MIX;
    basicDisplay.Add(std::make_shared<Mesh>(Geometry::Plane(12, 4), basic));
    const SceneView basicView{basicDisplay, camera};
    const auto      basicPixel = [&] {
        const auto            image   = renderer.RenderToImage(basicView, {4, 4});
        constexpr std::size_t kCenter = (4 * 2 + 2) * 4;
        const auto&           bytes   = image.pixels_;
        return std::array{
            bytes[kCenter], bytes[kCenter + 1], bytes[kCenter + 2], bytes[kCenter + 3]};
    };
    if (basicPixel() != std::array<std::uint8_t, 4>{255, 255, 255, 255}) {
        throw std::runtime_error("An uncaptured Basic cube changed its unlit fallback");
    }

    // The material can retain the logical texture before it has a published GPU image.
    const auto empty = render();
    probe->Update(renderer, room);
    auto before = render();
    if (empty.pixels_ == before.pixels_) {
        throw std::runtime_error("The first cube camera update did not publish color");
    }
    constexpr std::size_t kClassicCenter = (32 * kSize.width_ + 4 * 64 + 32) * 4;
    const auto            baked          = basicPixel();
    for (std::size_t channel = 0; channel < baked.size(); ++channel) {
        if (std::abs(int(baked[channel]) - int(before.pixels_[kClassicCenter + channel])) > 1) {
            throw std::runtime_error("Basic did not sample the same live +Z face as Lambert");
        }
    }
    mount->position_.x_ += 0.24f;
    for (auto& mark : marks) {
        mark->material_ = MeshBasicMaterial{{0.22f, 0.53f, 0.81f, 1}};
    }
    probe->Update(renderer, room);
    auto after = render();
    if (before.pixels_ == after.pixels_) {
        throw std::runtime_error("The reflection did not observe the next cube update");
    }

    // A third capture can reuse its spare. Invalid input must then leave that image published.
    probe->Update(renderer, room);
    if (render().pixels_ != after.pixels_) {
        throw std::runtime_error("Reusing the cube atlas changed its output");
    }
    // A reflective object in the capture must read the previous atlas, while this update
    // writes a different one. Place it outside the sampled directions of the display plates.
    MeshLambertMaterial feedback;
    feedback.env_map_ = target->GetTexture();
    feedback.combine_ = MeshEnvironmentParameters::Combine::MIX;
    room.Add(std::make_shared<Mesh>(
        Plate(kOrigin + glm::vec3{0.8f, -1.4f, 3.0f},
              {-0.08f, 0, 0}, {0, 0.08f, 0}, {0, 0, -1}), feedback));
    probe->Update(renderer, room);
    if (render().pixels_ != after.pixels_) {
        throw std::runtime_error("Feedback from the previous cube changed an unrelated direction");
    }
    probe->position_.x_ = std::numeric_limits<float>::quiet_NaN();
    bool rejected = false;
    try {
        probe->Update(renderer, room);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || render().pixels_ != after.pixels_) {
        throw std::runtime_error("A rejected cube update did not preserve the published faces");
    }

    // A quarter-strength reflection of a radiance of two must remain 0.5 in linear output.
    Scene hdrRoom;
    hdrRoom.background_ = Color{2, 0.25f, 0.5f, 1};
    const auto hdrTarget = std::make_shared<CubeRenderTarget>(8, true);
    const CubeCamera hdrProbe{0.1f, 20, hdrTarget};
    hdrProbe.Update(renderer, hdrRoom);
    feedback.env_map_ = hdrTarget->GetTexture();
    feedback.reflectivity_ = 0.25f;
    Scene hdrDisplay;
    hdrDisplay.Add(std::make_shared<Mesh>(Geometry::Plane(12, 4), feedback));
    const auto hdr = renderer.RenderToImage(SceneView{hdrDisplay, camera}, {4, 4});
    if (std::abs(int(hdr.pixels_[0]) - 128) > 1) {
        throw std::runtime_error("The floating-point cubemap clamped radiance before shading");
    }

    /*
     * Interleave the retained LDR and HDR cubes in one View. The last draw must read
     * the original Basic capture even after the lit draw binds a different image.
     */
    Scene      mixed;
    const auto cards        = Geometry::Plane(4, 4);
    const auto left         = mixed.CreateChild<Mesh>(cards, basic);
    const auto middle       = mixed.CreateChild<Mesh>(cards, feedback);
    const auto right        = mixed.CreateChild<Mesh>(cards, basic);
    left->position_.x_      = -4;
    right->position_.x_     = 4;
    middle->render_order_   = 1;
    right->render_order_    = 2;
    const auto interleaved  = renderer.RenderToImage(SceneView{mixed, camera}, {6, 2});
    const auto currentBasic = basicPixel();
    for (std::size_t channel = 0; channel < currentBasic.size(); ++channel) {
        if (std::abs(int(interleaved.pixels_[4 + channel]) - int(currentBasic[channel])) > 1 ||
            std::abs(int(interleaved.pixels_[12 + channel]) - int(hdr.pixels_[channel])) > 1 ||
            std::abs(int(interleaved.pixels_[20 + channel]) - int(currentBasic[channel])) > 1) {
            throw std::runtime_error("Interleaving live material cubes reused the wrong atlas");
        }
    }
    return {std::move(before), std::move(after)};
}

/**
 * @brief Compare multiple material responses to a captured light panel at fixed roughnesses.
 * @param renderer Renderer executing the cube and PBR passes.
 * @param measure Whether to report warm-frame timings for the same reference scene.
 * @param faceSize Size of each raw capture face in pixels.
 * @return Images after the original and repainted panel captures.
 */
std::array<Image, 2> CaptureCubeEnvironment(Isolated& renderer, bool measure, int faceSize) {
    Scene radiance;
    radiance.background_ = Color{0.08f, 0.11f, 0.16f, 1};
    const auto panel = std::make_shared<Mesh>(
        Plate({0.10f, -0.16f, 3}, {-0.70f, 0, 0}, {0, 0.64f, 0}, {0, 0, -1}),
        MeshBasicMaterial{{0.98f, 0.51f, 0.22f, 1}});
    radiance.Add(panel);

    // The consumers share one logical atlas before the camera has published its first image.
    Scene display;
    auto target = std::make_shared<CubeRenderTarget>(faceSize, true);
    auto probe = std::make_shared<CubeCamera>(0.1f, 20, target);
    radiance.Add(probe);
    display.environment_ = target->GetEnvironment();
    constexpr std::array kRoughness{0.0f, 0.16f, 0.32f, 0.56f, 0.82f, 1.0f};
    for (std::size_t i = 0; i < kRoughness.size(); ++i) {
        const float x = float(i) * 2 - 5;
        MeshStandardMaterial metal;
        metal.color_ = {1, 1, 1, 1};
        metal.metalness_ = 1;
        metal.roughness_ = kRoughness[i];
        display.Add(std::make_shared<Mesh>(
            Plate({x, 1, 0}, {0.78f, 0, 0}, {0, 0.78f, 0}, {0, 0, 1}), metal));

        // The second row covers a dielectric diffuse response and an independent coat lobe.
        MeshStandardMaterial coated;
        coated.color_ = {0.24f, 0.54f, 0.72f, 1};
        coated.roughness_ = 0.72f;
        coated.clearcoat_ = 0.85f;
        coated.clearcoat_roughness_ = kRoughness[i];
        const auto normal = glm::normalize(glm::vec3{0.05f, -0.02f, 1});
        display.Add(std::make_shared<Mesh>(
            Plate({x, -1, 0}, {0.78f, 0, 0}, {0, 0.78f, 0}, normal), coated));
    }
    OrthographicCamera camera{-6, 6, 2, -2, 0.1f, 20};
    camera.position_.z_ = 5;
    const SceneView view{display, camera};
    constexpr PixelSize kSize{384, 128};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    const auto render = [&] { return renderer.RenderToImage(view, kSize); };

    const auto empty = render();
    probe->Update(renderer, radiance);
    auto initial = render();
    const auto channel = [&](const Image& image, int strip, int card, int component) {
        return image.pixels_[((strip * 64 + 32) * kSize.width_ + card * 64 + 32) * 4 + component];
    };
    // A rough reflector spreads the angular panel; an uncaptured environment is unlit.
    if (channel(empty, 0, 0, 0) != 0 ||
        channel(initial, 0, 0, 0) <= channel(initial, 0, 2, 0) + 12 ||
        channel(initial, 0, 2, 0) <= channel(initial, 0, 5, 0) + 8 ||
        channel(initial, 1, 5, 0) == 0) {
        throw std::runtime_error("Captured PBR radiance did not distinguish specular and diffuse lobes");
    }

    /*
     * A sky-only View borrows the same published atlas without a lit mesh to
     * establish the environment binding. Look at the emitting panel directly.
     */
    Scene sky;
    sky.background_environment_ = display.environment_;
    PerspectiveCamera skyCamera{45, 0.1f, 20};
    skyCamera.position_ = {};
    skyCamera.LookAt(0, 0, 1);
    const SceneView skyView{sky, skyCamera};
    const auto skyCenter = [&](float blur) {
        constexpr PixelSize kSkySize{64, 64};
        constexpr auto      kCenter = (32 * kSkySize.width_ + 32) * 4;
        sky.background_blurriness_  = blur;
        const auto skyImage         = renderer.RenderToImage(skyView, kSkySize);
        return std::array{skyImage.pixels_[kCenter], skyImage.pixels_[kCenter + 2]};
    };
    const auto sharpSky = skyCenter(0);
    const auto broadSky = skyCenter(1);
    if (sharpSky[0] <= sharpSky[1] + 30 || sharpSky[0] <= broadSky[0] + 20) {
        throw std::runtime_error(
            "The live sky did not sample the sharp and rough probe bands (sharp red=" +
            std::to_string(sharpSky[0]) + ", blue=" + std::to_string(sharpSky[1]) +
            ", broad red=" + std::to_string(broadSky[0]) + ")");
    }

    panel->material_ = MeshBasicMaterial{{0.21f, 0.63f, 0.94f, 1}};
    probe->Update(renderer, radiance);
    auto updated = render();
    if (channel(updated, 0, 0, 2) <= channel(initial, 0, 0, 2) + 80) {
        throw std::runtime_error("The PBR material sampled an obsolete convolved atlas");
    }
    const auto updatedSky = skyCenter(0);
    if (updatedSky[1] <= updatedSky[0] + 30) {
        throw std::runtime_error("The live sky sampled an obsolete convolved atlas");
    }
    if (renderer.SupportsScreenSpaceReflections()) {
        // The isolated coplanar cards do not provide a hit. The SSR resolve must keep
        // their live environment response while using the GPU atlas as its fallback.
        display.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{});
        const auto traced = render();
        if (std::abs(int(channel(traced, 0, 0, 2)) - channel(updated, 0, 0, 2)) > 1) {
            throw std::runtime_error("Screen-space reflection changed the live environment fallback");
        }
        display.SetScreenSpaceReflections(std::nullopt);
    }
    if (measure) {
        using Clock = std::chrono::steady_clock;
        constexpr std::array kColors{Color{0.98f, 0.51f, 0.22f, 1},
                                      Color{0.21f, 0.63f, 0.94f, 1}};
        constexpr unsigned kWarmup = 6;
        std::array<double, 24> samples{};
        for (unsigned i = 0; i < kWarmup + samples.size(); ++i) {
            panel->material_ = MeshBasicMaterial{kColors[i % 2]};
            const auto begin = Clock::now();
            probe->Update(renderer, radiance);
            static_cast<void>(render());
            const auto elapsed = std::chrono::duration<double, std::milli>(Clock::now() - begin);
            if (i >= kWarmup) {
                samples[i - kWarmup] = elapsed.count();
            }
        }
        // Readback in the benchmark makes the measured interval include GPU completion.
        std::ranges::sort(samples);
        std::cout << "Cube PMREM " << faceSize << "px 384x128 capture + render + readback p50 "
                  << 0.5 * (samples[11] + samples[12]) << " ms, p95 " << samples[22]
                  << " ms from " << samples.size() << " frames\n";
    }
    probe->position_.x_ = std::numeric_limits<float>::quiet_NaN();
    bool rejected = false;
    try {
        probe->Update(renderer, radiance);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || render().pixels_ != updated.pixels_) {
        throw std::runtime_error("A rejected cube update replaced the published PBR environment");
    }

    // Demonstrate that the linear PBR atlas preserves values outside the uploaded RGBM range.
    probe->position_ = {};
    panel->visible_ = false;
    radiance.background_ = Color{24, 8, 2, 1};
    display.environment_intensity_ = 0.025f;
    probe->Update(renderer, radiance);
    if (std::abs(int(channel(render(), 0, 0, 0)) - 153) > 2) {
        throw std::runtime_error("Captured HDR radiance was clamped before environment exposure");
    }
    return {std::move(initial), std::move(updated)};
}

/**
 * @brief Capture independent raw cubes and convolved skies in the same retained View tree.
 * @param renderer Device used to render the probes and publish their queued consumers.
 * @return Frames captured before and after refreshing the left probe.
 */
Image CaptureCubeViews(Isolated& renderer) {
    constexpr PixelSize kSize{96, 96};
    Scene               warm;
    Scene               cool;
    warm.background_       = Color{0.82f, 0.16f, 0.08f, 0.75f};
    cool.background_       = Color{0.09f, 0.21f, 0.85f, 1};
    const auto       left  = std::make_shared<CubeRenderTarget>(23, true);
    const auto       right = std::make_shared<CubeRenderTarget>(32);
    const CubeCamera leftProbe{0.1f, 10, left};
    const CubeCamera rightProbe{0.1f, 10, right};
    Scene            leftSky;
    Scene            rightSky;
    Scene            leftCard;
    Scene            rightCard;

    /*
     * Both probes publish a raw cube and a filtered environment at different extents.
     * Each material uses the matching raw atlas without substituting the scene sky.
     */
    leftSky.background_environment_  = left->GetEnvironment();
    rightSky.background_environment_ = right->GetEnvironment();
    const auto        card           = Geometry::Plane(2.2f, 2.2f);
    MeshBasicMaterial material;
    material.unlit_.environment_.combine_ = MeshEnvironmentParameters::Combine::MIX;
    material.unlit_.environment_.env_map_ = left->GetTexture();
    leftCard.CreateChild<Mesh>(card, material);
    material.unlit_.environment_.env_map_ = right->GetTexture();
    rightCard.CreateChild<Mesh>(card, material);

    PerspectiveCamera  skyCamera{44};
    OrthographicCamera cardCamera{-1, 1, 1, -1, 0.1f, 10};
    cardCamera.position_.z_ = 3;
    ViewGroup root;
    root.Add(SceneView{leftSky, skyCamera}).SetBounds({0, 0, 48, 48});
    root.Add(SceneView{rightSky, skyCamera}).SetBounds({48, 0, 48, 48});
    root.Add(SceneView{leftCard, cardCamera}).SetBounds({0, 48, 48, 48});
    root.Add(SceneView{rightCard, cardCamera}).SetBounds({48, 48, 48, 48});
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(true);

    /*
     * Submit both probes and the four View paints without waiting for readback. A
     * later probe update must leave the already submitted View images readable.
     */
    leftProbe.Update(renderer, warm);
    rightProbe.Update(renderer, cool);
    renderer.UpdateView(root, kSize);
    warm.background_ = Color{0.12f, 0.76f, 0.19f, 0.75f};
    leftProbe.Update(renderer, warm);
    auto       oldFrame = renderer.ComposeToImage(root, kSize);
    auto       newFrame = renderer.RenderToImage(root, kSize);
    const auto dominant = [&](const Image& image, int x, int y, unsigned channel) {
        const auto* pixel = image.pixels_.data() + 4 * (y * kSize.width_ + x);
        return pixel[channel] > pixel[(channel + 1) % 3] + 30 &&
               pixel[channel] > pixel[(channel + 2) % 3] + 30 && pixel[3] > 100;
    };

    /*
     * The untouched right probe stays blue, while both representations of the left
     * probe move from red to green only when the Views are painted again.
     */
    for (const int y : {24, 72}) {
        if (!dominant(oldFrame, 24, y, 0) || !dominant(newFrame, 24, y, 1) ||
            !dominant(oldFrame, 72, y, 2) || !dominant(newFrame, 72, y, 2)) {
            throw std::runtime_error("An independent cube View sampled an incorrect update");
        }
    }
    leftProbe.Update(renderer, warm);
    if (renderer.RenderToImage(root, kSize).pixels_ != newFrame.pixels_) {
        throw std::runtime_error("Recycling a live cube changed the published View pixels");
    }
    oldFrame.size_.height_ += newFrame.size_.height_;
    oldFrame.pixels_.insert(
        oldFrame.pixels_.end(), newFrame.pixels_.begin(), newFrame.pixels_.end());
    std::cout << "Queued cube updates preserved separate raw, filtered and retained View images\n";
    return oldFrame;
}

/**
 * @brief Verify local reflections after a lateral camera move with a wall behind both views.
 * @param renderer Device used for the live box and its consumers.
 * @return Distant and local reflection rows, each shown from the left and right.
 */
Image CaptureEnvironmentBox(Isolated& renderer) {
    Scene room;
    room.background_ = Color{0.10f, 0.12f, 0.16f, 1};
    Scene                display;
    constexpr std::array kWallColors{
        Color{0.90f, 0.13f, 0.06f, 1},
        Color{0.07f, 0.76f, 0.94f, 1}
    };
    for (unsigned index = 0; index < kWallColors.size(); ++index) {
        // The +Z wall is behind the display camera, but its two panels are in the probe.
        const auto panel =
            Plate({index ? 0.9f : -0.9f, 0, 3}, {-0.32f, 0, 0}, {0, 1.04f, 0}, {0, 0, -1});
        const MeshBasicMaterial color{kWallColors[index]};
        room.Add(std::make_shared<Mesh>(panel, color));
        display.Add(std::make_shared<Mesh>(panel, color));
    }
    const auto target = std::make_shared<CubeRenderTarget>(64, true);
    const auto probe  = std::make_shared<CubeCamera>(0.1f, 10, target);
    room.Add(probe);
    display.environment_ = target->GetEnvironment();

    MeshStandardMaterial mirror;
    mirror.color_     = {1, 1, 1, 1};
    mirror.metalness_ = 1;
    mirror.roughness_ = 0;
    display.Add(
        std::make_shared<Mesh>(
            Plate({0, 0.55f, 0}, {1.62f, 0, 0}, {0, 0.49f, 0}, {0, 0, 1}), mirror));
    MeshStandardMaterial coat;
    coat.color_               = {0, 0, 0, 1};
    coat.roughness_           = 1;
    coat.specular_intensity_  = 0;
    coat.clearcoat_           = 1;
    coat.clearcoat_roughness_ = 0;
    display.Add(
        std::make_shared<Mesh>(
            Plate({0, -0.55f, 0}, {1.62f, 0, 0}, {0, 0.49f, 0}, {0, 0, 1}), coat));

    constexpr PixelSize kSize{192, 128};
    OrthographicCamera  camera{-1.2f, 1.2f, 1.15f, -1.15f, 0.1f, 10};
    const SceneView     view{display, camera};
    renderer.SetPostEffects({});
    renderer.SetOutputTransform({});
    renderer.SetTransparentBackground(false);
    renderer.SetClearColor({0, 0, 0, 1});
    probe->Update(renderer, room);
    const auto render = [&](float x) {
        camera.position_.Set(x, 0, 2);
        camera.LookAt(x, 0, 0);
        return renderer.RenderToImage(view, kSize);
    };
    const auto channel = [&](const Image& image, int strip, int x, int component) {
        const int y = kSize.height_ * (2 * strip + 1) / 4;
        return int(image.pixels_[((y * kSize.width_ + x) * 4) + component]);
    };
    const auto               farLeft  = render(-0.9f);
    const auto               farRight = render(0.9f);
    constexpr EnvironmentBox kBox{
        {-2, -2, -1},
        {2, 2, 3},
        {}
    };
    display.SetEnvironmentBox(kBox);
    const auto    localLeft  = render(-0.9f);
    const auto    localRight = render(0.9f);
    constexpr int kCenter    = kSize.width_ / 2;

    // A +Z ray has the same distant direction for both cameras. Room projection must land
    // directly above the receiving surface, first on the warm panel and then on the cool one.
    if (channel(farLeft, 0, kCenter, 0) != channel(farRight, 0, kCenter, 0) ||
        channel(localLeft, 0, kCenter, 0) <= channel(farLeft, 0, kCenter, 0) + 100 ||
        channel(localRight, 0, kCenter, 2) <= channel(farRight, 0, kCenter, 2) + 100 ||
        channel(localLeft, 1, kCenter, 0) <= channel(farLeft, 1, kCenter, 0) + 4 ||
        channel(localRight, 1, kCenter, 2) <= channel(farRight, 1, kCenter, 2) + 4) {
        throw std::runtime_error("Room projection did not align the PBR and coat reflections");
    }
    const auto moved = render(-0.65f);
    // A 0.25-unit pan moves the same world point 20 pixels left in this projection.
    const int shift = 20;
    for (int c = 0; c < 3; ++c) {
        if (std::abs(channel(moved, 0, kCenter - shift, c) - channel(localLeft, 0, kCenter, c)) >
            1) {
            throw std::runtime_error("A local reflection moved relative to its world receiver");
        }
    }
    if (renderer.SupportsScreenSpaceReflections()) {
        display.SetScreenSpaceReflections(ScreenSpaceReflectionOptions{});
        const auto traced = render(-0.9f);
        display.SetScreenSpaceReflections(std::nullopt);
        if (traced.pixels_ != localLeft.pixels_) {
            throw std::runtime_error("A screen-space miss changed the local probe reflection");
        }
    }
    bool rejected = false;
    try {
        auto invalid                 = kBox;
        invalid.capture_position_.x_ = invalid.maximum_.x_;
        display.SetEnvironmentBox(invalid);
    } catch (const std::invalid_argument&) {
        rejected = true;
    }
    if (!rejected || render(0.9f).pixels_ != localRight.pixels_) {
        throw std::runtime_error("Invalid environment bounds changed the last accepted projection");
    }
    display.SetEnvironmentBox(std::nullopt);
    if (render(0.9f).pixels_ != farRight.pixels_) {
        throw std::runtime_error("Clearing environment bounds did not restore distant sampling");
    }

    Image result{
        .size_ = {kSize.width_ * 2, kSize.height_ * 2}
    };
    result.pixels_.resize(std::size_t(result.size_.width_) * result.size_.height_ * 4);
    const std::array tiles{&farLeft, &farRight, &localLeft, &localRight};
    const auto       rowBytes = kSize.width_ * 4;
    for (unsigned index = 0; index < tiles.size(); ++index) {
        for (int y = 0; y < kSize.height_; ++y) {
            const auto source = tiles[index]->pixels_.begin() + y * rowBytes;
            const auto row    = (index / 2) * kSize.height_ + unsigned(y);
            auto       output = result.pixels_.begin() + (row * 2 + index % 2) * rowBytes;
            std::copy_n(source, rowBytes, output);
        }
    }
    std::cout << "Local environment parallax, clearcoat, camera pan and SSR fallback passed\n";
    return result;
}

}  // namespace XOS::Nerion::test
