/** @file operation.h
 * @brief Native entity numbers are local to a piece in one exact snapshot.
 */
#ifndef APP_SR3D_MODEL_SURFACE_OPERATION_H
#define APP_SR3D_MODEL_SURFACE_OPERATION_H
#include "profile.h"
#include <optional>
#include <array>
#include <vector>
#include <glm/vec2.hpp>
#include <glm/vec3.hpp>
#include <glm/geometric.hpp>
#include <cmath>

namespace XOS::Sr3d::Detail {
enum class SurfaceTool : uint8_t {
    PUSH,
    ROUND,
    G2,
    SHELL,
    CORNER,
    MOVE,
    ROTATE,
    SCALE,
    THICKEN,
    UNION,
    CUT,
    INTERSECT,
    INSERT_U,
    INSERT_V,
    REVERSE,
    CHAMFER,
    COPY,
    MIRROR,
    SLICE,
    BORE,
    EXTRUDE,
    REVOLVE,
    RULED,
    SWEEP,
    WEIGHT,
    SPLIT_U,
    SPLIT_V,
    DEGREE_U,
    DEGREE_V,
    DELETE_PIECE,
    DRAFT,
    VARIABLE,
    ASYMMETRIC,
    LINEAR_ARRAY,
    RADIAL_ARRAY,
    BOX,
    CYLINDER,
    BALL,
    PATCH,
    TUBE,
    DISK,
    RECTANGLE,
    CIRCLE,
    HEXAGON,
    CHORD,
    ANGLED,
    LINE,
    SPLINE,
    SPIRAL,
    BRIDGE,
    TRIM,
    SPLIT_CURVE,
    MOVE_POLE,
    // Persisted tool numbers. Append new values after existing project versions.
    CENTER_CIRCLE,
    DIAMETER_CIRCLE,
    THREE_CIRCLE,
    CENTER_ARC,
    THREE_ARC,
    TANGENT_ARC,
    CONIC,
    JOIN_CURVES,
    UNJOIN_CURVE,
    OFFSET_CURVE,
    REBUILD_CURVE
};

inline constexpr bool CircularTool(SurfaceTool tool) {
    return tool >= SurfaceTool::CENTER_CIRCLE && tool <= SurfaceTool::TANGENT_ARC;
}

inline constexpr bool FullCircle(SurfaceTool tool) {
    return tool >= SurfaceTool::CENTER_CIRCLE && tool <= SurfaceTool::THREE_CIRCLE;
}

inline constexpr bool CanTiltCircle(SurfaceTool tool) {
    return tool == SurfaceTool::CENTER_CIRCLE || tool == SurfaceTool::DIAMETER_CIRCLE;
}

inline constexpr bool CanFlipArc(SurfaceTool tool) {
    return tool == SurfaceTool::CENTER_ARC || tool == SurfaceTool::TANGENT_ARC;
}

inline constexpr size_t CircularClicks(SurfaceTool tool) {
    return CanTiltCircle(tool) || tool == SurfaceTool::TANGENT_ARC ? 2 : 3;
}
enum class SurfaceDomain : uint8_t {
    AUTO,
    POINT,
    EDGE,
    FACE,
    BODY
};
enum class SurfaceKind : uint8_t {
    SOLID,
    PATCH,
    DISK
};

/** @brief A frozen support frame in source coordinates, independent of camera and tessellation. */
struct PlaneFrame {
    glm::dvec3 origin_{}, u_{1, 0, 0}, v_{0, 1, 0};

    [[nodiscard]] glm::dvec3 Normal() const {
        return glm::cross(u_, v_);
    }

    [[nodiscard]] bool Valid() const {
        return std::isfinite(glm::length(origin_)) && std::abs(glm::dot(u_, u_) - 1.) < 1.e-9 &&
               std::abs(glm::dot(v_, v_) - 1.) < 1.e-9 && std::abs(glm::dot(u_, v_)) < 1.e-9;
    }

    bool operator==(const PlaneFrame&) const = default;
};

/** @brief Parameter is normalized on the original spline. Forward keeps the lower interval. */
struct BridgeEnd {
    double  parameter_{}, tension_ = 1.;
    uint8_t order_                             = 2;
    bool    forward_                           = true;
    bool    operator==(const BridgeEnd&) const = default;
};

struct CurveBridge {
    std::array<BridgeEnd, 2> ends_{};
    bool                     trim_ = true;

    [[nodiscard]] bool Valid() const {
        for (const auto& end : ends_) {
            if (!(end.parameter_ >= 0 && end.parameter_ <= 1 && end.tension_ >= .01 &&
                  end.tension_ <= 5 && end.order_ <= 3)) {
                return false;
            }
        }
        return true;
    }

    bool operator==(const CurveBridge&) const = default;
};

// Keep the original piecewise natural cubic for projects predating interactive splines.
enum class SplineMode : uint8_t {
    LEGACY,
    THROUGH,
    CONTROL,
    CLOSED_THROUGH,
    CLOSED_CONTROL,
    NATURAL,     // v28 natural boundary conditions
    CENTRIPETAL  // v29 single span up to four clicks, then natural ends
};

inline bool ClosedSpline(SplineMode mode) {
    return mode == SplineMode::CLOSED_THROUGH || mode == SplineMode::CLOSED_CONTROL;
}

inline SplineMode CloseSpline(SplineMode mode) {
    return mode == SplineMode::CONTROL ? SplineMode::CLOSED_CONTROL : SplineMode::CLOSED_THROUGH;
}

enum class ExtrudeSource : uint8_t {
    TOPOLOGY,
    CURVE,
    REGION,  // v27: one source curve, regardless of neighbouring strokes
    PROFILE  // v28: bounded face of a coplanar drawing
};

/** @brief A curve id or the face of another piece in the unmodified snapshot. */
struct Cutter {
    uint32_t id_{};
    std::optional<uint32_t> piece_;
    bool operator==(const Cutter&) const = default;
};

struct SurfaceCut {
    std::vector<Cutter> tools_;
    // Unit camera normal frozen on switching to screen space. Otherwise use sketch normals.
    std::optional<glm::dvec3> direction_;
    bool extend_{};
    bool operator==(const SurfaceCut&) const = default;
};

enum class RebuildMethod : uint8_t { REFIT, POINTS, EXPLICIT };

struct CurveRebuild {
    RebuildMethod method_ = RebuildMethod::REFIT;
    bool corners_ = true;
    int points_ = 8, degree_ = 3, spans_ = 5;
    double tolerance_ = .01, weight_ = .5;

    bool Valid() const {
        return method_ <= RebuildMethod::EXPLICIT && points_ >= 2 && points_ <= 512 &&
               degree_ >= 1 && degree_ <= 16 && spans_ >= 1 && spans_ <= 512 - degree_ &&
               tolerance_ >= .001 && tolerance_ <= 1.e6 && weight_ >= 0. && weight_ <= 1.;
    }
    bool operator==(const CurveRebuild&) const = default;
};

/** @brief A replayable edit. For booleans the first body is the target. */
struct SurfaceOperation {
    SurfaceTool           tool_   = SurfaceTool::PUSH;
    SurfaceDomain         domain_ = SurfaceDomain::AUTO;
    uint32_t              piece_{};
    std::vector<uint32_t> ids_;
    int                   axis_ = 2;
    double                amount_{};
    /** @brief End radius, second setback or total instance count for multi-value commands. */
    double                        secondary_{};
    std::optional<SurfaceProfile> profile_{};

    // Drawing vertices use the support plane coordinates in model units.
    std::vector<glm::dvec2>    path_;
    bool                       keep_{}, extent_{};
    double                     pitch_{};
    int                        rows_  = 1;
    int                        sides_ = 6;
    std::optional<PlaneFrame>  plane_;
    std::optional<CurveBridge> bridge_;
    SplineMode                 spline_ = SplineMode::LEGACY;

    // MOVE_POLE addresses an independent curve and a pole by ids_, in model-local units.
    std::optional<glm::dvec3> pole_;
    bool                      knife_{};
    // Curve and region use one independent curve index in ids_, never a body edge.
    ExtrudeSource source_ = ExtrudeSource::TOPOLOGY;
    // Signed distance along the support normal. Coplanar sketches leave this empty.
    std::vector<double> depths_;
    // Boolean operands are ordered as targets followed by tools.
    uint32_t targets_ = 1;
    bool     slice_{};
    // Tangent arcs use the frozen support's origin and +U tangent at the first pick.
    bool     flip_arc_{}, tilt_circle_{};
    // In a picked cut, ids_ address bodies (BODY) or standalone curves (AUTO).
    // Absence preserves legacy center-plane SLICE operations.
    std::optional<SurfaceCut> cut_;
    // Unit vector in model space. The manipulator pivot is viewport-only.
    std::optional<glm::dvec3> extrude_axis_;
    // Signed inward draft in degrees along the positive extrusion axis.
    double extrude_draft_{};
    double extrude_wall_{};
    std::optional<CurveRebuild> rebuild_;

    // Indices in a successful result. Other targets are erased in descending
    // order and disconnected fragments are appended after the retained tools.
    [[nodiscard]] std::vector<uint32_t> RetainedTools() const;

    [[nodiscard]] bool GroupBoolean() const {
        return Boolean() && (slice_ || ids_.size() > 2 || targets_ != 1);
    }

    [[nodiscard]] glm::dvec3 StrokePoint(size_t i) const {
        return {path_.at(i), depths_.empty() ? 0. : depths_.at(i)};
    }

    [[nodiscard]] std::vector<glm::dvec3> StrokePath() const {
        std::vector<glm::dvec3> points;
        points.reserve(path_.size());
        for (size_t i = 0; i < path_.size(); ++i) {
            points.push_back(StrokePoint(i));
        }
        return points;
    }

    [[nodiscard]] bool Region() const {
        return source_ == ExtrudeSource::REGION || source_ == ExtrudeSource::PROFILE;
    }

    [[nodiscard]] bool FaceExtrude() const {
        return tool_ == SurfaceTool::EXTRUDE && domain_ == SurfaceDomain::FACE &&
               source_ == ExtrudeSource::TOPOLOGY;
    }

    [[nodiscard]] bool SolidExtrude() const {
        return FaceExtrude() || source_ == ExtrudeSource::PROFILE;
    }

    [[nodiscard]] bool TwoSided() const {
        return FaceExtrude() || FromCurve();
    }

    [[nodiscard]] bool FromCurve() const {
        return source_ != ExtrudeSource::TOPOLOGY;
    }

    [[nodiscard]] bool Stroke() const {
        return (tool_ >= SurfaceTool::LINE && tool_ <= SurfaceTool::SPIRAL) || CircularTool(tool_);
    }

    [[nodiscard]] bool ReverseCurve() const {
        return tool_ == SurfaceTool::REVERSE && domain_ == SurfaceDomain::EDGE;
    }

    [[nodiscard]] bool RefineCurve() const {
        return domain_ == SurfaceDomain::EDGE &&
               (tool_ == SurfaceTool::INSERT_U || tool_ == SurfaceTool::DEGREE_U);
    }

    [[nodiscard]] bool ChainEdit() const {
        return tool_ == SurfaceTool::JOIN_CURVES || tool_ == SurfaceTool::UNJOIN_CURVE;
    }

    [[nodiscard]] bool CurveEdit() const {
        return tool_ == SurfaceTool::REBUILD_CURVE || tool_ == SurfaceTool::OFFSET_CURVE || ChainEdit() || ReverseCurve() || RefineCurve() || (tool_ >= SurfaceTool::BRIDGE && tool_ <= SurfaceTool::SPLIT_CURVE);
    }

    [[nodiscard]] bool Boolean() const {
        return tool_ >= SurfaceTool::UNION && tool_ <= SurfaceTool::INTERSECT;
    }

    [[nodiscard]] bool Extended() const {
        return Stroke() || CurveEdit() || keep_ || extent_ || rows_ != 1 || pitch_ != 0. ||
               sides_ != 6;
    }

    static constexpr double kPlacementScale = .65;

    [[nodiscard]] bool Primitive() const {
        return tool_ >= SurfaceTool::BOX && tool_ <= SurfaceTool::DISK;
    }

    [[nodiscard]] bool Sketch() const {
        return tool_ >= SurfaceTool::RECTANGLE && tool_ <= SurfaceTool::HEXAGON;
    }

    [[nodiscard]] bool Outline() const {
        return Sketch() && profile_ && profile_->mode_ == ProfileMode::OUTLINE;
    }

    [[nodiscard]] bool Through() const {
        return profile_ && profile_->mode_ == ProfileMode::THROUGH;
    }

    // A cut at zero offset passes through the mass center. For a two-sided
    // extrusion either side alone may define a non-empty feature.
    [[nodiscard]] bool HasExtent() const {
        return amount_ != 0. || tool_ == SurfaceTool::SLICE || Through() || Outline() ||
               (TwoSided() && secondary_ != 0.);
    }

    [[nodiscard]] bool Array() const {
        return tool_ == SurfaceTool::LINEAR_ARRAY || tool_ == SurfaceTool::RADIAL_ARRAY;
    }

    [[nodiscard]] bool Paired() const {
        return TwoSided() || Array() || tool_ == SurfaceTool::VARIABLE ||
               tool_ == SurfaceTool::ASYMMETRIC || tool_ == SurfaceTool::ANGLED ||
               tool_ == SurfaceTool::CONIC;
    }

    bool operator==(const SurfaceOperation&) const = default;
};
}
#endif
