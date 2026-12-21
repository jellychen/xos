/**
 * @file point-sweep.cc
 * @brief Forms mitred, translated and station-driven sweeps of a spatial drawing.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "point-sweep.h"
#include "loft-section.h"
#include "path-station.h"

#include "solid/surface/revolved-patch.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {

using Point              = glm::dvec3;
using Station            = Detail::PathStation;
constexpr double kDegree = std::numbers::pi / 180.;

/**
 * @brief Rejects conflicting laws before allocating section maps.
 * @param o Borrowed sweep controls.
 * @return True for supported combinations and finite values.
 */
bool Valid(const SweepOptions& o) {
    if (!(o.scale_ >= .01 && o.scale_ <= 100. && std::abs(o.twist_) <= 8. * std::numbers::pi) ||
        o.rails_.size() > 2 || (o.rail_fit_ != RailFit::SCALE && o.rail_fit_ != RailFit::STRETCH) ||
        (o.frame_ != SweepFrame::FOLLOW && o.frame_ != SweepFrame::TRANSLATE &&
         o.frame_ != SweepFrame::DIRECTION)) {
        return false;
    }
    if (!o.rails_.empty() && (o.scale_ != 1. || o.twist_ != 0. || o.frame_ != SweepFrame::FOLLOW)) {
        return false;
    }
    return std::ranges::all_of(
        o.rails_, [](const auto& r) { return r.size() >= 2 && r.size() <= 4096; });
}

/**
 * @brief Measures a Bezier endpoint and its unit tangent.
 * @param piece Positive clamped curve.
 * @param end Select the last endpoint.
 * @param sample Receives position and tangent.
 * @return False for an undefined endpoint direction.
 */
bool Endpoint(const Curve& piece, bool end, Station& sample) {
    const auto row = piece.Controls();
    const auto p = end ? row.back() : row.front(), q = end ? row[row.size() - 2] : row[1];
    sample.point_     = Point(p) / p.w;
    const auto delta  = Point(q) / q.w - sample.point_;
    const auto length = glm::length(delta);
    if (!(length > 0. && std::isfinite(length))) {
        return false;
    }
    sample.tangent_ = delta / (end ? -length : length);
    return true;
}

/**
 * @brief Samples a spline while retaining every piece boundary and its native tangent.
 * @param curve A clamped Bezier piece.
 * @param count Number of sample intervals.
 * @param samples Start sample followed by each new station.
 * @return False for a vanishing tangent or unresolved step.
 */
bool Sample(const Curve& curve, unsigned count, std::vector<Station>& samples) {
    const auto range = curve.Space().Range();
    const auto width = (range.y - range.x) / count;
    auto       prev  = curve.Jet(range.x, 1);
    if (!prev || samples.size() + count > 4096) {
        return false;
    }
    for (unsigned j = 1; j <= count; ++j) {
        const auto t    = j == count ? range.y : range.x + j * width;
        const auto next = curve.Jet(t, 1), mid = curve.Jet(t - .5 * width, 1);
        if (!next || !mid) {
            return false;
        }
        const auto speed = glm::length((*next)[1]);
        const auto increment =
            width * (glm::length((*prev)[1]) + 4. * glm::length((*mid)[1]) + speed) / 6.;
        const auto& last = samples.back();
        if (!(speed > 0. && increment > 0. && glm::dot(last.tangent_, (*next)[1]) > .99 * speed &&
              glm::dot(last.tangent_, (*mid)[1]) > 0. &&
              glm::distance(last.point_, (*next)[0]) > 0.)) {
            return false;
        }
        const auto length = last.length_ + increment;
        samples.push_back({(*next)[0], (*next)[1] / speed, length});
        prev = next;
    }
    return true;
}

/**
 * @brief Uses the source station density for a smooth line or arc with a placement law.
 * @param s Start and end samples.
 * @param o Section laws.
 * @param pieces Path Bezier spans.
 * @return Ordered path samples including the endpoints.
 */
std::vector<Station>
Refine(std::span<const Station> s, const SweepOptions& o, std::span<const Curve> pieces) {
    double angle = std::abs(o.twist_);
    for (std::size_t i = 1; i < s.size(); ++i) {
        const auto a = s[i - 1].tangent_, b = s[i].tangent_;
        angle += std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
    }
    auto count = unsigned(std::ceil(angle / kDegree));
    for (const auto& r : o.rails_) {
        count = std::max(count, unsigned(r.size() - 1));
    }
    count = std::clamp(count, 16u, 2048u);
    std::vector<Station> result;
    result.reserve(count + s.size());
    result.push_back(s.front());
    unsigned j = 1;
    for (std::size_t i = 1; i < s.size(); ++i) {
        const auto& a      = s[i - 1];
        const auto& b      = s[i];
        const auto  curved = pieces[i - 1].Controls().size() > 2;
        PlaneForm   plane;
        const auto  radius = curved ? Detail::CircularFrame(pieces[i - 1], plane) : 0.;
        if (curved && !(radius > 0.)) {
            return {};
        }
        for (; j < count; ++j) {
            const auto length = s.back().length_ * (double(j) / count);
            if (length >= b.length_ - 1.e-13 * s.back().length_) {
                break;
            }
            if (length <= a.length_ + 1.e-13 * s.back().length_) {
                continue;
            }
            const auto distance = length - a.length_;
            if (!curved) {
                result.push_back({a.point_ + distance * a.tangent_, a.tangent_, length});
            } else {
                const auto c = std::cos(distance / radius), sn = std::sin(distance / radius);
                result.push_back(
                    {plane.origin_ + radius * (c * plane.du_ + sn * plane.dv_),
                     c * plane.dv_ - sn * plane.du_,
                     length});
            }
        }
        result.push_back(b);
    }
    return result;
}

/**
 * @brief Tests whether two cubic pieces need a topological break in a translation sweep.
 * @param a Incoming polynomial Bezier span.
 * @param b Outgoing polynomial Bezier span.
 * @return True for C1 or tangent and curvature continuity.
 */
bool SmoothJoin(const Curve& a, const Curve& b) {
    const auto cubic = [](const Curve& c) {
        return c.Space().Degree() == 3 && c.Controls().size() == 4 &&
               std::ranges::all_of(c.Controls(), [](auto p) { return p.w == 1.; });
    };
    if (!cubic(a) || !cubic(b) || a.Controls().back() != b.Controls().front()) {
        return false;
    }
    const auto x = a.Controls(), y = b.Controls();
    const auto p = 3. * Point(x[3] - x[2]), q = 3. * Point(y[1] - y[0]);
    const auto u = glm::length(p), v = glm::length(q);
    if (!(u > 0. && v > 0. && glm::distance(p / u, q / v) < 1.e-9)) {
        return false;
    }
    if (glm::distance(p, q) <= 1.e-10 * std::max(u, v)) {
        return true;
    }
    const auto c      = 6. * Point((x[3] - x[2]) - (x[2] - x[1])) / (u * u);
    const auto e      = 6. * Point((y[2] - y[1]) - (y[1] - y[0])) / (v * v);
    const auto normal = [](Point t, Point value) { return value - glm::dot(t, value) * t; };
    return glm::distance(normal(p / u, c), normal(q / v, e)) * std::max(u, v) < 1.e-10;
}

/**
 * @brief Retains exact cubic controls across smooth translation joints.
 * @param pieces Positive path segments with unit-domain Bezier spans.
 * @return Path runs split at tangent-only or discontinuous joints.
 */
std::vector<Curve> TranslationRuns(std::span<const Curve> pieces) {
    std::vector<Curve> result;
    for (std::size_t i = 0; i < pieces.size();) {
        auto end = i + 1;
        while (end < pieces.size() && SmoothJoin(pieces[end - 1], pieces[end])) {
            ++end;
        }
        if (end == i + 1) {
            result.push_back(pieces[i]);
        } else {
            std::vector<glm::dvec4> points{pieces[i].Controls().front()};
            std::vector<double>     knots(4, 0.);
            for (auto j = i; j < end; ++j) {
                const auto row = pieces[j].Controls();
                points.insert(points.end(), row.begin() + 1, row.end());
                knots.insert(knots.end(), 3, double(j + 1 - i));
            }
            knots.push_back(double(end - i));
            auto basis = Basis::Adopt(3, std::move(knots));
            auto curve = basis ? Curve::Create(*basis, points) : std::nullopt;
            if (!curve) {
                return {};
            }
            result.push_back(std::move(*curve));
        }
        i = end;
    }
    return result;
}

/**
 * @brief Builds the planar walls directly when consecutive sections translate to the mitre.
 * @param section Oriented polygon rings.
 * @param maps Absolute placements at the path vertices.
 * @param closed Share the closing ring with the initial one.
 * @return A checked polyhedron or failure for invalid intersections.
 */
Body Mitred(const Detail::LoftSection& section, std::span<const glm::dmat4> maps, bool closed) {
    const auto& cap = section.cap_;
    const auto  n = unsigned(cap.next_.size()), count = unsigned(maps.size()) - unsigned(closed);
    if (!n || count > 65536 / n) {
        return {};
    }
    std::vector<Point> points;
    points.reserve(count * n);
    std::vector<PlanarFace> faces;
    faces.reserve(n * (maps.size() - 1) + 2);
    for (unsigned k = 0; k < count; ++k) {
        for (const auto& c : section.curves_) {
            const auto p = maps[k] * c.Controls().front();
            points.emplace_back(Point(p) / p.w);
        }
        if (!closed && (k == 0 || k + 1 == count)) {
            auto& end = faces.emplace_back();
            for (unsigned l = 1; l < cap.offsets_.size(); ++l) {
                auto& ring = l == 1 ? end.outer_ : end.holes_.emplace_back();
                for (auto i = cap.offsets_[l - 1]; i < cap.offsets_[l]; ++i) {
                    ring.push_back(k * n + i);
                }
                if (!k) {
                    std::reverse(ring.begin(), ring.end());
                }
            }
        }
        if (k + 1 < count || closed) {
            const auto low = k * n, high = ((k + 1) % count) * n;
            for (unsigned i = 0; i < n; ++i) {
                const auto j                = cap.next_[i];
                faces.emplace_back().outer_ = {low + i, low + j, high + j, high + i};
            }
        }
    }
    return Body::FromFaces(points, faces);
}
}

/**
 * @brief Sweeps closed loops through an ordered list of spatial sketch pieces.
 * @param profile Curves at the initial path point.
 * @param path Borrowed point and curve chains.
 * @param options Section laws.
 * @return A validated solid or failure on ambiguous transport or geometry.
 */
Body SweepPoints(
    std::span<const Curve>      profile,
    std::span<const PointPiece> path,
    const SweepOptions&         options) {
    if (!Valid(options) || !Detail::SectionCenter(profile)) {
        return {};
    }
    const auto source = PathCurves(path);
    if (source.empty()) {
        return {};
    }
    const auto plain = options.twist_ == 0. && options.scale_ == 1. && options.rails_.empty();
    std::vector<Curve> pieces;
    for (const auto& curve : source) {
        auto spans = curve.BezierPieces();
        if (spans.empty() || spans.size() > 1000 - pieces.size()) {
            return {};
        }
        for (auto& c : spans) {
            pieces.push_back(std::move(c));
        }
    }
    if (plain && options.frame_ == SweepFrame::TRANSLATE) {
        const auto runs = TranslationRuns(pieces);
        if (!runs.empty() && runs.size() != pieces.size()) {
            Detail::LoftSection base;
            Station             start, end;
            if (!Endpoint(pieces.front(), false, start) || !Endpoint(pieces.back(), true, end) ||
                !Detail::PrepareLoft(profile, start.tangent_, nullptr, base)) {
                return {};
            }
            if (glm::distance(start.point_, end.point_) >
                1.e-11 * (1. + glm::length(start.point_))) {
                auto body = Detail::Carry(base, runs, false, false);
                if (body) {
                    return body;
                }
            }
        }
        return Sweep(profile, source, options.frame_);
    }
    std::vector<Station> samples;
    samples.reserve(pieces.size() + 1);
    const auto spline  = std::ranges::any_of(pieces, [](const Curve& curve) {
        PlaneForm frame;
        return curve.Controls().size() > 2 && !(Detail::CircularFrame(curve, frame) > 0.);
    });
    bool       corners = false, curved = false;
    for (std::size_t i = 0; i < pieces.size(); ++i) {
        const auto& c = pieces[i];
        Station     start, end;
        if (!Endpoint(c, false, start) || !Endpoint(c, true, end)) {
            return {};
        }
        const bool line = c.Controls().size() == 2;
        if (!i) {
            samples.push_back(start);
        } else {
            auto&      joint = samples.back();
            const auto delta = start.tangent_ - joint.tangent_;
            if (glm::length(delta) > 1.e-8) {
                const auto sum   = start.tangent_ + joint.tangent_;
                const auto width = glm::length(sum);
                if (!(width > 1.e-8) || !line || pieces[i - 1].Controls().size() != 2) {
                    return {};
                }
                joint.tangent_  = sum / width;
                joint.across_   = glm::normalize(delta);
                joint.excess_   = 2. / width - 1.;
                joint.outgoing_ = start.tangent_;
                corners         = true;
            }
        }
        curved |= !line;
        if (spline) {
            const auto count =
                std::max(64u, unsigned(std::ceil(std::abs(options.twist_) / kDegree)));
            if (!Sample(c, count, samples)) {
                return {};
            }
            continue;
        }
        PlaneForm  arc;
        const auto radius = line ? 0. : Detail::CircularFrame(c, arc);
        const auto a = start.tangent_, b = end.tangent_;
        const auto length =
            line ? glm::distance(start.point_, end.point_)
                 : radius * std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
        if (!(length > 0.)) {
            return {};
        }
        end.length_ = samples.back().length_ + length;
        samples.push_back(end);
    }
    const auto closed = glm::distance(samples.front().point_, samples.back().point_) <=
                        1.e-11 * (1. + samples.back().length_);
    if (closed &&
        (glm::distance(samples.front().tangent_, samples.back().tangent_) > 1.e-8 || !plain)) {
        return {};
    }
    if (plain && options.frame_ == SweepFrame::FOLLOW && !spline && !corners) {
        return Sweep(profile, source, options.frame_);
    }
    Detail::LoftSection section;
    if (!Detail::PrepareLoft(profile, samples.front().tangent_, nullptr, section)) {
        return {};
    }
    const auto normal = section.cap_.normal_;
    if (corners) {
        if (options.twist_ != 0. || !options.rails_.empty() || spline ||
            (curved && (options.scale_ != 1. || options.frame_ != SweepFrame::FOLLOW))) {
            return {};
        }
    } else if (!spline) {
        samples = Refine(samples, options, pieces);
    }
    auto maps = Detail::PlaceSections(samples, normal, options);
    if (maps.empty()) {
        return {};
    }
    if (closed) {
        for (unsigned i = 0; i < 4; ++i) {
            if (!(glm::length(maps.front()[i] - maps.back()[i]) < 1.e-9)) {
                return {};
            }
        }
    }
    if (!corners) {
        return closed ? Body{} : Detail::MappedSkin(section, maps);
    }
    if (!curved && options.frame_ == SweepFrame::FOLLOW && options.scale_ == 1. &&
        glm::dot(normal, samples.front().tangent_) > 1. - 1.e-13 &&
        std::ranges::all_of(
            section.curves_, [](const auto& c) { return c.Controls().size() == 2; })) {
        return Mitred(section, maps, closed);
    }
    return Detail::Carry(section, pieces, true, closed, maps);
}

/**
 * @brief Sweeps an oriented polygonal section including all inner rings.
 * @param profile Placed polygonal sketch.
 * @param path Connected drawing pieces.
 * @param options Section laws.
 * @return Complete solid or failure.
 */
Body SweepPoints(
    const Region&               profile,
    std::span<const PointPiece> path,
    const SweepOptions&         options) {
    std::vector<Curve> lines;
    return Detail::SketchLines(profile, lines) ? SweepPoints(lines, path, options) : Body{};
}

/**
 * @brief Sweeps a polygon along a polyline.
 * @param profile Placed sketch.
 * @param points Successive path positions.
 * @param options Section laws.
 * @return Complete solid or failure.
 */
Body SweepPoints(
    const Region&          profile,
    std::span<const Point> points,
    const SweepOptions&    options) {
    const PointPiece piece{points};
    return SweepPoints(profile, std::span(&piece, 1), options);
}
}
