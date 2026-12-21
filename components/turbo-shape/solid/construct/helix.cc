/**
 * @file helix.cc
 * @brief Constructs clamped rational walls and shared trims for screw motion.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "helix.h"
#include "loft-section.h"
#include "solid/nurbs/screw.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point   = glm::dvec3;
using Control = glm::dvec4;

/**
 * @brief Angles are radians except at the public law knots.
 */
constexpr double kTurn = 2. * std::numbers::pi;

/**
 * @brief Total rational span budget across the entire screw.
 */
constexpr unsigned kMaxSpans = 12000;

/**
 * @brief Converts a positive homogeneous control to a model point.
 * @param p Weighted control.
 * @return World position.
 */
Point Position(Control p) {
    return Point(p) / p.w;
}

/**
 * @brief Checks input limits before measuring a section or allocating nets.
 * @param h Borrowed screw parameters.
 * @return True for a finite axis, signed pitch and increasing radial law.
 */
bool Valid(const Helix& h) {
    const auto origin = glm::abs(h.axis_.origin_);
    const auto length = glm::length(h.axis_.direction_);
    if (!(length > 1.e-12 && std::isfinite(length) && origin.x <= 1.e9 && origin.y <= 1.e9 &&
          origin.z <= 1.e9 && std::abs(h.pitch_) > 1.e-6 && std::abs(h.pitch_) < 1.e9 &&
          h.turns_ >= .001 && h.turns_ <= kMaxSpans / 8. && h.tolerance_ >= 1.e-6 &&
          h.tolerance_ < 1.e3 && h.law_.size() <= 1024)) {
        return false;
    }

    double previous = -1.;
    for (const auto knot : h.law_) {
        if (!(knot.x >= 0. && knot.x <= h.turns_ && knot.x > previous && std::abs(knot.y) < 1.e9)) {
            return false;
        }
        previous = knot.x;
    }
    return true;
}

/**
 * @brief Evaluates radial displacement before turning the section.
 * @param h Validated screw parameters.
 * @param turn Position in revolutions.
 * @return Interpolated offset with constant extensions.
 */
double Offset(const Helix& h, double turn) {
    if (h.law_.empty()) {
        return 0.;
    }
    const auto end = std::ranges::lower_bound(h.law_, turn, {}, &glm::dvec2::x);
    if (end == h.law_.begin()) {
        return end->y;
    }
    const auto start = *(end - 1);
    return end == h.law_.end() ? start.y
                               : std::lerp(start.y, end->y, (turn - start.x) / (end->x - start.x));
}

/**
 * @brief Finds a span count covering both axial and changing radial displacement.
 * @param h Validated screw motion.
 * @param angle Width of the interval in radians.
 * @param delta Change of radial offset across the entire interval.
 * @return Number of quadratic spans or zero when the station budget is exceeded.
 */
unsigned SpanCount(const Helix& h, double angle, double delta) {
    const auto rise  = std::abs(h.pitch_) / kTurn;
    const auto rate  = std::abs(delta) / angle;
    auto       width = std::min(kTurn / 8., std::cbrt(h.tolerance_ / (.008 * rise)));
    /*
     * In a frame rotating with the ideal circle the normalized radial
     * displacement is (s + i u)/(1 + i s u), u = tan(width/4).
     * For positive s the desired angle fraction lies between s and
     * the real part. The complex error is therefore at most u.
     */
    while (rise * Detail::ScrewLiftError(.5 * width) + .5 * rate * width * std::tan(.25 * width) >
           h.tolerance_) {
        width *= .99;
        if (width * kMaxSpans < angle) {
            return 0;
        }
    }
    const auto count = std::ceil(angle / width);
    return count >= 1. && count <= kMaxSpans ? unsigned(count) : 0;
}

/**
 * @brief A single homogeneous row transform reused by every profile control.
 */
struct Station {
    /**
     * @brief Cosine, sine, rational weight, signed lift and radial displacement.
     */
    double cosine_, sine_, weight_, lift_, shift_;

    /**
     * @brief Builds a row at an endpoint or the weighted middle of a span.
     * @param angle Rotation in radians.
     * @param weight One at endpoints or the half angle cosine.
     * @param lift Axial travel.
     * @param shift Radial travel.
     */
    Station(double angle, double weight, double lift, double shift)
        : cosine_(std::cos(angle)),
          sine_(std::sin(angle)),
          weight_(weight),
          lift_(lift),
          shift_(shift) {
    }
};

/**
 * @brief Local screw coordinates, also supplying the two meridian end planes.
 */
struct Frame {
    /**
     * @brief Axis origin, unit axis and starting radial unit direction.
     */
    Point origin_, axis_, radial_;

    /**
     * @brief Turns a displacement perpendicular to the axis.
     * @param p Radial vector.
     * @param s Precomputed station.
     * @return Turned displacement.
     */
    Point Turn(Point p, const Station& s) const {
        return s.cosine_ * p + s.sine_ * glm::cross(axis_, p);
    }

    /**
     * @brief Applies the common homogeneous motion to one profile control.
     * @param p Original weighted profile point.
     * @param s Precomputed station.
     * @return Product-weight control on the wall.
     */
    Control Apply(Control p, const Station& s) const {
        const auto v      = Position(p) - origin_;
        const auto z      = glm::dot(v, axis_);
        const auto radial = v - z * axis_ + s.shift_ * radial_;
        return p.w *
               Control(s.weight_ * (origin_ + (z + s.lift_) * axis_) + Turn(radial, s), s.weight_);
    }
};

/**
 * @brief Partitions a helix at slope changes and cylinder seams.
 * @param h Motion and requested wall layout.
 * @param cylinder Whether a generator runs parallel to the axis.
 * @return Increasing break points in turns, including both ends.
 */
std::vector<double> Breaks(const Helix& h, bool cylinder) {
    std::vector<double> turns{0., h.turns_};
    for (const auto p : h.law_) {
        if (p.x > 0. && p.x < h.turns_) {
            turns.push_back(p.x);
        }
    }
    if (cylinder) {
        for (double t = .5; t < h.turns_ - .0625; t += .5) {
            const auto it = std::ranges::lower_bound(h.law_, t, {}, &glm::dvec2::x);
            if ((it == h.law_.end() || it->x - t >= .0625) &&
                (it == h.law_.begin() || t - (it - 1)->x >= .0625)) {
                turns.push_back(t);
            }
        }
    }
    std::sort(turns.begin(), turns.end());
    return turns;
}

/**
 * @brief One interval fitting a clamped quadratic chart with at most 4096 controls.
 */
struct Piece {
    /**
     * @brief Absolute start and end turns with equally spaced rational spans.
     */
    double   begin_, end_;
    unsigned spans_;
};

/**
 * @brief Subdivides oversized pieces at original span boundaries before allocating surfaces.
 * @param h Validated motion.
 * @param breaks Slope and layout boundaries in turns.
 * @return Ordered chart pieces, empty when the total refinement is out of budget.
 */
std::vector<Piece> Plan(const Helix& h, std::span<const double> breaks) {
    std::vector<Piece> pieces;
    pieces.reserve(breaks.size() - 1);
    unsigned budget = kMaxSpans;
    for (unsigned i = 1; i < breaks.size(); ++i) {
        const auto a = breaks[i - 1], b = breaks[i];
        const auto n = SpanCount(h, (b - a) * kTurn, Offset(h, b) - Offset(h, a));
        if (!n || n > budget) {
            return {};
        }
        budget -= n;
        double first = a;
        for (unsigned start = 0; start < n; start += 2047) {
            const auto count = std::min(n - start, 2047u);
            const auto last  = std::lerp(a, b, double(start + count) / n);
            pieces.push_back({first, last, count});
            first = last;
        }
    }
    return pieces;
}

/**
 * @brief Forms one wall chart while keeping the original span widths across cylinder seams.
 * @param h Motion and requested layout.
 * @param pieces Angular pieces after refinement.
 * @param next First unprocessed piece index, advanced on success.
 * @param rows Reusable row transforms.
 * @return Angular basis or failure for unresolved adjacent knots.
 */
std::optional<Basis> Stations(
    const Helix&           h,
    std::span<const Piece> pieces,
    unsigned&              next,
    std::vector<Station>&  rows) {
    std::vector<double> knots;
    knots.push_back(kTurn * pieces[next].begin_);
    rows.clear();
    while (next < pieces.size()) {
        const auto [a, b, n] = pieces[next];
        if (rows.size() + 2 * n > 4095) {
            break;
        }
        const auto lo = Offset(h, a), hi = Offset(h, b);
        const auto weight = std::cos(.5 * kTurn * (b - a) / n);
        for (unsigned i = rows.empty() ? 0 : 1; i <= 2 * n; ++i) {
            const auto t     = double(i) / (2 * n);
            const auto turn  = std::lerp(a, b, t);
            const auto angle = kTurn * turn;
            if (!(i % 2)) {
                knots.insert(knots.end(), 2, angle);
            }
            rows.emplace_back(angle, i % 2 ? weight : 1., h.pitch_ * turn, std::lerp(lo, hi, t));
        }
        ++next;
        if (!h.continuous_flanks_ || std::ranges::binary_search(h.law_, b, {}, &glm::dvec2::x)) {
            break;
        }
    }
    knots.push_back(kTurn * pieces[next - 1].end_);
    return Basis::Adopt(2, std::move(knots));
}

/**
 * @brief Builds all walls from the initial profile, avoiding accumulated rotations.
 * @param section Oriented section with validated chain offsets.
 * @param h Validated screw motion.
 * @param frame Fixed screw coordinates.
 * @param cylinder Split at half turns when the profile has axial edges.
 * @return Complete checked body or failure without publishing partial geometry.
 */
Body Build(const Detail::LoftSection& section, const Helix& h, const Frame& frame, bool cylinder) {
    const auto pieces = Plan(h, Breaks(h, cylinder));
    const auto count  = unsigned(section.curves_.size());
    if (!count || pieces.empty() || pieces.size() + 1 > 65536 / count) {
        return {};
    }

    std::vector<TrimmedFace> faces;
    std::vector<CurveEdge>   edges;
    std::vector<Point>       vertices;
    faces.reserve(count * pieces.size() + 2);
    vertices.reserve(count * (pieces.size() + 1));
    edges.reserve(count * (pieces.size() + 1));
    const auto&     cap  = section.cap_;
    const auto&     axis = frame.axis_;
    const PlaneForm first{frame.origin_, axis, frame.radial_};
    Detail::EndFace(faces.emplace_back(), first, cap.offsets_, 0, true);

    std::size_t          available = 4000000;
    std::vector<Station> rows;
    for (unsigned k = 1, next = 0; next < pieces.size(); ++k) {
        const auto basis = Stations(h, pieces, next, rows);
        if (!basis) {
            return {};
        }
        const auto lower = (k - 1) * count, upper = k * count;
        for (unsigned i = 0; i < count; ++i) {
            const auto  j        = cap.next_[i];
            const auto& curve    = section.curves_[i];
            const auto  controls = curve.Controls();
            const auto  cost     = controls.size() * rows.size();
            if (cost > available) {
                return {};
            }
            available -= cost;
            Tensor net{
                {curve.Space(), *basis},
                {}
            };
            net.controls_.reserve(cost);
            for (const auto& row : rows) {
                for (const auto p : controls) {
                    net.controls_.push_back(frame.Apply(p, row));
                }
            }
            if (k == 1) {
                vertices.push_back(Position(net.controls_.front()));
            }
            auto& wall    = faces.emplace_back();
            wall.outer_   = {lower + i, lower + j, upper + j, upper + i};
            wall.surface_ = Surface::Nurbs(std::move(net));
            if (!wall.surface_) {
                return {};
            }

            /*
             * One trace per seam. Both walls must match the same spatial
             * curve when the shell binds the two opposite edge uses.
             */
            auto along = wall.surface_.IsoCurveChecked(0, curve.Space().Range().x);
            if (!along) {
                return {};
            }
            edges.push_back({
                {lower + i, upper + i},
                std::move(*along)
            });
            if (controls.size() > 2 || controls.front().w != controls.back().w) {
                for (unsigned side = k == 1 ? 0 : 1; side < 2; ++side) {
                    auto edge = wall.surface_.IsoCurveChecked(1, basis->Range()[side]);
                    if (!edge) {
                        return {};
                    }
                    const auto base = side ? upper : lower;
                    edges.push_back({
                        {base + i, base + j},
                        std::move(*edge)
                    });
                }
            }
        }
        for (const auto& curve : section.curves_) {
            vertices.push_back(Position(frame.Apply(curve.Controls().front(), rows.back())));
        }
    }
    const auto&     end = rows.back();
    const PlaneForm last{frame.origin_ + end.lift_ * axis, axis, frame.Turn(frame.radial_, end)};
    Detail::EndFace(
        faces.emplace_back(), last, cap.offsets_, unsigned(vertices.size()) - count, false);
    return Body::FromPatches(vertices, faces, edges);
}

}

/**
 * @brief Builds a capped screw sweep about a world axis.
 * @param profile Closed planar curves in world coordinates, exterior loop first.
 * @param helix Motion and accuracy. The section must lie in one meridian half-plane.
 * @return Validated body or failure on unsafe geometry or excessive refinement.
 */
Body SweepHelix(std::span<const Curve> profile, const Helix& helix) {
    if (!Valid(helix) || !Detail::SectionCenter(profile)) {
        return {};
    }
    Frame       frame{helix.axis_.origin_, glm::normalize(helix.axis_.direction_), {}};
    const auto& axis  = frame.axis_;
    double      reach = 0.;
    for (const auto& curve : profile) {
        for (const auto p : curve.Controls()) {
            const auto delta  = Position(p) - frame.origin_;
            const auto r      = delta - glm::dot(delta, axis) * axis;
            const auto length = glm::length(r);
            if (length > reach) {
                frame.radial_ = r / length;
                reach         = length;
            }
        }
    }
    if (!(reach > 1.e-6)) {
        return {};
    }

    /*
     * The section must remain in a single open meridian half-plane.
     * In particular a radial law cannot carry any part through the axis.
     */
    const auto tangent  = glm::cross(axis, frame.radial_);
    const auto epsilon  = std::max(1.e-12 * reach, 1.e-14 * glm::length(frame.origin_));
    double     nearest  = reach;
    bool       cylinder = false;
    for (const auto& curve : profile) {
        const auto row = curve.Controls();
        if (row.size() == 2 &&
            glm::length(glm::cross(Position(row.front()) - Position(row.back()), axis)) <=
                epsilon) {
            cylinder = true;
        }
        for (const auto p : row) {
            const auto delta = Position(p) - frame.origin_;
            if (!(std::abs(glm::dot(tangent, delta)) <= epsilon)) {
                return {};
            }
            nearest = std::min(nearest, glm::dot(frame.radial_, delta));
        }
    }
    if (nearest < -epsilon || (helix.law_.empty() && nearest <= epsilon)) {
        return {};
    }
    for (const auto knot : helix.law_) {
        if (!(nearest + knot.y > 1.e-6)) {
            return {};
        }
    }
    Detail::LoftSection section;
    if (!Detail::PrepareLoft(profile, tangent, nullptr, section)) {
        return {};
    }
    return Build(section, helix, frame, cylinder);
}

/**
 * @brief Builds a capped screw sweep about a world axis.
 * @param profile Placed sketch with optional holes.
 * @param helix Motion and accuracy. The section must lie in one meridian half-plane.
 * @return Validated body or failure on unsafe geometry or excessive refinement.
 */
Body SweepHelix(const Region& profile, const Helix& helix) {
    std::vector<Curve> lines;
    return Detail::SketchLines(profile, lines) ? SweepHelix(lines, helix) : Body{};
}

}
