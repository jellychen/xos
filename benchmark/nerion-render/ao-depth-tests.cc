/**
 * @file ao-depth-tests.cc
 * @brief Check forward depth encoding and camera clipping without a graphics device.
 */

#include "ao-depth-tests.h"
#include "../../components/nerion-render/adapter/draw.h"
#include "../../components/nerion-render/scene/morph-deltas.h"
#include "../../components/nerion-render/svm/forward/visibility-depth.h"

#include <glm/ext/matrix_clip_space.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace XOS::Nerion::Test {
namespace {

/**
 * @brief An odd viewport puts the center sample exactly on the optical axis.
 */
constexpr PixelSize kSize{65, 65};

/**
 * @brief Read depth in the byte order expected by the five forward shader implementations.
 * @param texture Camera map with top-down RGBA8 rows.
 * @param x Zero-based pixel column.
 * @param y Zero-based pixel row.
 * @param expected Positive camera depth in scene units or zero for empty space.
 * @throws std::runtime_error On a missing sample, nonfinite value or incorrect depth.
 */
void CheckDepth(const Texture& texture, unsigned x, unsigned y, float expected) {
    /*
     * Check the actual storage before reading. A format or size regression
     * should produce a diagnostic even if the selected pixel is out of range.
     */
    const auto& image = texture.GetImage();
    const auto& bytes = image.pixels_;
    if (image.size_ != kSize || bytes.size() != 4 * kSize.width_ * kSize.height_ ||
        x >= kSize.width_ || y >= kSize.height_) {
        throw std::runtime_error("Unexpected forward visibility depth extent or storage");
    }
    const auto offset = 4 * (y * kSize.width_ + x);
    const auto bits   = std::uint32_t{bytes[offset]} | (std::uint32_t{bytes[offset + 1]} << 8) |
                      (std::uint32_t{bytes[offset + 2]} << 16) |
                      (std::uint32_t{bytes[offset + 3]} << 24);
    const float actual = std::bit_cast<float>(bits);
    if (!(std::abs(actual - expected) < 1.e-4f)) {
        throw std::runtime_error(
            "Visibility depth at (" + std::to_string(x) + ", " + std::to_string(y) + ") was " +
            std::to_string(actual) + ", expected " + std::to_string(expected));
    }
}

/**
 * @brief Check a tilted triangle crossing both the near plane and the eye.
 * @param draws Mutable camera packets with a background sheet at depth four.
 * @param projection Symmetric perspective projection with a unit near distance.
 * @throws std::runtime_error If clipping or depth interpolation changes.
 */
void CheckNearClip(std::array<Detail::Draw, 2>& draws, const glm::mat4& projection) {
    /*
     * The triangle lies on depth = 1 - worldY/2. Its upper half is clipped,
     * and its center lies on the near plane. The lower sample distinguishes
     * affine orthographic depth from perspective reciprocal interpolation.
     */
    const glm::mat4 view{1};
    const auto      ortho  = glm::orthoRH_ZO(-2.f, 2.f, -2.f, 2.f, 1.f, 10.f);
    draws[0].geometry_     = std::make_shared<Geometry>(std::vector<Vertex>{
        {.position_ = {-2, -2, -2}}, {.position_ = {2, -2, -2}}, {.position_ = {0, 2, 0}}});
    const auto flat        = Detail::BuildVisibilityDepth(draws, view, ortho, kSize);
    const auto perspective = Detail::BuildVisibilityDepth(draws, view, projection, kSize);
    if (flat->Coordinates().scale_.x_ != -0.25f || flat->Coordinates().scale_.y_ != -0.25f) {
        throw std::runtime_error("Orthographic visibility projection lost its signed scale");
    }
    for (const auto* map : {flat.get(), perspective.get()}) {
        CheckDepth(*map, 32, 32, 1.f);
        CheckDepth(*map, 32, 16, 4.f);
    }
    CheckDepth(*flat, 32, 48, 1.f + 16.f / 32.5f);
    CheckDepth(*perspective, 32, 48, 1.f / (1.f - 8.f / 32.5f));
}

/**
 * @brief Exercise sparse shape keys, skinning, normal displacement and a cutout in sequence.
 * @param draws Camera packets with an unchanged rear plane four units from the camera.
 * @param projection Symmetric perspective projection.
 * @throws std::exception For pose construction failures or stale deformation and alpha inputs.
 */
void CheckAnimatedDepth(std::array<Detail::Draw, 2>& draws, const glm::mat4& projection) {
    /*
     * The shape key pushes the triangle back by half a unit. Its only joint
     * pushes another quarter. A normal displacement then offsets the shape.
     */
    const glm::mat4 view{1};
    auto            joint = view;
    joint[3].z            = -0.25f;
    SkinVertex skin{};
    skin.weights_[0] = 1;
    MorphTarget shape;
    shape.positions_.assign(3, Vec3{0, 0, -1});
    std::vector<Vertex> vertices{
        {.position_ = {-2, -2, -2}}, {.position_ = {2, -2, -2}}, {.position_ = {0, 2, -2}}};
    for (auto& vertex : vertices) {
        vertex.normal_ = {0, 0, 1};
    }
    auto& front     = draws[0];
    front.geometry_ = std::make_shared<Geometry>(
        std::move(vertices),
        std::vector<std::uint32_t>{},
        std::vector<SkinVertex>(3, skin),
        std::vector<MorphTarget>{shape});
    const std::array<float, 1> weights{0.5f};
    front.pose_ = Detail::DrawPose::Make({joint}, Detail::ActiveMorphs(*front.geometry_, weights));
    CheckDepth(*Detail::BuildVisibilityDepth(draws, view, projection, kSize), 32, 32, 2.75f);

    /*
     * Keep the pose fixed across material edits. An all-zero alpha map must
     * uncover the rear sheet instead of reusing the displaced foreground.
     */
    MeshStandardMaterial material;
    material.displacement_map_   = std::make_shared<Texture>(Image{
          {1, 1},
          {255, 255, 255, 255}
    });
    material.displacement_scale_ = 0.5f;
    front.material_              = Detail::DrawMaterial{material};
    CheckDepth(*Detail::BuildVisibilityDepth(draws, view, projection, kSize), 32, 32, 2.25f);
    material.alpha_test_ = 0.5f;
    material.alpha_map_  = std::make_shared<Texture>(Image{
         {1, 1},
         {255, 0, 255, 255}
    });
    front.material_      = Detail::DrawMaterial{material};
    CheckDepth(*Detail::BuildVisibilityDepth(draws, view, projection, kSize), 32, 32, 4.f);
}

}  // namespace

/**
 * @brief Verify camera depth ordering and invalidation for a pair of indexed sheets.
 * @throws std::exception On incorrect texture metadata, projection or depth coverage.
 */
void CheckVisibilityDepth() {
    /*
     * Both sheets share geometry. Their diagonal crosses the center sample
     * and the farther sheet is intentionally submitted last.
     */
    const glm::mat4 view{1};
    const auto      projection = glm::frustumRH_ZO(-1.f, 1.f, -1.f, 1.f, 1.f, 10.f);
    const auto      sheet      = std::make_shared<Geometry>(
        std::vector<Vertex>{
            {.position_ = {-4, -4, -2}},
            {.position_ = {4, -4, -2}},
            {.position_ = {4, 4, -2}},
            {.position_ = {-4, 4, -2}}},
        std::vector<std::uint32_t>{0, 1, 2, 0, 2, 3});
    std::array<Detail::Draw, 2> draws{};
    for (auto& draw : draws) {
        draw.geometry_ = sheet;
        draw.model_    = view;
    }
    draws[1].model_[3].z = -2;
    const auto initial   = Detail::BuildVisibilityDepth(draws, view, projection, kSize);
    constexpr TextureSampling kNearest{
        TextureSampling::Filter::NEAREST,
        TextureSampling::Filter::NEAREST,
        TextureSampling::Mipmap::NONE};
    if (initial->Sampling() != kNearest || initial->ColorSpace() != TextureColorSpace::LINEAR ||
        initial != Detail::BuildVisibilityDepth(draws, view, projection, kSize)) {
        throw std::runtime_error("Static visibility map lost nearest filtering or texture reuse");
    }
    for (unsigned i = 0; i < kSize.width_; ++i) {
        CheckDepth(*initial, i, kSize.height_ - 1 - i, 2.f);
    }

    /*
     * Global clipping leaves a genuinely empty half. Removing the plane and
     * selecting a single triangle must restore depth from the rear surface.
     */
    const std::array<ClippingPlane, 1> planes{{{{1, 0, 0}, 0}}};
    const auto clipped = Detail::BuildVisibilityDepth(draws, view, projection, kSize, planes);
    CheckDepth(*clipped, 0, 32, 0.f);
    CheckDepth(*clipped, 64, 32, 2.f);
    draws[0].range_ = {0, 3};
    const auto half = Detail::BuildVisibilityDepth(draws, view, projection, kSize);
    CheckDepth(*half, 12, 12, 4.f);
    CheckDepth(*half, 52, 52, 2.f);
    draws[0].model_[0][0] = -1;
    const auto mirrored   = Detail::BuildVisibilityDepth(draws, view, projection, kSize);
    CheckDepth(*mirrored, 12, 52, 2.f);
    CheckDepth(*mirrored, 52, 12, 4.f);

    /*
     * Flipping camera Y reverses row order. A shifted perspective frustum
     * must also preserve its asymmetric center after downsampling.
     */
    auto shifted = projection;
    shifted[1][1] *= -1;
    const auto flipped = Detail::BuildVisibilityDepth(draws, view, shifted, kSize);
    CheckDepth(*flipped, 12, 12, 2.f);
    CheckDepth(*flipped, 52, 52, 4.f);
    shifted[2][0]      = 0.25f;
    shifted[2][1]      = -0.5f;
    const auto  scaled = Detail::BuildVisibilityDepth(draws, view, shifted, {1920, 1080});
    const auto& uv     = scaled->Coordinates();
    if (scaled->GetImage().size_ != PixelSize{512, 288} || uv.scale_.x_ != 0.5f ||
        uv.scale_.y_ != 0.5f || uv.offset_.x_ != 0.375f || uv.offset_.y_ != 0.25f) {
        throw std::runtime_error("Unexpected camera projection in forward visibility texture");
    }

    /*
     * Restore the full draw before replacing its geometry with animated surfaces.
     */
    draws[0].range_ = {};
    draws[0].model_ = view;
    CheckNearClip(draws, projection);
    CheckAnimatedDepth(draws, projection);
}

}  // namespace XOS::Nerion::Test
