/**
 * @file indirect-history-fixture.cc
 * @brief Measure diffuse reprojected samples on known world surfaces across camera updates.
 */

#include "indirect-history-fixture.h"

#include "../../components/nerion/adapter/device.h"
#include "../../components/nerion/adapter/readback-profile.h"
#include "../../components/nerion/compositor/compositor.h"
#include "../../components/nerion/isolated.h"
#include "../../components/nerion/postprocess/pass/emissive-lighting.h"
#include "../../components/nerion/renderable/instanced-mesh.h"
#include "../../components/nerion/scene/camera/orthographic.h"
#include "../../components/nerion/scene/group.h"
#include "../../components/nerion/scene/light/directional.h"
#include "../../components/nerion/scene/mesh.h"
#include "../../components/nerion/scene/scene.h"
#include "../../components/nerion/scene/skin.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <iostream>
#include <numbers>
#include <stdexcept>

namespace XOS::Nerion::test {
namespace {

/**
 * @brief Rotation used to face the hidden lamp and relay toward one another.
 */
constexpr float kRelayRightAngle = std::numbers::pi_v<float> * 0.5f;

/**
 * @brief Create a neutral receiver and an entirely off-camera bounced light path.
 * @param scene Empty Scene that retains the fixture's geometry and materials.
 * @return Light source, reflecting wall and moving shutter in that order.
 */
std::array<std::shared_ptr<Mesh>, 3> BuildDiffuseRelayScene(Scene& scene) {
    scene.background_ = Color{0, 0, 0, 1};
    scene.Add(std::make_shared<Mesh>(Geometry::Plane(1.8f, 1.25f), MeshLambertMaterial{}));

    // The source's only emitting side faces away from the receiver and toward the green wall.
    MeshStandardMaterial luminous;
    luminous.color_              = {0, 0, 0, 1};
    luminous.emissive_           = {1, 1, 1, 1};
    luminous.emissive_intensity_ = 36;
    const auto source            = scene.CreateChild<Mesh>(Geometry::Plane(0.62f, 1.3f), luminous);
    source->position_.Set(1.29f, 0, 1.86f);
    source->rotation_.y_ = kRelayRightAngle;

    // The initial frame sees only the neutral wall. Both light and colored relay stay offscreen.
    MeshLambertMaterial tint;
    tint.color_      = {0.06f, 0.8f, 0.12f, 1};
    const auto relay = scene.CreateChild<Mesh>(Geometry::Plane(0.96f, 1.35f), tint);
    relay->position_.Set(2.07f, 0, 1.04f);
    relay->rotation_.y_ = -kRelayRightAngle;

    // An unlit black shutter changes visibility between the two hidden surfaces.
    const auto shutter = scene.CreateChild<Mesh>(
        Geometry::Plane(1.1f, 1.7f),
        MeshBasicMaterial{
            Color{0, 0, 0, 1}
    });
    shutter->position_.Set(1.68f, 3, 1.47f);
    shutter->rotation_.y_ = kRelayRightAngle;
    return {source, relay, shutter};
}

/**
 * @brief Point a fixed orthographic camera at the neutral receiver alone.
 * @return Camera excluding the hidden light source, relay and shutter.
 */
OrthographicCamera DiffuseRelayCamera() {
    OrthographicCamera camera{-0.8f, 0.8f, 0.54f, -0.54f, 0.1f, 8};
    camera.position_.z_ = 5;
    return camera;
}

}  // namespace

/**
 * @brief Verify light in the View from purely off-camera emission and diffuse reflection.
 * @param renderer Active native renderer used to capture color and publish history.
 * @param timing Optional configuration for the separate complete-frame benchmark.
 * @return Left-to-right strip of the four shutter poses and the two shelf bounce settings.
 */
Image CaptureWorldDiffuseBounces(Isolated& renderer, const IsolatedOptions* timing) {
    constexpr PixelSize kExtent{161, 103};
    Scene               scene;
    const auto [source, relay, shutter] = BuildDiffuseRelayScene(scene);
    const auto relayTint                = relay->GetMaterial().color_;
    auto       camera                   = DiffuseRelayCamera();
    SceneView  spatial{scene, camera};
    SceneView  temporal{scene, camera};
    const auto capture = [&](const SceneView& view) {
        return renderer.RenderToImage(view, kExtent);
    };
    spatial.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    const auto direct = capture(spatial);

    // The extra order colors the visible wall, without using off-camera color-buffer samples.
    spatial.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.world_diffuse_bounces_ = 2});
    const auto bounced = capture(spatial);
    const auto center = 4 * ((kExtent.height_ / 2) * kExtent.width_ + kExtent.width_ / 2);
    if (direct.pixels_[center + 1] > 1 || bounced.pixels_[center + 1] < 6 ||
        bounced.pixels_[center + 1] <= 2 * bounced.pixels_[center]) {
        throw std::runtime_error("Invalid hidden wall response, first-order green " +
            std::to_string(direct.pixels_[center + 1]) + ", second-order red/green " +
            std::to_string(bounced.pixels_[center]) + "/" +
            std::to_string(bounced.pixels_[center + 1]));
    }

    // The temporal view must discard the old radiance when the hidden light path changes.
    temporal.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{
        .history_weight_ = 0.95f, .world_diffuse_bounces_ = 2});
    static_cast<void>(capture(temporal));
    static_cast<void>(capture(temporal));
    shutter->position_.y_ = 0;
    const auto closed = capture(temporal);
    const auto closedSpatial = capture(spatial);
    if (closed.pixels_ != closedSpatial.pixels_ ||
        closed.pixels_[center + 1] >= bounced.pixels_[center + 1] / 2) {
        throw std::runtime_error("The hidden shutter did not remove previously accumulated light");
    }
    shutter->position_.y_ = 3;
    const auto reopened = capture(temporal);
    if (reopened.pixels_ != bounced.pixels_) {
        throw std::runtime_error("The reopened world path was blended with stale indirect history");
    }

    // Changing reflectance alone must also invalidate irradiance history, even with static depth.
    relay->GetMaterial().color_ = {0.8f, 0.06f, 0.12f, 1};
    relay->GetMaterial().MarkNeedsUpdate();
    const auto redWall = capture(temporal);
    if (redWall.pixels_ != capture(spatial).pixels_ ||
        redWall.pixels_[center] <= 2 * redWall.pixels_[center + 1]) {
        throw std::runtime_error("The previous relay color survived an authored material update");
    }
    relay->GetMaterial().color_ = relayTint;
    relay->GetMaterial().MarkNeedsUpdate();

    // Block the green wall's direct path to the receiver while allowing it to reach a low shelf.
    // The shelf sits on the non-emitting side of the lamp and outside the bottom of the View.
    const auto baffle = scene.CreateChild<Mesh>(
        Geometry::Plane(0.68f, 0.86f), MeshBasicMaterial{Color{0, 0, 0, 1}});
    baffle->position_.Set(1.1f, 0, 0.55f);
    baffle->rotation_.y_ = kRelayRightAngle;
    MeshLambertMaterial shelfMaterial;
    shelfMaterial.color_ = {0.65f, 0.9f, 0.65f, 1};
    const auto shelf = scene.CreateChild<Mesh>(Geometry::Plane(1.3f, 1.25f), shelfMaterial);
    shelf->position_.Set(0.15f, -1.15f, 1.2f);
    shelf->rotation_.x_ = -kRelayRightAngle;
    // Preserve several linear eight-bit levels after the third reflection attenuates the light.
    source->GetMaterial().Standard()->emissive_intensity_ = 112;
    source->GetMaterial().MarkNeedsUpdate();
    const auto twice = capture(spatial);
    spatial.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.world_diffuse_bounces_ = 3});
    const auto thrice = capture(spatial);
    if (twice.pixels_[center + 1] > 1 || thrice.pixels_[center + 1] < 2) {
        throw std::runtime_error("Invalid shelf response, second-order and third-order green " +
            std::to_string(twice.pixels_[center + 1]) + "/" +
            std::to_string(thrice.pixels_[center + 1]));
    }

    // Compose the fixed-position evidence in the original linear output encoding.
    const std::array<const Image*, 6> frames{&direct, &bounced, &closed, &reopened, &twice, &thrice};
    Image strip{{kExtent.width_ * static_cast<int>(frames.size()), kExtent.height_}, {}};
    strip.pixels_.reserve(static_cast<std::size_t>(strip.size_.width_) * strip.size_.height_ * 4);
    for (int row = 0; row < kExtent.height_; ++row) {
        const auto offset = row * kExtent.width_ * 4;
        for (const auto* frame : frames) {
            const auto first = frame->pixels_.begin() + offset;
            strip.pixels_.insert(strip.pixels_.end(), first, first + kExtent.width_ * 4);
        }
    }
    std::cout << "Off-camera diffuse green at center " << int(direct.pixels_[center + 1]) << " -> "
              << int(bounced.pixels_[center + 1]) << " -> " << int(closed.pixels_[center + 1])
              << " -> " << int(reopened.pixels_[center + 1]) << '\n';
    std::cout << "Off-camera shelf green at center " << int(twice.pixels_[center + 1]) << " -> "
              << int(thrice.pixels_[center + 1]) << '\n';

    if (timing) {
        constexpr std::size_t kWarmup = 7, kSamples = 100;
        constexpr std::array  kBounceCounts{1u, 2u, 3u, 2u};
        constexpr std::size_t kRefined = 3;
        std::array            views{
            SceneView{scene, camera},
            SceneView{scene, camera},
            SceneView{scene, camera},
            SceneView{scene, camera}
        };
        const auto         device = Detail::MakeDevice(*timing);
        Detail::Compositor compositor{device->MaxSampledTextureExtent()};
        std::array<std::array<double, kSamples>, kBounceCounts.size()> planTimes{};
        std::array<std::array<double, kSamples>, kBounceCounts.size()> completeTimes{};
        for (std::size_t mode = 0; mode < views.size(); ++mode) {
            views[mode].SetScreenSpaceIndirectLight(
                ScreenSpaceIndirectLightOptions{
                    .world_diffuse_bounces_        = kBounceCounts[mode],
                    .refine_world_diffuse_patches_ = mode == kRefined});
        }
        for (std::size_t index = 0; index < kWarmup + kSamples; ++index) {
            // All bounce counts see the same moving camera and off-camera shutter sequence.
            for (std::size_t offset = 0; offset < views.size(); ++offset) {
                const auto mode       = index % 2 ? offset : views.size() - 1 - offset;
                const auto start      = Detail::ReadbackProfile::Clock::now();
                camera.position_.x_   = static_cast<float>(int(index % 11) - 5) * 0.006f;
                shutter->position_.y_ = (index / 10) % 2 ? 0.0f : 3.0f;
                const auto&  frame    = compositor.Build(views[mode], kExtent, 1, {0, 0, 0, 1});
                const double plan     = Detail::ReadbackProfile::Elapsed(start);
                device->RenderOffscreenAndWait(frame);
                compositor.Finish(true);
                if (index >= kWarmup) {
                    planTimes[mode][index - kWarmup]     = plan;
                    completeTimes[mode][index - kWarmup] = Detail::ReadbackProfile::Elapsed(start);
                }
            }
        }
        for (std::size_t mode = 0; mode < views.size(); ++mode) {
            auto& plan     = planTimes[mode];
            auto& complete = completeTimes[mode];
            std::ranges::sort(plan);
            std::ranges::sort(complete);
            std::cout << kBounceCounts[mode] << " diffuse bounces"
                      << (mode == kRefined ? " with refined relays" : "") << ", plan p50 "
                      << plan[49] << " ms, plan p95 " << plan[94] << " ms, complete p50 "
                      << complete[49] << " ms, complete p95 " << complete[94]
                      << " ms (100 frames)\n";
        }
    }
    return strip;
}

/**
 * @brief Compare automatic subdivision with authored tessellation as an offscreen shutter moves.
 * @param renderer Native renderer used for spatial captures and the temporal check.
 * @return A three-row comparison of the same shutter sweep.
 */
Image CaptureDiffuseRelayDetail(Isolated& renderer) {
    constexpr PixelSize  kSize{161, 103};
    constexpr std::array kHeights{1.6f, 1.05f, 0.85f, 0.65f, 0.0f};
    Scene                scene;
    const auto [source, relay, shutter] = BuildDiffuseRelayScene(scene);
    auto       camera                   = DiffuseRelayCamera();
    const auto coarseWall               = relay->GetGeometry();
    // Eighteen relay triangles plus the neutral receiver fit inside the existing global budget.
    const auto                            authoredWall = Geometry::Plane(0.96f, 1.35f, 3, 3);
    SceneView                             spatial{scene, camera};
    SceneView                             refined{scene, camera};
    SceneView                             history{scene, camera};
    const ScreenSpaceIndirectLightOptions coarseOptions{.world_diffuse_bounces_ = 2};
    auto                                  detailedOptions = coarseOptions;
    detailedOptions.refine_world_diffuse_patches_         = true;
    spatial.SetScreenSpaceIndirectLight(coarseOptions);
    refined.SetScreenSpaceIndirectLight(detailedOptions);
    detailedOptions.history_weight_ = 0.95f;
    history.SetScreenSpaceIndirectLight(detailedOptions);

    std::array<std::array<Image, kHeights.size()>, 3> poses;
    std::array<double, 2>                             error{};
    for (std::size_t i = 0; i < kHeights.size(); ++i) {
        // All three representations get the same camera and off-screen shutter position.
        camera.position_.x_   = 0.004f * static_cast<float>(i);
        shutter->position_.y_ = kHeights[i];
        relay->SetGeometry(coarseWall);
        poses[0][i] = renderer.RenderToImage(spatial, kSize);
        poses[1][i] = renderer.RenderToImage(refined, kSize);
        relay->SetGeometry(authoredWall);
        poses[2][i] = renderer.RenderToImage(spatial, kSize);
        for (std::size_t mode = 0; mode < error.size(); ++mode) {
            for (std::size_t pixel = 0; pixel < poses[mode][i].pixels_.size(); pixel += 4) {
                // The green relay supplies the strongest signal in the near-black receiver.
                error[mode] += std::abs(
                    int(poses[mode][i].pixels_[pixel + 1]) - int(poses[2][i].pixels_[pixel + 1]));
            }
        }
    }
    const auto samples = double(kSize.width_ * kSize.height_ * kHeights.size());
    std::cout << "Off-camera partial shutter, mean green error against 3x3 tessellation "
              << error[0] / samples << " -> " << error[1] / samples << "/255\n";
    if (error[0] <= 0 || error[1] >= error[0] * 0.90) {
        throw std::runtime_error(
            "Subdividing the hidden relay failed to improve its partial shadow");
    }

    // Use one continuous history with the coarse authored geometry. Each moved shutter must
    // produce the same image as the independently resolved frame with refinement enabled.
    relay->SetGeometry(coarseWall);
    for (std::size_t i = 0; i < kHeights.size(); ++i) {
        camera.position_.x_   = 0.004f * static_cast<float>(i);
        shutter->position_.y_ = kHeights[i];
        const auto temporal   = renderer.RenderToImage(history, kSize);
        if (temporal.pixels_ != poses[1][i].pixels_) {
            throw std::runtime_error("The moved shutter retained radiance from a previous pose");
        }
        renderer.UpdateView(history, kSize);
    }

    Image sheet{
        {kSize.width_ * static_cast<int>(kHeights.size()), kSize.height_ * 3},
        {}
    };
    const auto stride = kSize.width_ * 4;
    sheet.pixels_.reserve(static_cast<std::size_t>(sheet.size_.width_) * sheet.size_.height_ * 4);
    for (const auto& row : poses) {
        for (int line = 0; line < kSize.height_; ++line) {
            for (const auto& pose : row) {
                const auto first = pose.pixels_.begin() + line * stride;
                sheet.pixels_.insert(sheet.pixels_.end(), first, first + stride);
            }
        }
    }
    return sheet;
}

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
 * @brief Find the opaque range that feeds this fixture's indirect pass.
 * @param frame Recorded submission with one scene and no reflected cameras.
 * @return Camera pass with the packed emitter data, or null if the effect did not run.
 */
const Detail::DrawPass* WorldLightingPass(const Detail::Frame& frame) noexcept {
    for (const auto& operation : frame.passes_) {
        const auto* draw = std::get_if<Detail::DrawPass>(&operation);
        if (draw && draw->screen_lighting_ && draw->screen_lighting_->emitters_) {
            return draw;
        }
    }
    return nullptr;
}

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

/**
 * @brief Compare the first deformed frame in each pose with its rigid reference.
 * @param render Captures a frame using the same camera with temporal GI enabled.
 * @param door Blocker that remains outside the view for every pose.
 * @param open Reference rendered with the blocker translated out of the light path.
 * @param closed Reference rendered with the blocker in the light path.
 * @return The reference poses and the actual closing and reopening frames.
 */
Image CapturePosedBlocker(const auto& render, Mesh& door, const Image& open, const Image& closed) {
    const auto base = door.GetGeometry();
    const auto vertices = base->Vertices();
    const auto indices  = base->Indices();
    MorphTarget normals;
    normals.normals_.assign(vertices.size(), {0.0f, 0.25f, 0.0f});
    MorphTarget position;
    position.positions_.assign(vertices.size(), {0, 3, 0});
    door.position_.y_ = 0;
    door.SetGeometry(std::make_shared<Geometry>(
        std::vector<Vertex>(vertices.begin(), vertices.end()),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>{}, std::vector{normals, position}));
    door.SetMorphWeight(0, 0.5f);
    door.SetMorphWeight(1, 1.0f);

    // The packed normal-only influence precedes the active position record.
    const auto morphOpened = render();
    static_cast<void>(render());
    door.SetMorphWeight(1, 0.0f);
    const auto morphClosed = render();

    // A joint rotation turns a local X delta into the world's Y translation. The two
    // different joint translations average to the rigid reference's three world units.
    std::vector<Vertex> rotated(vertices.begin(), vertices.end());
    for (auto& vertex : rotated) {
        const auto rotate = [](Vec3 v) { return Vec3{v.y_, -v.x_, v.z_}; };
        vertex.position_ = rotate(vertex.position_);
        vertex.normal_   = rotate(vertex.normal_);
        vertex.tangent_  = rotate(vertex.tangent_);
    }
    position.positions_.assign(vertices.size(), {3, 0, 0});
    const SkinVertex weights{{0, 1, 0, 0}, {0.25f, 0.75f, 0, 0}};
    door.SetGeometry(std::make_shared<Geometry>(std::move(rotated),
        std::vector<std::uint32_t>(indices.begin(), indices.end()),
        std::vector<SkinVertex>(vertices.size(), weights), std::vector{position}));
    constexpr float kRightAngle = std::numbers::pi_v<float> * 0.5f;
    const auto first  = door.CreateChild<Group>();
    const auto second = door.CreateChild<Group>();
    first->rotation_.z_  = kRightAngle;
    second->rotation_.z_ = kRightAngle;
    const auto skin = std::make_shared<Skin>();
    skin->joints_ = {first, second};
    constexpr std::array<float, 16> kIdentity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    skin->inverse_bind_ = {kIdentity, kIdentity};
    door.skin_ = skin;
    door.SetMorphWeight(0, 0);

    first->position_.y_  = 1.5f;
    second->position_.y_ = 3.5f;
    const auto skinOpened = render();
    static_cast<void>(render());
    first->position_.y_  = 0;
    second->position_.y_ = 0;
    const auto skinClosed = render();

    first->position_.y_  = 1.5f;
    second->position_.y_ = 3.5f;
    static_cast<void>(render());
    static_cast<void>(render());
    door.SetMorphWeight(0, -1);
    const auto combinedClosed = render();
    static_cast<void>(render());
    door.SetMorphWeight(0, 0);
    const auto combinedOpened = render();

    const std::array<const Image*, 6> actual{
        &morphOpened, &morphClosed, &skinOpened, &skinClosed, &combinedOpened, &combinedClosed};
    const std::array labels{"morph open", "morph closed", "skin open", "skin closed",
                            "combined open", "combined closed"};
    unsigned maximum = 0;
    for (std::size_t pose = 0; pose < actual.size(); ++pose) {
        const auto& expected = pose % 2 == 0 ? open : closed;
        unsigned largest = 0;
        std::size_t changed = 0;
        for (std::size_t byte = 0; byte < expected.pixels_.size(); ++byte) {
            const auto error = unsigned(std::abs(int(actual[pose]->pixels_[byte]) -
                                                 expected.pixels_[byte]));
            largest = std::max(largest, error);
            changed += error != 0;
        }
        std::cout << "Deformed diffuse blocker " << labels[pose] << ": largest " << largest
                  << "/255, changed channels " << changed << '\n';
        maximum = std::max(maximum, largest);
    }
    // Equivalent world transforms may round differently near a ray's triangle edge.
    if (maximum > 2) {
        throw std::runtime_error("Animated blocker diverged from its rigid reference");
    }

    const std::array<const Image*, 6> frames{
        &open, &closed, &morphClosed, &skinClosed, &combinedClosed, &combinedOpened};
    const int stride = open.size_.width_ * 4;
    Image strip{{open.size_.width_ * static_cast<int>(frames.size()), open.size_.height_}, {}};
    strip.pixels_.reserve(open.pixels_.size() * frames.size());
    for (int row = 0; row < open.size_.height_; ++row) {
        for (const auto* frame : frames) {
            const auto start = frame->pixels_.begin() + row * stride;
            strip.pixels_.insert(strip.pixels_.end(), start, start + stride);
        }
    }
    return strip;
}

/**
 * @brief Compare the first frame after opening or closing an off-camera blocker with fresh GI.
 * @param renderer Native device used to paint both the fresh and temporal image.
 * @param posed Optional destination for the deforming-blocker regression atlas.
 */
void VerifyMovingWorldBlocker(Isolated& renderer, Image* posed = nullptr) {
    constexpr PixelSize kExtent{161, 103};
    Scene scene;
    scene.background_ = Color{0, 0, 0, 1};
    scene.Add(std::make_shared<Mesh>(Geometry::Plane(3, 2), MeshStandardMaterial{}));

    MeshStandardMaterial light;
    light.emissive_ = {1, 0.15f, 0.03f, 1};
    light.emissive_intensity_ = 5.0f;
    const auto emitter = std::make_shared<Mesh>(Geometry::Box(0.6f, 1.2f, 0.4f), light);
    emitter->position_.Set(2.1f, 0, 0.85f);
    scene.Add(emitter);
    const auto door = std::make_shared<Mesh>(Geometry::Box(0.12f, 0.8f, 1.3f));
    scene.Add(door);

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    camera.position_.z_ = 4;
    const SceneView spatial{scene, camera};
    SceneView temporal{scene, camera};
    temporal.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.history_weight_ = 0.95f});
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});

    // Both blocker poses stay outside the camera. Visible depth and normals remain valid, even
    // though a large part of the wall receives different light.
    const auto render = [&](const SceneView& view) { return renderer.RenderToImage(view, kExtent); };
    door->position_.Set(1.58f, 3, 0.48f);
    const auto open = render(spatial);
    static_cast<void>(render(temporal));
    static_cast<void>(render(temporal));
    door->position_.y_ = 0;
    const auto firstClosed = render(temporal);
    const auto closed = render(spatial);
    door->position_.y_ = 3;
    const auto firstOpen = render(temporal);
    if (open.pixels_ == closed.pixels_) {
        throw std::runtime_error("The off-camera blocker did not change the receiving wall");
    }

    // Quantify the largest one-frame ghost and its coverage in either direction of the test.
    unsigned largest = 0;
    std::size_t affected = 0;
    for (std::size_t index = 0; index < open.pixels_.size(); index += 4) {
        unsigned pixelError = 0;
        for (std::size_t channel = index; channel < index + 3; ++channel) {
            pixelError = std::max({pixelError,
                unsigned(std::abs(int(firstClosed.pixels_[channel]) - closed.pixels_[channel])),
                unsigned(std::abs(int(firstOpen.pixels_[channel]) - open.pixels_[channel]))});
        }
        largest   = std::max(largest, pixelError);
        affected += pixelError != 0;
    }
    std::cout << "Off-camera blocker history error " << largest << "/255 over " << affected
              << " pixels\n";
    if (largest != 0) {
        throw std::runtime_error("An off-camera lighting change retained stale diffuse history");
    }
    if (posed) {
        *posed = CapturePosedBlocker([&] { return render(temporal); }, *door, open, closed);
        return;
    }

    // Editing a published emitter must also flush its former radiance, including transitions
    // between the world gather and its screen-only fallback.
    emitter->GetMaterial().MarkNeedsUpdate();
    emitter->GetMaterial().Standard()->emissive_intensity_ = 0;
    if (render(spatial).pixels_ != open.pixels_) {
        throw std::runtime_error("Unpublished emitter edits changed the world-space inputs");
    }
    emitter->GetMaterial().MarkNeedsUpdate();
    const auto extinguished = render(temporal);
    if (extinguished.pixels_ == open.pixels_ || extinguished.pixels_ != render(spatial).pixels_) {
        throw std::runtime_error("A published emitter edit retained its old indirect lighting");
    }
}

}  // namespace

/**
 * @brief Export the fixed-camera animated blocker and its rigid pose references.
 * @param renderer Active offscreen device.
 * @return Pose comparison atlas in linear output encoding.
 */
Image CaptureDeformedWorldVisibility(Isolated& renderer) {
    Image comparison;
    VerifyMovingWorldBlocker(renderer, &comparison);
    return comparison;
}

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
    /*
     * The settled camera sees the same panel and wall on every update. Independent
     * diffuse directions must change the accumulated wall irradiance by more than
     * an eight-bit rounding error, even though no geometry or material moved.
     */
    for (unsigned sample = 0; sample < 7; ++sample) {
        renderer.UpdateView(view, kExtent);
    }
    const auto settled = renderer.ComposeToImage(view, kExtent);
    unsigned   refined = 0;
    for (std::size_t pixel = 0; pixel < settled.pixels_.size(); pixel += 4) {
        if (std::abs(int(settled.pixels_[pixel]) - int(spatial.front().pixels_[pixel])) > 2) {
            ++refined;
        }
    }
    if (refined < 32) {
        throw std::runtime_error("Static-camera GI accumulated duplicate diffuse samples");
    }
    renderer.ResetPostProcessingHistory();
    if (render(kShifts.front()).pixels_ != spatial.front().pixels_) {
        throw std::runtime_error("Diffuse ray rotation survived a camera history reset");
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
    VerifyMovingWorldBlocker(renderer);
    return comparison;
}

/**
 * @brief Measure how much ordinary out-of-view geometry reaches a GI-enabled device.
 * @param options Backend configuration for the measured device.
 * @param withEmitters Whether to retain off-camera geometry for world-space emitters.
 * @return Centered image for byte-exact comparison between runs.
 */
Image BenchmarkIndirectCulling(const IsolatedOptions& options, bool withEmitters) {
    constexpr PixelSize   kExtent{384, 256};
    constexpr std::size_t kPlacements      = 12000;
    constexpr std::size_t kPanels          = 12;
    constexpr std::size_t kCertifiedPanels = 320;
    constexpr int         kWarmup          = 7;
    constexpr int         kSamples         = 30;
    Scene scene;
    scene.background_ = Color{0.025f, 0.04f, 0.05f, 1};
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{});
    auto key = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.5f);
    key->position_.Set(0, 1, 2);
    scene.Add(std::make_shared<Mesh>(Geometry::Box(), MeshStandardMaterial{}));
    const auto outside = std::make_shared<InstancedMesh>(
        Geometry::Sphere(0.2f, 16, 8), MeshStandardMaterial{}, kPlacements);
    for (std::size_t index = 0; index < kPlacements; ++index) {
        auto transform = outside->GetMatrixAt(index);
        transform[12] = 12.0f + float(index % 120) * 0.5f;
        transform[13] = float(index / 120) * 0.5f;
        outside->SetMatrixAt(index, transform);
    }
    scene.Add(outside);
    std::shared_ptr<InstancedMesh> panels;
    if (withEmitters) {
        // Allocate a larger range for the certificate check outside the timed portion.
        MeshStandardMaterial light;
        light.emissive_           = Color{1, 0.18f, 0.08f, 1};
        light.emissive_intensity_ = 3;
        panels = std::make_shared<InstancedMesh>(
            Geometry::Box(0.24f, 0.36f, 0.18f), light, kCertifiedPanels);
        for (std::size_t index = 0; index < kCertifiedPanels; ++index) {
            auto transform = panels->GetMatrixAt(index);
            transform[12]  = 1.75f + float(index) * 0.28f;
            transform[14]  = 0.9f;
            panels->SetMatrixAt(index, transform);
        }
        panels->SetCount(kPanels);
        scene.Add(panels);
    }
    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    const auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{*device};
    std::array<double, kSamples> planning{};
    std::array<double, kSamples> complete{};
    std::size_t submitted = 0;
    std::size_t commands  = 0;
    std::size_t triangles = 0;
    for (int index = -kWarmup; index < kSamples; ++index) {
        const auto  start  = Detail::ReadbackProfile::Clock::now();
        const auto& plan   = compositor.Build(view, kExtent, 1, {0, 0, 0, 1}, {});
        const auto planMs = Detail::ReadbackProfile::Elapsed(start);
        device->RenderOffscreenAndWait(plan);
        compositor.Finish(true);
        if (index >= 0) {
            planning[index] = planMs;
            complete[index] = Detail::ReadbackProfile::Elapsed(start);
            submitted       = plan.mesh_instance_stats_.placements_;
            commands        = plan.mesh_instance_stats_.draw_calls_;
            if (const auto* pass = WorldLightingPass(plan)) {
                triangles = static_cast<std::size_t>(
                    pass->screen_lighting_->emitters_->Packed().front().x);
            }
        }
    }
    std::ranges::sort(planning);
    std::ranges::sort(complete);
    std::cout << "GI culling, off-camera " << kPlacements << ", emitter triangles " << triangles
              << ", submitted " << submitted << " in " << commands << " native commands"
              << ", plan p50 " << planning[kSamples / 2 - 1]
              << " ms, GPU completion p50 " << complete[kSamples / 2 - 1] << " ms, p95 "
              << complete[kSamples * 95 / 100 - 1] << " ms\n";
    if ((withEmitters && triangles == 0) || submitted != 0) {
        throw std::runtime_error("Off-camera packets were submitted or lost their world emission");
    }

    // Read back a separate frame after the measured sequence has completed.
    const auto& plan = compositor.Build(view, kExtent, 1, {0, 0, 0, 1}, {});
    auto image       = device->Readback(plan);
    compositor.Finish(true);
    if (panels) {
        // The small measured panel group has no certificate. Grow it past the batching
        // threshold with camera culling disabled. The remaining suffix must stay certified.
        outside->frustum_culled_ = false;
        panels->frustum_culled_  = false;
        panels->SetCount(kCertifiedPanels);
        const auto& batched = compositor.Build(view, kExtent, 1, {0, 0, 0, 1}, {});
        const auto sources = static_cast<std::size_t>(
            std::ranges::count_if(batched.draws_, &Detail::Draw::world_emitter_));
        const auto validRun = [&](std::size_t count) {
            return std::ranges::any_of(batched.draws_, [&](const Detail::Draw& draw) {
                return !draw.world_emitter_ && draw.rigid_instance_run_ == count;
            });
        };
        const bool retained =
            sources > 0 && validRun(kPlacements) && validRun(kCertifiedPanels - sources);
        compositor.Finish(false);
        if (!retained) {
            throw std::runtime_error("Selecting world-space sources discarded a rigid instance run");
        }
    }
    return image;
}

/**
 * @brief Compare guarded camera culling with an uncullable reference containing shadow and glass.
 * @param options Native renderer configuration.
 * @return Culled image, after verifying that the offscreen light and caster are still effective.
 */
Image CaptureIndirectCameraCulling(const IsolatedOptions& options) {
    constexpr PixelSize   kRaster{192, 128};
    constexpr std::size_t kInstanceCount = 300;
    Scene scene;
    scene.shadows_enabled_ = true;
    scene.shadow_map_size_ = 256;
    scene.SetScreenSpaceIndirectLight(ScreenSpaceIndirectLightOptions{.history_weight_ = 0});

    auto receiver = scene.CreateChild<Mesh>(Geometry::Plane(2.8f, 1.8f), MeshStandardMaterial{});
    receiver->receive_shadow_ = true;
    auto sun = scene.CreateChild<DirectionalLight>(Color{1, 1, 1, 1}, 2.5f);
    sun->position_.Set(4, 0, 4);
    sun->cast_shadow_ = true;

    // The sun's rays drop the right-hand caster onto the receiver near the camera center.
    auto caster = scene.CreateChild<Mesh>(Geometry::Box(0.5f, 0.52f, 0.3f), MeshStandardMaterial{});
    caster->position_.Set(2, 0, 2);
    caster->cast_shadow_ = true;
    auto visibleCaster =
        scene.CreateChild<Mesh>(Geometry::Box(0.2f, 0.28f, 0.16f), MeshStandardMaterial{});
    visibleCaster->position_.Set(-0.85f, 0.4f, 0.4f);
    visibleCaster->cast_shadow_ = true;

    MeshStandardMaterial emissive;
    emissive.emissive_           = {1, 0.15f, 0.08f, 1};
    emissive.emissive_intensity_ = 5;
    emissive.double_sided_       = true;
    auto emitter = scene.CreateChild<Mesh>(Geometry::Plane(0.3f, 0.66f), emissive);
    emitter->position_.Set(-2.0f, -0.3f, 0.68f);

    MeshStandardMaterial transmission;
    transmission.transmission_ = 1;
    transmission.roughness_    = 0.12f;
    auto glass = scene.CreateChild<Mesh>(Geometry::Box(0.4f, 0.52f, 0.13f), transmission);
    glass->position_.Set(0.82f, -0.24f, 0.38f);

    // Keep one shared-basis run with frequent visibility gaps. Visible placements remain in
    // source order while their original continuation lengths can no longer be used verbatim.
    auto mixed = scene.CreateChild<InstancedMesh>(
        Geometry::Plane(0.075f, 0.075f), MeshBasicMaterial{}, kInstanceCount);
    for (std::size_t index = 0; index < kInstanceCount; ++index) {
        auto matrix = mixed->GetMatrixAt(index);
        matrix[12]  = index % 5 == 2 ? 3.0f : -1.25f + float(index % 31) * 0.08f;
        matrix[13]  = 0.61f + float(index % 4) * 0.065f;
        matrix[14]  = 0.28f;
        mixed->SetMatrixAt(index, matrix);
    }

    OrthographicCamera camera{-1.5f, 1.5f, 1, -1, 0.1f, 8};
    camera.position_.z_ = 4;
    const SceneView view{scene, camera};
    const auto device = Detail::MakeDevice(options);
    Detail::Compositor compositor{*device};
    const auto render = [&](bool prune, bool cast) {
        caster->frustum_culled_  = prune;
        emitter->frustum_culled_ = prune;
        mixed->frustum_culled_   = prune;
        caster->cast_shadow_     = cast;
        const auto& frame = compositor.Build(view, kRaster, 1, {0, 0, 0, 1}, {});
        const auto* pass  = WorldLightingPass(frame);
        if (!pass || !pass->shadows_ || !pass->transmission_start_) {
            throw std::runtime_error("The fixture needs a world emitter, shadow atlas and glass");
        }
        const auto cameraDraws = std::span{frame.draws_}.subspan(pass->first_, pass->count_);
        const auto hasPacket = [&](const Object3D* object) {
            return std::ranges::any_of(cameraDraws, [&](const Detail::Draw& draw) {
                return draw.object_ == object;
            });
        };
        if (hasPacket(caster.get()) == prune || hasPacket(emitter.get()) == prune ||
            frame.draws_[*pass->transmission_start_].object_ != glass.get()) {
            throw std::runtime_error("Pruning modified the wrong camera or refraction packet");
        }
        const auto visibleInstances = std::ranges::count_if(
            cameraDraws, [&](const Detail::Draw& draw) { return draw.object_ == mixed.get(); });
        const auto expected = prune ? kInstanceCount - kInstanceCount / 5 : kInstanceCount;
        if (static_cast<std::size_t>(visibleInstances) != expected) {
            throw std::runtime_error("Pruning lost a visible placement in a mixed instance run");
        }
        const auto& shadow = *pass->shadows_;
        const auto containsCaster = [&](const Object3D* object) {
            return std::ranges::any_of(shadow.casters_, [&](std::size_t index) {
                return frame.draws_[index].object_ == object;
            });
        };
        if (containsCaster(caster.get()) != cast || !containsCaster(visibleCaster.get())) {
            throw std::runtime_error("Pruning modified the light-space caster list");
        }
        auto image = device->Readback(frame);
        compositor.Finish(true);
        return image;
    };

    const auto reference = render(false, true);
    const auto pruned    = render(true, true);
    const auto unshadowed = render(true, false);
    if (pruned.pixels_ != reference.pixels_ || pruned.pixels_ == unshadowed.pixels_) {
        throw std::runtime_error("Camera pruning changed the image or removed an off-camera shadow");
    }
    // The emitter never enters the camera pass. Its updated material must still change GI.
    auto& lightMaterial = emitter->GetMaterial();
    lightMaterial.Standard()->emissive_ = {0.08f, 0.15f, 1, 1};
    lightMaterial.MarkNeedsUpdate();
    const auto changedLight = render(true, true);
    if (changedLight.pixels_ == pruned.pixels_) {
        throw std::runtime_error("A published off-camera emission change did not update GI");
    }
    std::cout << "GI camera culling preserved exact RGBA, changing world emitters, mixed "
                 "instances, shadows and transmission\n";
    return pruned;
}

}  // namespace XOS::Nerion::test
