/**
 * @file slide-planes.cc
 * @brief Classifies translating planar faces and stitches their silhouette walls.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "motion-envelope.h"
#include "extrude.h"

#include "solid/boolean/boolean.h"
#include "solid/boolean/material.h"

#include <algorithm>
#include <cmath>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid::Detail {
namespace {
using Point = glm::dvec3;
using Mask  = std::span<const unsigned char>;

/**
 * @brief Keeps the back faces, moves the front and connects only boundary edges of the front.
 * @param body Planar source.
 * @param by Translation.
 * @param front Faces with positive outward velocity.
 * @return An embedded shell or failure at a fold or crossing.
 */
Body Envelope(const Body& body, Point by, Mask front) {
    const auto&             s = body.Shell();
    const auto              n = unsigned(s.vertices_.size());
    std::vector<unsigned>   ids(2 * n, ~0u);
    std::vector<Point>      points;
    std::vector<PlanarFace> faces(s.faces_.size());
    points.reserve(2 * n);
    faces.reserve(faces.size() + s.edges_.size());
    const auto place = [&](unsigned v, bool moved) {
        auto& id = ids[v + unsigned(moved) * n];
        if (id == ~0u) {
            id = unsigned(points.size());
            points.push_back(moved ? s.vertices_[v] + by : s.vertices_[v]);
        }
        return id;
    };
    for (unsigned f = 0; f < s.faces_.size(); ++f) {
        const auto& face = s.faces_[f];
        for (unsigned l = 0; l < face.size_; ++l) {
            auto&      ring  = l ? faces[f].holes_.emplace_back() : faces[f].outer_;
            const auto edges = body.LoopEdges(face.first_ + l);
            ring.reserve(edges.size());
            for (const auto& edge : edges) {
                const auto a = edge.vertex_;
                ring.push_back(place(a, front[f]));
                if (front[f] && !front[s.loops_[s.uses_[edge.twin_].loop_].face_]) {
                    const auto b                = s.uses_[edge.next_].vertex_;
                    faces.emplace_back().outer_ = {
                        place(a, false), place(b, false), place(b, true), place(a, true)};
                }
            }
        }
    }
    return Body::FromFaces(points, faces);
}

/**
 * @brief Resolves closing holes in one sketch overlay before restoring the depth.
 * @param body Normal extrusion.
 * @param by World displacement.
 * @return Union of the initial section with its leading edge strips.
 */
Body AcrossSketch(const Body& body, Point by) {
    auto       sketch = body.Profile();
    const auto f      = sketch.frame_;
    if (std::abs(glm::dot(by, glm::cross(f.du_, f.dv_))) > 1.e-14 * glm::length(by)) {
        return {};
    }
    const glm::dvec2    delta{glm::dot(by, f.du_), glm::dot(by, f.dv_)};
    std::vector<Region> strips;
    const auto          add = [&](const auto& ring) {
        for (unsigned i = 0; i < ring.size(); ++i) {
            const auto a = ring[i], b = ring[(i + 1) % ring.size()], v = b - a;
            if (delta.x * v.y - delta.y * v.x > 1.e-14 * glm::length(v) * glm::length(delta)) {
                strips.push_back({
                    {a, b, b + delta, a + delta},
                    {},
                    f
                });
            }
        }
    };
    add(sketch.outer_);
    for (const auto& ring : sketch.holes_) {
        add(ring);
    }
    strips.push_back(std::move(sketch));
    const auto joined = RegionUnion(strips);
    return joined && joined->size() == 1 ? Extrude(joined->front(), body.Height()) : Body{};
}

/**
 * @brief Unites the tool with each moving face prism when the envelope folds into the tool.
 * @param body Original body.
 * @param by Total slide.
 * @param front Face mask.
 * @return A connected union or failure if any intermediate edit is ambiguous.
 */
Body UnionPrisms(const Body& body, Point by, Mask front) {
    const auto& s      = body.Shell();
    Body        result = body;
    for (unsigned f = 0; f < front.size(); ++f) {
        if (!front[f]) {
            continue;
        }
        const auto& face = s.faces_[f];
        Region      profile;
        auto&       frame = profile.frame_;
        frame             = face.plane_;
        const auto normal = glm::normalize(glm::cross(frame.du_, frame.dv_));
        frame.du_         = glm::normalize(frame.du_);
        frame.dv_         = glm::cross(normal, frame.du_);
        for (unsigned l = 0; l < face.size_; ++l) {
            auto& ring = l ? profile.holes_.emplace_back() : profile.outer_;
            for (const auto& edge : body.LoopEdges(face.first_ + l)) {
                const auto p = s.vertices_[edge.vertex_] - frame.origin_;
                ring.emplace_back(glm::dot(p, frame.du_), glm::dot(p, frame.dv_));
            }
        }
        const auto piece = Extrude(profile, by);
        if (!piece) {
            return {};
        }
        const auto parts = Boolean(result, piece, BoolOp::UNION);
        if (!parts || parts->size() != 1) {
            return {};
        }
        result = parts->front();
    }
    return result;
}
}

/**
 * @brief Classifies faces by oriented area and velocity, then resolves occluded front faces.
 * @param body Planar source.
 * @param by Translation.
 * @return An immutable envelope or failure.
 */
Body SlidePlanes(const Body& body, Point by) {
    const auto& s = body.Shell();
    const auto& g = s.geometry_;
    if (g && (std::ranges::any_of(g->curves_, [](const auto& c) { return bool(c); }) ||
              std::ranges::any_of(
                  g->surfaces_, [](const auto& p) { return !std::get_if<PlaneForm>(p.Form()); }))) {
        return {};
    }
    std::vector<unsigned char> front(s.faces_.size());
    double                     upper     = body.Volume();
    const auto                 tolerance = 1.e-14 * glm::length(by);
    for (unsigned f = 0; f < s.faces_.size(); ++f) {
        const auto& face   = s.faces_[f];
        const auto  edges  = body.LoopEdges(face.first_);
        const auto  origin = s.vertices_[edges.front().vertex_];
        Point       area{};
        for (const auto& e : body.FaceEdges(f)) {
            area += glm::cross(
                s.vertices_[e.vertex_] - origin, s.vertices_[s.uses_[e.next_].vertex_] - origin);
        }
        const auto flux = glm::dot(area, by);
        if (flux > tolerance * glm::length(area)) {
            front[f] = 1;
            upper += .5 * flux;
        }
    }
    if (!(upper > body.Volume() && std::isfinite(upper))) {
        return {};
    }

    /*
     * Positive flux counts all forward prisms, including overlaps. An embedded
     * envelope attains the bound. A concavity can consume some of that volume.
     */
    auto       result = Envelope(body, by, front);
    const auto error  = 1.e-9 * upper;
    if (result && std::abs(result.Volume() - upper) <= error && result.Volume() > body.Volume()) {
        return result;
    }
    if (body.IsExtrusion()) {
        result = AcrossSketch(body, by);
        if (result && result.Volume() > body.Volume() && result.Volume() <= upper + error) {
            return result;
        }
    }
    result = UnionPrisms(body, by, front);
    return result && result.Volume() > body.Volume() && result.Volume() <= upper + error ? result
                                                                                         : Body{};
}

}
