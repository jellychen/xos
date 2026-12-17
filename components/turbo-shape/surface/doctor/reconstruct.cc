/**
 * @file reconstruct.cc
 * @brief Recovers exposed cells of crossing shells using local cuts and oriented ray counts.
 */

#include "repair.h"

#include "exterior.h"
#include "geometry.h"
#include "sets.h"
#include "base/math/spatial/aabb/box-tree.h"
#include "surface/algorithms/contact-query.h"

#include <algorithm>
#include <unordered_map>

namespace XOS::TS::Surface::Doctor::Detail {

namespace {

using XOS::TS::Detail::Bounds;
using XOS::TS::Detail::BoxTree;
using Triangle = std::array<glm::dvec3, 3>;

/**
 * @brief Computes a unit normal for a previously validated triangle.
 * @param t Oriented triangle.
 * @return Outward unit vector.
 */
glm::dvec3 Direction(const Triangle& t) {
    return glm::normalize(glm::cross(t[1] - t[0], t[2] - t[0]));
}

/**
 * @brief Cuts convex cells by a local plane without introducing zero-length slivers.
 * @param cells Current subdivision of a single triangle.
 * @param origin Point on the cutting plane.
 * @param axis Unit plane normal.
 * @param epsilon Distance indistinguishable from roundoff.
 * @return False if an ill-conditioned arrangement exceeds the local complexity budget.
 */
bool Cut(
    std::vector<Loop>& cells,
    const glm::dvec3&  origin,
    const glm::dvec3&  axis,
    double             epsilon) {
    constexpr size_t kMaxCells = 4096;
    const size_t     count     = cells.size();
    for (size_t i = 0; i < count; ++i) {
        auto&  ring = cells[i];
        double low = 0, high = 0;
        for (const auto& p : ring) {
            const double d = glm::dot(p - origin, axis);
            low            = std::min(low, d);
            high           = std::max(high, d);
        }
        if (low >= -epsilon || high <= epsilon) {
            continue;
        }
        if (cells.size() >= kMaxCells) {
            return false;
        }
        Loop   left, right;
        auto   a  = ring.back();
        double da = glm::dot(a - origin, axis);
        for (const auto& b : ring) {
            const double db = glm::dot(b - origin, axis);
            if ((da > epsilon && db < -epsilon) || (da < -epsilon && db > epsilon)) {
                auto p = a + (b - a) * (da / (da - db));
                /*
                 * Preserve exact constant coordinates of either constraint.
                 * A rounded displacement off a flat plane can make an adjacent
                 * collinear chain look like a new triangle across the seam.
                 */
                for (int k = 0; k < 3; ++k) {
                    if (axis[(k + 1) % 3] == 0 && axis[(k + 2) % 3] == 0) {
                        p[k] = origin[k];
                    }
                }
                left.push_back(p);
                right.push_back(p);
            }
            if (db <= epsilon) {
                left.push_back(b);
            }
            if (db >= -epsilon) {
                right.push_back(b);
            }
            a  = b;
            da = db;
        }
        if (left.size() < 3 || right.size() < 3) {
            return false;
        }
        ring = std::move(left);
        cells.push_back(std::move(right));
    }
    return true;
}

/**
 * @brief Applies a half-open projected triangle rule so a shared edge contributes once.
 * @param t Outward triangle.
 * @param p Origin of the positive X ray.
 * @return Signed crossing count of this triangle.
 */
int Crossing(const Triangle& t, const glm::dvec3& p) {
    const auto a = t[0] - p, b = t[1] - p, c = t[2] - p;
    const auto n = glm::cross(b - a, c - a);
    if (n.x == 0 || glm::dot(n, a) * n.x <= 0) {
        return 0;
    }
    const auto edge = [](const auto& u, const auto& v) {
        /*
         * Evaluate a shared determinant in a canonical order. Fused arithmetic
         * on reversed operands need not produce opposite signs near zero.
         */
        if (u.z < v.z || (u.z == v.z && u.y > v.y)) {
            return u.y * v.z - u.z * v.y >= 0;
        }
        return v.y * u.z - v.z * u.y < 0;
    };
    if (n.x > 0) {
        return edge(a, b) && edge(b, c) && edge(c, a) ? 1 : 0;
    }
    return edge(b, a) && edge(c, b) && edge(a, c) ? -1 : 0;
}

/**
 * @brief Classifies cells against other components in their contact cluster only.
 */
class Classifier final {
public:

    /**
     * @brief Borrows an audited mesh and builds a spatial index for oriented queries.
     * @param mesh Source mesh.
     * @param shells Source component labels.
     * @param roots Contact group for each shell.
     * @param epsilon Numerical tolerance for cutting and classifying.
     * @throws std::logic_error If the polygon decomposition is incomplete.
     */
    Classifier(
        const Mesh&                mesh,
        const Shells&              shells,
        const std::vector<size_t>& roots,
        double                     epsilon)
        : mesh_(mesh),
          shells_(shells),
          roots_(roots),
          epsilon_(epsilon),
          starts_(mesh.FacesSize() + 1) {
        if (!Surface::Detail::ContactGeometry(mesh, triangles_, boxes_)) {
            throw std::logic_error("Incomplete surface decomposition");
        }
        for (const auto& triangle : triangles_) {
            ++starts_[triangle.owner_.Index() + 1];
        }
        std::partial_sum(starts_.begin(), starts_.end(), starts_.begin());
        tree_.BuildForOverlap(boxes_);
    }

    /**
     * @brief Preserves untouched polygons and subdivides only actual contact faces.
     * @param face Original face.
     * @param cutters Neighboring source faces on other components or null for no cuts.
     * @param skin Independently stored outside polygons.
     * @return False on a subdivision budget violation.
     */
    bool Collect(Face face, const std::vector<Face>* cutters, Exterior& skin) const {
        const auto label = shells_.labels_[face.Index()];
        skin.affected_.push_back(face);
        const size_t begin = starts_[face.Index()], end = starts_[face.Index() + 1];
        if (!cutters) {
            const auto t = Points(begin);
            if (Outside(label, (t[0] + t[1] + t[2]) / 3., Direction(t))) {
                skin.kept_.push_back(face);
            }
            return true;
        }
        for (size_t i = begin; i < end; ++i) {
            const auto        t    = Points(i);
            const auto        axis = Direction(t);
            std::vector<Loop> cells{Loop(t.begin(), t.end())};
            for (auto other : *cutters) {
                for (size_t j = starts_[other.Index()]; j < starts_[other.Index() + 1]; ++j) {
                    if (!boxes_[i].Overlaps(boxes_[j], epsilon_)) {
                        continue;
                    }
                    const auto cutter = Points(j);
                    const auto normal = Direction(cutter);
                    if (glm::length(glm::cross(axis, normal)) > 1e-12) {
                        if (!Cut(cells, cutter[0], normal, epsilon_)) {
                            return false;
                        }
                    } else if (std::abs(glm::dot(axis, cutter[0] - t[0])) <= epsilon_) {
                        /*
                         * A coplanar overlap has no unique plane intersection.
                         * Its three side lines delimit the coincident region.
                         */
                        for (size_t k = 0; k < 3; ++k) {
                            const auto side =
                                glm::normalize(glm::cross(cutter[(k + 1) % 3] - cutter[k], normal));
                            if (!Cut(cells, cutter[k], side, epsilon_)) {
                                return false;
                            }
                        }
                    }
                }
            }
            for (auto& ring : cells) {
                glm::dvec3 center(0);
                for (const auto& p : ring) {
                    center += p;
                }
                if (Outside(label, center / double(ring.size()), axis)) {
                    skin.pieces_.emplace_back(face, std::move(ring));
                }
            }
        }
        return true;
    }

private:

    /**
     * @brief Normalizes inverted components for the ray and cell tests.
     * @param i Index in the common decomposition.
     * @return Outward coordinates.
     */
    Triangle Points(size_t i) const {
        const auto& t = triangles_[i];
        const auto& v = t.vertices_;
        Triangle    points{Position(mesh_, v[0]), Position(mesh_, v[1]), Position(mesh_, v[2])};
        if (shells_.volumes_[shells_.labels_[t.owner_.Index()]] < 0) {
            std::swap(points[1], points[2]);
        }
        return points;
    }

    /**
     * @brief Classifies a cell just outside its outward face and assigns coplanar ownership.
     * @param label Source component.
     * @param center Interior sample in the cell.
     * @param normal Outward normal.
     * @return True only for an exposed, uniquely owned patch.
     */
    bool Outside(size_t label, const glm::dvec3& center, const glm::dvec3& normal) const {
        const auto p = center + normal * (4 * epsilon_);
        Bounds     ray;
        ray.Extend(p);
        ray.high_.x  = std::numeric_limits<double>::infinity();
        bool covered = false;
        int  winding = 0;
        tree_.Overlap(ray, 6 * epsilon_, [&](uint32_t j) {
            const auto other = shells_.labels_[triangles_[j].owner_.Index()];
            if (covered || other == label || roots_[other] != roots_[label] ||
                !boxes_[j].Overlaps(ray, 6 * epsilon_)) {
                return;
            }
            const auto t = Points(j);
            winding += Crossing(t, p);
            if (boxes_[j].DistanceSquared(center) > epsilon_ * epsilon_) {
                return;
            }
            const auto axis = Direction(t);
            if (std::abs(glm::dot(center - t[0], axis)) > epsilon_) {
                return;
            }
            for (size_t k = 0; k < 3; ++k) {
                const auto d = t[(k + 1) % 3] - t[k];
                if (glm::dot(glm::cross(d, center - t[k]), axis) < -epsilon_ * glm::length(d)) {
                    return;
                }
            }
            covered = other < label || glm::dot(axis, normal) < 0;
        });
        return !covered && winding == 0;
    }

    /**
     * @brief Immutable geometry, component membership and local precision.
     */
    const Mesh&                mesh_;
    const Shells&              shells_;
    const std::vector<size_t>& roots_;
    double                     epsilon_;

    /**
     * @brief Face-to-triangle offsets and ray acceleration structure.
     */
    std::vector<size_t>                           starts_;
    std::vector<Surface::Detail::ContactTriangle> triangles_;
    std::vector<Bounds>                           boxes_;
    BoxTree                                       tree_;
};

}

/**
 * @brief Reconstructs only crossing components, leaving all independent cavity walls intact.
 * @param mesh Private checked surface.
 * @param report Complete contact selections.
 * @param shells Topological components of the source.
 * @return True for an assembled closed manifold ready for a final geometric audit.
 */
bool ReconstructExterior(Mesh& mesh, const Report& report, const Shells& shells) {
    Sets                                             clusters(shells.faces_.size());
    std::vector<size_t>                              roots(shells.faces_.size());
    std::vector<bool>                                active(roots.size());
    std::unordered_map<IndexType, std::vector<Face>> cutters;
    for (const auto& group : report.intersections_) {
        for (const auto& [a, b] : group.pairs_) {
            const auto u = shells.labels_[a.Index()], v = shells.labels_[b.Index()];
            if (u == v) {
                return false;
            }
            active[u] = active[v] = true;
            clusters.Join(u, v);
            cutters[a.Index()].push_back(b);
            cutters[b.Index()].push_back(a);
        }
    }
    Exterior skin;
    for (size_t i = 0; i < roots.size(); ++i) {
        roots[i] = clusters.Find(i);
        if (active[i]) {
            if (!std::isfinite(shells.volumes_[i]) ||
                std::abs(shells.volumes_[i]) <= report.length_ * report.area_) {
                return false;
            }
            const auto& box = shells.bounds_[i];
            skin.epsilon_   = std::max(skin.epsilon_, glm::length(box.high_ - box.low_) * 1e-12);
        }
    }
    {
        const Classifier query(mesh, shells, roots, skin.epsilon_);
        for (size_t i = 0; i < roots.size(); ++i) {
            if (!active[i]) {
                continue;
            }
            for (auto face : shells.faces_[i]) {
                const auto it = cutters.find(face.Index());
                if (!query.Collect(face, it == cutters.end() ? nullptr : &it->second, skin)) {
                    return false;
                }
            }
        }
    }
    return skin.Assemble(mesh, shells);
}

}
