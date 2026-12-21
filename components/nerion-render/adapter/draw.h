/**
 * @file draw.h
 * @brief Immutable submission packet for a scene primitive.
 */

#ifndef NXR_RENDER_ADAPTER_DRAW_H
#define NXR_RENDER_ADAPTER_DRAW_H

#include "../core/matrix.h"
#include "../scene/geometry.h"
#include "draw-material.h"
#include "draw-pose.h"
#include "raster-depth-bias.h"

#include <glm/vec4.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <optional>

namespace XOS::Nerion {
class Object3D;
class Reflector;
}

namespace XOS::Nerion::Detail {

/**
 * @brief Immutable submission packet for a scene primitive.
 */
struct Draw {
    /**
     * @brief Keeps the vertex source valid during encoding.
     */
    std::shared_ptr<const Geometry> geometry_;

    /**
     * @brief Immutable surface state. Placements of an authored material share this payload.
     */
    DrawMaterial material_;

    /**
     * @brief Local-to-output-clip transform.
     */
    Matrix transform_;

    /**
     * @brief Local-to-world transform for light evaluation and tangent-space normals.
     */
    Matrix model_;

    /**
     * @brief Shared immutable skinning and morph state used by camera and auxiliary passes.
     */
    std::shared_ptr<const DrawPose> pose_;

    /**
     * @brief Whether this mesh contributes depth to the view's shadow atlas.
     */
    bool cast_shadow_{};

    /**
     * @brief Whether this mesh evaluates the view's shadow atlas in its lighting shader.
     */
    bool receive_shadow_{};

    /**
     * @brief Draw environment radiance at the View boundary without writing geometry depth.
     */
    bool environment_background_{};

    /**
     * @brief Camera projection assigns larger depth values to nearer fragments.
     */
    bool reversed_depth_{};

    /**
     * @brief Sky roughness in [0, 1], or the negative last mip for footprint-filtered skies.
     * @details The sign keeps both mutually exclusive filters in one existing uniform.
     */
    float background_filter_{};

    /**
     * @brief Depth-write policy when geometry uses native line topology.
     */
    bool line_depth_write_{true};

    /**
     * @brief Mesh identity borrowed during frame planning to match outline selections.
     */
    const Object3D* object_{};

    /**
     * @brief Nonzero recording-local identity of an InstancedMesh draw range.
     */
    std::size_t instance_group_{};

    /**
     * @brief One-based placement for a deferred Object Info camera override.
     */
    std::size_t object_instance_{};

    /**
     * @brief Prefix of rigid placements with identical clip and model bases in this group.
     * @details A value greater than one certifies contiguous packets beginning here. Clear it
     * when a later pass can change raster state independently within that prefix.
     */
    unsigned rigid_instance_run_{};

    /**
     * @brief Per-placement linear RGB multiplier after vertex Morph tint has been resolved.
     */
    Vec3 instance_tint_{1, 1, 1};

    /**
     * @brief The world-space emitter integral already accounts for this opaque source.
     */
    bool world_emitter_{};

    /**
     * @brief Mirror node borrowed by the compositor while planning its reflected scene.
     */
    const Reflector* reflector_{};

    /**
     * @brief Optional linear color attachment produced by this mesh's reflected camera.
     */
    std::optional<unsigned> reflection_{};

    /**
     * @brief Optional index of retained depth reconstruction controls for this mirror.
     */
    std::optional<unsigned> reflection_depth_{};

    /**
     * @brief Published GPU cube atlas selected for a classic environment material.
     */
    std::optional<unsigned> cube_target_{};

    /**
     * @brief Authored queue priorities captured during scene traversal.
     */
    float group_order_{};
    float render_order_{};

    /**
     * @brief Eye-space distance of the primitive center, cached before ordering.
     */
    float sort_depth_{};

    /**
     * @brief One-based index of the pending material override shared by a camera group.
     * @details Zero keeps the authored material. The scene planner clears this before submission.
     */
    unsigned override_material_{};

    /**
     * @brief Stable object creation identifier used at equivalent depths and priorities.
     */
    std::uint64_t sort_id_{};

    /**
     * @brief Index of the projected material state. Zero selects default fragment behavior.
     */
    unsigned raster_material_{};

    /**
     * @brief Authored interval captured before preparing any camera or light pass.
     */
    DrawRange range_{};

    /**
     * @brief Graph-local color binding, independent of placement tint and pipeline keys.
     */
    unsigned color_binding_{};

    /**
     * @brief Borrow the packet's material controls without its per-placement RGB multiplier.
     * @return Immutable material available through the lifetime of this draw.
     */
    [[nodiscard]] const MeshMaterial& Material() const noexcept {
        return material_.Get();
    }

    /**
     * @brief Translate authored depth ordering without modifying shared material state.
     * @return Native comparison for the projection stored in this packet.
     */
    [[nodiscard]] DepthFunction DepthComparison() const noexcept {
        const auto comparison = Material().depth_func_;
        if (!reversed_depth_) {
            return comparison;
        }
        switch (comparison) {
        case DepthFunction::LESS:          return DepthFunction::GREATER;
        case DepthFunction::LESS_EQUAL:    return DepthFunction::GREATER_EQUAL;
        case DepthFunction::GREATER:       return DepthFunction::LESS;
        case DepthFunction::GREATER_EQUAL: return DepthFunction::LESS_EQUAL;
        default:                           return comparison;
        }
    }

    /**
     * @brief Borrow size, texture coverage and depth controls for point instances.
     * @return Recorded point settings or default controls for bare point geometry.
     */
    [[nodiscard]] const PointDraw& PointSettings() const noexcept {
        if (const auto* primitive = material_.Primitive()) {
            if (const auto* points = std::get_if<PointDraw>(&primitive->settings_)) {
                return *points;
            }
        }
        static const PointDraw kDefaults;
        return kDefaults;
    }

    /**
     * @brief Borrow the width, dash pattern and endpoint colors for a stroke.
     * @return Recorded stroke settings or default controls for bare wide-line geometry.
     */
    [[nodiscard]] const LineMaterial& WideLineSettings() const noexcept {
        if (const auto* primitive = material_.Primitive()) {
            if (const auto* line = std::get_if<LineMaterial>(&primitive->settings_)) {
                return *line;
            }
        }
        static const LineMaterial kDefaults;
        return kDefaults;
    }

    /**
     * @brief Borrow clipped point or stroke instance ranges in authored order.
     * @return Empty if the native draw covers its entire authored interval.
     */
    [[nodiscard]] std::span<const DrawRange> VisibleInstanceRanges() const noexcept {
        const auto* primitive = material_.Primitive();
        return primitive ? std::span{primitive->visible_} : std::span<const DrawRange>{};
    }

    /**
     * @brief Resolve the authored linear tint and preserve its untouched base alpha.
     * @return Material color modulated by the placement's RGB factors.
     */
    [[nodiscard]] Color MaterialColor() const noexcept {
        return ApplyInstanceTint(Material().color_);
    }

    /**
     * @brief Resolve mesh RGB and the unlit material's effective coverage alpha.
     * @return Straight RGBA for the unlit draw or per-instance color upload.
     */
    [[nodiscard]] Color UnlitTint() const noexcept {
        return ApplyInstanceTint(Material().UnlitTint());
    }

    /**
     * @brief Multiply only RGB. Material opacity and coverage remain unchanged by placement tint.
     * @param color Linear color or unlit coverage selected for this pass.
     * @return Color with the placement factors applied once.
     */
    [[nodiscard]] Color ApplyInstanceTint(Color color) const noexcept {
        return {
            color.r_ * instance_tint_.x_,
            color.g_ * instance_tint_.y_,
            color.b_ * instance_tint_.z_,
            color.a_};
    }

    /**
     * @brief Borrow the current snapshot's skin matrices, or an empty range for a rigid pose.
     */
    [[nodiscard]] std::span<const Matrix> Palette() const noexcept {
        return pose_ ? pose_->Palette() : std::span<const Matrix>{};
    }

    /**
     * @brief Borrow the active morph records in the backend's packed vertex input format.
     */
    [[nodiscard]] std::span<const glm::uvec4> Morph() const noexcept {
        return pose_ ? std::span{pose_->morph_} : std::span<const glm::uvec4>{};
    }

    /**
     * @brief Resolve the selected source interval in the native index stream.
     * @param wireframe Whether triangles read six edge indices for every three source elements.
     * @return Source offset and count for one native draw.
     */
    [[nodiscard]] DrawRange NativeRange(bool wireframe = false) const noexcept {
        auto range = range_;
        if (range.count_ == DrawRange::all_) {
            range.count_ = geometry_->DrawElementCount();
        }
        if (wireframe) {
            return {2 * range.first_, 2 * range.count_};
        }
        // A full loop already has its closing index in the immutable GPU buffer.
        range.count_ += unsigned(
            geometry_->Topology() == PrimitiveTopology::LINE_LOOP &&
            range.count_ == geometry_->DrawElementCount());
        return range;
    }

    /**
     * @brief Check whether a closed path needs a closing edge other than its uploaded edge.
     * @return True for a nonempty slice of at least two vertices in a line loop.
     */
    [[nodiscard]] bool NeedsLoopClosure() const noexcept {
        return geometry_->Topology() == PrimitiveTopology::LINE_LOOP && range_.count_ > 1 &&
               range_.count_ < geometry_->DrawElementCount();
    }

    /**
     * @brief Resolve the selected path's last and first original vertex indices.
     * @return Two indices when this is a partial loop, or no extra edge for another draw.
     */
    [[nodiscard]] std::optional<std::array<std::uint32_t, 2>> LoopClosure() const noexcept {
        if (!NeedsLoopClosure()) {
            return std::nullopt;
        }
        const auto indices = geometry_->Indices();
        return std::array{indices[range_.first_ + range_.count_ - 1], indices[range_.first_]};
    }

    /**
     * @brief Check whether source alpha should modulate camera samples for this draw.
     * @details Packed depth uses the alpha channel to store depth bits.
     */
    [[nodiscard]] bool AlphaToCoverage() const noexcept {
        return Material().alpha_to_coverage_ && !Material().PacksDepth();
    }

    /**
     * @brief Check whether the forward shader needs a per-material fragment coverage block.
     * @return True for multisample alpha or stochastic mesh cutouts.
     */
    [[nodiscard]] bool HasRasterCoverage() const noexcept {
        return AlphaToCoverage() || Material().alpha_hash_;
    }

    /**
     * @brief Check whether only position and normal are needed to produce this draw's color.
     * @param auxiliaryOutputs Whether the pass also writes screen-space material guides.
     * @param individualDeformation Whether a standalone vertex shader evaluates skin or Morph.
     * @return True for normal-only triangles that can use the smaller shader interface.
     */
    [[nodiscard]] bool UsesUntexturedNormalOutput(bool auxiliaryOutputs, bool individualDeformation)
        const noexcept {
        const auto& material = Material();
        const auto* normal   = material.Normal();
        return normal && !auxiliaryOutputs && !individualDeformation &&
               Topology() == PrimitiveTopology::TRIANGLES && !normal->normal_map_ &&
               !normal->bump_map_ && !normal->displacement_map_ && !material.alpha_hash_;
    }

    /**
     * @brief Encode surviving points or wide lines without changing source order or allocation.
     * @param submit Receives the first instance and the count of each contiguous range.
     */
    template <typename Submit>
    void ForEachVisibleInstanceRange(const Submit& submit) const {
        const auto visible = VisibleInstanceRanges();
        if (visible.empty()) {
            const auto selected = NativeRange();
            submit(selected.first_, selected.count_);
            return;
        }
        // The compositor has clipped these runs to the selected interval.
        for (const auto& range : visible) {
            submit(range.first_, range.count_);
        }
    }

    /**
     * @brief Resolve whether the draw updates the camera depth buffer.
     * @return False whenever depth testing is disabled, otherwise the primitive's write policy.
     */
    [[nodiscard]] bool DepthWrite() const noexcept {
        if (!Material().depth_test_) {
            return false;
        }
        switch (geometry_->Topology()) {
        case PrimitiveTopology::TRIANGLES:
            // A depth-fading reflector traditionally contributes depth even when blended.
            return (reflection_depth_.has_value() && !Material().depth_write_override_) ||
                   Material().DepthWrite();
        case PrimitiveTopology::POINTS:     return PointSettings().depth_write_;
        case PrimitiveTopology::WIDE_LINES: return WideLineSettings().depth_write_;
        case PrimitiveTopology::GAUSSIAN_SPLATS:
            // A translucent ellipse tests opaque depth but never masks subsequent coverage.
            return false;
        case PrimitiveTopology::LINE_SEGMENTS:
        case PrimitiveTopology::LINE_STRIP:
        case PrimitiveTopology::LINE_LOOP:
            return Material().depth_write_override_.value_or(line_depth_write_);
        }
        return false;
    }

    /**
     * @brief Check whether this draw uses the triangle mesh's derived edge indices.
     * @return True only for mesh-material wireframe on triangle geometry.
     */
    [[nodiscard]] bool Wireframe() const noexcept {
        return Material().wireframe_ && geometry_->Topology() == PrimitiveTopology::TRIANGLES;
    }

    /**
     * @brief Resolve the color pass's face policy after selecting the native topology.
     * @return The authored side for filled triangles. Point and line commands have no faces.
     */
    [[nodiscard]] MaterialSide RasterSide() const noexcept {
        return Topology() == PrimitiveTopology::TRIANGLES ? Material().Side()
                                                          : MaterialSide::DOUBLE;
    }

    /**
     * @brief Check whether to submit back faces before front faces within this draw's queue slot.
     * @return True for blended, double-sided triangle surfaces using ordered face rendering.
     */
    [[nodiscard]] bool SplitsTransparentFaces() const noexcept {
        return Material().Transparent() && !Material().force_single_pass_ &&
               geometry_->Topology() == PrimitiveTopology::TRIANGLES && !Material().wireframe_ &&
               Material().Side() == MaterialSide::DOUBLE;
    }

    /**
     * @brief Check whether this surface contributes a rear layer to the transmission backdrop.
     * @return True for transmissive double-sided triangle surfaces with a filled interior.
     */
    [[nodiscard]] bool CapturesTransmissionBackface() const noexcept {
        return Material().Transmissive() && geometry_->Topology() == PrimitiveTopology::TRIANGLES &&
               !Material().wireframe_ && Material().Side() == MaterialSide::DOUBLE;
    }

    /**
     * @brief Resolve native connectivity without changing the underlying geometry.
     * @return Line segments for wireframe, or the source topology for every other draw.
     */
    [[nodiscard]] PrimitiveTopology Topology() const noexcept {
        return Wireframe() ? PrimitiveTopology::LINE_SEGMENTS : geometry_->Topology();
    }

    /**
     * @brief Resolve polygon offset for the native topology of this camera draw.
     * @return Finite factor and units for filled polygons, or zero bias for other draws.
     */
    [[nodiscard]] RasterDepthBias DepthBias() const noexcept {
        if (!Material().polygon_offset_ || !Material().depth_test_) {
            return {};
        }

        // Fat lines and sprites use filled quads. Native lines, wireframes, splats and points
        // keep their own raster depth, including when a backend expands points into quads.
        const auto topology = Topology();
        if (topology != PrimitiveTopology::TRIANGLES && topology != PrimitiveTopology::WIDE_LINES) {
            return {};
        }
        const auto factor = Material().polygon_offset_factor_;
        const auto units  = Material().polygon_offset_units_;
        return {std::isfinite(factor) ? factor : 0.0f, std::isfinite(units) ? units : 0.0f};
    }
};

}  // namespace XOS::Nerion::Detail
#endif
