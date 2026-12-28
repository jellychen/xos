/**
 * @file dxf-path.h
 * @brief Describes planar DXF path entities and checked conversion.
 * @details C++20 adaptation of SolidCore path conversion. See solid/NOTICE.
 */

#ifndef TS_SOLID_IO_DXF_PATH_H
#define TS_SOLID_IO_DXF_PATH_H

#include "dxf-geometry.h"
#include "solid/curve/ellipse-arc.h"
#include "solid/curve/segment.h"
#include "solid/sketch/circle.h"

#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace XOS::TS::Solid {

/**
 * @brief Identifies the first failure without retaining a reference to the source sketch.
 */
struct DxfRefusal {
    /**
     * @brief Original index and count, absent for path-wide failures.
     */
    std::optional<std::pair<std::size_t, std::size_t>> piece_;

    /**
     * @brief Diagnostic suitable for display by the caller.
     */
    std::string reason_;
};

/**
 * @brief A successful owned result or its conversion failure.
 */
template <class T>
using DxfResult = std::variant<T, DxfRefusal>;

/**
 * @brief Controls which entities the path converter may emit.
 */
enum class DxfStyle {
    /**
     * @brief Preserve curves and spline control points.
     */
    EXACT,
    /**
     * @brief Pack continuous straight and circular runs into bulged polylines.
     */
    POLYLINE,
    /**
     * @brief Accept pre-fitted lines and circular arcs only.
     */
    ARCS
};

/**
 * @brief Deterministic scalar round trip. A null callback selects identity encoding.
 */
using DxfEncoding = std::optional<double> (*)(double);

/**
 * @brief Describes the writer, without replacing the original full precision geometry.
 */
struct DxfOptions {
    /**
     * @brief Shape representation and external arc fitting tolerance in millimetres.
     */
    DxfStyle style_     = DxfStyle::EXACT;
    double   tolerance_ = 1.e-9;

    /**
     * @brief Decode-after-write callbacks for lengths and dimensionless fields.
     */
    DxfEncoding length_ = nullptr, scalar_ = nullptr;

    /**
     * @brief Smallest ellipse ratio and full turn snapping distance in radians.
     */
    double min_ratio_ = 0., turn_snap_ = 0.;
};

/**
 * @brief A DXF arc with increasing counterclockwise angles modulo 360 degrees.
 */
struct DxfArc {
    /**
     * @brief Model-space center and radius, followed by angles in degrees.
     */
    glm::dvec2 center_;
    double     radius_, start_, end_;
};

/**
 * @brief An owned clamped single-span spline with Cartesian controls.
 */
struct DxfSpline {
    /**
     * @brief Original polynomial degree.
     */
    unsigned degree_;

    /**
     * @brief Nonhomogeneous control coordinates in source order.
     */
    std::vector<glm::dvec2> controls_;

    /**
     * @brief Full knot vector and optional positive control weights.
     */
    std::vector<double> knots_, weights_;
};

/**
 * @brief Origin and tangent of one quarter of the signed sweep of an outgoing edge.
 */
struct DxfVertex {
    /**
     * @brief Position in millimetres and signed bulge, zero for a straight edge.
     */
    glm::dvec2 point_;
    double     bulge_ = 0.;
};

/**
 * @brief A continuous run of line and arc segments.
 */
struct DxfPolyline {
    /**
     * @brief Departure data and optional open terminal point.
     */
    std::vector<DxfVertex> vertices_;

    /**
     * @brief Connects the last departure point directly to the first.
     */
    bool closed_ = false;
};

/**
 * @brief Owning output type. Circular angles use degrees, ellipse parameters use radians.
 */
using DxfShape = std::variant<PlanarLine, SketchCircle, DxfArc, EllipseArc, DxfSpline, DxfPolyline>;

/**
 * @brief Converts borrowed planar sketches into owned writer entities.
 */
class DxfPath {
public:

    /**
     * @brief Checks a source segment without consulting a writer.
     * @param piece Borrowed sketch geometry.
     * @param index Zero-based source index.
     * @param total Original path size.
     * @return First refusal or no value on success.
     */
    [[nodiscard]] static std::optional<DxfRefusal>
    AdmitPiece(const SketchSegment& piece, std::size_t index = 0, std::size_t total = 1);

    /**
     * @brief Checks the budget and every source piece before conversion.
     * @param path Borrowed source pieces in traversal order.
     * @param options Path style and scalar policies.
     * @return First refusal or no value on success.
     */
    [[nodiscard]] static std::optional<DxfRefusal> AdmitPath(
        std::span<const SketchSegment> path,
        const DxfOptions&              options = {});

    /**
     * @brief Preserves an individual curve or returns its original source location.
     * @param piece Source curve or externally fitted piece.
     * @param index Zero-based source index.
     * @param total Number of source pieces.
     * @param options Writer precision callbacks.
     * @return Owned analytic entity, spline or refusal.
     */
    [[nodiscard]] static DxfResult<DxfShape> ExactPiece(
        const SketchSegment& piece,
        std::size_t          index   = 0,
        std::size_t          total   = 1,
        const DxfOptions&    options = {});

    /**
     * @brief Looks for a complete circle or ellipse without sampling or fitting.
     * @param path Borrowed source geometry.
     * @param closed False skips recognition and admission.
     * @param options Writer style and encoding.
     * @return Single entity, empty optional for no match, or refusal.
     */
    [[nodiscard]] static DxfResult<std::optional<DxfShape>> RecognizedPath(
        std::span<const SketchSegment> path,
        bool                           closed,
        const DxfOptions&              options = {});

    /**
     * @brief Converts all pieces atomically and retains source order.
     * @param path Sketch pieces borrowed until return.
     * @param closed Allows recognition and closing a continuous polyline.
     * @param options Precision and style. Fit free-form curves before requesting ARCS.
     * @return Owned geometry or the first refusal, without partial output.
     */
    [[nodiscard]] static DxfResult<std::vector<DxfShape>> PathShapes(
        std::span<const SketchSegment> path,
        bool                           closed  = false,
        const DxfOptions&              options = {});

    /**
     * @brief Encloses every line and the complete support of every bulged edge.
     * @param vertices Borrowed vertices with outgoing signed bulges.
     * @param closed Adds a final edge to the first vertex.
     * @param maxVertices Upper limit on input vertices.
     * @param maxWork Upper limit in units of one per vertex and 512 per edge.
     * @return Outward rounded bounds or a path-level refusal.
     */
    [[nodiscard]] static DxfResult<DxfBounds> BulgedBounds(
        std::span<const DxfVertex> vertices,
        bool                       closed      = false,
        std::size_t                maxVertices = 200000,
        std::size_t                maxWork     = 64u << 20);
};

}

#endif
