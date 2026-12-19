/**
 * @file quad-routing.cc
 * @brief Redistributes poles by replacing the shared edge of two adjacent quadrilaterals.
 */

#include "quad-routing.h"

#include "soup/packed-contact.h"
#include "soup/soup.h"

#include <limits>
#include <numeric>
#include <utility>

namespace XOS::TS::Detail::Grid {
namespace {

using Hexagon     = std::array<Index, 6>;
using Coordinates = std::array<Vec, 6>;
using Edit        = std::pair<Index, Index>;
using Group       = std::array<Index, 3>;
using Octagon     = std::array<Index, 8>;
using Strip       = std::array<Quad, 3>;
using Positions   = std::array<Vec, 8>;

/**
 * @brief Scores angular distortion and side length jumps in the original oriented tangent plane.
 * @param points Current candidate positions.
 * @param ring Ordered cell corners.
 * @param reference Normal before the edit.
 * @param minimum Smallest permitted oriented corner sine.
 * @return Dimensionless cost, or infinity when a corner folds or flattens.
 */
double
Distortion(const std::vector<Vec>& points, const Quad& ring, Vec reference, double minimum = .1) {
    double cost = 0;
    for (int j = 0; j < 4; ++j) {
        const Vec  u = points[ring[(j + 1) % 4]] - points[ring[j]];
        const Vec  v = points[ring[(j + 3) % 4]] - points[ring[j]];
        const auto a = glm::length(u), b = glm::length(v);
        const auto sine = glm::dot(glm::cross(u, v), reference) / (a * b);
        if (!(sine > minimum)) {
            return std::numeric_limits<double>::infinity();
        }
        cost += 1. - sine + .125 * (a / b + b / a - 2.);
    }
    return cost;
}

/**
 * @brief Borrows the current sweep and owns small scratch buffers reused across edge trials.
 */
struct Patch {
    /**
     * @brief Projection surface, editable positions and cyclic cell rings.
     */
    const TriangleProjector& source_;
    std::vector<Vec>&        points_;
    std::vector<Quad>&       cells_;

    /**
     * @brief Offsets and incident cell IDs for the topology at the start of a sweep.
     */
    std::vector<size_t> offsets_;
    std::vector<Index>  incident_;

    /**
     * @brief Reserved vertices, one-ring faces, and their original normals.
     */
    std::vector<unsigned char> busy_;
    std::vector<Index>         region_;
    std::vector<Vec>           normals_;

    /**
     * @brief Allocates a contiguous fan index shared by all trials.
     * @param source Source triangle mesh for projection.
     * @param points Mutable positions of the independent candidate.
     * @param cells Candidate quad rings.
     */
    Patch(const TriangleProjector& source, std::vector<Vec>& points, std::vector<Quad>& cells)
        : source_(source),
          points_(points),
          cells_(cells),
          offsets_(points.size() + 1),
          incident_(4 * cells.size()),
          busy_(points.size()) {
    }

    /**
     * @brief Buckets incident faces in stable order at the start of every sweep.
     */
    void IndexFans() {
        std::fill(busy_.begin(), busy_.end(), 0);
        std::fill(offsets_.begin(), offsets_.end(), 0);
        for (const auto& cell : cells_) {
            for (auto v : cell) {
                ++offsets_[v];
            }
        }
        std::partial_sum(offsets_.begin(), offsets_.end(), offsets_.begin());
        for (size_t f = cells_.size(); f-- > 0;) {
            for (auto v : cells_[f]) {
                incident_[--offsets_[v]] = Index(f);
            }
        }
    }

    /**
     * @brief Looks up the fan of an untouched vertex.
     * @param v Grid vertex.
     * @return Borrowed incident face IDs, ordered by index.
     */
    [[nodiscard]] std::span<const Index> Fan(Index v) const {
        return std::span<const Index>(incident_).subspan(
            offsets_[v], offsets_[v + 1] - offsets_[v]);
    }

    /**
     * @brief Relaxes just the six touched nodes and projects the last step onto the scan.
     * @param boundary Cyclic boundary of the two cells.
     * @param replaced Old cells excluded from the fan index.
     * @param left First trial quad.
     * @param right Second trial quad.
     * @param normal Reference tangent plane for both cells.
     */
    void
    Place(const Hexagon& boundary, Edit replaced, const Quad& left, const Quad& right, Vec normal) {
        Coordinates moves;
        for (int step = 0; step < 4; ++step) {
            for (size_t k = 0; k < boundary.size(); ++k) {
                const auto v = boundary[k];
                Vec        sum(0);
                int        degree = 0;
                const auto add    = [&](const Quad& ring) {
                    for (int j = 0; j < 4; ++j) {
                        if (ring[j] == v) {
                            sum += points_[ring[(j + 1) % 4]] + points_[ring[(j + 3) % 4]];
                            ++degree;
                        }
                    }
                };
                for (auto f : Fan(v)) {
                    if (f != replaced.first && f != replaced.second) {
                        add(cells_[f]);
                    }
                }
                add(left);
                add(right);
                const Vec delta  = sum / (2. * degree) - points_[v];
                const Vec target = points_[v] + .72 * (delta - normal * glm::dot(delta, normal));
                moves[k] = step == 3 ? glm::mix(source_.Project(target), points_[v], .10) : target;
            }
            for (size_t k = 0; k < boundary.size(); ++k) {
                points_[boundary[k]] = moves[k];
            }
        }
    }

    /**
     * @brief Evaluates the two other diagonals, excluding existing edges and narrow folds.
     * @param boundary Six distinct vertices around the patch.
     * @param pair Faces to replace in place.
     * @param first First old face normal.
     * @param second Second old face normal.
     * @param exploratory Whether a neutral move can temporarily cost more before settling.
     * @return True if a candidate improved the local score.
     */
    bool TryRotate(const Hexagon& boundary, Edit pair, Vec first, Vec second, bool exploratory) {
        const Vec normal = glm::normalize(first + second);
        region_.clear();
        for (auto v : boundary) {
            for (auto f : Fan(v)) {
                if (f != pair.first && f != pair.second) {
                    region_.push_back(f);
                }
            }
        }
        std::sort(region_.begin(), region_.end());
        region_.erase(std::unique(region_.begin(), region_.end()), region_.end());
        double baseline = Distortion(points_, cells_[pair.first], first) +
                          Distortion(points_, cells_[pair.second], second);
        normals_.clear();
        for (auto f : region_) {
            const auto n = CellNormal(points_, cells_[f]);
            if (glm::dot(n, normal) < 0) {
                return false;
            }
            normals_.push_back(n);
            baseline += Distortion(points_, cells_[f], n);
        }
        if (!std::isfinite(baseline)) {
            return false;
        }

        Coordinates initial, optimal;
        for (size_t k = 0; k < boundary.size(); ++k) {
            initial[k] = points_[boundary[k]];
        }
        double     best = 0;
        Quad       bestLeft, bestRight;
        const auto degree = [&](int j) { return int(Fan(boundary[j]).size()); };
        for (int shift : {1, 2}) {
            const auto c = boundary[shift], d = boundary[shift + 3];
            /*
             * The old endpoints lose one edge, the new endpoints gain one.
             * Track both the squared valence defect and the number of poles.
             */
            const int  gain    = degree(0) + degree(3) - degree(shift) - degree(shift + 3) - 2;
            const auto change  = [](int n, int delta) { return int(n + delta == 4) - int(n == 4); };
            const int  removed = change(degree(0), -1) + change(degree(3), -1) +
                                change(degree(shift), 1) + change(degree(shift + 3), 1);
            if (gain < 0 || (removed < 0 && gain == 0)) {
                continue;
            }
            const auto fan = Fan(c);
            if (std::any_of(fan.begin(), fan.end(), [&](Index f) {
                    const auto& q = cells_[f];
                    return std::find(q.begin(), q.end(), d) != q.end();
                })) {
                continue;
            }

            const Quad left{c, boundary[shift + 1], boundary[shift + 2], d};
            const Quad right{d, boundary[(shift + 4) % 6], boundary[(shift + 5) % 6], c};
            Place(boundary, pair, left, right, normal);
            double cost  = Distortion(points_, left, normal) + Distortion(points_, right, normal);
            bool   valid = CornerBound(points_, left, CellNormal(points_, left)) >= .12 &&
                         CornerBound(points_, right, CellNormal(points_, right)) >= .12;
            for (size_t j = 0; valid && j < region_.size(); ++j) {
                const auto& cell = cells_[region_[j]];
                cost += Distortion(points_, cell, normals_[j]);
                valid = CornerBound(points_, cell, CellNormal(points_, cell)) >= .09;
            }

            const double allowance = exploratory && removed >= 0 ? 2. : 0.;
            const double improvement =
                baseline - cost + 3. * std::max(0, removed) + .25 * gain + allowance;
            if (valid && improvement > best + .035) {
                best      = improvement;
                bestLeft  = left;
                bestRight = right;
                for (size_t k = 0; k < boundary.size(); ++k) {
                    optimal[k] = points_[boundary[k]];
                }
            }
            for (size_t k = 0; k < boundary.size(); ++k) {
                points_[boundary[k]] = initial[k];
            }
        }

        if (!(best > 0)) {
            return false;
        }
        cells_[pair.first]  = bestLeft;
        cells_[pair.second] = bestRight;
        for (size_t k = 0; k < boundary.size(); ++k) {
            points_[boundary[k]] = optimal[k];
            busy_[boundary[k]]   = 1;
        }
        for (auto f : region_) {
            for (auto v : cells_[f]) {
                busy_[v] = 1;
            }
        }
        return true;
    }

    /**
     * @brief Finds the unique reverse edge, rejecting shared corners and overlapping edits.
     * @param face First cell.
     * @param side Directed edge offset within that cell.
     * @param exploratory Whether to allow temporary distortion in the initial sweeps.
     * @return Index of the second edited cell, or the first index when unchanged.
     */
    [[nodiscard]] Index Visit(Index face, unsigned side, bool exploratory) {
        const auto& left = cells_[face];
        const Index a = left[side], b = left[(side + 1) % 4];
        if (a >= b || busy_[a] || busy_[b] || Fan(a).size() < 4 || Fan(b).size() < 4 ||
            Fan(a).size() + Fan(b).size() < 9) {
            return face;
        }
        for (auto other : Fan(b)) {
            const auto& right = cells_[other];
            for (unsigned j = 0; j < 4; ++j) {
                if (right[j] != b || right[(j + 1) % 4] != a) {
                    continue;
                }
                const auto n = CellNormal(points_, left), m = CellNormal(points_, right);
                if (glm::dot(n, m) < .55) {
                    return face;
                }
                const Hexagon boundary{
                    a,
                    right[(j + 2) % 4],
                    right[(j + 3) % 4],
                    b,
                    left[(side + 2) % 4],
                    left[(side + 3) % 4]};
                for (auto k = boundary.begin(); k != boundary.end(); ++k) {
                    if (busy_[*k] || std::find(boundary.begin(), k, *k) != k) {
                        return face;
                    }
                }
                return TryRotate(boundary, {face, other}, n, m, exploratory) ? other : face;
            }
        }
        return face;
    }

    /**
     * @brief Relaxes one three-cell trial in the original tangent planes.
     * @param ring Counterclockwise octagonal boundary.
     * @param group Three old face IDs to exclude from the incident lists.
     * @param trial Oriented replacement faces sharing exactly two diagonals.
     * @param axes Unit normals of the original vertex fans.
     */
    void
    PlaceStrip(const Octagon& ring, const Group& group, const Strip& trial, const Positions& axes) {
        Positions     moves;
        constexpr int kPasses = 6;
        for (int step = 0; step < kPasses; ++step) {
            for (size_t j = 0; j < ring.size(); ++j) {
                const auto v = ring[j];
                Vec        sum(0);
                int        count = 0;
                const auto add   = [&](const Quad& cell) {
                    for (int i = 0; i < 4; ++i) {
                        if (cell[i] == v) {
                            sum += points_[cell[(i + 1) % 4]] + points_[cell[(i + 3) % 4]];
                            count += 2;
                        }
                    }
                };
                for (auto f : Fan(v)) {
                    if (std::find(group.begin(), group.end(), f) == group.end()) {
                        add(cells_[f]);
                    }
                }
                for (const auto& cell : trial) {
                    add(cell);
                }
                const auto delta  = sum / double(count) - points_[v];
                const auto target = points_[v] + .7 * (delta - glm::dot(delta, axes[j]) * axes[j]);
                moves[j]          = step == kPasses - 1 ? source_.Project(target) : target;
            }
            for (size_t j = 0; j < ring.size(); ++j) {
                points_[ring[j]] = moves[j];
            }
        }
    }

    /**
     * @brief Scores a strip after projected relaxation and checks the complete moving fan.
     * @param ring Boundary of the three cells.
     * @param group Face indices of the old tiling.
     * @param trial Tiling to evaluate.
     * @param normal Normal of the center face before replacement.
     * @param proposal Positions receiving the trial coordinates.
     * @return Decrease in distortion, or negative infinity for an unsafe placement.
     */
    double EvaluateStrip(
        const Octagon& ring,
        const Group&   group,
        const Strip&   trial,
        Vec            normal,
        Positions&     proposal) {
        constexpr double kRejected = -std::numeric_limits<double>::infinity();
        constexpr double kMinimum  = .11;
        Positions        before, axes;
        region_.clear();
        for (size_t j = 0; j < ring.size(); ++j) {
            const auto v = ring[j];
            before[j]    = points_[v];
            Vec sum(0);
            for (auto f : Fan(v)) {
                sum += CellNormal(points_, cells_[f]);
                if (std::find(group.begin(), group.end(), f) == group.end()) {
                    region_.push_back(f);
                }
            }
            if (!(glm::dot(sum, sum) > 1.e-16)) {
                return kRejected;
            }
            axes[j] = glm::normalize(sum);
        }
        std::sort(region_.begin(), region_.end());
        region_.erase(std::unique(region_.begin(), region_.end()), region_.end());
        normals_.clear();
        double decrease = 0;
        for (auto f : region_) {
            normals_.push_back(CellNormal(points_, cells_[f]));
            decrease += Distortion(points_, cells_[f], normals_.back(), kMinimum);
        }
        for (auto f : group) {
            decrease += Distortion(points_, cells_[f], CellNormal(points_, cells_[f]), kMinimum);
        }
        if (!std::isfinite(decrease)) {
            return kRejected;
        }

        /*
         * This is a trial only. Restore all eight coordinates even when the
         * new diagonal creates a fold, before comparing the next partition.
         */
        PlaceStrip(ring, group, trial, axes);
        for (const auto& cell : trial) {
            const auto n = CellNormal(points_, cell);
            if (glm::dot(n, normal) < .1 || CornerBound(points_, cell, n) < kMinimum) {
                decrease = kRejected;
            }
            decrease -= Distortion(points_, cell, n, kMinimum);
        }
        for (size_t j = 0; j < region_.size(); ++j) {
            const auto& cell = cells_[region_[j]];
            decrease -= Distortion(points_, cell, normals_[j], kMinimum);
            if (CornerBound(points_, cell, CellNormal(points_, cell)) < kMinimum) {
                decrease = kRejected;
            }
        }
        for (size_t j = 0; j < ring.size(); ++j) {
            proposal[j]      = points_[ring[j]];
            points_[ring[j]] = before[j];
        }
        return decrease;
    }

    /**
     * @brief Connects a central cell and two neighboring cells without changing their boundary.
     * @param face Center of the strip.
     * @return The three edited face IDs, all equal if no partition removed a pole.
     */
    [[nodiscard]] Group Retile(Index face) {
        const auto& center = cells_[face];
        Group       selected{face, face, face};
        if (std::any_of(center.begin(), center.end(), [&](Index v) { return busy_[v]; })) {
            return selected;
        }
        std::array<Index, 4> twins{};
        for (int i = 0; i < 4; ++i) {
            const auto a = center[i], b = center[(i + 1) % 4];
            for (auto f : Fan(b)) {
                for (Index j = 0; j < 4; ++j) {
                    if (cells_[f][j] == b && cells_[f][(j + 1) % 4] == a) {
                        twins[i] = 4 * f + j;
                    }
                }
            }
        }

        /*
         * Each of the six pairs of shared sides defines a potential octagon.
         * Its two chords contribute once at each endpoint to the old degrees.
         */
        double     best = 0;
        Octagon    boundary;
        Positions  positions;
        Strip      replacement;
        const auto normal = CellNormal(points_, center);
        for (int u = 0; u < 3; ++u) {
            for (int v = u + 1; v < 4; ++v) {
                const auto g = twins[u] / 4, h = twins[v] / 4;
                if (g == h || glm::dot(normal, CellNormal(points_, cells_[g])) < .1 ||
                    glm::dot(normal, CellNormal(points_, cells_[h])) < .1) {
                    continue;
                }
                const Group group{face, g, h};
                Octagon     ring;
                int         offset = 0;
                for (int j = 0; j < 4; ++j) {
                    ring[offset++] = center[j];
                    if (j == u || j == v) {
                        const auto e   = twins[j];
                        ring[offset++] = cells_[e / 4][(e + 2) % 4];
                        ring[offset++] = cells_[e / 4][(e + 3) % 4];
                    }
                }
                std::array<int, 8> base;
                int                oldPoles = 0, oldCost = 0;
                for (int j = 0; j < 8; ++j) {
                    const auto w = ring[j];
                    if (busy_[w] || Fan(w).size() > 32 ||
                        std::find(ring.begin(), ring.begin() + j, w) != ring.begin() + j) {
                        oldPoles = 0;
                        break;
                    }
                    const int degree = int(Fan(w).size());
                    base[j] =
                        degree - int(j == u || j == u + 3) - int(j == v + 2 || j == (v + 5) % 8);
                    oldPoles += degree != 4;
                    oldCost += (degree - 4) * (degree - 4);
                }
                if (oldPoles < 2) {
                    continue;
                }

                /*
                 * Eight partitions have a common chord endpoint, four have
                 * disjoint chords. Eliminate impossible degree changes before
                 * allocating any projection work.
                 */
                for (int r = 0; r < 12; ++r) {
                    const int a = r % 8, b = r < 8 ? 3 : 4;
                    int       poles = 0, cost = 0;
                    for (int j = 0; j < 8; ++j) {
                        const auto m      = (j + 8 - a) % 8;
                        const int  degree = base[j] + (m == 0) + (m == 3) + (m == b) + (m == b + 3);
                        if (degree < 3) {
                            poles = oldPoles;
                            break;
                        }
                        poles += degree != 4;
                        cost += (degree - 4) * (degree - 4);
                    }
                    const int gain = oldPoles - poles;
                    if (gain < 1 || cost > oldCost) {
                        continue;
                    }
                    const auto get       = [&](int j) { return ring[(a + j) % 8]; };
                    const auto connected = [&](Index x, Index y) {
                        for (auto f : Fan(x)) {
                            if (f == face || f == g || f == h) {
                                continue;
                            }
                            const auto& q = cells_[f];
                            if (std::find(q.begin(), q.end(), y) != q.end()) {
                                return true;
                            }
                        }
                        return false;
                    };
                    if (connected(get(0), get(3)) || connected(get(b), get(b + 3))) {
                        continue;
                    }

                    const Strip trial{
                        Quad{get(0),     get(1),     get(2),     get(3)},
                        Quad{get(b), get(b + 1), get(b + 2), get(b + 3)},
                        b == 3 ? Quad{get(0),     get(3),     get(6),     get(7)}
                               : Quad{get(0),     get(3),     get(4),     get(7)}
                    };
                    Positions  proposal;
                    const auto score = EvaluateStrip(ring, group, trial, normal, proposal) +
                                       3. * gain + .4 * (oldCost - cost);
                    if (score > best) {
                        best        = score;
                        selected    = group;
                        boundary    = ring;
                        positions   = proposal;
                        replacement = trial;
                    }
                }
            }
        }
        if (best > 0) {
            for (size_t j = 0; j < boundary.size(); ++j) {
                const auto w = boundary[j];
                points_[w]   = positions[j];
                for (auto f : Fan(w)) {
                    for (auto v : cells_[f]) {
                        busy_[v] = 1;
                    }
                }
            }
            for (size_t j = 0; j < selected.size(); ++j) {
                cells_[selected[j]] = replacement[j];
            }
        }
        return selected;
    }
};
}

/**
 * @brief Alternates pole movement and local settling on nonoverlapping patches.
 * @param source Spatial index of the input.
 * @param points Movable vertex positions.
 * @param cells Mutable quad rings.
 * @param output Independent candidate used for contact tests at publication precision.
 * @param strips Use the three-cell partitions after the first two-cell pass.
 * @return True when the candidate is ready to be projected and independently checked.
 */
bool RotateEdges(
    const TriangleProjector& source,
    std::vector<Vec>&        points,
    std::vector<Quad>&       cells,
    Soup&                    output,
    bool                     strips) {
    Patch                      patch(source, points, cells);
    auto                       vertices = output.Vertices().View();
    auto                       ids      = output.FacesIndices().View();
    std::vector<unsigned char> hits(cells.size());
    std::vector<Group>         edits;
    const auto                 store = [&](Index f) {
        const auto& ring = cells[f];
        std::copy(ring.begin(), ring.end(), ids.begin() + 4 * f);
        for (auto v : ring) {
            vertices[v] = glm::vec3(points[v]);
        }
    };

    bool      changed = false;
    const int sweeps  = strips ? 4 : 10;
    for (int pass = 0; pass < sweeps; ++pass) {
        patch.IndexFans();
        const auto saved = points;
        const auto prior = cells;
        edits.clear();
        for (Index i = 0; i < cells.size(); ++i) {
            if (strips) {
                const auto group = patch.Retile(i);
                if (group[0] != group[1]) {
                    edits.push_back(group);
                    for (auto f : group) {
                        store(f);
                    }
                }
                continue;
            }
            for (unsigned side = 0; side < 4; ++side) {
                const auto j = patch.Visit(i, side, pass < sweeps / 2);
                if (i != j) {
                    edits.push_back({i, j, j});
                    store(i);
                    store(j);
                    break;
                }
            }
        }
        if (edits.empty()) {
            break;
        }

        /*
         * A good local orientation does not rule out contact with a nearby sheet.
         * Roll back implicated patches as units. Recheck because restoring an old
         * patch can expose a contact with a different edit in this sweep.
         */
        for (int check = 0; !MarkQuadContacts(vertices, ids, hits, strips); ++check) {
            if (check == 8) {
                return false;
            }
            auto& touched = patch.busy_;
            std::fill(touched.begin(), touched.end(), 0);
            for (size_t f = 0; f < cells.size(); ++f) {
                if (hits[f]) {
                    for (auto v : cells[f]) {
                        touched[v] = 1;
                    }
                }
            }
            bool restored = false;
            for (auto& group : edits) {
                if (group[0] == group[1]) {
                    continue;
                }
                const auto affected = [&](Index f) {
                    const auto& ring = prior[f];
                    return std::any_of(
                        ring.begin(), ring.end(), [&](Index v) { return touched[v] != 0; });
                };
                if (std::any_of(group.begin(), group.end(), affected)) {
                    for (auto f : group) {
                        cells[f] = prior[f];
                        for (auto v : prior[f]) {
                            points[v] = saved[v];
                        }
                        store(f);
                    }
                    group[1] = group[0];
                    restored = true;
                }
            }
            if (!restored) {
                return false;
            }
        }
        if (std::none_of(edits.begin(), edits.end(), [](const Group& e) { return e[0] != e[1]; })) {
            break;
        }
        changed = true;
    }
    return changed;
}
}
