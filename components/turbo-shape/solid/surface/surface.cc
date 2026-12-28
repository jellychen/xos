/**
 * @file surface.cc
 * @brief Validates analytic and spline shapes before exposing immutable surface handles.
 * @details C++20 adaptation of SolidCore and NVIDIA USD BRep v1.0.1 SMLib. See solid/NOTICE.
 */

#include "surface.h"

#include "solid/blend/variable-chart.h"
#include "solid/held/proof-definition.h"
#include "solid/nurbs/homogeneous.h"

#include "solid/query/surface-cell.h"
#include "solid/query/roll-chart.h"

#include <mutex>
#include <numbers>

namespace XOS::TS::Solid {

namespace {
/**
 * @brief Complete angular parameter interval in radians.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Checks all matrix columns and the homogeneous bottom row.
 * @param transform Placement applied to revolved points.
 * @return True for a finite nonsingular affine map.
 */
bool IsAffine(const glm::dmat4& transform) noexcept {
    for (int i = 0; i < 4; ++i) {
        if (!Detail::Finite(glm::dvec3(transform[i])) || transform[i].w != double(i == 3)) {
            return false;
        }
    }
    const double determinant = glm::determinant(glm::dmat3(transform));
    return std::isfinite(determinant) && determinant != 0.;
}
}

/**
 * @brief Owns immutable geometry and a lazily published sequence of spatial bounds.
 */
struct Surface::Data {
    SurfaceForm                                    form_;
    std::unique_ptr<const Detail::RollChart>       roll_;
    std::unique_ptr<const Detail::ProofDefinition> proof_;
    std::unique_ptr<const Detail::VariableChart>   variable_;
    mutable std::once_flag                         once_;
    mutable std::vector<Detail::SurfaceCell>       cells_;

    /**
     * @brief Moves the shape into the shared allocation.
     * @param form Validated surface form.
     * @param roll Original frame when this wall carries a trimmed fillet.
     */
    explicit Data(SurfaceForm&& form, const Detail::RollChart* roll = nullptr)
        : form_(std::move(form)),
          roll_(roll ? std::make_unique<const Detail::RollChart>(*roll) : nullptr) {
    }
};

/**
 * @brief Reads the immutable shape independently of the spatial index.
 * @return Form pointer for the lifetime of the handle or null.
 */
const SurfaceForm* Surface::Form() const noexcept {
    return form_ ? &form_->form_ : nullptr;
}

const Detail::VariableChart* Detail::VariableChart::Find(const Surface& band) noexcept {
    return band.form_ ? band.form_->variable_.get() : nullptr;
}

Surface Detail::VariableChart::Bind(const Surface& band) const {
    const auto* tensor = band.ControlNet();
    if (!tensor || !support_.ControlNet() || !(range_.x < range_.y)) {
        return {};
    }
    auto owner       = std::make_shared<Surface::Data>(SurfaceForm(*tensor));
    owner->variable_ = std::make_unique<const VariableChart>(*this);
    auto result      = band;
    result.form_     = std::move(owner);
    return result;
}

/**
 * @brief Accesses the sampled definition of an immutable support.
 * @param net Candidate tensor.
 * @return Its definition or null when no certification was deferred.
 */
const Detail::ProofDefinition* Detail::ProofDefinition::Find(const Surface& net) noexcept {
    return net.form_ ? net.form_->proof_.get() : nullptr;
}

/**
 * @brief Keeps proof metadata and spatial caches independent of the input handle.
 * @param net Checked tensor carrying the intended surface domain.
 * @return Independent immutable support or failure on a missing tensor.
 */
Surface Detail::ProofDefinition::Bind(const Surface& net) const {
    const auto* tensor = net.ControlNet();
    if (!tensor) {
        return {};
    }
    auto owner    = std::make_shared<Surface::Data>(SurfaceForm(*tensor));
    owner->proof_ = std::make_unique<const ProofDefinition>(*this);
    auto result   = net;
    result.form_  = std::move(owner);
    return result;
}

/**
 * @brief Constructs the spatial bounds on the first line query only.
 * @param surface Shared geometry handle.
 * @return Leaves owned by the surface, empty for an unsupported net.
 */
std::span<const Detail::SurfaceCell> Detail::SurfaceCell::Cached(const Surface& surface) {
    if (!surface.ControlNet()) {
        return {};
    }
    const auto& data = *surface.form_;
    std::call_once(data.once_, [&] {
        if (!SurfaceCells(surface, data.cells_, true)) {
            data.cells_.clear();
        }
    });
    return data.cells_;
}

/**
 * @brief Shares a validated shape without retaining any query-local evaluation state.
 * @param form Geometry to transfer.
 * @param domain Cached bounds and periods.
 */
Surface::Surface(SurfaceForm&& form, const ParameterDomain& domain)
    : form_(std::make_shared<const Data>(std::move(form))), domain_(domain) {
}

/**
 * @brief Rejects singular or nonfinite parameter frames.
 * @param plane Affine surface in world space.
 * @return Unbounded plane or an empty handle.
 */
Surface Surface::Plane(const PlaneForm& plane) {
    const SurfaceJet frame{plane.origin_, plane.du_, plane.dv_};
    if (!Detail::Finite(plane.origin_) || !frame.Normal()) {
        return {};
    }
    return Surface(plane, {});
}

/**
 * @brief Copies a borrowed control net only after validating its dimensions.
 * @param u Horizontal basis.
 * @param v Vertical basis.
 * @param controls Projective row-major coordinates.
 * @return A tensor patch or empty handle.
 */
Surface Surface::Nurbs(const Basis& u, const Basis& v, std::span<const glm::dvec4> controls) {
    if (controls.size() / u.Count() != v.Count() || controls.size() % u.Count()) {
        return {};
    }
    return Nurbs(Tensor{
        {               u,              v},
        {controls.begin(), controls.end()}
    });
}

/**
 * @brief Determines closed directions from clamping and the two boundary rows.
 * @param net Complete tensor data to validate and transfer.
 * @return A read-only tensor surface or empty handle.
 */
Surface Surface::Nurbs(Tensor&& net) {
    const auto width = net.basis_[0].Count(), height = net.basis_[1].Count();
    if (net.controls_.size() / width != height || net.controls_.size() % width ||
        !Detail::ValidControls(net.controls_)) {
        return {};
    }
    const double extent = Detail::Extent(net.controls_);
    net.origin_         = glm::dvec3(0.);
    if (extent > 0.) {
        const auto& start  = net.controls_.front();
        const auto  offset = glm::dvec3(start) / start.w;
        if (glm::length(offset) > 16. * extent) {
            net.origin_ = offset;
        }
    }
    ParameterDomain domain;
    for (int d = 0; d < 2; ++d) {
        const auto range = net.basis_[d].Range();
        domain.range_[d] = range;
        if (!net.basis_[d].IsClamped()) {
            continue;
        }
        const auto stride = d ? 1u : width, offset = d ? (height - 1) * width : width - 1;
        bool       closed = true;
        for (std::size_t i = 0; i < (d ? width : height); ++i) {
            if (!Detail::SameEnd(
                    net.controls_[i * stride], net.controls_[i * stride + offset], extent)) {
                closed = false;
                break;
            }
        }
        if (closed) {
            domain.period_[d] = range.y - range.x;
        }
    }
    return Surface(std::move(net), domain);
}

/**
 * @brief Measures the profile interval once and normalizes the rotation axis.
 * @param revolution Profile, orientation and affine placement.
 * @return The validated surface or empty handle.
 */
Surface Surface::Revolve(Revolution&& revolution) {
    const double length = glm::length(revolution.axis_);
    if (!(length > 0.) || !std::isfinite(length) || !Detail::Finite(revolution.origin_) ||
        !IsAffine(revolution.transform_)) {
        return {};
    }
    revolution.axis_ /= length;
    ParameterDomain domain;
    const int       d     = revolution.swap_ ? 1 : 0;
    const auto      range = revolution.profile_.Space().Range();
    domain.range_[d]      = range;
    if (revolution.profile_.IsClosed()) {
        domain.period_[d] = range.y - range.x;
    }
    domain.range_[1 - d]  = glm::dvec2{0., kTurn};
    domain.period_[1 - d] = kTurn;
    return Surface(std::move(revolution), domain);
}

/**
 * @brief Converts local axes to an orthonormal frame and validates the profile law.
 * @param form Analytic profile and placement.
 * @return A bounded surface with exact angular parameters, or empty handle.
 */
Surface Surface::Axial(const AxialForm& form) {
    return CreateAxial(form, nullptr);
}

/**
 * @brief Retains the native cylinder before moving the seam of the topological profile.
 * @param wall Normalized profile to be validated.
 * @return A wall sharing the lifetime of its fitted frame.
 */
Surface Detail::RollChart::Bind(const AxialForm& wall) const {
    return Surface::CreateAxial(wall, this);
}

/**
 * @brief Retrieves the original fit independently of the seam placement.
 * @param wall Immutable axial surface.
 * @return Chart owned by the wall, if present.
 */
const Detail::RollChart* Detail::RollChart::Find(const Surface& wall) noexcept {
    return wall.form_ ? wall.form_->roll_.get() : nullptr;
}

/**
 * @brief Normalizes the placement before publishing an axial support.
 * @param form Requested profile and placement.
 * @param roll Optional rolling frame used to regenerate the rational measurement support.
 * @return Validated axial surface or an empty handle.
 */
Surface Surface::CreateAxial(const AxialForm& form, const Detail::RollChart* roll) {
    AxialForm a = form;
    if (!Detail::Finite(a.origin_) || !std::isfinite(a.radius_) || !std::isfinite(a.end_radius_) ||
        !std::isfinite(a.height_) || a.radius_ <= 0.) {
        return {};
    }
    const double axisLength = glm::length(a.z_);
    if (!(axisLength > 0.) || !std::isfinite(axisLength)) {
        return {};
    }
    a.z_ /= axisLength;
    a.x_ -= glm::dot(a.x_, a.z_) * a.z_;
    const double radialLength = glm::length(a.x_);
    if (!(radialLength > 0.) || !std::isfinite(radialLength)) {
        return {};
    }
    a.x_ /= radialLength;
    if (std::abs(glm::dot(a.z_, a.x_)) > 1.e-12) {
        return {};
    }
    ParameterDomain domain;
    domain.range_[0] = glm::dvec2{0., kTurn};
    domain.period_.x = kTurn;
    if (a.kind_ == AxialKind::LINEAR) {
        if (!(a.height_ > 0.) || a.end_radius_ < 0.) {
            return {};
        }
        domain.range_[1] = glm::dvec2{0., a.height_};
    } else if (a.kind_ == AxialKind::SPHERE) {
        domain.range_[1] = glm::dvec2{-kTurn / 4., kTurn / 4.};
    } else if (a.kind_ == AxialKind::TORUS) {
        if (!(a.end_radius_ > 0. && a.end_radius_ < a.radius_)) {
            return {};
        }
        domain.range_[1] = glm::dvec2{0., kTurn};
        domain.period_.y = kTurn;
    } else {
        return {};
    }
    Surface result;
    result.form_   = std::make_shared<const Data>(a, roll);
    result.domain_ = domain;
    return result;
}

/**
 * @brief Extracts a tensor section in the knot insertion order of N_SrfExtractIsoCrv.
 * @param fixed Zero for a constant U and one for a constant V.
 * @param t Native parameter of the section.
 * @return Exact projective control polygon in the remaining space.
 */
std::optional<Curve> Surface::IsoCurve(unsigned fixed, double t) const {
#if defined(__clang__)
#pragma clang fp contract(off)
#endif
    const auto* net = ControlNet();
    if (!net || fixed > 1 || !std::isfinite(t)) {
        return {};
    }
    const auto& space  = net->basis_[fixed];
    const auto& free   = net->basis_[1 - fixed];
    const auto  width  = net->basis_[0].Count();
    const auto  range  = space.Range();
    const auto  knots  = space.Knots();
    const auto  degree = space.Degree();
    const auto  step   = fixed ? width : 1;
    const auto  next   = fixed ? 1 : width;

    /*
     * The original boundary branch copies a whole row or column even for
     * an unclamped basis. A full interior break has no unique section.
     */
    std::size_t first = 0;
    unsigned    depth = 0;
    if (t == range.y) {
        first = space.Count() - 1;
    } else if (t != range.x) {
        const auto span   = space.Span(t);
        first             = span - degree;
        unsigned repeated = 0;
        while (repeated <= degree && knots[span - repeated] == t) {
            ++repeated;
        }
        if (repeated > degree) {
            return {};
        }
        depth = degree - repeated;
    }
    const auto* start = net->controls_.data() + first * step;
    if (!depth && next == 1) {
        return Curve::Create(free, std::span(start, free.Count()));
    }

    /*
     * Share the triangular insertion factors across the free direction.
     * The degree limit is sixteen. Each pass consumes one fewer pole.
     */
    std::array<glm::dvec2, 16 * 17 / 2> factors;
    std::size_t                         offset = 0;
    for (unsigned level = 1; level <= depth; ++level) {
        for (unsigned j = 0; j <= depth - level; ++j) {
            const double lo    = knots[first + level + j];
            const double hi    = knots[first + degree + j + 1];
            const double alpha = (t - lo) / (hi - lo);
            factors[offset++]  = {alpha, 1. - alpha};
        }
    }

    std::vector<glm::dvec4> controls;
    controls.reserve(free.Count());
    std::array<glm::dvec4, 17> row;
    for (std::size_t i = 0; i < free.Count(); ++i) {
        for (unsigned j = 0; j <= depth; ++j) {
            row[j] = start[i * next + j * step];
        }
        offset = 0;
        for (unsigned remaining = depth; remaining > 0; --remaining) {
            for (unsigned j = 0; j < remaining; ++j) {
                const auto w = factors[offset++];
                row[j]       = w.x * row[j + 1] + w.y * row[j];
            }
        }
        controls.push_back(row[0]);
    }
    return Curve::Adopt(Basis(free), std::move(controls));
}

/**
 * @brief Keeps unsupported endpoint lines out of edge construction.
 * @param fixed Index of the constant parameter.
 * @param t Requested native coordinate.
 * @return Supported section or no value if the domain, support or weights are invalid.
 */
std::optional<Curve> Surface::IsoCurveChecked(unsigned fixed, double t) const {
    const auto* net = ControlNet();
    if (!net || fixed > 1 || !std::isfinite(t)) {
        return {};
    }
    const auto& space = net->basis_[fixed];
    const auto  range = space.Range();
    const auto  knots = space.Knots();
    if (t < range.x || t > range.y) {
        t = domain_.Wrap({t, t})[fixed];
        if (!(t >= range.x && t <= range.y)) {
            return {};
        }
    }
    if ((t == range.x && (knots[1] != t || space.Span(t) != space.Degree())) ||
        (t == range.y && (knots[knots.size() - 2] != t || space.Span(t) + 1 != space.Count()))) {
        return {};
    }
    auto section = IsoCurve(fixed, t);
    if (!section || !std::ranges::all_of(section->Controls(), [](const auto& h) {
            return h.w > 0. && Detail::CanDivide(h.w) && Detail::Finite(glm::dvec3(h) / h.w);
        })) {
        return {};
    }
    return section;
}

}
