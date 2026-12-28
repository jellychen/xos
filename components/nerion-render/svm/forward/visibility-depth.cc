/**
 * @file visibility-depth.cc
 * @brief Project forward draw snapshots into a bounded linear-depth texture.
 */

#include "visibility-depth.h"
#include "../closure-set.h"
#include "../../adapter/draw.h"
#include "../../adapter/draw-material-pool.h"
#include "../../scene/image-sampler.h"
#include "../../scene/morph-deltas.h"

#include <glm/geometric.hpp>
#include <glm/matrix.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <limits>
#include <map>
#include <stdexcept>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Limit CPU fill cost and keep each camera plane within one MiB.
 */
constexpr int kMaximumExtent = 512;

/**
 * @brief Homogeneous position and unprojected attributes for one triangle corner.
 */
struct DepthVertex final {
    /**
     * @brief Projected position before perspective division and backend remapping.
     */
    glm::vec4 clip_;

    /**
     * @brief World-space XYZ for clipping, with positive view depth in W.
     */
    glm::vec4 world_;

    /**
     * @brief Texture coordinates for the base color and opacity masks.
     */
    glm::vec4 uv_;

    /**
     * @brief Linear vertex opacity before multiplying texture coverage.
     */
    float alpha_;

    /**
     * @brief Bit per violated frustum half-space for rejection before clipping.
     */
    unsigned outside_;

    /**
     * @brief Source vertex index for the draw-local transformed vertex cache.
     */
    unsigned index_;

    /**
     * @brief Smooth world normal before interpolation, zero for a flat triangle.
     */
    glm::vec3 normal_{};
};

/**
 * @brief Select surfaces that can hide geometry in the opaque camera pass.
 * @param draw Immutable packet after scene collection.
 * @return Whether its visible filled triangles should contribute depth.
 */
[[nodiscard]] bool WritesDepth(const Draw& draw) noexcept {
    if (!draw.geometry_ || draw.environment_background_ ||
        draw.geometry_->Topology() != PrimitiveTopology::TRIANGLES || draw.Wireframe() ||
        !draw.DepthWrite()) {
        return false;
    }

    /*
     * Keep depth-only masks, but exclude blended surfaces and volume boundaries.
     */
    const auto& material = draw.Material();
    const auto* standard = material.Standard();
    return !material.Transparent() && !material.Transmissive() &&
           !(standard && standard->volume_only_);
}

/**
 * @brief Resolve the alpha threshold in the combined texture and tint domain.
 * @param draw Camera draw with immutable opacity inputs.
 * @return Positive threshold for cutout draws, or zero for solid coverage.
 */
[[nodiscard]] float CoverageThreshold(const Draw& draw) noexcept {
    /*
     * A single depth value cannot carry multisample coverage. Use the median
     * sample for stochastic alpha while preserving explicit cutoffs.
     */
    const auto& material = draw.Material();
    const auto* surface  = material.Surface();
    const auto  cutoff   = surface                              ? surface->alpha_test_
                           : material.UnlitAlphaThreshold() > 0 ? material.unlit_.alpha_cutoff_
                                                                : 0.f;
    return std::max(cutoff, material.alpha_hash_ ? 0.5f : 0.f);
}

/**
 * @brief Select the authored texture coordinates for a depth-affecting map.
 * @param mesh Mesh after any morph evaluation.
 * @param index Vertex in the original attribute ordering.
 * @param texture Borrowed texture view or null for a missing mask.
 * @return Untransformed coordinates, or zero if the selected set is absent.
 */
[[nodiscard]] glm::vec2
VertexUv(const Geometry& mesh, unsigned index, const Texture* texture) noexcept {
    if (!texture) {
        return {};
    }

    /*
     * Additional channels are optional even on meshes with a primary UV.
     */
    const auto channel   = texture->Coordinates().channel_;
    const auto secondary = mesh.SecondaryUvs();
    if (channel && secondary.empty()) {
        return {};
    }
    const auto uv = channel ? secondary[index][channel - 1] : mesh.Vertices()[index].uv_;
    return {uv.x_, uv.y_};
}

/**
 * @brief Evaluate the signed homogeneous distance for a frustum clip.
 * @param p Projected position before dividing by W.
 * @param plane Zero-based plane, ordered left, right, bottom, top, near, far.
 * @return Nonnegative for points retained in the common zero-to-one clip volume.
 */
[[nodiscard]] float PlaneDistance(const glm::vec4& p, unsigned plane) noexcept {
    switch (plane) {
    case 0:  return p.w + p.x;
    case 1:  return p.w - p.x;
    case 2:  return p.w + p.y;
    case 3:  return p.w - p.y;
    case 4:  return p.z;
    default: return p.w - p.z;
    }
}

/**
 * @brief Apply displacement, skinning and the complete camera transform in vertex order.
 * @param draw Immutable world transform, palette and material settings.
 * @param mesh Geometry with any required normal and color morphs already folded in.
 * @param morphs Sparse position deltas when the pass does not need a full morph bake.
 * @param index Valid vertex offset in the geometry.
 * @param view Camera transform before projection.
 * @param projection Common zero-to-one projection.
 * @param masked Whether the fragment test needs interpolated opacity inputs.
 * @param normalMatrix Inverse transpose of the placement, null for AO alone.
 * @return Projected vertex ready for homogeneous clipping.
 */
[[nodiscard]] DepthVertex ProjectVertex(
    const Draw&           draw,
    const Geometry&       mesh,
    const PositionMorphs& morphs,
    unsigned              index,
    const glm::mat4&      view,
    const glm::mat4&      projection,
    bool                  masked,
    const glm::mat3*      normalMatrix) noexcept {
    /*
     * Displacement uses the morphed object-space normal before the joint palette.
     */
    const auto& vertex   = mesh.Vertices()[index];
    const auto& material = draw.Material();
    const auto* surface  = material.Surface();
    const auto  p        = vertex.position_;
    glm::vec4   local{p.x_, p.y_, p.z_, 1.f};
    for (const auto& [positions, weight] : morphs) {
        const auto delta = positions[index];
        local += glm::vec4{delta.x_, delta.y_, delta.z_, 0.f} * weight;
    }
    if (surface && surface->displacement_map_) {
        const auto      n = vertex.normal_;
        const glm::vec3 normal{n.x_, n.y_, n.z_};
        if (glm::dot(normal, normal) > 0) {
            const auto* map    = surface->displacement_map_.get();
            const auto  height = SampleMaterialTexture(*map, VertexUv(mesh, index, map)).r;
            const auto offset = height * surface->displacement_scale_ + surface->displacement_bias_;
            local += glm::vec4{glm::normalize(normal) * offset, 0.f};
        }
    }

    /*
     * Only skinned draws need a per-vertex matrix. Collection validates joint indices.
     */
    const auto sourceNormal = vertex.normal_;
    glm::vec3  direction{sourceNormal.x_, sourceNormal.y_, sourceNormal.z_};
    const auto palette = draw.Palette();
    if (!palette.empty() && !mesh.SkinVertices().empty()) {
        const auto& skin = mesh.SkinVertices()[index];
        glm::mat4   blend{0};
        for (unsigned joint = 0; joint < skin.weights_.size(); ++joint) {
            blend += palette[static_cast<unsigned>(skin.joints_[joint])] * skin.weights_[joint];
        }
        local = blend * local;
        if (normalMatrix) {
            direction = glm::mat3{blend} * direction;
        }
    }

    /*
     * Keep linear depth separately so an oblique or reversed near plane cannot
     * change the distance reconstructed by the forward shader.
     */
    const auto  world  = draw.model_ * local;
    const auto  camera = view * world;
    DepthVertex output{
        projection * camera, {glm::vec3{world}, -camera.z},
           {},
           1.f, 0, index
    };
    if (normalMatrix) {
        const auto  normal  = *normalMatrix * direction;
        const float squared = glm::dot(normal, normal);
        if (squared > 0 && std::isfinite(squared)) {
            output.normal_ = normal / std::sqrt(squared);
        }
    }
    for (unsigned plane = 0; plane < 6; ++plane) {
        if (PlaneDistance(output.clip_, plane) < 0) {
            output.outside_ |= 1u << plane;
        }
    }
    if (masked) {
        output.uv_ = {
            VertexUv(mesh, index, material.map_.get()),
            VertexUv(mesh, index, material.AlphaMap().get())};
        if (!draw.color_binding_ && !mesh.Colors().empty()) {
            output.alpha_ = mesh.Colors()[index].a_;
        }
    }
    return output;
}

/**
 * @brief Reject fragments outside the selected world-space half-spaces.
 * @param planes Global or local clipping equations.
 * @param world Perspective-correct fragment position.
 * @param intersection Require exclusion by every plane to reject the fragment.
 * @return Whether clipping removes the fragment.
 */
[[nodiscard]] bool RejectPoint(
    std::span<const ClippingPlane> planes,
    const glm::vec3&               world,
    bool                           intersection) noexcept {
    /*
     * Intersection clipping keeps the first accepted half-space. Ordinary
     * clipping rejects the first violated one. Empty lists keep all fragments.
     */
    for (const auto& plane : planes) {
        const auto n       = plane.normal_;
        const bool outside = glm::dot(glm::vec3{n.x_, n.y_, n.z_}, world) + plane.constant_ < 0;
        if (outside != intersection) {
            return outside;
        }
    }
    return intersection && !planes.empty();
}

/**
 * @brief Interpolate optional clipping and cutout inputs only after a successful depth test.
 * @param draw Source of coverage maps and local clipping mode.
 * @param planes Scene-wide clipping equations.
 * @param localPlanes Active material equations, empty when local clipping is disabled.
 * @param cutoff Threshold for combined material opacity.
 * @param a First clipped corner.
 * @param b Second clipped corner.
 * @param c Third clipped corner.
 * @param weights Perspective-correct barycentric weights.
 * @return Whether the fragment covers the current depth sample.
 */
[[nodiscard]] bool CoversSample(
    const Draw&                    draw,
    std::span<const ClippingPlane> planes,
    std::span<const ClippingPlane> localPlanes,
    float                          cutoff,
    const DepthVertex&             a,
    const DepthVertex&             b,
    const DepthVertex&             c,
    const glm::vec3&               weights) noexcept {
    /*
     * World clipping precedes both texture reads, including for alpha masks.
     */
    const auto& material = draw.Material();
    if (!planes.empty() || !localPlanes.empty()) {
        const glm::vec3 world{a.world_ * weights.x + b.world_ * weights.y + c.world_ * weights.z};
        if (RejectPoint(planes, world, false) ||
            RejectPoint(localPlanes, world, material.clipping_.clip_intersection_)) {
            return false;
        }
    }
    if (cutoff <= 0.f) {
        return true;
    }

    /*
     * Sample each texture in its own UV channel and apply its coordinate transform once.
     */
    const auto uv      = a.uv_ * weights.x + b.uv_ * weights.y + c.uv_ * weights.z;
    const auto opacity = a.alpha_ * weights.x + b.alpha_ * weights.y + c.alpha_ * weights.z;
    float      alpha   = opacity * material.Opacity() * material.color_.a_;
    if (material.map_) {
        alpha *= SampleMaterialTexture(*material.map_, glm::vec2{uv}).a;
    }
    if (const auto& map = material.AlphaMap()) {
        alpha *= SampleMaterialTexture(*map, {uv.z, uv.w}).g;
    }
    return alpha >= cutoff;
}

/**
 * @brief Clip one triangle to the camera volume without any per-face allocation.
 * @param input Original projected corners.
 * @param mask Union of the input corners' violated half-spaces.
 * @param emit Borrowed raster function called for each triangle of the clipped fan.
 */
template <typename Emit>
void ClipTriangle(
    const std::array<DepthVertex, 3>& input,
    unsigned                          mask,
    const Emit&                       emit) noexcept {
    /*
     * Each half-space can add at most one vertex to this convex polygon.
     * Alternate buffers so intersection points do not overwrite pending edges.
     */
    std::array<DepthVertex, 9> buffers[2];
    auto*                      source      = buffers[0].data();
    auto*                      destination = buffers[1].data();
    std::copy(input.begin(), input.end(), source);
    auto count = input.size();
    for (unsigned plane = 0; plane < 6; ++plane) {
        if (!(mask & (1u << plane))) {
            continue;
        }

        /*
         * Strict sign changes avoid duplicating endpoints on a clip plane.
         * Interpolate attributes in the same homogeneous edge parameter.
         */
        std::size_t written  = 0;
        const auto* previous = &source[count - 1];
        float       from     = PlaneDistance(previous->clip_, plane);
        for (std::size_t i = 0; i < count; ++i) {
            const auto& next = source[i];
            const float to   = PlaneDistance(next.clip_, plane);
            if ((from < 0 && to > 0) || (from > 0 && to < 0)) {
                const float t          = from / (from - to);
                destination[written++] = {
                    glm::mix(previous->clip_, next.clip_, t),
                    glm::mix(previous->world_, next.world_, t),
                    glm::mix(previous->uv_, next.uv_, t),
                    glm::mix(previous->alpha_, next.alpha_, t),
                    0,
                    0,
                    glm::mix(previous->normal_, next.normal_, t)};
            }
            if (to >= 0) {
                destination[written++] = next;
            }
            previous = &next;
            from     = to;
        }
        if (written < 3) {
            return;
        }
        std::swap(source, destination);
        count = written;
    }
    for (std::size_t i = 2; i < count; ++i) {
        emit(source[0], source[i - 1], source[i]);
    }
}

/**
 * @brief Pack a world direction into two little-endian octahedral UNORM16 coordinates.
 * @param normal Interpolated world normal, which can be zero at a degenerate vertex.
 * @return Encoded unit direction, falling back to the positive Z pole.
 */
[[nodiscard]] std::uint32_t EncodeSurfaceNormal(glm::vec3 normal) noexcept {
    const auto extent = glm::dot(glm::abs(normal), glm::vec3{1.f});
    if (!(extent > 0) || !std::isfinite(extent)) {
        return 0x80008000u;
    }
    glm::vec2 xy = glm::vec2{normal} / extent;
    if (normal.z < 0) {
        xy = {
            (1.f - std::abs(xy.y)) * (xy.x < 0 ? -1.f : 1.f),
            (1.f - std::abs(xy.x)) * (xy.y < 0 ? -1.f : 1.f)};
    }
    const auto encoded = glm::uvec2{glm::clamp(xy * 0.5f + 0.5f, 0.f, 1.f) * 65535.f + 0.5f};
    return encoded.x | (encoded.y << 16);
}

/**
 * @brief Rasterize one camera draw into a shared positive linear depth buffer.
 * @param depth Top-down depth storage initialized to zero for uncovered pixels.
 * @param attributes Optional placement IDs followed by octahedral normal words.
 * @param placement One-based object instance index for this pass.
 * @param size Reduced viewport dimensions.
 * @param draw Opaque filled triangle range.
 * @param view World-to-camera transform.
 * @param projection Camera projection without viewport adjustment.
 * @param planes World-space scene clipping equations.
 * @param localClipping Enable material half-spaces.
 * @throws std::runtime_error If the requested morph pose cannot be evaluated.
 */
void RasterizeDraw(
    std::span<float>               depth,
    std::span<std::uint32_t>       attributes,
    std::uint32_t                  placement,
    PixelSize                      size,
    const Draw&                    draw,
    const glm::mat4&               view,
    const glm::mat4&               projection,
    std::span<const ClippingPlane> planes,
    bool                           localClipping) {
    /*
     * A depth-only pose needs neither a full geometry copy nor a bounds update.
     * Bake the complete pose only when displacement needs morphed normals or
     * a cutout uses morphed vertex alpha. Both paths preserve the skin stream.
     */
    const auto  cutoff  = CoverageThreshold(draw);
    const auto* surface = draw.Material().Surface();
    const bool  needsBake =
        !draw.Morph().empty() && (!attributes.empty() || (surface && surface->displacement_map_) ||
                                  (cutoff > 0 && HasMorphColor(draw.Morph())));
    const auto baked = needsBake ? BakeMeshMorph(*draw.geometry_, draw.Morph(), true) : nullptr;
    if (needsBake && !baked) {
        throw std::runtime_error("Cannot resolve the camera depth morph pose");
    }
    const auto& mesh = baked ? *baked : *draw.geometry_;
    const auto  morphs =
        baked || draw.Morph().empty() ? PositionMorphs{} : DecodePositionMorphs(mesh, draw.Morph());
    const auto indices = mesh.Indices();
    const auto range   = draw.NativeRange();
    const auto end     = std::min<std::size_t>(
        std::size_t{range.first_} + range.count_,
        indices.empty() ? mesh.Vertices().size() : indices.size());

    /*
     * A top-down target reverses the usual counterclockwise winding. A mirror
     * in either the model transform or projection changes the facing again.
     */
    const glm::vec2 half{0.5f * size.width_, 0.5f * size.height_};
    const glm::vec2 scale{half.x, -half.y};
    const bool      perspective = projection[2][3] != 0;
    const bool      mirrored =
        (glm::determinant(glm::mat3{draw.model_}) < 0) != (projection[0][0] * projection[1][1] < 0);
    const auto side = draw.RasterSide();
    const auto localPlanes =
        localClipping ? draw.Material().clipping_.Planes() : std::span<const ClippingPlane>{};
    const bool coverage = cutoff > 0 || !planes.empty() || !localPlanes.empty();

    /*
     * Only live material rays request normals. Singular placements can
     * still expose a nondegenerate face after collapsing one axis.
     */
    const glm::mat3 linear{draw.model_};
    const auto      normalMatrix = !attributes.empty() && glm::determinant(linear) != 0
                                       ? glm::transpose(glm::inverse(linear))
                                       : glm::mat3{0.f};
    const auto*     transform    = attributes.empty() ? nullptr : &normalMatrix;

    /*
     * Rasterize the fully contained fast path and each clipped fan with the
     * same center and edge rule. The bound prevents divisions through the eye.
     */
    const auto raster =
        [&](const DepthVertex& a, const DepthVertex& b, const DepthVertex& c) noexcept {
            if (!(a.clip_.w > 0 && b.clip_.w > 0 && c.clip_.w > 0)) {
                return;
            }
            const glm::vec3 inverseW{1.f / a.clip_.w, 1.f / b.clip_.w, 1.f / c.clip_.w};
            const auto      p     = half + scale * glm::vec2{a.clip_} * inverseW.x;
            const auto      q     = half + scale * glm::vec2{b.clip_} * inverseW.y;
            const auto      r     = half + scale * glm::vec2{c.clip_} * inverseW.z;
            const float     area  = (q.x - p.x) * (r.y - p.y) - (q.y - p.y) * (r.x - p.x);
            const bool      front = (area < 0) != mirrored;
            if (!std::isfinite(area) || area == 0 || (side == MaterialSide::FRONT && !front) ||
                (side == MaterialSide::BACK && front)) {
                return;
            }

            /*
             * Store edge gradients in pixel units. Re-evaluate from the origin
             * at each row to avoid accumulating drift across long, shallow edges.
             */
            const auto low     = glm::min(p, glm::min(q, r)) - 0.5f;
            const auto high    = glm::max(p, glm::max(q, r)) - 0.5f;
            const int  left    = std::max(0, static_cast<int>(std::ceil(low.x)));
            const int  right   = std::min(size.width_ - 1, static_cast<int>(std::floor(high.x)));
            const int  top     = std::max(0, static_cast<int>(std::ceil(low.y)));
            const int  bottom  = std::min(size.height_ - 1, static_cast<int>(std::floor(high.y)));
            const glm::vec3 dx = glm::vec3{q.y - r.y, r.y - p.y, p.y - q.y} / area;
            const glm::vec3 dy = glm::vec3{r.x - q.x, p.x - r.x, q.x - p.x} / area;
            const glm::vec3 z{a.world_.w, b.world_.w, c.world_.w};
            /*
             * Keep the frontmost geometric normal for flat faces. A mirrored
             * placement changes winding independently of the authored normal.
             */
            const auto face =
                attributes.empty()
                    ? glm::vec3{}
                    : glm::cross(glm::vec3{b.world_ - a.world_}, glm::vec3{c.world_ - a.world_}) *
                          (((area < 0) != (projection[0][0] * projection[1][1] < 0)) ? 1.f : -1.f);
            const bool smooth =
                a.normal_ != glm::vec3{} || b.normal_ != glm::vec3{} || c.normal_ != glm::vec3{};
            const auto flat = !attributes.empty() && !smooth ? EncodeSurfaceNormal(face) : 0u;
            for (int y = top; y <= bottom; ++y) {
                const auto row = glm::vec3{1, 0, 0} + dy * (y + 0.5f - p.y);
                for (int x = left; x <= right; ++x) {
                    const auto bary = row + dx * (x + 0.5f - p.x);
                    if (glm::any(glm::lessThan(bary, glm::vec3{-1.e-6f}))) {
                        continue;
                    }

                    /*
                     * Perspective W equals positive camera depth. Its reciprocal
                     * is affine in screen space. Orthographic Z is already affine.
                     */
                    const float distance =
                        perspective ? 1.f / glm::dot(bary, inverseW) : glm::dot(bary, z);
                    const auto offset  = std::size_t(y) * size.width_ + x;
                    auto&      nearest = depth[offset];
                    if (!(distance > 0) || !std::isfinite(distance) ||
                        (nearest > 0 && distance >= nearest)) {
                        continue;
                    }
                    if (coverage && !CoversSample(
                                        draw,
                                        planes,
                                        localPlanes,
                                        cutoff,
                                        a,
                                        b,
                                        c,
                                        perspective ? bary * inverseW * distance : bary)) {
                        continue;
                    }
                    nearest = distance;
                    if (!attributes.empty()) {
                        attributes[offset] = placement;
                        auto& word         = attributes[depth.size() + offset];
                        if (smooth) {
                            const auto weights = perspective ? bary * inverseW * distance : bary;
                            const auto normal  = a.normal_ * weights.x + b.normal_ * weights.y +
                                                c.normal_ * weights.z;
                            word = EncodeSurfaceNormal(front ? normal : -normal);
                        } else {
                            word = flat;
                        }
                    }
                }
            }
        };

    /*
     * Cache a bounded working set of transformed indexed vertices, including
     * skinning and displacement. Copy corners before a later index can evict
     * a slot. Non-indexed geometry visits each submitted vertex exactly once.
     */
    std::array<DepthVertex, 256> cache;
    if (!indices.empty()) {
        for (auto& entry : cache) {
            entry.index_ = std::numeric_limits<unsigned>::max();
        }
    }
    for (auto i = std::size_t{range.first_}; i + 2 < end; i += 3) {
        std::array<DepthVertex, 3> triangle;
        for (unsigned k = 0; k < 3; ++k) {
            if (indices.empty()) {
                triangle[k] = ProjectVertex(
                    draw,
                    mesh,
                    morphs,
                    static_cast<unsigned>(i + k),
                    view,
                    projection,
                    cutoff > 0,
                    transform);
            } else {
                const auto index = indices[i + k];
                auto&      entry = cache[index % cache.size()];
                if (entry.index_ != index) {
                    entry = ProjectVertex(
                        draw, mesh, morphs, index, view, projection, cutoff > 0, transform);
                }
                triangle[k] = entry;
            }
        }

        /*
         * A shared outside bit rejects the entire face. Only triangles that
         * actually straddle a frustum boundary require polygon clipping.
         */
        const auto& [a, b, c] = triangle;
        if (a.outside_ & b.outside_ & c.outside_) {
            continue;
        }
        if (const auto mask = a.outside_ | b.outside_ | c.outside_) {
            ClipTriangle(triangle, mask, raster);
        } else {
            raster(a, b, c);
        }
    }
}

/**
 * @brief Own one reusable camera texture per recording thread without retaining scene geometry.
 */
class VisibilityCache final {
public:

    /**
     * @brief Match the previous depth pass against the current immutable draws.
     * @param draws Camera collection including packets that never write depth.
     * @param view World-to-camera matrix.
     * @param projection Unadjusted camera projection.
     * @param size Reduced target dimensions.
     * @param rays Optional receiver for a cached three-plane texture.
     * @return Cached texture on an exact match, or null when rasterization is required.
     */
    [[nodiscard]] std::shared_ptr<const Texture> Lookup(
        std::span<const Draw>           draws,
        const glm::mat4&                view,
        const glm::mat4&                projection,
        PixelSize                       size,
        std::shared_ptr<const Texture>* rays) const noexcept {
        if (!texture_ || (rays && !rays_) || view != view_ || projection != projection_ ||
            size != size_) {
            return {};
        }

        /*
         * The weak lock protects against address reuse after replacing a mesh.
         * Shading-only edits do not affect this list of depth inputs.
         */
        std::size_t index = 0;
        for (const auto& draw : draws) {
            if (!WritesDepth(draw)) {
                continue;
            }
            if (index == keys_.size() || !IsStatic(draw)) {
                return {};
            }
            const auto& [geometry, model, range, side, object, instance] = keys_[index++];
            if (geometry.lock() != draw.geometry_ || model != draw.model_ ||
                range != draw.NativeRange() || side != draw.RasterSide() ||
                (rays && (draw.sort_id_ != object || draw.object_instance_ != instance))) {
                return {};
            }
        }
        if (index != keys_.size()) {
            return {};
        }
        if (rays) {
            *rays = rays_;
        }
        return texture_;
    }

    /**
     * @brief Publish a completed map only when all depth inputs can be compared exactly.
     * @param draws Immutable camera packet range.
     * @param view World-to-camera matrix.
     * @param projection Unadjusted camera projection.
     * @param size Reduced target dimensions.
     * @param texture Completed camera texture shared with the current recording.
     * @param rays Optional complete camera surface data, null when only depth was needed.
     */
    void Store(
        std::span<const Draw>                 draws,
        const glm::mat4&                      view,
        const glm::mat4&                      projection,
        PixelSize                             size,
        const std::shared_ptr<const Texture>& texture,
        const std::shared_ptr<const Texture>& rays) {
        /*
         * Invalidate the old entry before growing its key array so an allocation
         * failure cannot expose a partially updated key with a stale texture.
         */
        texture_.reset();
        rays_.reset();
        keys_.clear();
        for (const auto& draw : draws) {
            if (!WritesDepth(draw)) {
                continue;
            }
            if (!IsStatic(draw)) {
                keys_.clear();
                return;
            }
            keys_.emplace_back(
                draw.geometry_,
                draw.model_,
                draw.NativeRange(),
                draw.RasterSide(),
                draw.sort_id_,
                draw.object_instance_);
        }
        view_       = view;
        projection_ = projection;
        size_       = size;
        texture_    = texture;
        rays_       = rays;
    }

private:

    /**
     * @brief Check that the opaque range has no per-vertex or per-pixel overrides.
     * @param draw Candidate surface that writes camera depth.
     * @return Whether immutable geometry and its rigid placement determine coverage.
     */
    [[nodiscard]] static bool IsStatic(const Draw& draw) noexcept {
        const auto* surface = draw.Material().Surface();
        return draw.Morph().empty() && draw.Palette().empty() &&
               !(surface && surface->displacement_map_) && CoverageThreshold(draw) == 0;
    }

    /**
     * @brief Geometry, transform, range, culling, object and instance in draw order.
     */
    std::vector<std::tuple<
        std::weak_ptr<const Geometry>,
        glm::mat4,
        DrawRange,
        MaterialSide,
        std::uint64_t,
        std::size_t>>
        keys_;

    /**
     * @brief World-to-camera transform of the cached frame.
     */
    glm::mat4 view_{1};

    /**
     * @brief Camera projection including off-center shifts and oblique clipping.
     */
    glm::mat4 projection_{1};

    /**
     * @brief Pixel dimensions of the retained depth level.
     */
    PixelSize size_;

    /**
     * @brief Last complete immutable image or null for an invalid entry.
     */
    std::shared_ptr<const Texture> texture_;

    /**
     * @brief Optional placement and normal planes captured alongside the same depth.
     */
    std::shared_ptr<const Texture> rays_;
};

/**
 * @brief Encode positive view depth without a color conversion or mip filtering.
 * @param depth Linear depths, using zero for background.
 * @param size Dimensions of the top-down depth buffer.
 * @param projection Projection used to locate the current shading point in this map.
 * @param attributes Optional placement and normal planes, contiguous in that order.
 * @return Shared texture view with signed camera scale and center in the UV transform.
 */
[[nodiscard]] std::shared_ptr<const Texture> EncodeDepth(
    std::span<const float>         depth,
    PixelSize                      size,
    const glm::mat4&               projection,
    std::span<const std::uint32_t> attributes = {}) {
    /*
     * GPU samplers recover the little-endian float bits from four UNORM bytes.
     * Native little-endian hosts can copy each row without per-pixel conversion.
     */
    static_assert(sizeof(float) == 4 && std::numeric_limits<float>::is_iec559);
    if (!attributes.empty()) {
        size.height_ *= 3;
    }
    Image image{size, std::vector<std::uint8_t>(depth.size_bytes() + attributes.size_bytes())};
    if constexpr (std::endian::native == std::endian::little) {
        std::memcpy(image.pixels_.data(), depth.data(), depth.size_bytes());
        if (!attributes.empty()) {
            std::memcpy(
                image.pixels_.data() + depth.size_bytes(),
                attributes.data(),
                attributes.size_bytes());
        }
    } else {
        for (std::size_t i = 0; i < depth.size() + attributes.size(); ++i) {
            const auto bits = i < depth.size() ? std::bit_cast<std::uint32_t>(depth[i])
                                               : attributes[i - depth.size()];
            for (unsigned byte = 0; byte < 4; ++byte) {
                image.pixels_[4 * i + byte] = static_cast<std::uint8_t>(bits >> (8 * byte));
            }
        }
    }

    /*
     * GLM matrices are column-major. Perspective centers come from the Z
     * column divided by -Z, while orthographic centers use translation.
     * The sign of horizontal scale encodes projection type for shader readers.
     */
    const bool               parallel = projection[2][3] == 0;
    const auto               center   = parallel ? projection[3] : -projection[2];
    const TextureCoordinates coordinates{
        .offset_ = {                     0.5f * (1.f + center.x),  0.5f * (1.f - center.y)},
        .scale_  = {(parallel ? -0.5f : 0.5f) * projection[0][0], -0.5f * projection[1][1]}
    };
    constexpr TextureSampling kSampling{
        TextureSampling::Filter::NEAREST,
        TextureSampling::Filter::NEAREST,
        TextureSampling::Mipmap::NONE};
    const auto texture =
        std::make_shared<Texture>(std::move(image), TextureColorSpace::LINEAR, kSampling);
    return Texture::WithCoordinates(texture, coordinates);
}

}  // namespace

/**
 * @brief Resolve a bounded depth map on demand for forward visibility nodes.
 * @param draws Immutable camera packets before backend viewport adjustment.
 * @param view World-to-camera matrix.
 * @param projection Camera projection in the common clip volume.
 * @param size Original viewport dimensions in pixels.
 * @param planes Global clipping planes borrowed during rasterization.
 * @param localClipping Enable clipping from the individual materials.
 * @param rays Optional three-plane output for camera-space material rays.
 * @return Shared immutable nearest-sampled depth map, independent of the draw lifetimes.
 * @throws std::invalid_argument For a nonpositive viewport dimension.
 * @throws std::runtime_error When a required morph pose cannot be evaluated.
 */
std::shared_ptr<const Texture> BuildVisibilityDepth(
    std::span<const Draw>           draws,
    const glm::mat4&                view,
    const glm::mat4&                projection,
    PixelSize                       size,
    std::span<const ClippingPlane>  planes,
    bool                            localClipping,
    std::shared_ptr<const Texture>* rays) {
    if (size.width_ <= 0 || size.height_ <= 0) {
        throw std::invalid_argument("Camera depth requires a positive viewport");
    }

    /*
     * Do not supersample small views. Round each dimension independently to
     * preserve the original aspect ratio as closely as a texel grid permits.
     */
    const auto scale = std::min(1.0, double(kMaximumExtent) / std::max(size.width_, size.height_));
    const PixelSize extent{
        std::max(1, int(std::round(size.width_ * scale))),
        std::max(1, int(std::round(size.height_ * scale)))};

    /*
     * Plane equations are dynamic state. Keep them out of the static scene
     * cache so an animated clip plane can never reuse a previous depth mask.
     */
    thread_local VisibilityCache cache;
    const bool                   cacheable = planes.empty() && !localClipping;
    if (cacheable) {
        if (auto previous = cache.Lookup(draws, view, projection, extent, rays)) {
            return previous;
        }
    }

    /*
     * The caller requests this pass only for graphs with live visibility reads.
     * Rasterize in draw order into a zero-cleared top-down depth surface.
     */
    std::vector<float> depth(std::size_t(extent.width_) * extent.height_);
    /*
     * Use one ID per placement across all material groups. Zero denotes
     * background and is never reused as an object ID in the same view.
     */
    std::vector<std::uint32_t> attributes(rays ? depth.size() * 2 : 0);
    std::map<std::pair<std::uint64_t, std::size_t>, std::uint32_t> placements;
    for (const auto& draw : draws) {
        if (WritesDepth(draw)) {
            std::uint32_t id = 0;
            if (rays) {
                const auto key = std::pair{draw.sort_id_, draw.object_instance_};
                id = placements.try_emplace(key, static_cast<std::uint32_t>(placements.size() + 1))
                         .first->second;
            }
            RasterizeDraw(
                depth, attributes, id, extent, draw, view, projection, planes, localClipping);
        }
    }
    auto texture = EncodeDepth(depth, extent, projection);
    if (rays) {
        *rays = EncodeDepth(depth, extent, projection, attributes);
    }
    if (cacheable) {
        cache.Store(draws, view, projection, extent, texture, rays ? *rays : nullptr);
    }
    return texture;
}

/**
 * @brief Reuse immutable program images while the camera and material stay unchanged.
 * @param draws Visible packets in this camera pass.
 * @param depth Camera depth shared across the surface graph bindings.
 * @param rays Camera depth and surface data, null for ordinary AO.
 * @param materials Allocator for the current recording.
 * @throws std::bad_alloc When a material or a new map entry cannot be allocated.
 */
void BindVisibilityDepth(
    std::span<Draw>                       draws,
    const std::shared_ptr<const Texture>& depth,
    const std::shared_ptr<const Texture>& rays,
    DrawMaterialPool&                     materials) {
    /*
     * Keep at most one pass per recording thread. Weak ownership distinguishes
     * recycled pool addresses without retaining the original authored graph.
     * Replacing either the program or the depth texture invalidates the pair.
     */
    using Programs = std::
        map<std::weak_ptr<const ClosureSet>, std::shared_ptr<const ClosureSet>, std::owner_less<>>;
    thread_local Programs                                 previous;
    Programs                                              current;
    std::unordered_map<const MeshMaterial*, DrawMaterial> bindings;
    for (auto& draw : draws) {
        const auto& source  = draw.Material();
        const auto* surface = source.Standard();
        if (!surface || !surface->closures_ ||
            (surface->closures_->depth_slot_ == std::dynamic_extent &&
             surface->closures_->raycast_slot_ == std::dynamic_extent)) {
            continue;
        }
        auto [it, fresh] = bindings.try_emplace(&source);
        if (fresh) {
            const auto& graph   = surface->closures_;
            auto&       program = current[graph];
            if (!program) {
                const auto found   = previous.find(graph);
                const auto matches = [&](std::size_t                           slot,
                                         const std::shared_ptr<const Texture>& view) {
                    return slot == std::dynamic_extent || found->second->masks_.at(slot) == view;
                };
                program = found != previous.end() && matches(graph->depth_slot_, depth) &&
                                  matches(graph->raycast_slot_, rays)
                              ? found->second
                              : graph->WithDepth(depth, rays);
            }
            it->second = materials.Store(
                source, [&](MeshMaterial& snapshot) { snapshot.Standard()->closures_ = program; });
        }
        draw.material_ = it->second;
    }
    previous.swap(current);
}

}  // namespace XOS::Nerion::Detail
