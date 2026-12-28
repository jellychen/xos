/**
 * @file trace-scene.cc
 * @brief Capture Nerion draw packets and prepare triangle queries in world space.
 */

#include "trace-scene.h"
#include "trace-exception.h"
#include "trace-hit.h"
#include "trace-texture.h"

#include "../adapter/morph-deltas.h"
#include "../renderable/reflector.h"
#include "../scene/ibl/rotation.h"
#include "../scene/ibl/specular-integration.h"
#include "../scene/lod-history.h"
#include "../scene/transforms.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Decode Nerion's two integrated Schlick coefficients for unit reflectance.
 * @return Row-major directional energy and its hemispherical average for each roughness.
 */
const TraceGgxTable& GgxEnergy() {
    static const auto table = [] {
        TraceGgxTable result{};
        const auto&   pixels = SpecularIntegration()->GetImage().pixels_;
        for (unsigned row = 0; row < 16; ++row) {
            const float weight = (2 * row + 1) / 256.0f;
            for (unsigned column = 0; column < 16; ++column) {
                const auto i   = (row * 16 + column) * 4;
                const auto sum = (pixels[i] + pixels[i + 2]) * 255 + pixels[i + 1] + pixels[i + 3];
                const auto energy                        = std::clamp(sum / 65025.0f, 1e-6f, 1.0f);
                result[row * 4 + column / 4][column % 4] = energy;
                result[64 + column / 4][column % 4] += energy * weight;
            }
        }
        return result;
    }();
    return table;
}

/**
 * @brief Convert Nerion's authored vector to the renderer's math format.
 * @param value World vector or local vertex attribute.
 * @return Three packed components.
 */
glm::vec3 ToTraceVector(Vec3 value) noexcept {
    return {value.x_, value.y_, value.z_};
}

/**
 * @brief Blend the captured joint matrices for one vertex.
 * @param draw Draw owning the live pose snapshot and world transform.
 * @param skin Skin weights for the selected vertex, or null for rigid geometry.
 * @return Deformed local-to-world matrix.
 */
Matrix TraceVertexModel(const Draw& draw, const SkinVertex* skin) {
    const auto palette = draw.Palette();
    if (!skin || palette.empty()) {
        return draw.model_;
    }
    Matrix deformation{0};
    for (unsigned i = 0; i < skin->weights_.size(); ++i) {
        deformation += palette[static_cast<unsigned>(skin->joints_[i])] * skin->weights_[i];
    }
    return draw.model_ * deformation;
}

/**
 * @brief Append one mesh draw's triangle range and the attributes it references.
 * @param scene Worker-owned geometry buffers and draw packets.
 * @param drawIndex Stable index into the captured draw packets.
 * @param positions Reusable world-space position scratch for the current draw.
 * @param stop Cancellation token checked during large geometry uploads.
 */
void AppendTraceTriangles(
    TraceScene&             scene,
    std::uint32_t           drawIndex,
    std::vector<glm::vec4>& positions,
    TraceStopToken          stop) {
    const auto& draw   = scene.draws_[drawIndex];
    const auto& source = *draw.geometry_;
    if (source.Topology() != PrimitiveTopology::TRIANGLES || draw.Wireframe() ||
        !draw.Material().color_write_) {
        return;
    }
    const auto baked = BakeMeshMorph(source, draw.Morph(), true);
    if (!baked && !draw.Morph().empty()) {
        throw std::runtime_error("Could not prepare a captured morph pose for path tracing");
    }
    const auto& geometry  = baked ? *baked : source;
    const auto  vertices  = geometry.Vertices();
    const auto  indices   = geometry.Indices();
    const auto  colors    = geometry.Colors();
    const auto  secondary = geometry.SecondaryUvs();
    const auto  skin      = geometry.SkinVertices();
    const auto  range     = draw.NativeRange();
    const auto  first     = scene.vertices_.size();
    if (vertices.size() > TraceHit::miss_ - first) {
        throw std::length_error("Trace geometry exceeds the vertex index range");
    }

    // Rigid meshes share their normal matrix across the entire draw. Only skinning varies it.
    const glm::mat3 rigidAxes{draw.model_};
    const auto      determinant = glm::determinant(rigidAxes);
    const bool      mirrored    = determinant < 0;
    const bool      skinned     = !skin.empty() && !draw.Palette().empty();
    const auto  rigidNormal = determinant != 0 ? glm::inverseTranspose(rigidAxes) : glm::mat3{0};
    const auto* surface     = draw.Material().Surface();
    positions.resize(vertices.size());
    scene.vertices_.resize(first + vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if ((i & 1023u) == 0 && stop.stop_requested()) {
            return;
        }
        const auto& vertex = vertices[i];
        const auto  model  = skinned ? TraceVertexModel(draw, &skin[i]) : draw.model_;
        const auto  axes   = skinned ? glm::mat3{model} : rigidAxes;
        const auto  normalTransform =
            skinned ? (glm::determinant(axes) != 0 ? glm::inverseTranspose(axes) : glm::mat3{0})
                     : rigidNormal;
        auto& output         = scene.vertices_[first + i];
        output.normal_       = normalTransform * ToTraceVector(vertex.normal_);
        output.tangent_      = axes * ToTraceVector(vertex.tangent_);
        output.tangent_sign_ = mirrored ? -vertex.tangent_sign_ : vertex.tangent_sign_;
        output.uv_[0]        = {vertex.uv_.x_, vertex.uv_.y_};
        if (!secondary.empty()) {
            for (unsigned channel = 0; channel < secondary[i].size(); ++channel) {
                const auto uv           = secondary[i][channel];
                output.uv_[channel + 1] = {uv.x_, uv.y_};
            }
        }
        if (!colors.empty()) {
            const auto color = colors[i];
            output.color_    = {color.r_, color.g_, color.b_, color.a_};
        }
        auto point = ToTraceVector(vertex.position_);
        if (surface && surface->displacement_map_) {
            const auto& map    = *surface->displacement_map_;
            const auto  uv     = output.uv_[map.Coordinates().channel_];
            const auto  amount = SampleTraceTexture(map, uv).r * surface->displacement_scale_ +
                                surface->displacement_bias_;
            const auto normal = ToTraceVector(vertex.normal_);
            if (glm::dot(normal, normal) > 0) {
                point += glm::normalize(normal) * amount;
            }
        }
        positions[i] = model * glm::vec4{point, 1};
    }

    // Preserve primitive order so native hits and software leaves use the same shading indices.
    const auto end = static_cast<std::size_t>(range.first_) + range.count_;
    for (std::size_t i = range.first_; i + 2 < end; i += 3) {
        if ((i & 1023u) < 3 && stop.stop_requested()) {
            return;
        }
        TracePrimitive primitive{};
        TraceFace      face{{}, drawIndex, {}};
        for (unsigned corner = 0; corner < 3; ++corner) {
            const auto index             = indices.empty() ? i + corner : indices[i + corner];
            primitive.positions_[corner] = positions[index];
            face.vertices_[corner]       = static_cast<std::uint32_t>(first + index);
        }
        const auto a      = glm::vec3{primitive.positions_[0]};
        const auto b      = glm::vec3{primitive.positions_[1]};
        const auto c      = glm::vec3{primitive.positions_[2]};
        const auto cross  = glm::cross(b - a, c - a);
        const auto length = glm::length(cross);
        if (!(length > 0 && std::isfinite(length))) {
            continue;
        }
        if (scene.primitives_.size() >= TraceHit::miss_ / 2) {
            throw std::length_error("Trace scene exceeds the primitive index range");
        }
        face.normal_ = cross * ((mirrored ? -1.0f : 1.0f) / length);
        scene.primitives_.push_back(primitive);
        scene.faces_.push_back(face);
    }
}

}  // namespace

/**
 * @brief Freeze the scene's selected material, geometry revision and pose packets.
 * @param scene Source scene borrowed during capture.
 * @param camera Camera borrowed during capture.
 * @param options Output dimensions for aspect and LOD selection.
 * @return An owned snapshot independent of further scene edits.
 */
TraceScene
CaptureTraceScene(const Scene& scene, const Camera& camera, const TraceOptions& options) {
    const auto size   = options.size_;
    const auto aspect = static_cast<float>(size.width_) / static_cast<float>(size.height_);
    TraceScene captured;
    const auto pose   = camera.Pose();
    captured.eye_     = ToTraceVector(pose.eye_);
    captured.forward_ = glm::normalize(ToTraceVector(pose.forward_));
    captured.right_   = glm::normalize(glm::cross(captured.forward_, ToTraceVector(pose.up_)));
    captured.up_      = glm::cross(captured.right_, captured.forward_);
    captured.bounds_  = camera.Bounds(aspect);
    const auto eye    = captured.eye_;
    const auto [left, right, bottom, top] = captured.bounds_;
    if (!std::isfinite(glm::dot(captured.forward_, captured.forward_)) ||
        !std::isfinite(glm::dot(captured.right_, captured.right_)) || !std::isfinite(eye.x) ||
        !std::isfinite(eye.y) || !std::isfinite(eye.z) || !(right > left && top > bottom) ||
        !std::isfinite(right - left) || !std::isfinite(top - bottom)) {
        throw std::invalid_argument("Invalid path tracing camera pose or projection");
    }
    captured.near_          = camera.NearPlane();
    captured.far_           = camera.FarPlane();
    captured.orthographic_  = camera.IsOrthographic();
    captured.filter_glossy_ = options.filter_glossy_;
    const auto planes       = scene.ClippingPlanes();
    captured.planes_.assign(planes.begin(), planes.end());
    captured.local_clipping_ = scene.local_clipping_enabled_;
    captured.background_     = scene.background_.value_or(Color{0, 0, 0, 0});
    auto& background         = captured.background_;
    if (!std::isfinite(background.r_) || !std::isfinite(background.g_) ||
        !std::isfinite(background.b_) || !std::isfinite(background.a_)) {
        throw std::invalid_argument("Path tracing requires finite background color and coverage");
    }
    background.a_ = std::clamp(background.a_, 0.0f, 1.0f);
    /*
     * Rotate directions into the authored panorama before sampling. Bake
     * the inverse once for both the importance distribution and path hits.
     */
    const auto lookup = [](const PanoramaRotation& angles) {
        if (!std::isfinite(angles.x_) || !std::isfinite(angles.y_) || !std::isfinite(angles.z_)) {
            throw std::invalid_argument("Path tracing requires finite panorama angles");
        }
        const auto q = glm::conjugate(EnvironmentToWorld(angles));
        return glm::vec4{q.x, q.y, q.z, q.w};
    };
    if (scene.environment_) {
        if (!std::isfinite(scene.environment_intensity_)) {
            throw std::invalid_argument(
                "Path tracing requires finite environment rotation and intensity");
        }
        captured.environment_           = scene.environment_->RadianceAtlas(false);
        captured.environment_intensity_ = std::max(0.0f, scene.environment_intensity_);
        captured.environment_rotation_  = lookup(scene.EnvironmentRotation());
        if (!captured.environment_ && captured.environment_intensity_ > 0) {
            throw TraceException{
                TraceError::INTEGRATION_UNAVAILABLE,
                "Path tracing requires a CPU-readable radiance atlas for IBL"};
        }
    }
    if (scene.background_environment_) {
        if (!std::isfinite(scene.background_intensity_) ||
            !std::isfinite(scene.background_blurriness_)) {
            throw std::invalid_argument(
                "Path tracing requires finite sky rotation, intensity and blur");
        }

        /*
         * The prefilter bakes roughness = 1 - sqrt(1 - level). Invert it once for both
         * CPU and device camera rays. Lighting rays still use the sharp radiance atlas.
         */
        const float blur        = std::clamp(scene.background_blurriness_, 0.0f, 1.0f);
        captured.sky_level_     = blur * (2.0f - blur);
        captured.sky_           = scene.background_environment_->RadianceAtlas(blur > 0);
        captured.sky_intensity_ = std::max(0.0f, scene.background_intensity_);
        captured.sky_rotation_  = lookup(scene.BackgroundRotation());
        if (!captured.sky_ && captured.sky_intensity_ > 0) {
            throw TraceException{
                TraceError::INTEGRATION_UNAVAILABLE,
                "Path tracing requires a CPU-readable radiance atlas for the background sky"};
        }
    }

    // The existing scene collector resolves material groups, inherited opacity, LOD and
    // instance overrides. Keep off-screen geometry for secondary rays and skip raster passes.
    LodHistory                  previous, current;
    std::vector<RasterMaterial> clipping;
    std::unique_ptr<ShadowPlan> shadows;
    (void)AppendSceneDraws(
        scene,
        camera,
        aspect,
        {},
        size,
        size,
        true,
        1.0f,
        static_cast<float>(size.height_),
        captured.draws_,
        clipping,
        captured.lighting_,
        shadows,
        previous,
        current,
        false,
        nullptr,
        true);
    for (auto& draw : captured.draws_) {
        if (draw.reflector_ && !scene.override_material_) {
            // Reflectors use the same triangle surfaces as other mirrors in path tracing.
            MeshStandardMaterial mirror;
            mirror.color_     = draw.reflector_->Options().color_;
            mirror.metalness_ = 1.0f;
            mirror.roughness_ = 0.0f;
            mirror.side_      = draw.Material().Side();
            mirror.opacity_   = draw.Material().Opacity();
            draw.material_    = DrawMaterial{MeshMaterial{std::move(mirror)}};
        }
        draw.object_    = nullptr;
        draw.reflector_ = nullptr;
    }
    return captured;
}

/**
 * @brief Resolve GGX energy without invalidating cached geometry on material edits.
 * @param scene Current scene capture with immutable material records.
 */
void PrepareTraceTables(TraceScene& scene) {
    for (const auto& draw : scene.draws_) {
        const auto* standard = draw.Material().Standard();
        if (standard && standard->metalness_ > 0) {
            scene.ggx_ = &GgxEnergy();
            break;
        }
    }
}

/**
 * @brief Expand immutable draw packets without consulting live scene state.
 * @param scene Job-owned capture and output streams.
 * @param stop Cancellation token.
 */
void PrepareTraceGeometry(TraceScene& scene, TraceStopToken stop) {
    if (scene.draws_.size() >= TraceHit::miss_) {
        throw std::length_error("Trace scene exceeds the draw index range");
    }
    PrepareTraceTables(scene);
    std::size_t vertexCount   = 0;
    std::size_t triangleCount = 0;
    for (const auto& draw : scene.draws_) {
        if (draw.geometry_->Topology() == PrimitiveTopology::TRIANGLES && !draw.Wireframe() &&
            draw.Material().color_write_) {
            vertexCount += draw.geometry_->Vertices().size();
            triangleCount += draw.NativeRange().count_ / 3;
        }
    }
    scene.vertices_.reserve(vertexCount);
    scene.faces_.reserve(triangleCount);
    scene.primitives_.reserve(triangleCount);
    std::vector<glm::vec4> positions;
    for (std::uint32_t draw = 0; draw < scene.draws_.size() && !stop.stop_requested(); ++draw) {
        AppendTraceTriangles(scene, draw, positions, stop);
    }
}

}  // namespace XOS::Nerion::Detail
