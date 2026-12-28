/**
 * @file curvature-blend.cc
 * @brief Converts planar contact rails into checked, shared curved boundary patches.
 * @details C++20 adaptation of NVIDIA SMLib and SolidCore blend geometry. See solid/NOTICE.
 */

#include "curvature-section.h"
#include "section.h"
#include "solid/runtime/work-scope.h"
#include "solid/topo/axis-box.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace Detail {
namespace {
using Point = glm::dvec3;

/**
 * @brief Recovers an oriented support normal from a planar shell.
 * @param shell Checked input shell.
 * @param face Index of a planar face.
 * @return Unit outward normal.
 */
Point Normal(const Boundary& shell, unsigned face) {
    const auto& p = shell.faces_[face].plane_;
    return glm::normalize(glm::cross(p.du_, p.dv_));
}

/**
 * @brief Assigns exact rail distances before clipping the original planar faces.
 * @param body Checked input body.
 * @param edits Independent edge sections.
 * @return Planar clipping result or a failed handle.
 */
Body Contacts(const Body& body, std::span<const EdgeBlend> edits) {
    const auto& shell = body.Shell();
    if (shell.geometry_ || shell.seams_ || edits.empty() ||
        edits.size() > shell.vertices_.size() / 2) {
        return {};
    }
    std::vector<unsigned char> touched(shell.vertices_.size());
    std::vector<EdgeBlend>     rails;
    rails.reserve(edits.size());
    for (const auto& edit : edits) {
        const auto ends  = body.EdgeVertices(edit.edge_);
        const auto faces = body.EdgeFaces(edit.edge_);
        if (!ends || !faces || touched[ends->x] || touched[ends->y] || WorkScope::Cancelled()) {
            return {};
        }
        touched[ends->x] = touched[ends->y] = 1;
        const auto n0 = Normal(shell, faces->x), n1 = Normal(shell, faces->y);
        const auto run = shell.vertices_[ends->y] - shell.vertices_[ends->x];
        if (!(glm::dot(glm::cross(n0, n1), run) > 0.)) {
            return {};
        }
        if (edit.kind_ == BlendKind::ROUND) {
            const auto law = Setbacks(edit, -glm::dot(n0, n1), true);
            rails.push_back({edit.edge_, BlendKind::CHAMFER, law.x});
        } else if (edit.kind_ == BlendKind::DISTANCES) {
            auto next = edit;
            if (n0.z == n1.z && run.z > 0. && run.x == 0. && run.y == 0.) {
                // The native vertical wedge starts at the descending blend use.
                next.flip_ = !next.flip_;
            }
            rails.push_back(next);
        } else {
            return {};
        }
    }
    return BlendStraight(body, rails);
}

/**
 * @brief Recovers an oriented vertex cycle without introducing extra edges.
 * @param body Checked clipping result.
 * @param loop Index of an exterior or hole.
 * @return Shared vertex indices.
 */
std::vector<unsigned> Ring(const Body& body, unsigned loop) {
    const auto            uses = body.LoopEdges(loop);
    std::vector<unsigned> result;
    result.reserve(uses.size());
    for (const auto& use : uses) {
        result.push_back(use.vertex_);
    }
    return result;
}

/**
 * @brief Builds the natural sheet by translating a normal section along the edge.
 * @param controls One complete section in homogeneous coordinates.
 * @param run Displacement from the first section to the last.
 * @return The clipped tensor patch in axial and transverse parameter order.
 */
template <std::size_t N>
Surface Sheet(const std::array<glm::dvec4, N>& controls, Point run) {
    constexpr unsigned kDegree = N == 6 ? 3 : 1;
    Tensor             net{
                    {*Basis::Uniform(kDegree), *Basis::Uniform(N - 1)},
                    {}
    };
    net.controls_.reserve(N * (kDegree + 1));
    for (const auto& p : controls) {
        for (unsigned i = 0; i <= kDegree; ++i) {
            net.controls_.push_back(p + glm::dvec4(run * (p.w * double(i) / kDegree), 0.));
        }
    }
    return Surface::Nurbs(std::move(net));
}

/**
 * @brief Builds one strip and shares each nonlinear natural side with its adjacent end face.
 * @param body Original solid.
 * @param edit Selected edge and section law.
 * @param points Contact vertices after clipping.
 * @param face Four oriented rail endpoints and the new support.
 * @param curves Exact natural section curves appended on success.
 * @return True if the rails belong to the requested section and both end cuts are square.
 */
bool Strip(
    const Body&             body,
    const EdgeBlend&        edit,
    std::span<const Point>  points,
    TrimmedFace&            face,
    std::vector<CurveEdge>& curves) {
    if (face.outer_.size() != 4 || !face.holes_.empty()) {
        return false;
    }
    const auto&  shell = body.Shell();
    const auto   ends  = *body.EdgeVertices(edit.edge_);
    const auto   pair  = *body.EdgeFaces(edit.edge_);
    const auto   first = shell.vertices_[ends.x], last = shell.vertices_[ends.y];
    const auto   run = last - first;
    const auto   a = face.outer_[0], b = face.outer_[1], c = face.outer_[2], e = face.outer_[3];
    const auto   p = points[a], q = points[b];
    const auto   n0 = Normal(shell, pair.x), n1 = Normal(shell, pair.y);
    const double tolerance =
        64. * std::numeric_limits<double>::epsilon() *
        std::max({glm::length(first), glm::length(last), glm::length(p), glm::length(q)});
    const auto axis = glm::normalize(run);
    if (!(glm::length(points[e] - p - run) <= tolerance &&
          glm::length(points[c] - q - run) <= tolerance &&
          std::abs(glm::dot(p - first, axis)) <= tolerance &&
          std::abs(glm::dot(q - first, axis)) <= tolerance &&
          std::abs(glm::dot(p - first, n0)) <= tolerance &&
          std::abs(glm::dot(q - first, n1)) <= tolerance)) {
        return false;
    }

    // Orient the axial span forward and the transverse span so their
    // cross product is outward, as on the native blend surface.
    const bool       forward  = run.x != 0. ? run.x > 0. : run.y != 0. ? run.y > 0. : run.z > 0.;
    const glm::uvec2 startIds = forward ? glm::uvec2{b, a} : glm::uvec2{e, c};
    const glm::uvec2 endIds   = forward ? glm::uvec2{c, e} : glm::uvec2{a, b};
    const auto       left = points[startIds.x], right = points[startIds.y];
    const auto       span = forward ? run : -run;
    if (edit.kind_ == BlendKind::ROUND) {
        const auto section = FairQuintic(left, right, forward ? first : last);
        if (!section) {
            return false;
        }
        face.surface_ = Sheet(*section, span);
    } else {
        const auto section = TangentConic(left, right, forward ? n1 : n0, forward ? n0 : n1);
        if (!section) {
            return false;
        }
        face.surface_ = Sheet(*section, span);
    }
    if (!face.surface_) {
        return false;
    }
    auto start = face.surface_.IsoCurveChecked(0, 0.);
    auto end   = face.surface_.IsoCurveChecked(0, 1.);
    if (!start || !end) {
        return false;
    }
    curves.push_back({startIds, std::move(*start)});
    curves.push_back({endIds, std::move(*end)});
    return true;
}

/**
 * @brief Replaces the two corners of a block edge in one topology pass.
 * @param body Verified axis-aligned block.
 * @param edit Selected edge and profile law.
 * @param bounds Exact block limits.
 * @return The closed result, including cases where one or both sides disappear.
 */
Body Block(const Body& body, const EdgeBlend& edit, const std::pair<Point, Point>& bounds) {
    const auto& shell = body.Shell();
    const auto  ends  = body.EdgeVertices(edit.edge_);
    const auto  pair  = body.EdgeFaces(edit.edge_);
    if (!ends || !pair || WorkScope::Cancelled()) {
        return {};
    }
    const auto first = shell.vertices_[ends->x], last = shell.vertices_[ends->y];
    const auto n0 = Normal(shell, pair->x), n1 = Normal(shell, pair->y);
    const bool before = n0.z == n1.z ? first.z > last.z : n0.z > n1.z;
    const auto size   = Setbacks(edit, 0., before);
    const auto extent = bounds.second - bounds.first;
    const auto width  = glm::abs(glm::dot(n1, extent));
    const auto height = glm::abs(glm::dot(n0, extent));
    if (!(size.x > 0. && size.x <= width && size.y > 0. && size.y <= height)) {
        return {};
    }

    std::vector<Point> points;
    points.reserve(10);
    std::array<unsigned, 8> remap{};
    for (unsigned i = 0; i < 8; ++i) {
        if (i != ends->x && i != ends->y) {
            remap[i] = unsigned(points.size());
            points.push_back(shell.vertices_[i]);
        }
    }

    // A rail exactly on the opposite edge reuses the two existing endpoints.
    // Nearby distinct rails remain distinct and are checked at shell precision.
    const auto contact = [&](Point corner, Point normal, double distance, double limit) {
        auto point = corner - distance * normal;
        if (distance == limit) {
            for (int axis = 0; axis < 3; ++axis) {
                if (normal[axis] != 0.) {
                    point[axis] = normal[axis] > 0. ? bounds.first[axis] : bounds.second[axis];
                }
            }
        }
        const auto found = std::find(points.begin(), points.end(), point);
        const auto id    = unsigned(found - points.begin());
        if (found == points.end()) {
            points.push_back(point);
        }
        return id;
    };
    const auto a = contact(first, n1, size.x, width), e = contact(last, n1, size.x, width);
    const auto b = contact(first, n0, size.y, height), c = contact(last, n0, size.y, height);

    std::vector<TrimmedFace> faces;
    faces.reserve(7);
    for (unsigned i = 0; i < 6; ++i) {
        const auto& source = shell.faces_[i];
        auto&       face   = faces.emplace_back();
        face.surface_      = Surface::Plane(source.plane_);
        auto& loop         = face.outer_;
        loop.reserve(5);
        for (const auto& use : body.LoopEdges(source.first_)) {
            if (use.vertex_ == ends->x) {
                if (i != pair->x) {
                    loop.push_back(b);
                }
                if (i != pair->y) {
                    loop.push_back(a);
                }
            } else if (use.vertex_ == ends->y) {
                if (i != pair->y) {
                    loop.push_back(e);
                }
                if (i != pair->x) {
                    loop.push_back(c);
                }
            } else {
                loop.push_back(remap[use.vertex_]);
            }
        }
        loop.erase(std::unique(loop.begin(), loop.end()), loop.end());
        if (loop.front() == loop.back()) {
            loop.pop_back();
        }
        if (loop.size() < 3) {
            faces.pop_back();
        }
    }
    auto& patch  = faces.emplace_back();
    patch.outer_ = {a, b, c, e};
    std::vector<CurveEdge> curves;
    curves.reserve(2);
    if (!Strip(body, edit, points, patch, curves) || WorkScope::Cancelled()) {
        return {};
    }
    return Body::FromPatches(points, faces, curves);
}
}

/**
 * @brief Replaces planar chords by tangent conics or curvature-continuous sections.
 * @param body Original planar solid.
 * @param edits Independent edges with ROUND or DISTANCES contact laws.
 * @return Checked shell, or a failed handle if a section or a trim is unsupported.
 */
Body CurvatureBlend(const Body& body, std::span<const EdgeBlend> edits) {
    if (!body) {
        return {};
    }
    if (edits.size() == 1 && body.Shell().vertices_.size() == 8) {
        const auto bounds = body.Bounds();
        if (bounds && IsAxisBox(body.Shell(), *bounds)) {
            return Block(body, edits.front(), *bounds);
        }
    }
    const auto clipped  = Contacts(body, edits);
    const auto original = body.Shell().faces_.size();
    if (!clipped || clipped.Shell().faces_.size() != original + edits.size()) {
        return {};
    }
    const auto&              shell = clipped.Shell();
    std::vector<TrimmedFace> faces;
    std::vector<CurveEdge>   curves;
    faces.reserve(shell.faces_.size());
    curves.reserve(2 * edits.size());
    for (std::size_t i = 0; i < shell.faces_.size(); ++i) {
        const auto& f    = shell.faces_[i];
        auto&       face = faces.emplace_back();
        face.outer_      = Ring(clipped, f.first_);
        face.holes_.reserve(f.size_ - 1);
        for (unsigned j = 1; j < f.size_; ++j) {
            face.holes_.push_back(Ring(clipped, f.first_ + j));
        }
        if (i < original) {
            face.surface_ = Surface::Plane(f.plane_);
        } else if (!Strip(body, edits[i - original], shell.vertices_, face, curves)) {
            return {};
        }
    }
    return WorkScope::Cancelled() ? Body{} : Body::FromPatches(shell.vertices_, faces, curves);
}

}

}
