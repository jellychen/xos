/**
 * @file trace-scene.cc
 * @brief Prepare path-specific attributes after retaining the common scene inputs.
 */

#include "trace-scene.h"
#include "mesh-topology.h"
#include "trace-anisotropy.h"
#include "trace-exception.h"
#include "../scene/capture/captured-mesh.h"
#include "../scene/scene.h"
#include "../svm/closure-set.h"
#include "../svm/geometry-fields.h"

#include <algorithm>
#include <utility>

namespace XOS::Nerion::Detail {

/**
 * @brief Freeze scene inputs and retain path-specific filtering controls.
 * @param scene Source scene borrowed during capture.
 * @param camera Camera borrowed during capture.
 * @param options Projection size and glossy regularization.
 * @return An owned snapshot independent of further scene edits.
 * @throws TraceException If the selected radiance atlas cannot be read.
 * @throws std::invalid_argument For an invalid projection or scene.
 * @throws std::length_error For an unrepresentable draw count.
 */
TraceScene
CaptureTraceScene(const Scene& scene, const Camera& camera, const TraceOptions& options) {
    try {
        auto capture = CaptureScene(scene, camera, options.size_, CaptureShading::PATH);
        /*
         * Invert the actual raster transform in float precision. Folding
         * the two reciprocals into span / pixels changes which triangle
         * owns a sample on a shared diagonal at some image heights.
         */
        const auto spacing = [&](float span, unsigned pixels) {
            if (!capture.orthographic_) {
                return span / float(pixels);
            }
            const float scale = float(pixels) * (1.f / span);
            return 1.f / scale;
        };
        const glm::vec2 step{
            spacing(capture.bounds_[1] - capture.bounds_[0], options.size_.width_),
            spacing(capture.bounds_[3] - capture.bounds_[2], options.size_.height_)};
        /*
         * A final direction may enter a different, emitting box. Freeze the
         * source flag with the material snapshot even when geometry is reused.
         */
        const bool volumeEmission = std::ranges::any_of(capture.draws_, [](const auto& draw) {
            const auto* surface = draw.Material().Standard();
            return surface && surface->volume_only_ && surface->volume_emission_ != glm::vec3{};
        });
        return {
            std::move(capture),
            options.filter_glossy_,
            options.camera_sampling_ == CameraSampling::PROCEDURAL_SOBOL
                ? 0u
                : options.samples_per_pixel_,
            {},
            {},
            scene.environment_ ? scene.environment_->UniformRadiance() : std::nullopt,
            step,
            {},
            volumeEmission,
            {}};
    } catch (const MissingRadianceAtlas& error) {
        throw TraceException{TraceError::INTEGRATION_UNAVAILABLE, error.what()};
    }
}

/**
 * @brief Generate traversal geometry, including connectivity inputs used only at ray hits.
 * @param scene Job-owned capture and output streams.
 * @param stop Cancellation token polled during mesh expansion and topology analysis.
 * @param precision Normal encoding for transport or unquantized scene exchange.
 * @throws std::runtime_error If deformation cannot be resolved.
 * @throws std::length_error For unrepresentable triangle or vertex indices.
 */
void PrepareTraceGeometry(TraceScene& scene, TraceStopToken stop, CapturedNormal precision) {
    if (stop.stop_requested()) {
        return;
    }
    scene.film_.Prepare(scene.samples_, scene.lens_.x > 0);
    /*
     * A distant light parallel to a coordinate plane can retrace a whole
     * row of orthographic samples along an exact slab boundary. Other
     * configurations need neither the bounds reduction nor a device table.
     */
    const auto punctual = static_cast<unsigned>(scene.lighting_.camera_.w);
    for (unsigned i = 0; scene.orthographic_ && i < punctual; ++i) {
        const auto light = scene.lighting_.lights_[i];
        if (light.w < 0 && (light.x == 0 || light.y == 0 || light.z == 0)) {
            scene.shadow_bounds_.resize(scene.draws_.size());
            break;
        }
    }
    /*
     * Reuse the vertex scratch across objects. The cancellation callback is borrowed
     * only during expansion and never stored in the scene.
     */
    std::vector<glm::vec4>      positions;
    const std::function<bool()> cancelled = [&stop] { return stop.stop_requested(); };
    for (std::uint32_t index = 0; index < scene.draws_.size() && !stop.stop_requested(); ++index) {
        const auto& draw     = scene.draws_[index];
        const auto  geometry = ResolveCapturedMesh(draw);
        if (!geometry) {
            continue;
        }

        /*
         * Connectivity is defined on the deformed local mesh. The corresponding
         * output indices must precede the append that advances the vertex stream.
         */
        const auto* standard = draw.Material().Standard();
        const auto  fields   = GeometryFields(standard);
        scene.geometry_fields_ |= fields;
        if (fields & (kPointinessField | kIslandField)) {
            const auto offset = scene.vertices_.size();
            scene.mesh_topology_.resize(offset + geometry->Vertices().size(), glm::vec2{});
            MeshTopology::Resolve(
                *geometry, fields, std::span{scene.mesh_topology_}.subspan(offset), stop);
            if (stop.stop_requested()) {
                return;
            }
        }

        /*
         * Anisotropic closures can need the same generated frame as an explicit tangent socket.
         */
        const bool generated =
            standard && ((fields & kTangentFields) || TraceAnisotropy(*standard) > 0 ||
                         (standard->closures_ &&
                          std::ranges::any_of(standard->closures_->leaves_, [](const auto& leaf) {
                              const auto* parameters = leaf.material_.Standard();
                              return parameters && TraceAnisotropy(*parameters) > 0;
                          })));
        const auto first = scene.primitives_.size();
        AppendCapturedMesh(
            scene,
            index,
            *geometry,
            positions,
            generated ? CapturedTangent::NORMAL : CapturedTangent::NONE,
            false,
            precision,
            cancelled);
        if (!scene.shadow_bounds_.empty() && first < scene.primitives_.size()) {
            /*
             * Reduce only triangles in this draw range, after deformation.
             * Unused vertices must not extend a silhouette into a neighbor.
             */
            auto& [lower, upper] = scene.shadow_bounds_[index];
            lower = upper = glm::vec3{scene.primitives_[first].positions_.front()};
            for (auto i = first; i < scene.primitives_.size(); ++i) {
                if ((i & 4095u) == 0 && stop.stop_requested()) {
                    return;
                }
                for (const auto& point : scene.primitives_[i].positions_) {
                    lower = glm::min(lower, glm::vec3{point});
                    upper = glm::max(upper, glm::vec3{point});
                }
            }
        }
    }
}

}  // namespace XOS::Nerion::Detail
