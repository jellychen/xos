/**
 * @file rotational-sweep.cc
 * @brief Joins rational rotation patches with oriented disk, annulus and end trims.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "rotational-sweep.h"
#include "solid/surface/cylinder.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Ring             = std::vector<std::uint32_t>;
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Converts radians to the native quadratic circle coordinate.
 * @param angle Angle in the closed interval from zero to a full turn.
 * @return Parameter between zero and four.
 */
double Longitude(double angle) noexcept {
    const auto quadrant = std::floor(angle / (.5 * std::numbers::pi));
    const auto half     = .5 * (angle - quadrant * (.5 * std::numbers::pi));
    const auto sine     = std::sin(half);
    return quadrant + sine / (sine + std::sin(.25 * std::numbers::pi - half));
}

/**
 * @brief Private candidate sharing a unique vertex per profile point and longitude.
 */
class Sweep {
public:

    /**
     * @brief Chooses chart breaks no farther apart than half a turn.
     * @param section Validated and oriented radius-height data.
     * @param curves Aligned rational meridians where present.
     * @param angle Sweep in radians.
     */
    Sweep(const Section& section, std::span<const std::optional<Curve>> curves, double angle)
        : section_(section),
          curves_(curves),
          size_(unsigned(section.points_.size())),
          full_(angle == kTurn) {
        const auto& frame = section_.frame_;
        count_            = angle > std::numbers::pi ? 2 : 1;
        // Bound pole fans by a quadrant. The collapsed row has no
        // azimuthal tangent from which to derive a half-turn frame.
        bool pole = false;
        for (unsigned i = 0; i < size_; ++i) {
            const auto a = section.points_[i], b = section.points_[section.next_[i]];
            if ((a.x == 0.) != (b.x == 0.) && (a.y != b.y || (!curves.empty() && curves[i]))) {
                pole = true;
            }
        }
        // A chart just past a quarter turn creates a second, tiny span.
        // Keep its angular scale above the packed mesh's sagitta resolution.
        constexpr double quarter = .5 * std::numbers::pi;
        const double     excess  = angle / count_ - quarter;
        const bool       shortSpan =
            excess > 0. && excess * excess < std::numeric_limits<float>::epsilon();
        if (pole || !curves.empty() || shortSpan) {
            count_ = unsigned(std::ceil(angle / quarter));
        }
        // Start each chart at its own zero. A global quadrant boundary can
        // otherwise introduce an arbitrarily short knot span near a pole.
        span_ = {0., Longitude(angle / count_)};
        const std::array directions{frame.du_, frame.dv_, -frame.du_, -frame.dv_};
        for (unsigned k = 0; k <= count_; ++k) {
            const auto t = angle * k / count_;
            rays_[k]     = full_ ? directions[(4 * k / count_) % 4]
                                 : std::cos(t) * frame.du_ + std::sin(t) * frame.dv_;
        }
        indices_.assign((count_ + 1) * size_, UINT32_MAX);
        points_.reserve(indices_.size());
        faces_.reserve(size_ * count_ + 2);
        edges_.reserve(size_ * count_);
    }

    /**
     * @brief Builds circles only once and omits generators lying on the axis.
     * @return Validated solid with no retained construction state.
     */
    Body Build() {
        for (unsigned i = 0; i < size_; ++i) {
            const auto p = section_.points_[i];
            const auto j = section_.next_[i];
            const auto q = section_.points_[j];
            if (p.x > 0.) {
                for (unsigned k = 0; k < count_; ++k) {
                    auto arc = RimCurve(Frame(p.y, k), p.x, span_);
                    if (!arc) {
                        return {};
                    }
                    edges_.push_back({
                        {Vertex(i, k), Vertex(i, k + 1)},
                        std::move(*arc), Rim(i, k)
                    });
                }
            }
            const auto* curve = curves_.empty() || !curves_[i] ? nullptr : &*curves_[i];
            if (!curve && !p.x && !q.x) {
                continue;
            }
            if (!curve && p.y == q.y) {
                Deck(i, j);
                continue;
            }
            for (unsigned k = 0; k < count_; ++k) {
                if (!Wall(i, j, k, curve)) {
                    return {};
                }
            }
        }
        if (!full_) {
            Cap(0);
            Cap(count_);
        }
        return Body::FromPatches(points_, faces_, edges_);
    }

private:

    /**
     * @brief Moves the support plane along the rotation axis.
     * @param height Signed axial coordinate.
     * @param k First station of the sector.
     * @return Orthonormal placement for one rim.
     */
    PlaneForm Frame(double height, unsigned k = 0) const noexcept {
        return {
            section_.frame_.origin_ + height * section_.normal_,
            rays_[k],
            glm::cross(section_.normal_, rays_[k])};
    }

    /**
     * @brief Identifies the two ends of a complete rotation.
     * @param k Station.
     * @return Canonical station index.
     */
    unsigned Station(unsigned k) const noexcept {
        return full_ && k == count_ ? 0 : k;
    }

    /**
     * @brief Allocates axis points only when visible on the boundary.
     * @param i Meridian point.
     * @param k Station index.
     * @return Shared vertex ID.
     */
    unsigned Vertex(unsigned i, unsigned k) {
        const auto p     = section_.points_[i];
        const auto slot  = p.x == 0. ? 0 : Station(k);
        auto&      index = indices_[slot * size_ + i];
        if (index == UINT32_MAX) {
            index = unsigned(points_.size());
            points_.push_back(Frame(p.y).origin_ + p.x * rays_[slot]);
        }
        return index;
    }

    /**
     * @brief Distinguishes arcs that have the same two endpoints.
     * @param i Meridian point.
     * @param k Sector.
     * @return Nonzero edge identity.
     */
    unsigned Rim(unsigned i, unsigned k) const noexcept {
        return 1 + k * size_ + i;
    }

    /**
     * @brief Shares a generator between sectors or between the two planar caps.
     * @param i Starting meridian point.
     * @param k Station index.
     * @return Nonzero edge identity.
     */
    unsigned Generator(unsigned i, unsigned k) const noexcept {
        const auto axial =
            section_.points_[i].x == 0. && section_.points_[section_.next_[i]].x == 0.;
        return Rim(i, count_ + (axial ? 0 : Station(k)));
    }

    /**
     * @brief Appends a circular chain in the requested orientation.
     * @param face Receiving trim metadata.
     * @param ring Destination vertex loop.
     * @param i Meridian point.
     * @param forward Increasing longitude.
     */
    void Arc(TrimmedFace& face, Ring& ring, unsigned i, bool forward) {
        if (section_.points_[i].x == 0.) {
            return;
        }
        for (unsigned k = 0; k < count_; ++k) {
            ring.push_back(Vertex(i, forward ? k : count_ - k));
            face.edge_ids_.push_back(Rim(i, forward ? k : count_ - 1 - k));
        }
    }

    /**
     * @brief Emits a single planar face for a swept radial segment.
     * @param i Start of the segment.
     * @param j End of the segment.
     */
    void Deck(unsigned i, unsigned j) {
        const auto a = section_.points_[i], b = section_.points_[j];
        auto&      face = faces_.emplace_back();
        face.surface_   = Surface::Plane(Frame(a.y));
        face.reversed_  = a.x < b.x;
        if (full_) {
            Arc(face, face.outer_, face.reversed_ ? j : i, !face.reversed_);
            const auto inner = face.reversed_ ? i : j;
            if (section_.points_[inner].x > 0.) {
                Arc(face, face.holes_.emplace_back(), inner, face.reversed_);
            }
        } else {
            Arc(face, face.outer_, i, true);
            face.outer_.push_back(Vertex(i, count_));
            face.edge_ids_.push_back(Generator(i, count_));
            Arc(face, face.outer_, j, false);
            face.outer_.push_back(Vertex(j, 0));
            face.edge_ids_.push_back(Generator(i, 0));
        }
    }

    /**
     * @brief Multiplies rational angular weights by the profile weights without fitting.
     * @param i Starting vertex.
     * @param j Ending vertex.
     * @param k Index of the starting ray.
     * @param curve Optional local rational meridian, otherwise a pole segment.
     * @return Native U-angle tensor or invalid surface.
     */
    Surface Product(unsigned i, unsigned j, unsigned k, const Curve* curve) const {
        const auto circle = RimCurve({}, 1., span_);
        if (!circle) {
            return {};
        }
        const auto       frame = Frame(0., k);
        const auto       a = section_.points_[i], b = section_.points_[j];
        const std::array ends{glm::dvec4(a, 0., 1.), glm::dvec4(b, 0., 1.)};
        const auto       row = curve ? curve->Controls() : std::span<const glm::dvec4>(ends);
        const auto       line =
            curve ? std::optional<Basis>{} : Basis::Create(1, std::array{0., 0., 1., 1.});
        if (!curve && !line) {
            return {};
        }
        Tensor net{
            {circle->Space(), curve ? curve->Space() : *line},
            {}
        };
        net.controls_.reserve(row.size() * circle->Controls().size());
        for (const auto p : row) {
            const auto center = p.w * frame.origin_ + p.y * section_.normal_;
            for (const auto r : circle->Controls()) {
                net.controls_.emplace_back(
                    r.w * center + p.x * (r.x * frame.du_ + r.y * frame.dv_), p.w * r.w);
            }
        }
        return Surface::Nurbs(std::move(net));
    }

    /**
     * @brief Joins one longitudinal wall to the neighboring generators and rims.
     * @param i First profile point.
     * @param j Next profile point.
     * @param k Sector.
     * @param curve Optional native curved segment.
     * @return True when all needed isocurves were obtained.
     */
    bool Wall(unsigned i, unsigned j, unsigned k, const Curve* curve) {
        const auto a = section_.points_[i], b = section_.points_[j];
        auto&      face = faces_.emplace_back();
        if (!curve && a.x > 0. && b.x > 0.) {
            face.reversed_ = b.y < a.y;
            const auto lo = face.reversed_ ? b : a, hi = face.reversed_ ? a : b;
            face.surface_ = Surface::FrustumPatch(Frame(lo.y, k), lo.x, hi.x, hi.y - lo.y, span_);
        } else {
            face.surface_ = Product(i, j, k, curve);
        }
        if (!face.surface_) {
            return false;
        }
        if (curve) {
            for (unsigned s = k; s <= k + 1; ++s) {
                if (s != k && (full_ || s < count_)) {
                    continue;
                }
                auto meridian = face.surface_.IsoCurveChecked(0, span_[s - k]);
                if (!meridian) {
                    return false;
                }
                edges_.push_back({
                    {Vertex(i, s), Vertex(j, s)},
                    std::move(*meridian), Generator(i, s)
                });
            }
        }
        if (a.x > 0.) {
            face.outer_.push_back(Vertex(i, k));
            face.edge_ids_.push_back(Rim(i, k));
        }
        face.outer_.push_back(Vertex(i, k + 1));
        face.edge_ids_.push_back(Generator(i, k + 1));
        if (b.x > 0.) {
            face.outer_.push_back(Vertex(j, k + 1));
            face.edge_ids_.push_back(Rim(j, k));
        }
        face.outer_.push_back(Vertex(j, k));
        face.edge_ids_.push_back(Generator(i, k));
        return true;
    }

    /**
     * @brief Closes a partial sweep, reversing the far end and every hole.
     * @param k First or last station.
     */
    void Cap(unsigned k) {
        auto& face     = faces_.emplace_back();
        face.surface_  = Surface::Plane({section_.frame_.origin_, rays_[k], section_.normal_});
        face.reversed_ = k != 0;
        for (std::size_t l = 1; l < section_.offsets_.size(); ++l) {
            auto&      ring  = l == 1 ? face.outer_ : face.holes_.emplace_back();
            const auto start = section_.offsets_[l - 1], end = section_.offsets_[l];
            for (auto s = start; s < end; ++s) {
                const auto i = k ? end - 1 - (s - start) : s;
                ring.push_back(Vertex(k ? section_.next_[i] : i, k));
                face.edge_ids_.push_back(Generator(i, k));
            }
        }
    }

    /**
     * @brief Oriented section with loop boundaries.
     */
    const Section& section_;
    /**
     * @brief Optional rational generator for each section segment.
     */
    std::span<const std::optional<Curve>> curves_;
    /**
     * @brief Section vertex count and angular interval count.
     */
    unsigned size_, count_;
    /**
     * @brief Identifies the final meridian with the first.
     */
    bool full_;
    /**
     * @brief Local quarter-turn parameter domain shared by all sectors.
     */
    glm::dvec2 span_{};
    /**
     * @brief Unit radial directions at sector boundaries.
     */
    std::array<glm::dvec3, 5> rays_{};
    /**
     * @brief Shared vertex identifiers indexed by station and section point.
     */
    Ring indices_;
    /**
     * @brief Positions of the retained vertices.
     */
    std::vector<glm::dvec3> points_;
    /**
     * @brief Oriented planar trims and tensor walls.
     */
    std::vector<TrimmedFace> faces_;
    /**
     * @brief Explicit shared circular and meridian edges.
     */
    std::vector<CurveEdge> edges_;
};
}

/**
 * @brief Applies the operation angle limits and excludes isolated axis contacts on full turns.
 * @param section Meridian loops.
 * @param angle Requested radians.
 * @param curves Optional ordered meridian splines.
 * @return A validated closed body.
 */
Body RotationalSweep(
    const Section&                        section,
    double                                angle,
    std::span<const std::optional<Curve>> curves) {
    if (!(angle >= kTurn * (1.e-6 / 360.) && angle <= kTurn * (1. + 1.e-12)) ||
        section.low_.x < 0. || section.high_.x <= 0.) {
        return {};
    }
    if (angle >= kTurn * (359.99999 / 360.)) {
        angle = kTurn;
        if (section.offsets_.size() != 2) {
            return {};
        }
        for (unsigned i = 0; i < section.points_.size(); ++i) {
            const auto j = section.next_[i], k = section.next_[j];
            if (section.points_[i].x > 0. && section.points_[j].x == 0. &&
                section.points_[k].x > 0.) {
                return {};
            }
        }
    }
    return Sweep(section, curves, angle).Build();
}
}
