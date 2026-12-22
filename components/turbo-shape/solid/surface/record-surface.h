/**
 * @file record-surface.h
 * @brief Prepares portable surface records for repeated read-only evaluation.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_SURFACE_RECORD_SURFACE_H
#define TS_SOLID_SURFACE_RECORD_SURFACE_H

#include "projector.h"
#include "record-axis.h"

namespace XOS::TS::Solid {

/**
 * @brief Preserves unbounded axial domains, native frames and torus angle origins.
 */
class RecordSurface {
public:

    /**
     * @brief Adopts a validated native plane, tensor or placed revolution.
     * @param surface Immutable parametric surface.
     * @return Evaluator retaining the native parameterization or no value.
     */
    [[nodiscard]] static std::optional<RecordSurface> Read(Surface surface);

    /**
     * @brief Reads a plane defined by its origin and two points at unit parameters.
     * @param origin Reference position.
     * @param uPoint Position at unit U and zero V.
     * @param vPoint Position at zero U and unit V.
     * @return Plane or no value for singular axes.
     */
    [[nodiscard]] static std::optional<RecordSurface>
    PlaneThrough(glm::dvec3 origin, glm::dvec3 uPoint, glm::dvec3 vPoint);

    /**
     * @brief Reads an analytic surface without introducing a finite height or changing its axes.
     * @param axis Analytic record with a slope for cones and tube origin for tori.
     * @return Evaluator or no value for invalid geometry.
     */
    [[nodiscard]] static std::optional<RecordSurface> Read(const RecordAxis& axis);

    /**
     * @brief Infers both degrees and transposes the record into contiguous U rows.
     * @param knots Full U and V knot sequences.
     * @param rows Homogeneous control rows indexed by U then V.
     * @return Owning evaluator or no value for invalid or ragged data.
     */
    [[nodiscard]] static std::optional<RecordSurface> ReadSpline(
        std::array<std::vector<double>, 2>       knots,
        std::span<const std::vector<glm::dvec4>> rows);

    /**
     * @brief Evaluates a point at the original parameters.
     * @param uv Native parameter pair.
     * @return Position or no value when unresolved.
     */
    [[nodiscard]] std::optional<glm::dvec3> Point(glm::dvec2 uv) const noexcept;

    /**
     * @brief Evaluates the point and both first partial derivatives.
     * @param uv Native parameter pair.
     * @return Point and first derivatives with higher entries zero, or no value.
     */
    [[nodiscard]] std::optional<SurfaceJet> Derivs(glm::dvec2 uv) const noexcept;

    /**
     * @brief Evaluates the triangular derivative table up to total order four.
     * @param uv Native parameter pair.
     * @return Derivatives indexed by U then V or no value when unresolved.
     */
    [[nodiscard]] std::optional<SurfacePartials> Partials(glm::dvec2 uv) const noexcept;

    /**
     * @brief Finds native parameters and verifies the spatial residual.
     * @param point World position.
     * @param accept Nonnegative maximum distance, infinity for an unrestricted projection.
     * @param near Optional hint, also used on the axis of a round surface.
     * @return Parameters or no value if the distance check or iteration failed.
     */
    [[nodiscard]] std::optional<glm::dvec2>
    Project(glm::dvec3 point, double accept, std::optional<glm::dvec2> near = {}) const;

    /**
     * @brief Reports ranges and periods in native coordinates.
     * @return The evaluator's parameter domain by value.
     */
    [[nodiscard]] ParameterDomain Domain() const noexcept {
        return domain_;
    }

    /**
     * @brief Exposes the original analytic description or native surface.
     * @return Read-only view valid while this evaluator lives.
     */
    [[nodiscard]] const std::variant<Surface, RecordAxis>& Form() const& noexcept {
        return form_;
    }

    /**
     * @brief Disallows borrowing the form of a temporary.
     */
    const std::variant<Surface, RecordAxis>& Form() const&& = delete;

private:

    /**
     * @brief Initializes an evaluator before its geometry is assigned.
     */
    RecordSurface() = default;

    /**
     * @brief Immutable native surface or an untrimmed analytic record.
     */
    std::variant<Surface, RecordAxis> form_;
    /**
     * @brief Original parameter limits and seam periods.
     */
    ParameterDomain domain_;
    /**
     * @brief Reusable projection starts for native surfaces only.
     */
    struct Starts;
    /**
     * @brief Shared projection state retained by evaluator copies.
     */
    std::shared_ptr<Starts> starts_;
};

}

#endif
