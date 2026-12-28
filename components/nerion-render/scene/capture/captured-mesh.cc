/**
 * @file captured-mesh.cc
 * @brief Expand immutable meshes after applying morphs, skinning and displacement.
 */

#include "captured-mesh.h"
#include "capture-vector.h"
#include "../../svm/geometry-fields.h"
#include "../image-sampler.h"
#include "../morph-deltas.h"

#include <glm/geometric.hpp>
#include <glm/gtc/matrix_inverse.hpp>

#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Blend the captured joint matrices for one vertex.
 * @param draw Draw owning the live pose snapshot and world transform.
 * @param skin Skin weights for the selected vertex, or null for rigid geometry.
 * @return Deformed local-to-world matrix.
 */
Matrix VertexModel(const Draw& draw, const SkinVertex* skin) {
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

}  // namespace

/**
 * @brief Select drawable triangles and apply the captured morph pose before skinning.
 * @param draw Immutable geometry, material and deformation inputs.
 * @return Owned mesh or null for a draw without visible triangle surfaces.
 * @throws std::runtime_error If the captured morph cannot be evaluated on the CPU.
 */
std::shared_ptr<const Geometry> ResolveCapturedMesh(const Draw& draw) {
    const auto& source = *draw.geometry_;
    if (source.Topology() != PrimitiveTopology::TRIANGLES || draw.Wireframe() ||
        !draw.Material().color_write_) {
        return {};
    }
    if (draw.Morph().empty()) {
        return draw.geometry_;
    }
    auto baked = BakeMeshMorph(source, draw.Morph(), true);
    if (!baked) {
        throw std::runtime_error("Could not prepare a captured morph pose");
    }
    return baked;
}

/**
 * @brief Append one draw without retaining its temporary deformation buffers.
 * @param scene Destination snapshot owning the draw and output streams.
 * @param drawIndex Stable draw index in the snapshot.
 * @param geometry Resolved local geometry, including any baked morph offsets.
 * @param positions Reusable world-space scratch for the current mesh.
 * @param tangent Transform to apply to generated tangent directions.
 * @param normalUv Normalize the UV tangent with the normal matrix before interpolation.
 * @param precision Directional precision applied after skinning and the normal transform.
 * @param cancelled Optional polling function, checked once per block of vertices or indices.
 * @throws std::length_error For unrepresentable vertex or triangle indices.
 */
void AppendCapturedMesh(
    SceneCapture&                scene,
    std::uint32_t                drawIndex,
    const Geometry&              geometry,
    std::vector<glm::vec4>&      positions,
    CapturedTangent              tangent,
    bool                         normalUv,
    CapturedNormal               precision,
    const std::function<bool()>& cancelled) {
    const auto& draw      = scene.draws_[drawIndex];
    const auto& source    = *draw.geometry_;
    const auto  vertices  = geometry.Vertices();
    const auto  indices   = geometry.Indices();
    const auto  colors    = geometry.Colors();
    const auto  secondary = geometry.SecondaryUvs();
    const auto  skin      = geometry.SkinVertices();
    const auto  range     = draw.NativeRange();
    const auto  first     = scene.vertices_.size();
    if (vertices.size() > std::numeric_limits<std::uint32_t>::max() - first) {
        throw std::length_error("Geometry exceeds the vertex index range");
    }

    /*
     * Rigid meshes share the same normal matrix. Only skinning varies it per vertex.
     */
    const glm::mat3 rigidAxes{draw.model_};
    const auto      determinant = glm::determinant(rigidAxes);
    const bool      mirrored    = determinant < 0;
    const bool      skinned     = !skin.empty() && !draw.Palette().empty();
    const auto  rigidNormal = determinant != 0 ? glm::inverseTranspose(rigidAxes) : glm::mat3{0};
    const auto* surface     = draw.Material().Surface();
    /*
     * Use the authored bounds before morphing. Normalization happens after interpolation.
     */
    const auto& bounds    = source.LocalBounds();
    const bool  generated = tangent != CapturedTangent::NONE;
    glm::vec3   center{}, scale{};
    if (generated) {
        scene.generated_tangents_.resize(first + vertices.size(), glm::vec3{});
        center            = bounds ? CaptureVector(bounds->center_) : glm::vec3{};
        const auto extent = bounds
                                ? CaptureVector(bounds->maximum_) - CaptureVector(bounds->minimum_)
                                : glm::vec3{};
        scale.x           = extent.x > 0 ? 1.f / extent.x : 0.f;
        scale.y           = extent.y > 0 ? 1.f / extent.y : 0.f;
    }
    /*
     * Capture the original local stream only for draws with a live rest
     * coordinate. The resolved mesh has the same vertex order after morphing.
     */
    if ((scene.geometry_fields_ & kRestPositionField) &&
        (GeometryFields(draw.Material().Standard()) & kRestPositionField)) {
        scene.rest_positions_.resize(first + vertices.size(), glm::vec3{});
    }
    positions.resize(vertices.size());
    scene.vertices_.resize(first + vertices.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        if ((i & 1023u) == 0 && cancelled && cancelled()) {
            return;
        }
        const auto& vertex = vertices[i];
        const auto  model  = skinned ? VertexModel(draw, &skin[i]) : draw.model_;
        const auto  axes   = skinned ? glm::mat3{model} : rigidAxes;
        const auto  normalTransform =
            skinned ? (glm::determinant(axes) != 0 ? glm::inverseTranspose(axes) : glm::mat3{0})
                     : rigidNormal;
        auto& output   = scene.vertices_[first + i];
        output.normal_ = CaptureNormal(normalTransform * CaptureVector(vertex.normal_), precision);
        if (normalUv) {
            /*
             * Raster graphs consume the normalized per-vertex attribute.
             * A missing derivative must remain finite through interpolation.
             */
            const auto t      = normalTransform * CaptureVector(vertex.tangent_);
            const auto length = glm::dot(t, t);
            output.tangent_   = length > 0.f ? t / std::sqrt(length) : glm::vec3{};
        } else {
            output.tangent_ = axes * CaptureVector(vertex.tangent_);
        }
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
        if (first + i < scene.rest_positions_.size()) {
            scene.rest_positions_[first + i] = CaptureVector(source.Vertices()[i].position_);
        }
        if (generated) {
            const auto p = (CaptureVector(source.Vertices()[i].position_) - center) * scale;
            scene.generated_tangents_[first + i] =
                (tangent == CapturedTangent::DIRECTION ? axes : normalTransform) *
                glm::vec3{-p.y, p.x, 0.f};
        }
        auto point = CaptureVector(vertex.position_);
        if (surface && surface->displacement_map_) {
            const auto& map    = *surface->displacement_map_;
            const auto  uv     = output.uv_[map.Coordinates().channel_];
            const auto  amount = SampleMaterialTexture(map, uv).r * surface->displacement_scale_ +
                                surface->displacement_bias_;
            const auto normal = CaptureVector(vertex.normal_);
            if (glm::dot(normal, normal) > 0) {
                point += glm::normalize(normal) * amount;
            }
        }
        positions[i] = model * glm::vec4{point, 1};
    }

    /*
     * Preserve submission order and keep face indices paired with nondegenerate triangles.
     */
    const auto end = static_cast<std::size_t>(range.first_) + range.count_;
    for (std::size_t i = range.first_; i + 2 < end; i += 3) {
        if ((i & 1023u) < 3 && cancelled && cancelled()) {
            return;
        }
        CapturedTriangle primitive{};
        CapturedFace     face{{}, drawIndex, {}};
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
        if (scene.primitives_.size() >= std::numeric_limits<std::uint32_t>::max() / 2) {
            throw std::length_error("Scene exceeds the primitive index range");
        }
        face.normal_ = cross * ((mirrored ? -1.0f : 1.0f) / length);
        scene.primitives_.push_back(primitive);
        scene.faces_.push_back(face);
    }
}

}  // namespace XOS::Nerion::Detail
