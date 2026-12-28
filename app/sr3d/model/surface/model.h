/** @file model.h
 * @brief Immutable exact document and derived viewport data. No kernel headers in UI targets.
 */
#ifndef APP_SR3D_MODEL_SURFACE_MODEL_H
#define APP_SR3D_MODEL_SURFACE_MODEL_H
#include "piece.h"
#include <filesystem>
#include "../mesh-version.h"

namespace XOS::Sr3d::Detail {
// The planar fill is for picking and shading only. Solids use the original spline.
struct CurveSection {
    SketchPlane             plane_{};
    std::vector<glm::dvec3> anchors_;
    std::vector<glm::dvec2> outline_;
    std::vector<glm::uvec3> triangles_;

    // End offsets of independent rings, exterior first. Empty for a single outline.
    std::vector<size_t> ends_;
    std::optional<glm::dvec3> circle_center_;

    [[nodiscard]] bool Contains(glm::dvec2 p) const {
        bool inside = false;
        if (triangles_.empty()) {
            return false;
        }
        size_t start = 0;
        auto   ring  = [&](size_t end) {
            auto a = outline_[end - 1];
            for (; start < end; ++start) {
                auto b = outline_[start];
                if ((a.y > p.y) != (b.y > p.y) &&
                    p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) {
                    inside = !inside;
                }
                a = b;
            }
        };
        if (ends_.empty()) {
            ring(outline_.size());
        } else {
            for (auto end : ends_) {
                ring(end);
            }
        }
        return inside;
    }
};

struct SurfaceModel {
    std::shared_ptr<const struct ExactGeometry> exact_;
    std::shared_ptr<const std::string>          source_;
    std::vector<SurfaceOperation>               history_;
    std::vector<SurfacePiece>                   pieces_;
    std::vector<std::vector<glm::vec3>>         curves_;
    std::vector<CurveSection>                   sections_;
    glm::dvec3                                  origin_{};
    [[nodiscard]] std::span<const CurveSection> Regions() const;
};

/** Convert paired chamfer parameters when all selected edges share a section angle. */
[[nodiscard]] std::optional<double> ChamferParameter(
    const SurfaceModel& source, const SurfaceOperation& op, SurfaceTool target);

using SurfaceVersion = std::shared_ptr<const MeshVersion>;
/** @brief A display-only subset, with the same piece numbers as its source. */
[[nodiscard]] SurfaceVersion VisibleSurface(
    const MeshVersion&       source,
    std::span<const uint8_t> hidden);
/** @brief Restore from the embedded exchange file and deterministic exact operations. */
[[nodiscard]] SurfaceVersion ReadSurface(
    std::string                       bytes,
    std::span<const SurfaceOperation> edits = {});
/** @brief Build an independent validated candidate, returning null on kernel refusal. */
[[nodiscard]] SurfaceVersion EditSurface(
    const SurfaceModel&     source,
    const SurfaceOperation& operation);
/** @brief Start a centered block using the same portable representation as imported parts. */
[[nodiscard]] SurfaceVersion NewSurface();
enum class SurfaceExport { STEP, IGES, PARTS, FREE };
struct SurfaceContents {
    bool parts_{}, curves_{}, patches_{};
    explicit SurfaceContents(const SurfaceModel& model) : curves_(!model.curves_.empty()) {
        for (const auto& piece : model.pieces_) {
            if (piece.kind_ == SurfaceKind::PATCH) patches_ = true;
            else parts_ = true; // Bodies and bounded circular sheets share the STEP writer.
        }
    }
    bool Mixed() const { return parts_ && (curves_ || patches_); }
};

/** @brief Export committed geometry in part coordinates. Only explicit subsets omit geometry. */
[[nodiscard]] bool WriteSurface(const SurfaceModel& model, const std::filesystem::path& path,
                                SurfaceExport scope = SurfaceExport::STEP);

// A nested transform stays local to the Boolean dialog. Once applied it is
// represented by ordinary exact body edits for project replay.
struct ToolMotion {
    SurfaceTool kind_ = SurfaceTool::MOVE;
    int         axis_{};
    double      value_{};

    [[nodiscard]] bool Identity() const {
        return value_ == (kind_ == SurfaceTool::SCALE ? 1. : 0.);
    }

    bool operator==(const ToolMotion&) const = default;
};

[[nodiscard]] std::optional<glm::dvec3> ToolPivot(
    const SurfaceModel&     source,
    const SurfaceOperation& op);
[[nodiscard]] SurfaceVersion
PlaceTools(const SurfaceVersion& source, const SurfaceOperation& op, const ToolMotion& motion);

/** @brief Convert the selected native entities of a single piece without tessellation. */
[[nodiscard]] std::vector<uint32_t> ConvertSurfaceSelection(
    const SurfaceModel&     model,
    const SurfaceOperation& selection,
    SurfaceDomain           target);

/** @brief Expand only edges that the exact kernel reports as tangent continuations. */
[[nodiscard]] std::vector<uint32_t> TangentEdges(
    const SurfaceModel&     model,
    const SurfaceOperation& op);

struct RebuildReport {
    double deviation_{};
    size_t points_{};
    std::vector<std::vector<glm::vec3>> polygons_;
};
[[nodiscard]] const RebuildReport* RebuildPreview(const SurfaceModel& model);

struct OffsetGuide {
    glm::dvec3 point_, axis_;
    bool fitted_{};
    bool operator==(const OffsetGuide&) const = default;
};
[[nodiscard]] std::optional<OffsetGuide> CurveOffsetGuide(
    const SurfaceModel& model, const std::vector<uint32_t>& ids);

struct CurveControls {
    uint32_t                id_{}, degree_{}, spans_{};
    bool                    closed_{}, clamped_{}, can_unjoin_{}, can_refit_{};
    std::optional<double>   length_;
    std::optional<double>   radius_, sweep_;
    std::vector<glm::dvec3> poles_;
};

[[nodiscard]] std::shared_ptr<const CurveControls> InspectCurve(
    const SurfaceModel& model,
    uint32_t            id);
[[nodiscard]] std::vector<glm::vec3> PreviewPole(
    const SurfaceModel&     model,
    const SurfaceOperation& op);

/** @brief Transient spline geometry in support coordinates, without remeshing the part. */
[[nodiscard]] std::vector<glm::dvec3> DraftPoles(
    const SurfaceModel& model,
    const SketchPlane&  plane);

struct SpatialPreview {
    std::vector<glm::dvec3> line_, poles_;
};

[[nodiscard]] SpatialPreview
PreviewSpatialSpline(const SketchPlane& plane, std::span<const glm::dvec3> path, SplineMode mode);

struct SplinePreview {
    std::vector<glm::dvec2> line_, poles_;
};

[[nodiscard]] SplinePreview
PreviewSpline(const SketchPlane& plane, std::span<const glm::dvec2> path, SplineMode mode);

/** @brief Local baseline and curvature tips, one continuous run per comb. */
using CurveComb = std::vector<std::array<glm::vec3, 2>>;
[[nodiscard]] std::vector<CurveComb> BridgeCombs(
    const SurfaceModel&     model,
    const SurfaceOperation& op);
/** @brief Reserve polygonal STEP representations for the existing Soup reader. */
[[nodiscard]] bool PolygonStep(std::string_view bytes);
}
#endif
