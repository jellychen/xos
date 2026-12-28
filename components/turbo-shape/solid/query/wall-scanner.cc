/**
 * @file wall-scanner.cc
 * @brief Classifies wall passages using oriented solid crossings on a shared probe.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-query.h"
#include "face-index.h"

#include "solid/affine/extent.h"
#include "solid/curve/plane-section.h"
#include "solid/nurbs/homogeneous.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {

namespace {

using Point  = glm::dvec3;
using UV     = glm::dvec2;
using Column = std::pair<WallVerdict, double>;

constexpr double   kTaperCos      = .9903417466743302;
constexpr double   kParallelCos   = .999999999;
constexpr double   kFlatCurvature = 1.e-6;
constexpr unsigned kGrid          = 12;
constexpr unsigned kSegments      = 64;

/**
 * @brief Normalizes before crossing to apply a size-independent angular cutoff.
 * @param a First axis.
 * @param b Second axis.
 * @return Unit normal or no value for dependent axes.
 */
std::optional<Point> CrossDirection(Point a, Point b) noexcept {
    const auto scale = [](Point v) {
        return std::max({std::abs(v.x), std::abs(v.y), std::abs(v.z)});
    };
    const double sa = scale(a), sb = scale(b);
    if (sa == 0. || sb == 0.) {
        return {};
    }
    const auto cross = glm::cross(glm::normalize(a / sa), glm::normalize(b / sb));
    if (glm::dot(cross, cross) <= 1.e-16) {
        return {};
    }
    return glm::normalize(cross);
}

/**
 * @brief One oriented surface meeting with signed transverse curvature.
 */
struct Crossing {
    /**
     * @brief World-space crossing and outward unit normal.
     */
    FaceHit hit_;
    Point   normal_;

    /**
     * @brief Signed direction cosine and curvature, positive on convex walls.
     */
    double cosine_, curvature_;
};

}

/**
 * @brief Owns reusable ray and crossing buffers for exactly one scan.
 */
class WallScanner {
public:

    /**
     * @brief Borrows an immutable index for a synchronous batch.
     * @param probe Retained body query.
     * @param query Validated scan input.
     * @param direction Unit inward direction.
     */
    WallScanner(const BodyQuery& probe, const WallQuery& query, Point direction)
        : probe_(probe),
          index_(*probe.index_),
          query_(query),
          z_(direction),
          cross_(CrossDirection(query.section_axis_, direction)),
          tol_(probe.ZoneTolerance()) {
    }

    /**
     * @brief Collects the back planes, then classifies points and segments independently.
     * @return Complete readings or no result for an unresolved scan.
     */
    std::optional<WallScan> Run() {
        if (!FindBacks()) {
            return {};
        }
        WallScan result;
        const auto [depth, taper] = Nearest(query_.origin_);
        result.thickness_         = depth;
        result.taper_             = taper;
        result.points_.reserve(query_.points_.size());
        result.exits_.reserve(query_.points_.size());
        for (const auto at : query_.points_) {
            const auto value = Read(at);
            if (!value) {
                return {};
            }
            result.points_.push_back(value->first);
            result.exits_.push_back(value->second);
        }

        result.lines_.reserve(query_.lines_.size());
        for (const auto& line : query_.lines_) {
            if (!ScanLine(line, result.lines_.emplace_back())) {
                return {};
            }
        }
        result.tube_ = tube_;
        return result;
    }

private:

    /**
     * @brief Probe, immutable snapshot metadata and borrowed scan request.
     */
    const BodyQuery& probe_;
    const FaceIndex& index_;
    const WallQuery& query_;

    /**
     * @brief Inward normal, transverse section direction and model tolerance.
     */
    Point                z_;
    std::optional<Point> cross_;
    double               tol_;

    /**
     * @brief Outline eligibility and detection of a complete second wall.
     */
    bool outline_ = false, tube_ = false;

    /**
     * @brief Reused raw hits, accepted alternating crossings and distinct back planes.
     */
    KnownHits             ray_;
    std::vector<Crossing> crossings_, backs_;

    /**
     * @brief One byte per face for constant-time deduplication of back planes.
     */
    std::vector<unsigned char> found_;

    /**
     * @brief Maps a local sample onto the mating plane.
     * @param at Local coordinates.
     * @return World position.
     */
    Point Position(UV at) const noexcept {
        return query_.origin_ + at.x * query_.x_ + at.y * query_.y_;
    }

    /**
     * @brief Checks a face against the small input selection.
     * @param face Candidate face.
     * @return True for a selected mating face.
     */
    bool Selected(std::size_t face) const noexcept {
        return std::ranges::find(query_.faces_, face) != query_.faces_.end();
    }

    /**
     * @brief Extracts alternating material crossings while skipping tangencies and duplicate seams.
     * @param on Position on the mating plane.
     * @return False for a refused ray, unsupported support or exceeded hit budget.
     */
    bool Crossings(Point on) {
        const auto start = on - query_.front_ * z_;
        if (!probe_.TraceRay(start, z_, tol_, query_.front_ + query_.reach_, true, ray_) ||
            ray_.second || ray_.first.size() > 256) {
            return false;
        }
        crossings_.clear();
        for (const auto& hit : ray_.first) {
            const auto f = hit.face_;
            Point      n;
            double     curvature = 0.;
            if (index_.Plane(f)) {
                n = index_.normals_[f];
            } else {
                /*
                 * The exact curved ray path accepts split surfaces of revolution.
                 * Their longitudinal curvature vanishes, including on the cone.
                 */
                if (!index_.round_) {
                    return false;
                }
                const bool   bore   = index_.RoundSlot(f) >= 4;
                const auto&  a      = bore ? *index_.round_->inner_ : *index_.round_->outer_;
                const auto   v      = hit.point_ - a.origin_;
                const auto   radial = v - glm::dot(v, a.z_) * a.z_;
                const double r      = glm::length(radial),
                             slope  = (a.end_radius_ - a.radius_) / a.height_;
                if (!(r > 0.)) {
                    return false;
                }
                const double sign = (bore ? -1. : 1.) / std::hypot(1., slope);
                n                 = sign * (radial / r - slope * a.z_);
                curvature         = sign / r;
            }
            const auto cosine = glm::dot(n, z_);
            const bool inside = !crossings_.empty() && crossings_.back().cosine_ < 0.;
            if ((cosine < -1.e-9 && !inside) ||
                (cosine > 1.e-9 && (inside || crossings_.empty()))) {
                crossings_.push_back({hit, n, cosine, curvature});
            }
        }
        return true;
    }

    /**
     * @brief Accepts a back plane only after a ray actually enters through the selected face.
     * @param on Sample in the mating plane.
     * @param entered Whether any sample entered by the selection.
     * @param level Whether all selected entries still coincide with the mating plane.
     * @return False if a required crossing is unresolved.
     */
    bool ReadBack(Point on, bool& entered, bool& level) {
        if (!Crossings(on)) {
            return false;
        }
        if (crossings_.empty() || crossings_.front().cosine_ >= 0. ||
            !Selected(crossings_.front().hit_.face_)) {
            return true;
        }
        entered = true;
        level &= std::abs(crossings_.front().hit_.distance_ - query_.front_) <= tol_;
        for (const auto& hit : crossings_) {
            if (hit.cosine_ >= kTaperCos && hit.hit_.distance_ - query_.front_ > tol_ &&
                std::abs(hit.curvature_) <= kFlatCurvature && !found_[hit.hit_.face_]) {
                found_[hit.hit_.face_] = 1;
                backs_.push_back(hit);
            }
        }
        return true;
    }

    /**
     * @brief Checks planar backs too narrow to be sampled by the regular grid.
     * @param entered Whether any ray has entered the selected face.
     * @param level Whether selected entry points remain coplanar.
     * @return False if the probe could not resolve a candidate ray.
     */
    bool CheckNarrowBacks(bool& entered, bool& level) {
        const auto& shell   = index_.body_.Shell();
        const auto  project = [&](Point p) {
            const double depth = glm::dot(p - query_.origin_, z_);
            return depth <= tol_ || depth > query_.reach_ ||
                   ReadBack(p - depth * z_, entered, level);
        };
        for (std::size_t f = 0; f < found_.size(); ++f) {
            if (found_[f] || !index_.Exact(f) || !index_.Plane(f) ||
                glm::dot(index_.normals_[f], z_) < kTaperCos) {
                continue;
            }
            if (index_.round_) {
                const auto&  a      = *index_.round_->outer_;
                const double outer  = std::min(a.radius_, a.end_radius_);
                const double inner  = index_.round_->inner_ ? index_.round_->inner_->radius_ : 0.;
                const auto   center = a.origin_ + (f ? a.height_ : 0.) * a.z_;
                if (!project(center + std::midpoint(inner, outer) * a.x_)) {
                    return false;
                }
                continue;
            }

            /*
             * Move into material from a directed edge. Every sample is still
             * clipped to the actual entry and exit trims by the crossing test.
             * This avoids promoting the extension of a disjoint back plane.
             */
            for (const auto& use : index_.body_.FaceEdges(f)) {
                const auto   a      = shell.vertices_[use.vertex_];
                const auto   b      = shell.vertices_[shell.uses_[use.next_].vertex_];
                const auto   inward = glm::cross(index_.normals_[f], b - a);
                const double length = glm::length(inward);
                if (length > 0. && !project(.5 * a + .5 * b + (4. * tol_ / length) * inward)) {
                    return false;
                }
                if (found_[f]) {
                    break;
                }
            }
        }
        return true;
    }

    /**
     * @brief Discovers overlapping back planes across the box of each mating face.
     * @return False when a required face or grid ray cannot be evaluated.
     */
    bool FindBacks() {
        found_.resize(index_.normals_.size());
        bool level = true, entered = false;
        for (const auto face : query_.faces_) {
            if (!index_.Exact(face)) {
                return false;
            }
            level &= index_.Plane(face) != nullptr;
            FaceBox     box;
            const auto& shell = index_.body_.Shell();
            for (const auto& edge : index_.body_.FaceEdges(face)) {
                const auto p = shell.vertices_[edge.vertex_];
                box.low_     = glm::min(box.low_, p);
                box.high_    = glm::max(box.high_, p);
            }
            if (index_.round_) {
                const auto  slot = index_.RoundSlot(face);
                const auto& a    = slot >= 4 ? *index_.round_->inner_ : *index_.round_->outer_;
                const auto  y    = glm::cross(a.z_, a.x_);
                for (int i = 0; i < 3; ++i) {
                    const double extent = std::hypot(a.x_[i], y[i]);
                    for (int end = 0; end <= 1; ++end) {
                        if (slot < 2 && slot != std::size_t(end)) {
                            continue;
                        }
                        const double c = a.origin_[i] + end * a.height_ * a.z_[i];
                        const double r = (end ? a.end_radius_ : a.radius_) * extent;
                        box.low_[i]    = std::min(box.low_[i], c - r);
                        box.high_[i]   = std::max(box.high_[i], c + r);
                    }
                }
            }
            const auto sx = SpanAlong(box.low_, box.high_, query_.origin_, query_.x_);
            const auto sy = SpanAlong(box.low_, box.high_, query_.origin_, query_.y_);
            if (!sx || !sy) {
                return false;
            }
            for (unsigned i = 0; i < kGrid; ++i) {
                for (unsigned j = 0; j < kGrid; ++j) {
                    const auto on = Position(
                        {std::lerp(sx->x, sx->y, (i + .5) / kGrid),
                         std::lerp(sy->x, sy->y, (j + .5) / kGrid)});
                    if (!ReadBack(on, entered, level)) {
                        return false;
                    }
                }
            }
        }
        if (!CheckNarrowBacks(entered, level)) {
            return false;
        }
        outline_ = level && entered;
        return true;
    }

    /**
     * @brief Extends each eligible back plane to the sample to detect ribs and steps.
     * @param on Position on the mating plane.
     * @return Positive depth and taper flag, or zero and false without a back plane.
     */
    std::pair<double, bool> Nearest(Point on) const noexcept {
        double depth = 0.;
        bool   taper = false;
        for (const auto& back : backs_) {
            const double d = glm::dot(back.hit_.point_ - on, back.normal_) / back.cosine_;
            if (d > tol_ && (depth == 0. || d < depth)) {
                depth = d;
                taper = back.cosine_ < kParallelCos;
            }
        }
        return {depth, taper};
    }

    /**
     * @brief Checks for material beyond a point in a test direction.
     * @param from Interior of the candidate void.
     * @param direction Direction of the test ray.
     * @return Forward obstruction, or no value on failure.
     */
    std::optional<bool> Blocked(Point from, Point direction) {
        if (!probe_.TraceRay(
                from, direction, tol_, std::numeric_limits<double>::infinity(), true, ray_) ||
            ray_.second) {
            return {};
        }
        return !ray_.first.empty() && ray_.first.back().distance_ > 0.;
    }

    /**
     * @brief Separates a through hole from a gap between selected faces.
     * @param on Plane location.
     * @param entry Depth of the first lower step, if present.
     * @return Hole or exterior verdict, absent for a refused lateral ray.
     */
    std::optional<Column> Miss(Point on, double entry) {
        if (outline_) {
            for (const auto f : query_.faces_) {
                if (probe_.PointOnFace(f, on, tol_, true)) {
                    return Column{WallVerdict::OPEN, 0.};
                }
            }
            return Column{WallVerdict::OFF, 0.};
        }
        /*
         * Stay ahead of a recessed step. Starting inside material would make
         * all lateral rays report an obstruction even at an exterior ledge.
         */
        const double depth  = Nearest(on).first;
        const double offset = std::min(depth > 0. ? depth * .5 : 10. * tol_, entry * .5);
        for (const auto d : {query_.x_, -query_.x_, query_.y_, -query_.y_}) {
            const auto hit = Blocked(on + offset * z_, d);
            if (!hit) {
                return {};
            }
            if (!*hit) {
                return Column{WallVerdict::OFF, 0.};
            }
        }
        return Column{WallVerdict::OPEN, 0.};
    }

    /**
     * @brief Tests the transverse and diagonal directions through the section.
     * @param point Midpoint of a gap between two successive walls.
     * @return Whether the void is enclosed, absent if a transverse ray fails.
     */
    std::optional<bool> Enclosed(Point point) {
        if (!cross_) {
            return false;
        }
        for (const auto v : {*cross_, -*cross_}) {
            for (const auto d : {v, v + z_, v - z_}) {
                const auto hit = Blocked(point, d);
                if (hit != true) {
                    return hit;
                }
            }
        }
        return true;
    }

    /**
     * @brief Classifies the first entry and up to two wall passages.
     * @param at Location in the scan frame.
     * @return Verdict and final flat exit depth, absent when any required ray fails.
     */
    std::optional<Column> Read(UV at) {
        using enum WallVerdict;
        const auto on = Position(at);
        if (!Crossings(on)) {
            return {};
        }
        if (crossings_.empty()) {
            return Miss(on, std::numeric_limits<double>::infinity());
        }
        const auto& first = crossings_.front();
        if (first.cosine_ > 0.) {
            return Column{PROUD, 0.};
        }
        const double depth = first.hit_.distance_ - query_.front_;
        const auto bend = std::abs(depth * first.curvature_) <= 1. + 1.e-9 ? first.curvature_ : 0.;
        if (depth < -tol_) {
            return Column{bend < -kFlatCurvature ? ROOT_RADIUS : PROUD, 0.};
        }
        if (depth > tol_) {
            if (bend > kFlatCurvature) {
                return Column{CORNER_RADIUS, 0.};
            }
            return Miss(on, depth);
        }
        if (!Selected(first.hit_.face_) && std::ranges::none_of(query_.faces_, [&](auto f) {
                return probe_.Contains(f, on, tol_) == true;
            })) {
            return Column{
                bend < -kFlatCurvature  ? ROOT_RADIUS
                : bend > kFlatCurvature ? CORNER_RADIUS
                                        : OFF,
                0.};
        }

        constexpr Column kBehind{BEHIND, 0.};
        if (crossings_.size() < 2) {
            return kBehind;
        }
        const auto&  back    = crossings_[1];
        const double nearest = Nearest(on).first;
        const double exit    = back.hit_.distance_ - query_.front_;
        if (back.cosine_ < kTaperCos || std::abs(back.curvature_) > kFlatCurvature ||
            nearest == 0. || exit > nearest + tol_) {
            return kBehind;
        }
        if (crossings_.size() == 2) {
            return Column{FLAT, exit};
        }

        /*
         * Recheck enclosure at each point. A window in a side wall can change
         * this answer even if the two faces bounding the gap stay the same.
         */
        const auto& next   = crossings_[2];
        const auto  closed = Enclosed(.5 * back.hit_.point_ + .5 * next.hit_.point_);
        if (!closed) {
            return {};
        }
        if (!*closed) {
            return Column{FLAT, exit};
        }
        if (crossings_.size() < 4) {
            return kBehind;
        }
        const auto& far = crossings_[3];
        if (next.cosine_ > -kTaperCos || far.cosine_ < kTaperCos ||
            std::abs(next.curvature_) > kFlatCurvature ||
            std::abs(far.curvature_) > kFlatCurvature) {
            return kBehind;
        }
        tube_ = true;
        return Column{FLAT, far.hit_.distance_ - query_.front_};
    }

    /**
     * @brief Inserts a witness in every projected trim interval missed by the uniform grid.
     * @param start World position of the first endpoint.
     * @param delta Segment vector on the mating plane.
     * @param length Segment length in model units.
     * @return Increasing parameters ending at one.
     */
    std::vector<double> Samples(Point start, Point delta, double length) const {
        std::vector<double> samples;
        samples.reserve(kSegments);
        for (unsigned i = 1; i <= kSegments; ++i) {
            samples.push_back(double(i) / kSegments);
        }
        if (length <= 10. * tol_) {
            return samples;
        }

        const auto          axis   = delta / length;
        const auto          across = glm::cross(z_, axis);
        std::vector<double> cuts{0., 1.};
        const auto          add = [&](double s) {
            if (s > 0. && s < 1.) {
                cuts.push_back(s);
            }
        };
        if (index_.round_) {
            /*
             * The end rings project to circles when scanning along the axis.
             * Check their exact chords even for a line almost tangent to the bore.
             */
            const auto& a = *index_.round_->outer_;
            if (std::abs(glm::dot(a.z_, z_)) < 1. - 1.e-12) {
                return samples;
            }
            const double center = glm::dot(a.origin_ - start, axis);
            const double side   = std::abs(glm::dot(a.origin_ - start, across));
            for (const double r :
                 {a.radius_,
                  a.end_radius_,
                  index_.round_->inner_ ? index_.round_->inner_->radius_ : 0.}) {
                if (side < r) {
                    const double half = std::sqrt((r - side) * (r + side));
                    add((center - half) / length);
                    add((center + half) / length);
                }
            }
        } else {
            /*
             * A straight edge crosses the plane spanned by the segment and the
             * inward direction at most once. Coplanar edges contribute both ends.
             */
            const auto& shell = index_.body_.Shell();
            for (const auto edge : shell.edges_) {
                const auto a   = shell.vertices_[shell.uses_[edge.x].vertex_] - start,
                           b   = shell.vertices_[shell.uses_[edge.y].vertex_] - start;
                const double u = glm::dot(a, across), v = glm::dot(b, across);
                if (std::abs(u) <= tol_) {
                    add(glm::dot(a, axis) / length);
                }
                if (std::abs(v) <= tol_) {
                    add(glm::dot(b, axis) / length);
                }
                if ((u < 0. && v > 0.) || (v < 0. && u > 0.)) {
                    add(glm::dot(a + (u / (u - v)) * (b - a), axis) / length);
                }
            }
        }
        std::sort(cuts.begin(), cuts.end());
        for (std::size_t i = 1; i < cuts.size(); ++i) {
            const double lo = cuts[i - 1], hi = cuts[i];
            const double grid = (std::floor(lo * kSegments) + 1.) / kSegments;
            if ((hi - lo) * length > 10. * tol_ && grid >= hi) {
                samples.push_back(std::midpoint(lo, hi));
            }
        }
        if (samples.size() > kSegments) {
            std::sort(samples.begin(), samples.end());
        }
        return samples;
    }

    /**
     * @brief Locates verdict changes and folds slivers inside the topological tolerance band.
     * @param line Ordered endpoints.
     * @param runs Run buffer for this segment.
     * @return False on an unresolved sample or an exhausted subdivision budget.
     */
    bool ScanLine(const WallLine& line, std::vector<WallRun>& runs) {
        const auto& [a, b] = line;
        const auto length  = glm::distance(Position(a), Position(b));
        const auto first   = Read(a);
        if (!std::isfinite(length) || !first) {
            return false;
        }
        const double bracket = std::max(.01, tol_);
        runs.push_back({0., first->first});
        double from = 0.;
        auto   now  = first->first;
        for (const double to : Samples(Position(a), Position(b) - Position(a), length)) {
            const auto next = Read(a + to * (b - a));
            if (!next) {
                return false;
            }
            for (unsigned change = 0; now != next->first; ++change) {
                if (change >= 8) {
                    return false;
                }
                double lo = from, hi = to;
                auto   after = next->first;
                for (unsigned step = 0; (hi - lo) * length > bracket; ++step) {
                    if (step >= 64) {
                        return false;
                    }
                    const double mid   = std::midpoint(lo, hi);
                    const auto   value = Read(a + mid * (b - a));
                    if (!value) {
                        return false;
                    }
                    if (value->first == now) {
                        lo = mid;
                    } else {
                        hi    = mid;
                        after = value->first;
                    }
                }
                if ((hi - runs.back().from_) * length <= 10. * tol_) {
                    runs.back().verdict_ = after;
                } else {
                    runs.push_back({hi, after});
                }
                if (runs.size() > 1 && runs[runs.size() - 2].verdict_ == after) {
                    runs.pop_back();
                }
                from = hi;
                now  = after;
            }
            from = to;
        }
        return true;
    }
};

}

/**
 * @brief Reads the active tolerance of a native probe.
 * @return Zone tolerance or zero for an invalid probe.
 */
double BodyQuery::ZoneTolerance() const noexcept {
    if (!index_) {
        return 0.;
    }
    const double zone = index_->body_.placement_zone_;
    return zone > 0. ? zone : Solid::ZoneTolerance();
}

/**
 * @brief Checks all borrowed inputs before casting any rays.
 * @param query Mating faces, axes, distances and sample coordinates.
 * @return Wall measurements or no value on invalid or unresolved input.
 */
std::optional<WallScan> BodyQuery::ScanWall(const WallQuery& query) const {
    const auto valid = [](glm::dvec2 p) { return std::isfinite(p.x) && std::isfinite(p.y); };
    if (!index_ || query.faces_.empty() || query.faces_.size() > 64 ||
        query.points_.size() > 4096 || query.lines_.size() > 256 ||
        !(query.front_ >= 0. && query.front_ <= 2000. && query.reach_ > 0. &&
          query.reach_ <= 2000.) ||
        !Detail::Finite(query.origin_) || !Detail::Finite(query.x_) || !Detail::Finite(query.y_) ||
        !Detail::Finite(query.section_axis_) || !std::ranges::all_of(query.points_, valid) ||
        !std::ranges::all_of(
            query.lines_,
            [&](const auto& line) { return valid(line.first) && valid(line.second); }) ||
        !std::ranges::all_of(query.faces_, [&](auto f) { return f < index_->normals_.size(); })) {
        return {};
    }
    const auto z = Detail::CrossDirection(query.x_, query.y_);
    if (!z) {
        return {};
    }
    return Detail::WallScanner(*this, query, *z).Run();
}

}
