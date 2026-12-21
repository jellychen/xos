/**
 * @file axial.cc
 * @brief Intersects complete circular rims with planar seats for bores, bosses and plugs.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "axial.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Parts = std::vector<Body>;

/**
 * @brief An interval end on an existing face or a free tool cap.
 */
struct Seat {
    /**
     * @brief Signed height along the tool and optional workpiece face.
     */
    double               level_;
    std::optional<Index> face_;
};

/**
 * @brief Computes the tool radius at a clamped station.
 * @param wall Linear surface law.
 * @param level Distance from the base.
 * @return Interpolated model radius.
 */
[[nodiscard]] double Radius(const AxialForm& wall, double level) noexcept {
    return std::lerp(wall.radius_, wall.end_radius_, level / wall.height_);
}

/**
 * @brief Proves that an existing curved wall and its rims miss the tool column.
 * @param stock Original solid.
 * @param id Nonplanar face.
 * @param wall Tool axis.
 * @param reach Tool clearance radius including roundoff.
 * @return True only for a separated parallel complete linear wall.
 */
[[nodiscard]] bool ClearWall(const Body& stock, Index id, const AxialForm& wall, double reach) {
    const auto& surface = stock.Shell().geometry_->surfaces_[id];
    const auto* axis    = surface.LinearSupport();
    if (!axis || !std::get_if<Tensor>(surface.Form()) ||
        glm::length(glm::cross(axis->z_, wall.z_)) > 1e-14) {
        return false;
    }
    const auto distance = glm::length(glm::cross(wall.z_, axis->origin_ - wall.origin_));
    return distance > reach + std::max(axis->radius_, axis->end_radius_) + 1e-14 * axis->height_;
}

/**
 * @brief Finds every intersection of the infinite tool column with the workpiece.
 * @param stock Oriented input.
 * @param wall Full tool law.
 * @param epsilon Absolute resolution.
 * @param seats Receives entry and exit faces in increasing axial order.
 * @return True only for whole circular seats with no other wall contact.
 */
[[nodiscard]] bool
Locate(const Body& stock, const AxialForm& wall, double epsilon, std::vector<Seat>& seats) {
    const auto& shell    = stock.Shell();
    const auto& geometry = shell.geometry_;
    const auto  y        = glm::cross(wall.z_, wall.x_);
    const auto  reach    = std::max(wall.radius_, wall.end_radius_) + epsilon;
    const auto  project  = [&](const Point& p) {
        const auto d = p - wall.origin_;
        return glm::dvec2{glm::dot(d, wall.x_), glm::dot(d, y)};
    };
    for (Index i = 0; i < shell.faces_.size(); ++i) {
        if (geometry && !std::get_if<PlaneForm>(geometry->surfaces_[i].Form())) {
            if (!ClearWall(stock, i, wall, reach)) {
                return false;
            }
            continue;
        }

        /*
         * If the projected boundary misses the entire disk, its winding at
         * the center classifies every point of that disk, including holes.
         */
        bool inside = false;
        for (const auto& edge : stock.FaceEdges(i)) {
            const auto a       = project(shell.vertices_[edge.vertex_]);
            const auto b       = project(shell.vertices_[shell.uses_[edge.next_].vertex_]);
            const auto d       = b - a;
            const auto length2 = glm::dot(d, d);
            const auto t       = length2 > 0. ? std::clamp(-glm::dot(a, d) / length2, 0., 1.) : 0.;
            if (!(glm::length(a + t * d) > reach)) {
                return false;
            }

            /*
             * A curved rim may be replaced by its chord for this winding
             * test only if its entire wall is outside the projected disk.
             */
            if (geometry && geometry->curves_[edge.edge_]) {
                const auto other = shell.loops_[shell.uses_[edge.twin_].loop_].face_;
                if (!ClearWall(stock, other, wall, reach)) {
                    return false;
                }
            }
            if ((a.y > 0.) != (b.y > 0.) && (a.x * b.y - a.y * b.x > 0.) == (b.y > a.y)) {
                inside = !inside;
            }
        }
        if (!inside) {
            continue;
        }
        const auto& plane  = shell.faces_[i].plane_;
        const auto  normal = glm::normalize(glm::cross(plane.du_, plane.dv_));
        if (!(glm::length(glm::cross(normal, wall.z_)) <= 1e-14)) {
            return false;
        }
        const auto& p = shell.vertices_[stock.FaceEdges(i).front().vertex_];
        seats.push_back({glm::dot(p - wall.origin_, wall.z_), i});
    }
    std::ranges::sort(seats, {}, &Seat::level_);
    if (seats.size() % 2) {
        return false;
    }
    for (std::size_t i = 0; i < seats.size(); ++i) {
        auto&       seat  = seats[i];
        const auto& plane = shell.faces_[*seat.face_].plane_;
        const bool  exit  = glm::dot(glm::cross(plane.du_, plane.dv_), wall.z_) > 0.;
        if (std::abs(seat.level_) <= epsilon) {
            seat.level_ = 0.;
        } else if (std::abs(seat.level_ - wall.height_) <= epsilon) {
            seat.level_ = wall.height_;
        }
        if (exit != bool(i % 2) || (i && !(seat.level_ - seats[i - 1].level_ > epsilon))) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Collects the exact stock boundary and all new intervals for one atomic edit.
 */
class Feature {
public:

    /**
     * @brief Copies topology with unique edge identities, retaining immutable supports.
     * @param stock Input snapshot with planar seats.
     */
    explicit Feature(const Body& stock) {
        const auto& shell    = stock.Shell();
        const auto& geometry = shell.geometry_;
        vertices_            = shell.vertices_;
        faces_.resize(shell.faces_.size());
        for (Index i = 0; i < faces_.size(); ++i) {
            auto& face = faces_[i];
            face.surface_ =
                geometry ? geometry->surfaces_[i] : Surface::Plane(shell.faces_[i].plane_);
            face.reversed_    = geometry && geometry->reversed_[i];
            face.uncertainty_ = geometry ? geometry->uncertainty_ : 0.;
            for (const auto& loop : stock.FaceLoops(i)) {
                auto& ring = face.outer_.empty() ? face.outer_ : face.holes_.emplace_back();
                for (Index j = 0; j < loop.size_; ++j) {
                    const auto& use = shell.uses_[loop.first_ + j];
                    ring.push_back(use.vertex_);
                    face.edge_ids_.push_back(use.edge_ + 1);
                }
            }
        }
        next_ = Index(shell.edges_.size() + 1);
        if (geometry) {
            for (Index i = 0; i < shell.edges_.size(); ++i) {
                if (const auto& curve = geometry->curves_[i]) {
                    const auto pair = shell.edges_[i];
                    curves_.push_back({
                        {shell.uses_[pair.x].vertex_, shell.uses_[pair.y].vertex_},
                        *curve, i + 1
                    });
                }
            }
        }
    }

    /**
     * @brief Adds two exact half-turn charts and connects their end circles.
     * @param wall Tool support.
     * @param lower Start station.
     * @param upper End station.
     * @param bore True for a removed interval.
     * @return False for an unsupported internal cavity or failed arc construction.
     */
    [[nodiscard]] bool Add(const AxialForm& wall, const Seat& lower, const Seat& upper, bool bore) {
        if (!lower.face_ && !upper.face_) {
            return false;
        }
        const double height = upper.level_ - lower.level_;
        const double start = Radius(wall, lower.level_), end = Radius(wall, upper.level_);
        PlaneForm    base{
            wall.origin_ + wall.z_ * lower.level_, wall.x_, glm::cross(wall.z_, wall.x_)};
        const Index v = Index(vertices_.size()), e = next_;
        next_ += 6;
        const auto left  = Surface::FrustumPatch(base, start, end, height, {0., 2.});
        const auto right = Surface::FrustumPatch(base, start, end, height, {2., 4.});
        if (!left || !right) {
            return false;
        }

        /*
         * A free end needs a disk. An attached end instead becomes an
         * inner loop of the original planar face with the same arc IDs.
         */
        for (unsigned i = 0; i < 2; ++i) {
            const auto& seat  = i ? upper : lower;
            auto        plane = base;
            plane.origin_ += wall.z_ * (i ? height : 0.);
            const auto offset = wall.x_ * (i ? end : start);
            vertices_.push_back(plane.origin_ + offset);
            vertices_.push_back(plane.origin_ - offset);
            const Index a = v + 2 * i, b = e + 2 * i;
            auto&       face = seat.face_ ? faces_[*seat.face_]
                                          : faces_.emplace_back(TrimmedFace{
                                          Surface::Plane(plane), bool(!i) != bore, {}, {}});
            auto&       ring = seat.face_ ? face.holes_.emplace_back() : face.outer_;
            ring             = {a + unsigned(bool(!i) != bore), a + unsigned(bool(i) != bore)};
            face.edge_ids_.insert(face.edge_ids_.end(), {b, b + 1});
            for (unsigned j = 0; j < 2; ++j) {
                auto arc = (j ? right : left).IsoCurveChecked(1, i ? height : 0.);
                if (!arc) {
                    return false;
                }
                curves_.push_back({
                    {a + j, a + 1 - j},
                    std::move(*arc), b + j
                });
            }
        }
        if (bore) {
            faces_.push_back({
                left, true, {v, v + 2, v + 3, v + 1},
                  {},
                  {e + 5, e + 2, e + 4, e}
            });
            faces_.push_back({
                right, true, {v + 1, v + 3, v + 2, v},
                  {},
                  {e + 4, e + 3, e + 5, e + 1}
            });
        } else {
            faces_.push_back({
                left, false, {v, v + 1, v + 3, v + 2},
                  {},
                  {e, e + 4, e + 2, e + 5}
            });
            faces_.push_back({
                right, false, {v + 1, v, v + 2, v + 3},
                  {},
                  {e + 1, e + 5, e + 3, e + 4}
            });
        }
        return true;
    }

    /**
     * @brief Validates the complete candidate before returning a new snapshot.
     * @return A closed manifold or a failed handle.
     */
    [[nodiscard]] Body Finish() const {
        return Body::FromPatches(vertices_, faces_, curves_);
    }

private:

    /**
     * @brief Candidate geometry and next unused positive shared edge ID.
     */
    std::vector<Point>       vertices_;
    std::vector<TrimmedFace> faces_;
    std::vector<CurveEdge>   curves_;
    Index                    next_ = 1;
};
}

/**
 * @brief Resolves whole-disk contacts using ordered one-dimensional occupancy intervals.
 * @param stock Existing workpiece.
 * @param tool Round primitive aligned with the cutting direction.
 * @param wall Exterior linear radius law.
 * @param op Material rule.
 * @param first Whether the round primitive is the minuend for subtraction.
 * @return Closed components or no value when an end cannot be safely attached.
 */
std::optional<Parts>
AxialBoolean(const Body& stock, const Body& tool, const AxialForm& wall, BoolOp op, bool first) {
    const double epsilon =
        128. * std::numeric_limits<double>::epsilon() *
        std::max({wall.height_, wall.radius_, wall.end_radius_, std::sqrt(stock.Area())});
    std::vector<Seat> seats;
    if (!Locate(stock, wall, epsilon, seats)) {
        return std::nullopt;
    }

    /*
     * Classify intervals by entry and exit parity at the lower limit.
     * A tool endpoint on the
     * stock must retain the original face ID even for a touching boss.
     */
    const bool        inside = op == BoolOp::INTERSECT || (op == BoolOp::CUT && !first);
    const bool        edit   = op == BoolOp::UNION || (op == BoolOp::CUT && !first);
    std::vector<Seat> events{
        {          0., {}},
        {wall.height_, {}}
    };
    for (const auto& seat : seats) {
        if (seat.level_ == 0.) {
            events[0] = seat;
        } else if (seat.level_ == wall.height_) {
            events[1] = seat;
        } else if (seat.level_ > 0. && seat.level_ < wall.height_) {
            events.push_back(seat);
        }
    }
    std::ranges::sort(events, {}, &Seat::level_);
    std::optional<Feature> feature;
    Parts                  result;
    double                 volume = 0.;
    for (std::size_t i = 1; i < events.size(); ++i) {
        const auto& lo = events[i - 1];
        const auto& hi = events[i];
        const auto  n =
            std::ranges::upper_bound(seats, lo.level_, {}, &Seat::level_) - seats.begin();
        if (bool(n % 2) != inside) {
            continue;
        }
        const auto   r = Radius(wall, lo.level_), s = Radius(wall, hi.level_);
        const double height = hi.level_ - lo.level_;
        volume += std::numbers::pi * height * (r * r + r * s + s * s) / 3.;
        if (!edit) {
            const PlaneForm base{
                wall.origin_ + lo.level_ * wall.z_, wall.x_, glm::cross(wall.z_, wall.x_)};
            if (!result.emplace_back(Frustum(r, s, height, base))) {
                return std::nullopt;
            }
        } else {
            if (!lo.face_ && !hi.face_ && op == BoolOp::UNION) {
                return Parts{stock, tool};
            }
            if (!feature) {
                feature.emplace(stock);
            }
            if (!feature->Add(wall, lo, hi, inside)) {
                return std::nullopt;
            }
        }
    }
    if (edit) {
        if (!feature) {
            return Parts{stock};
        }
        if (!result.emplace_back(feature->Finish())) {
            return std::nullopt;
        }
        volume = stock.Volume() + (inside ? -volume : volume);
    }
    double measured = 0.;
    for (const auto& part : result) {
        measured += part.Volume();
    }
    if (!(std::abs(measured - volume) <= 1e-9 * volume)) {
        return std::nullopt;
    }
    return result;
}

}
