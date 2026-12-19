/**
 * @file mirror.cc
 * @brief Evaluates welded multi-axis mirrors and constrains edits of the original control.
 */

#include "mirror.h"

#include "mirror-motion.h"
#include "mirror-selection.h"
#include "symmetry.h"
#include "surface/algorithms/normals.h"
#include "surface/doctor/inspect-index.h"
#include "surface/operator/face/knife.h"
#include "surface/operator/selection-marks.h"
#include "surface/topology-exception.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <limits>
#include <unordered_set>
#include <utility>
#include <vector>

namespace XOS::TS::Surface {
namespace {

/**
 * @brief Appends corresponding handles without duplicating welded seams.
 * @param source Original control for this axis.
 * @param items Selected handles, control entries first.
 * @param reflect Mapping into the child mesh.
 * @return False for a stale or removed source element.
 */
template <class Handle, class Reflect>
bool Expand(const Mesh& source, std::vector<Handle>& items, Reflect reflect) {
    const size_t                  size = items.size();
    std::unordered_set<IndexType> seen;
    for (size_t i = 0; i < size; ++i) {
        const auto item = items[i];
        if (!source.Available(item) || !seen.insert(item.Index()).second) {
            return false;
        }
        const auto copy = reflect(item);
        if (!copy.IsValid()) {
            return false;
        }
        if (copy != item) {
            items.push_back(copy);
        }
    }
    return true;
}

/**
 * @brief Detects a narrow profile beside a seam already represented by an exact edge.
 * @param mesh Inspected control or completed joint edit.
 * @param v Off-plane sample inside the requested weld band.
 * @param axis Active coordinate.
 * @param center Mirror plane coordinate.
 * @return True when welding this interior sample would consume an adjacent face.
 */
bool TouchesSeam(const Mesh& mesh, Vertex v, int axis, double center) {
    if (mesh.IsBoundary(v)) {
        return false;
    }
    for (auto h : mesh.Halfedges(v)) {
        const auto onPlane = [&](Vertex u) { return mesh.GetPosition(u)[axis] == center; };
        if (onPlane(mesh.ToVertex(h)) && onPlane(mesh.ToVertex(mesh.NextHalfedge(h)))) {
            return true;
        }
    }
    return false;
}

/**
 * @brief Measures both sides and keeps the first interior row of an existing profile.
 * @param mesh Control or joint result before sectioning.
 * @param axis Active coordinate.
 * @param center Mirror plane coordinate.
 * @param radius Inclusive weld radius, reduced just below the nearest protected sample.
 * @return Signed extents including the plane itself.
 */
std::pair<double, double> SeamBounds(const Mesh& mesh, int axis, double center, double& radius) {
    double low = 0, high = 0;
    for (auto v : mesh.Vertices()) {
        const double d = mesh.GetPosition(v)[axis] - center;
        low            = std::min(low, d);
        high           = std::max(high, d);
        if (d != 0 && std::abs(d) <= radius && TouchesSeam(mesh, v, axis, center)) {
            radius = std::nextafter(std::abs(d), 0.);
        }
    }
    return {low, high};
}

/**
 * @brief Detects planes already represented by complete face boundaries.
 * @param mesh Inspected control or symmetric operation output.
 * @param axis Active coordinate.
 * @param center Plane coordinate.
 * @param distance Weld radius.
 * @return True when a polygon crosses the plane or a close point requires snapping.
 */
bool NeedsSection(const Mesh& mesh, int axis, double center, double distance) {
    for (auto f : mesh.Faces()) {
        bool positive = false, negative = false;
        for (auto v : mesh.Vertices(f)) {
            const double d = mesh.GetPosition(v)[axis] - center;
            positive |= d > distance;
            negative |= d < -distance;
            if ((negative && positive) || (d != 0 && std::abs(d) <= distance)) {
                return true;
            }
        }
    }
    return false;
}

/**
 * @brief Restricts all active axes before generating the first reflected copy.
 * @param mesh Private control version.
 * @param options Enabled planes and retained sides.
 * @param origin Mirror center rounded to the coordinate storage type.
 * @param radius Per-axis weld radii, narrowed for an existing fine profile.
 * @param axes Returns the axes that actually generate copies.
 * @param allowTrim False when a joint edit would lose the hidden control geometry.
 * @return True for nonempty geometry with no unsplit crossing.
 */
bool Prepare(
    Mesh&         mesh,
    const Mirror& options,
    glm::dvec3    origin,
    glm::dvec3&   radius,
    glm::bvec3&   axes,
    bool          allowTrim = true) {
    using namespace FaceOps;
    glm::bvec3 trim(false);
    for (int i = 0; i < 3; ++i) {
        if (!axes[i]) {
            continue;
        }
        auto& distance         = radius[i];
        const auto [low, high] = SeamBounds(mesh, i, origin[i], distance);
        const bool positive = high > distance, negative = low < -distance;
        if (low == 0 && high == 0) {
            axes[i] = false;
            continue;
        }
        if (!(positive || negative) ||
            (options.bisect_[i] && !(options.flip_[i] ? negative : positive))) {
            return false;
        }
        if (positive && negative) {
            if (!allowTrim || !options.bisect_[i]) {
                return false;
            }
            trim[i] = true;
            if (!NeedsSection(mesh, i, origin[i], distance)) {
                continue;
            }
            glm::dvec3 normal(0);
            normal[i]         = 1;
            const auto status = Knife::CutPlane(mesh, origin, normal, KnifeSide::BOTH, distance);
            if (status != PlaneCutStatus::CUT && status != PlaneCutStatus::UNCHANGED) {
                return false;
            }
        }
    }

    /*
     * A closed half may already own a lid on the symmetry plane. Retaining
     * that lid in both copies would place four faces on each seam edge.
     * Expose every join in one batch before mirroring the remaining shell.
     */
    std::vector<Face>    discard;
    std::vector<Face>    lids;
    std::vector<uint8_t> planar;
    for (auto f : mesh.Faces()) {
        for (int i = 0; i < 3; ++i) {
            if (!axes[i]) {
                continue;
            }
            const double distance = radius[i];
            bool         positive = false, negative = false;
            for (auto v : mesh.Vertices(f)) {
                const double d = mesh.GetPosition(v)[i] - origin[i];
                positive |= d > distance;
                negative |= d < -distance;
                if (!trim[i] && (positive || negative)) {
                    break;
                }
            }
            if (positive && negative) {
                return false;
            }
            if (!positive && !negative) {
                if (planar.empty()) {
                    planar.resize(mesh.FacesSize());
                }
                planar[f.Index()] = 1;
                lids.push_back(f);
                discard.push_back(f);
                break;
            }
            if (trim[i] && (options.flip_[i] ? positive : negative)) {
                discard.push_back(f);
                break;
            }
        }
    }
    /*
     * A detached sheet lying on a mirror plane is not a lid. Never silently
     * remove an entire component when another shell needs its seam exposed.
     */
    std::vector<Face> patch;
    for (auto first : lids) {
        if (planar[first.Index()] != 1) {
            continue;
        }
        patch.assign(1, first);
        planar[first.Index()] = 2;
        bool attached         = false;
        for (size_t k = 0; k < patch.size(); ++k) {
            for (auto h : mesh.Halfedges(patch[k])) {
                const auto other = mesh.GetFace(mesh.OppositeHalfedge(h));
                if (!other.IsValid()) {
                    continue;
                }
                auto& mark = planar[other.Index()];
                attached |= mark == 0;
                if (mark == 1) {
                    mark = 2;
                    patch.push_back(other);
                }
            }
        }
        if (!attached) {
            return false;
        }
    }
    return discard.empty() || (discard.size() < mesh.FacesCount() && mesh.TryDeleteFaces(discard));
}

}

/**
 * @brief Applies clipping from the original transform position independently on each axis.
 * @param start Position at drag start.
 * @param target Desired position prior to mirror clipping.
 * @return Proposed tangential motion with pinned or crossed components set to the plane.
 */
Point Mirror::ClipPosition(const Point& start, Point target) const noexcept {
    if (clipping_) {
        for (int i = 0; i < 3; ++i) {
            if (!axes_[i]) {
                continue;
            }
            const auto   center = Scalar(origin_[i]);
            const double d      = double(start[i]) - center;
            if (std::abs(d) <= merge_distance_ || (d < 0 && target[i] > center) ||
                (d > 0 && target[i] < center)) {
                target[i] = center;
            }
        }
    }
    return target;
}

/**
 * @brief Constrains the whole selection before checking either the cage or the mirror.
 * @param cage Current control.
 * @param vertices Selected control handles.
 * @param targets Absolute target positions.
 * @return Checked preview after a successful control update.
 */
std::shared_ptr<Mesh>
Mirror::Edit(Mesh& cage, std::span<const Vertex> vertices, std::span<const Point> targets) const {
    std::shared_ptr<Mesh> edited;
    auto                  result = Move(cage, edited, vertices, targets, nullptr);
    if (result) {
        cage = *edited;
    }
    return result;
}

/**
 * @brief Uses prepared stages only for their exact control, including custom property versions.
 * @param cage Read-only authoring input.
 * @param edited Receives the clipped control only on success.
 * @param vertices Vertices selected at drag start.
 * @param targets Absolute model-space positions.
 * @param motion Optional prepared reflection for this modifier.
 * @param verified Optional previously inspected control.
 * @return Inspected full result or null without changing the source.
 */
std::shared_ptr<Mesh> Mirror::Move(
    const Mesh&                 cage,
    std::shared_ptr<Mesh>&      edited,
    std::span<const Vertex>     vertices,
    std::span<const Point>      targets,
    const Detail::MirrorMotion* motion,
    const Mesh*                 verified) const {
    const bool prepared = motion && cage.SharesStateWith(*motion->stages_[0].source_);
    if (vertices.empty() || vertices.size() != targets.size() ||
        (!prepared && (!verified || !cage.SharesGeometryWith(*verified)) &&
         !cage.IsManifoldSurface())) {
        return {};
    }
    auto                   work = cage.MakeSnapshot();
    Detail::SelectionMarks seen;
    for (size_t i = 0; i < vertices.size(); ++i) {
        const auto  v      = vertices[i];
        const auto& target = targets[i];
        if (!cage.Available(v) || !seen.Insert(v.Index()) || !std::isfinite(target[0]) ||
            !std::isfinite(target[1]) || !std::isfinite(target[2])) {
            return {};
        }
        work->SetPosition(v, ClipPosition(cage.GetPosition(v), target));
    }
    const bool reuse = prepared && motion->Compatible(*this, *work, vertices);
    if (!reuse && !RefreshNormalCaches(*work)) {
        return {};
    }
    auto result = reuse ? motion->Update(*this, *work, vertices) : Preview(*work);
    if (result) {
        edited = std::move(work);
    }
    return result;
}

/**
 * @brief Evaluates the active axes in X, Y, Z order on independent COW versions.
 * @param source Original editable mesh.
 * @return Complete checked result. No intermediate version is published.
 */
std::shared_ptr<Mesh> Mirror::Preview(const Mesh& source) const {
    return Evaluate(source, nullptr);
}

/**
 * @brief Evaluates the mirror and expands a private selection across each active axis.
 * @param source Immutable control.
 * @param selection Optional control handles.
 * @param motion Optional immutable correspondence and contact data for an untrimmed control.
 * @return Verified mirror or null on an invalid selection or geometry.
 */
std::shared_ptr<Mesh> Mirror::Evaluate(
    const Mesh&           source,
    MirrorSelection*      selection,
    Detail::MirrorMotion* motion) const {
    if (!(merge_distance_ >= 0) || !std::isfinite(merge_distance_)) {
        return {};
    }
    glm::dvec3 origin(0);
    for (int i = 0; i < 3; ++i) {
        if (!(std::abs(origin_[i]) <= std::numeric_limits<Scalar>::max())) {
            return {};
        }
        origin[i] = Scalar(origin_[i]);
    }
    const auto audit =
        Doctor::Detail::InspectWithIndex(source, {}, motion ? &motion->stages_[0] : nullptr);
    if (!audit.IsCleanSurface()) {
        return {};
    }

    /*
     * Merge compares source-to-copy separation with a strict threshold.
     * Symmetry takes an inclusive point-to-plane radius. Coincident points
     * must still share a handle when the requested distance is zero.
     */
    const double distance = std::nextafter(.5 * merge_distance_, 0.);
    glm::dvec3   radius(distance);
    auto         axes = axes_;
    auto         work = source.MakeSnapshot();
    try {
        if (!Prepare(*work, *this, origin, radius, axes, selection == nullptr)) {
            return {};
        }
        if (motion &&
            (axes != axes_ || radius != glm::dvec3(distance) || !work->SharesStateWith(source))) {
            return {};
        }
        const int last = axes.z ? 2 : axes.y ? 1 : axes.x ? 0 : -1;
        if (last < 0 && selection) {
            const auto identity = [](auto item) { return item; };
            if (!Expand(*work, selection->vertices_, identity) ||
                !Expand(*work, selection->edges_, identity) ||
                !Expand(*work, selection->faces_, identity)) {
                return {};
            }
        }
        if (last < 0 && require_closed_ && !audit.IsClean()) {
            return {};
        }
        for (int i = 0; i <= last; ++i) {
            if (!axes[i]) {
                continue;
            }
            Symmetry plane;
            plane.normal_         = glm::dvec3(0);
            plane.normal_[i]      = 1;
            plane.offset_         = origin[i];
            plane.weld_distance_  = radius[i];
            plane.require_closed_ = i == last && (require_closed_ || audit.IsClean());
            plane.flip_u_         = flip_u_;
            plane.flip_v_         = flip_v_;
            /*
             * Prepare returns only an inspected source, a checked plane section
             * or a validated patch deletion. Each axis audits its own output.
             */
            SymmetryMap map;
            auto        child = plane.PreviewChecked(
                *work,
                selection || motion ? &map : nullptr,
                motion ? &motion->stages_[i + 1] : nullptr);
            if (!child) {
                return {};
            }
            if (selection) {
                const auto edge = [&](Edge e) {
                    const auto h = work->GetHalfedge(e, 0);
                    return child->GetEdge(map.reversed_[h.Index()]);
                };
                if (!Expand(
                        *work,
                        selection->vertices_,
                        [&](Vertex v) { return map.vertices_[v.Index()]; }) ||
                    !Expand(*work, selection->edges_, edge) ||
                    !Expand(
                        *work, selection->faces_, [&](Face f) { return map.faces_[f.Index()]; })) {
                    return {};
                }
            }
            if (motion) {
                motion->copies_[i] = std::move(map.vertices_);
            }
            work = std::move(child);
        }
    } catch (const TopologyException&) {
        return {};
    }
    return work;
}

/**
 * @brief Recovers authored sides and preserves the original control's closure policy.
 * @param mesh Fully expanded private operator result.
 * @param source Original control, including the sign of each active half.
 * @return False if any hidden source geometry would be lost.
 */
bool Mirror::Recover(Mesh& mesh, const Mesh& source) const {
    using namespace FaceOps;
    Mirror keep   = *this;
    bool   closed = true;
    for (auto h : source.Halfedges()) {
        if (source.IsBoundary(h)) {
            closed = false;
            break;
        }
    }
    const double radius = std::nextafter(.5 * merge_distance_, 0.);
    for (int i = 0; i < 3; ++i) {
        keep.origin_[i] = Scalar(origin_[i]);
        if (!axes_[i]) {
            continue;
        }
        bool positive = false, negative = false;
        for (auto v : source.Vertices()) {
            const double d = source.GetPosition(v)[i] - keep.origin_[i];
            positive |= d > radius;
            negative |= d < -radius;
        }
        if (positive && negative) {
            return false;
        }
        keep.axes_[i] = positive || negative;
        keep.flip_[i] = negative;
        if (closed && keep.axes_[i]) {
            glm::dvec3 normal(0);
            normal[i]       = negative ? -1 : 1;
            double distance = radius;
            SeamBounds(mesh, i, keep.origin_[i], distance);
            if (Knife::CutPlane(mesh, keep.origin_, normal, KnifeSide::POSITIVE, distance) !=
                PlaneCutStatus::CUT) {
                return false;
            }
        }
    }
    if (closed) {
        return true;
    }
    keep.bisect_ = keep.axes_;
    glm::dvec3 distances(radius);
    return Prepare(mesh, keep, keep.origin_, distances, keep.axes_);
}

/**
 * @brief Commits the evaluated surface exactly once.
 * @param mesh Editable model.
 * @return True when a verified surface was produced.
 */
bool Mirror::Apply(Mesh& mesh) const {
    if (auto result = Preview(mesh)) {
        mesh = *result;
        return true;
    }
    return false;
}

/**
 * @brief Replaces the private version supplied by the modifier stack.
 * @param work Input and result of this stage.
 * @return False leaves the working version intact.
 */
bool Mirror::operator()(std::shared_ptr<Mesh>& work) const {
    if (work) {
        if (auto result = Preview(*work)) {
            work = std::move(result);
            return true;
        }
    }
    return false;
}

}
