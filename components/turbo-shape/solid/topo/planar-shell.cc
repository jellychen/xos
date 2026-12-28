/**
 * @file planar-shell.cc
 * @brief Assembles and measures a closed boundary from independently trimmed planar faces.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#include "body-data.h"
#include "incidence.h"
#include "shell-audit.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <glm/common.hpp>
#include <glm/geometric.hpp>

namespace XOS::TS::Solid {

namespace {
using Point = glm::dvec3;
using Index = std::uint32_t;
using Edges = Detail::ShellEdges;

/**
 * @brief Derives a unit face frame from an oriented outer loop or an explicit support.
 * @param vertices World positions indexed by the loop.
 * @param face Input with range-checked vertex references.
 * @param plane Orthonormal outward frame to populate.
 * @return True on finite, independent tangent directions.
 */
bool Frame(std::span<const Point> vertices, const PlanarFace& face, PlaneForm& plane) noexcept {
    const auto& ring = face.outer_;
    Point       normal{};
    if (face.plane_) {
        plane  = *face.plane_;
        normal = glm::cross(plane.du_, plane.dv_);
        if (face.reversed_) {
            normal = -normal;
        }
    } else {
        plane.origin_ = vertices[ring.front()];
        /*
         * Use SolidCore's sampled Newell frame. Taking the farthest projected point as
         * the reference axis keeps a short or almost collinear first edge from dominating.
         */
        Point  previous{}, far{};
        double distance = 0.;
        for (std::size_t i = 0; i < ring.size(); ++i) {
            const auto a = vertices[ring[i]], b = vertices[ring[(i + 1) % ring.size()]];
            for (int k = 0; k < 8; ++k) {
                const auto p = (a + (b - a) * (double(k) / 8.)) - plane.origin_;
                normal += glm::cross(previous, p);
                previous       = p;
                const double d = glm::dot(p, p);
                if (d >= distance) {
                    far      = p;
                    distance = d;
                }
            }
        }
        const auto squared = glm::dot(normal, normal);
        if (!(squared > 0.)) {
            return false;
        }
        plane.du_ = far - normal * (glm::dot(far, normal) / squared);
    }
    const double length = glm::length(normal), width = glm::length(plane.du_);
    if (!(length > 0. && width > 0. && std::isfinite(length) && std::isfinite(width) &&
          std::isfinite(glm::length(plane.origin_)))) {
        return false;
    }
    plane.du_ /= width;
    plane.dv_ = glm::cross(normal / length, plane.du_);
    return true;
}

/**
 * @brief Projects a ring without accepting missing points, repeated closure or wrong winding.
 * @param vertices Validated world positions.
 * @param ring Oriented vertex indices.
 * @param original Optional original trim points beginning at the ring.
 * @param seams Optional retained source UV values.
 * @param first First use of the ring.
 * @param plane Outward unit support.
 * @param hole Whether clockwise orientation is required.
 * @param tolerance Maximum plane residual.
 * @param uv Empty ring receiving the projected coordinates.
 * @return True for a nondegenerate ring with correct orientation.
 */
bool Project(
    std::span<const Point>     vertices,
    std::span<const Index>     ring,
    std::span<const Point>     original,
    const Detail::PlanarSeams* seams,
    std::size_t                first,
    const PlaneForm&           plane,
    bool                       hole,
    double                     tolerance,
    std::vector<glm::dvec2>&   uv) {
    const auto n = glm::cross(plane.du_, plane.dv_);
    uv.reserve(ring.size());
    double area = 0.;
    for (auto v : ring) {
        const Point delta = (original.empty() ? vertices[v] : original[uv.size()]) - plane.origin_;
        if (!(std::abs(glm::dot(delta, n)) <= tolerance)) {
            return false;
        }
        const glm::dvec2 projected(glm::dot(delta, plane.du_), glm::dot(delta, plane.dv_));
        uv.push_back(seams ? seams->Parameter(first + uv.size(), projected) : projected);
        if (uv.size() > 2) {
            const auto a = uv[uv.size() - 2] - uv.front(), b = uv.back() - uv.front();
            area += a.x * b.y - a.y * b.x;
        }
    }
    return (hole ? area < 0. : area > 0.) && uv.front() != uv.back();
}

/**
 * @brief Converts one oriented face to trim loops and an independently verified cap fill.
 * @param data Private body candidate.
 * @param face Face with checked indices and resource bounds.
 * @param edges Shared edge lookup.
 * @param tolerance Spatial resolution.
 * @return First construction diagnostic.
 */
BodyStatus AddFace(Detail::BodyData& data, const PlanarFace& face, Edges& edges, double tolerance) {
    auto&  shell = data.shell_;
    Region region;
    auto   original = shell.seams_ ? shell.seams_->Corners() : std::span<const Point>{};
    if (!original.empty()) {
        original = original.subspan(shell.uses_.size());
    }
    if (!Frame(shell.vertices_, face, region.frame_) || !Project(
                                                            shell.vertices_,
                                                            face.outer_,
                                                            original,
                                                            shell.seams_.get(),
                                                            shell.uses_.size(),
                                                            region.frame_,
                                                            false,
                                                            tolerance,
                                                            region.outer_)) {
        return BodyStatus::INVALID_FRAME;
    }
    if (!original.empty()) {
        original = original.subspan(face.outer_.size());
    }
    auto offset = shell.uses_.size() + face.outer_.size();
    region.holes_.resize(face.holes_.size());
    for (std::size_t i = 0; i < face.holes_.size(); ++i) {
        if (!Project(
                shell.vertices_,
                face.holes_[i],
                original,
                shell.seams_.get(),
                offset,
                region.frame_,
                true,
                tolerance,
                region.holes_[i])) {
            return BodyStatus::INVALID_HOLE;
        }
        if (!original.empty()) {
            original = original.subspan(face.holes_[i].size());
            offset += face.holes_[i].size();
        }
    }
    Detail::Section section;
    const auto      status = Detail::PrepareSection(region, section);
    if (status != BodyStatus::SUCCESS) {
        return status;
    }
    const auto id = Index(shell.faces_.size()), first = Index(shell.uses_.size());
    shell.faces_.push_back(
        {region.frame_, Index(shell.loops_.size()), Index(1 + region.holes_.size())});
    if (!Detail::AddLoop(shell, face.outer_, region.outer_, edges)) {
        return BodyStatus::TOPOLOGY;
    }
    for (std::size_t i = 0; i < face.holes_.size(); ++i) {
        if (!Detail::AddLoop(shell, face.holes_[i], region.holes_[i], edges)) {
            return BodyStatus::TOPOLOGY;
        }
    }
    for (const auto t : section.fill_) {
        const auto       corners = t + first;
        const glm::uvec3 vertices{
            shell.uses_[corners.x].vertex_,
            shell.uses_[corners.y].vertex_,
            shell.uses_[corners.z].vertex_};
        data.corners_.push_back(corners);
        data.triangles_.push_back(vertices);
        data.labels_.push_back(id);
    }
    return BodyStatus::SUCCESS;
}

/**
 * @brief Computes moments around a local origin and verifies each triangle's outward winding.
 * @param data Complete candidate receiving the area, volume and centroid.
 * @param tolerance Spatial resolution.
 * @return True for a finite positive-volume component with resolvable thickness.
 */
bool Measure(Detail::BodyData& data, double tolerance) noexcept {
    const auto& shell  = data.shell_;
    const auto& p      = shell.vertices_;
    const auto  origin = p.front();
    Point       moment{};
    double      sixVolume = 0., twiceArea = 0.;
    for (std::size_t i = 0; i < data.triangles_.size(); ++i) {
        const auto  t     = data.triangles_[i];
        const auto& plane = shell.faces_[data.labels_[i]].plane_;
        const Point a = p[t.x] - origin, b = p[t.y] - origin, c = p[t.z] - origin;
        const Point cross = glm::cross(b - a, c - a);
        if (!(glm::dot(cross, glm::cross(plane.du_, plane.dv_)) > 0.)) {
            return false;
        }
        const auto weight = glm::dot(a, cross);
        sixVolume += weight;
        twiceArea += glm::length(cross);
        moment += (a + b + c) * weight;
    }
    if (!(sixVolume > tolerance * twiceArea && std::isfinite(sixVolume))) {
        return false;
    }
    data.area_     = twiceArea * .5;
    data.volume_   = sixVolume / 6.;
    data.centroid_ = origin + moment / (4. * sixVolume);
    return std::isfinite(glm::length(data.centroid_));
}
}

/**
 * @brief Builds a checked single planar shell without implicitly welding or repairing faces.
 * @param vertices Shared world coordinates.
 * @param faces Exterior and interior trim indices in oriented order.
 * @return Complete snapshot or a diagnostic without partial geometry.
 */
Body Body::FromFaces(std::span<const Point> vertices, std::span<const PlanarFace> faces) {
    return BuildFaces(vertices, faces, {});
}

/**
 * @brief Restores paired uses only after verifying their correspondence to the new rings.
 * @param vertices Shared positions.
 * @param faces Oriented planar boundaries.
 * @param order Requested edge numbering and directions, or empty for encounter order.
 * @param seams Retained spatial trim endpoints and vertex zones, if sewn.
 * @return A complete checked solid or failure.
 */
Body Body::BuildFaces(
    std::span<const Point>                     vertices,
    std::span<const PlanarFace>                faces,
    std::span<const glm::uvec2>                order,
    std::shared_ptr<const Detail::PlanarSeams> seams) {
    constexpr std::size_t kMaxUses = 1u << 21;
    if (vertices.size() < 4 || faces.size() < 4) {
        return Body(BodyStatus::TOPOLOGY);
    }
    if (vertices.size() > kMaxUses || faces.size() > kMaxUses / 3) {
        return Body(BodyStatus::LIMIT);
    }
    Point  low = vertices.front(), high = low;
    double magnitude = 0.;
    for (const auto& p : vertices) {
        if (!std::isfinite(glm::length(p))) {
            return Body(BodyStatus::INVALID_PROFILE);
        }
        low       = glm::min(low, p);
        high      = glm::max(high, p);
        magnitude = std::max(magnitude, glm::length(p));
    }
    const auto size = glm::length(high - low);
    if (!(size > 1e-35 && size < 1e35)) {
        return Body(BodyStatus::PRECISION);
    }
    const double tolerance =
        std::max(1e-11 * size, 16. * std::numeric_limits<double>::epsilon() * magnitude);
    std::size_t uses = 0, loops = 0;
    for (const auto& face : faces) {
        if (face.holes_.size() > 64) {
            return Body(BodyStatus::LIMIT);
        }
        std::size_t corners = 0;
        for (std::size_t i = 0; i <= face.holes_.size(); ++i) {
            const auto& ring = i ? face.holes_[i - 1] : face.outer_;
            if (ring.size() < 3 || ring.size() > 4096 - corners) {
                return Body(ring.size() < 3 ? BodyStatus::TOPOLOGY : BodyStatus::LIMIT);
            }
            for (auto id : ring) {
                if (id >= vertices.size()) {
                    return Body(BodyStatus::TOPOLOGY);
                }
            }
            corners += ring.size();
            ++loops;
        }
        uses += corners;
        if (uses > kMaxUses) {
            return Body(BodyStatus::LIMIT);
        }
    }
    if ((uses & 1) || vertices.size() > uses / 2) {
        return Body(BodyStatus::TOPOLOGY);
    }
    auto  data  = std::make_shared<Detail::BodyData>();
    auto& shell = data->shell_;
    if (seams && !seams->Corners().empty() && seams->Corners().size() != uses) {
        return Body(BodyStatus::TOPOLOGY);
    }
    shell.seams_ = std::move(seams);
    shell.vertices_.assign(vertices.begin(), vertices.end());
    shell.faces_.reserve(faces.size());
    shell.loops_.reserve(loops);
    shell.edges_.reserve(uses / 2);
    shell.uses_.reserve(uses);
    const auto count = uses + 2 * loops - 4 * faces.size();
    data->triangles_.reserve(count);
    data->corners_.reserve(count);
    data->labels_.reserve(count);
    Edges edges;
    edges.reserve(uses / 2);
    for (const auto& face : faces) {
        const auto status = AddFace(*data, face, edges, tolerance);
        if (status != BodyStatus::SUCCESS) {
            return Body(status);
        }
    }
    if (!order.empty()) {
        if (order.size() != shell.edges_.size()) {
            return Body(BodyStatus::TOPOLOGY);
        }
        for (Index i = 0; i < order.size(); ++i) {
            const auto pair = order[i];
            if (pair.x >= uses || pair.y >= uses || shell.uses_[pair.x].twin_ != pair.y) {
                return Body(BodyStatus::TOPOLOGY);
            }
            shell.edges_[i]           = pair;
            shell.uses_[pair.x].edge_ = shell.uses_[pair.y].edge_ = i;
        }
    }
    if (!shell.IsClosedManifold() || data->triangles_.size() != count) {
        return Body(BodyStatus::TOPOLOGY);
    }
    if (shell.seams_ && !shell.seams_->Matches(shell)) {
        return Body(BodyStatus::INVALID_FRAME);
    }
    const bool                   displaced = shell.seams_ && !shell.seams_->Corners().empty();
    const std::span<const Index> labels =
        displaced ? std::span<const Index>{} : std::span<const Index>(data->labels_);
    if (!Detail::SeparatedShell(vertices, data->triangles_, labels, tolerance)) {
        return Body(BodyStatus::INTERSECTION);
    }
    if (!Measure(*data, tolerance)) {
        return Body(BodyStatus::TOPOLOGY);
    }
    if (!displaced) {
        Detail::RecognizePrism(*data, faces, tolerance);
    }
    return Body(std::move(data));
}

}
