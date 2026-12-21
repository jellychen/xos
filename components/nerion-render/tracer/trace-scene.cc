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
        auto            capture = CaptureScene(scene, camera, options.size_, CaptureShading::PATH);
        const glm::vec2 step{
            (capture.bounds_[1] - capture.bounds_[0]) / options.size_.width_,
            (capture.bounds_[3] - capture.bounds_[2]) / options.size_.height_};
        return {
            std::move(capture),
            options.filter_glossy_,
            options.camera_sampling_ == CameraSampling::PROCEDURAL_SOBOL
                ? 0u
                : options.samples_per_pixel_,
            {},
            {},
            scene.environment_ ? scene.environment_->UniformRadiance() : std::nullopt,
            step};
    } catch (const MissingRadianceAtlas& error) {
        throw TraceException{TraceError::INTEGRATION_UNAVAILABLE, error.what()};
    }
}

/**
 * @brief Generate traversal geometry, including connectivity inputs used only at ray hits.
 * @param scene Job-owned capture and output streams.
 * @param stop Cancellation token polled during mesh expansion and topology analysis.
 * @throws std::runtime_error If deformation cannot be resolved.
 * @throws std::length_error For unrepresentable triangle or vertex indices.
 */
void PrepareTraceGeometry(TraceScene& scene, TraceStopToken stop) {
    if (stop.stop_requested()) {
        return;
    }
    scene.film_.Prepare(scene.samples_, scene.lens_.x > 0);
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
        AppendCapturedMesh(
            scene,
            index,
            *geometry,
            positions,
            generated ? CapturedTangent::NORMAL : CapturedTangent::NONE,
            false,
            cancelled);
    }
}

}  // namespace XOS::Nerion::Detail
