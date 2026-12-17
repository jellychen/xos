/**
 * @file topology.cc
 * @brief Separates UV seams, triangulates simple polygon boundaries and fills interior holes.
 */

#include "unwrap-data.h"

#include <algorithm>
#include <utility>
#include <stdexcept>
#include <unordered_map>

namespace XOS::TS::Detail {
namespace {

/**
 * @brief Disjoint corner and face partitions with path compression and union by size.
 */
class Partition {
public:

    /**
     * @brief Initializes the partition from the supplied parameters.
     * @param count Number of entries to process.
     */
    explicit Partition(size_t count) : links_(count, -1) {
    }

    /**
     * @brief Computes the root result for UV parameterization.
     * @param v Component value.
     * @return Computed int.
     */
    int Root(int v) {
        int root = v;
        while (links_[root] >= 0) {
            root = links_[root];
        }

        while (v != root) {
            v = std::exchange(links_[v], root);
        }

        return root;
    }

    /**
     * @brief Waits for the associated work to finish.
     * @param a First operand.
     * @param b Second operand.
     * @return True if the requested operation succeeds.
     */
    bool Join(int a, int b) {
        a = Root(a);
        b = Root(b);
        if (a == b) {
            return false;
        }
        if (links_[a] > links_[b]) {
            std::swap(a, b);
        }
        links_[a] += links_[b];
        links_[b] = a;
        return true;
    }

private:

    /**
     * @brief Links in storage order.
     */
    std::vector<int> links_;
};

/**
 * @brief Computes the orient result for UV parameterization.
 * @param a First operand.
 * @param b Second operand.
 * @param c Third operand.
 * @param normal Normal direction in model space.
 * @return Orient.
 */
double Orient(const Position& a, const Position& b, const Position& c, const Position& normal) {
    return (b - a).cross(c - a).dot(normal);
}

/**
 * @brief Computes the oriented normal from a cyclic sequence of polygon corners.
 * @param input Input.
 * @param face Face to process.
 * @return Polygon normal.
 * @throws std::invalid_argument Degenerate UV face.
 */
Position PolygonNormal(const UnwrapData& input, int face) {
    const auto  start  = input.offsets_[face];
    const auto& origin = input.corners_[start].point_;
    Position    n      = Position::Zero();
    for (int i = start + 2; i < input.offsets_[face + 1]; ++i) {
        n += (input.corners_[i - 1].point_ - origin).cross(input.corners_[i].point_ - origin);
    }
    if (!(n.squaredNorm() > 0)) {
        throw std::invalid_argument("Degenerate UV face");
    }

    return n.normalized();
}

/**
 * @brief Decomposes the supplied polygons into triangles.
 * @param corners Polygon corners in boundary order.
 * @param triangles Triangles in input order.
 * @param ring Ring.
 * @param normal Normal direction in model space.
 * @throws std::invalid_argument Self-intersecting UV polygon.
 */
void Triangulate(
    const std::vector<Corner>& corners,
    std::vector<Triangle>&     triangles,
    std::vector<int>&          ring,
    const Position&            normal) {
    const auto p = [&](int i) -> const Position& { return corners[i].point_; };
    while (ring.size() > 3) {
        const auto count   = ring.size();
        bool       clipped = false;
        for (size_t i = 0; i < count; ++i) {
            const int a = ring[(i + count - 1) % count], b = ring[i], c = ring[(i + 1) % count];
            if (Orient(p(a), p(b), p(c), normal) <= 0) {
                continue;
            }
            bool occupied = false;
            for (int id : ring) {
                if (id == a || id == b || id == c) {
                    continue;
                }
                if (Orient(p(a), p(b), p(id), normal) >= 0 &&
                    Orient(p(b), p(c), p(id), normal) >= 0 &&
                    Orient(p(c), p(a), p(id), normal) >= 0) {
                    occupied = true;
                    break;
                }
            }
            if (occupied) {
                continue;
            }
            triangles.push_back({a, b, c});
            ring.erase(ring.begin() + i);
            clipped = true;
            break;
        }
        if (!clipped) {
            throw std::invalid_argument("Self-intersecting UV polygon");
        }
    }
    triangles.push_back({ring[0], ring[1], ring[2]});
}

/**
 * @brief Adds the point.
 * @param chart UV island in solver-local coordinates.
 * @param p Sample or position in model space.
 * @param uv Texture coordinate data.
 * @param pinned Flag controlling pinned.
 * @param selected Selection state.
 * @param weight Weight.
 */
void AddPoint(
    Chart&          chart,
    const Position& p,
    const Texel&    uv,
    bool            pinned,
    bool            selected,
    double          weight) {
    chart.positions_.push_back(p);
    chart.coordinates_.push_back(uv);
    chart.pinned_.push_back(pinned);
    chart.selected_.push_back(selected);
    chart.weights_.push_back(weight);
    chart.fixed_ |= pinned;
}

/**
 * @brief Reconstructs the face iteration order used for chart and anchor tie breaks.
 * @param keys Face handles in triangle submission order.
 * @return Triangle indices in the order in which vertex fans are visited.
 */
std::vector<int> FaceOrder(const std::vector<UV::Key>& keys) {
    /*
     * Buckets.
     */
    constexpr size_t kBuckets[] = {1,        3,        5,        11,        17,       37,
                                   67,       131,      257,      521,       1031,     2053,
                                   4099,     8209,     16411,    32771,     65537,    131101,
                                   262147,   524309,   1048583,  2097169,   4194319,  8388617,
                                   16777259, 33554467, 67108879, 134217757, 268435459};
    size_t           level      = 0;
    std::vector<int> slots(1, -1), links(keys.size());
    int              head = -1;
    auto             push = [&](int id) {
        auto& slot = slots[keys[id] % slots.size()];
        if (slot < 0) {
            slot      = id;
            links[id] = std::exchange(head, id);
        } else {
            links[id] = std::exchange(links[slot], id);
        }
    };
    for (size_t i = 0; i < keys.size(); ++i) {
        push(static_cast<int>(i));
        if (i + 1 <= 3 * slots.size() || level + 1 == std::size(kBuckets)) {
            continue;
        }
        slots.assign(kBuckets[++level], -1);
        int current = std::exchange(head, -1);
        while (current >= 0) {
            const int next = links[current];
            push(current);
            current = next;
        }
    }
    std::vector<int> result;
    result.reserve(keys.size());
    for (int f = head; f >= 0; f = links[f]) {
        result.push_back(f);
    }

    return result;
}
}

/**
 * @brief Builds the charts.
 * @param input Input.
 * @param fillHoles Flag controlling fill holes.
 * @param topologyFromUvs Flag controlling topology from uvs.
 */
void BuildCharts(UnwrapData& input, bool fillHoles, bool topologyFromUvs) {
    auto&                 corners = input.corners_;
    std::vector<Triangle> triangles;
    std::vector<UV::Key>  keys;
    std::vector<int>      ring;
    triangles.reserve(input.face_keys_.size());
    keys.reserve(input.face_keys_.size());
    for (size_t f = 0; f < input.face_keys_.size(); ++f) {
        const int start = input.offsets_[f], end = input.offsets_[f + 1];
        if (end - start == 3) {
            triangles.push_back({start, start + 1, start + 2});
        } else {
            ring.clear();
            for (int i = start; i < end; ++i) {
                ring.push_back(i);
            }
            Triangulate(corners, triangles, ring, PolygonNormal(input, static_cast<int>(f)));
        }
        keys.resize(triangles.size(), input.face_keys_[f]);
    }
    const auto                             order = FaceOrder(keys);
    const int                              count = static_cast<int>(triangles.size());
    std::vector<int>                       partner(3 * count, -1);
    std::unordered_map<std::uint64_t, int> owners;
    owners.reserve(2 * count);
    const auto corner = [&](int e) { return triangles[e / 3][e % 3]; };
    const auto next   = [&](int e) { return triangles[e / 3][(e + 1) % 3]; };
    for (int i = 0; i < 3 * count; ++i) {
        const auto& a   = corners[corner(i)];
        const auto& b   = corners[next(i)];
        auto        key = EdgeKey(a.key_, b.key_);
        if (input.seams_.contains(key)) {
            continue;
        }
        auto [it, inserted] = owners.emplace(key, i);
        if (inserted) {
            continue;
        }
        const int j = it->second;
        if (j < 0) {
            continue;
        }
        if (partner[j] >= 0) {
            partner[partner[j]] = -1;
            partner[j]          = -1;
            it->second          = -1;
            continue;
        }
        auto matches = [&](const Corner& x, const Corner& y) {
            return x.key_ == y.key_ && (!(topologyFromUvs || (x.pinned_ && y.pinned_)) ||
                                        (x.original_ - y.original_).cwiseAbs().maxCoeff() <= 1e-5f);
        };
        const bool flipped = a.key_ == corners[corner(j)].key_;
        if (matches(a, corners[flipped ? corner(j) : next(j)]) &&
            matches(b, corners[flipped ? next(j) : corner(j)])) {
            partner[i] = j;
            partner[j] = i;
        } else {
            it->second = -1;
        }
    }

    /*
     * Orient adjacent triangles consistently. A conflicting edge ends the fan.
     */
    Partition         vertices(corners.size());
    std::vector<int>  chartId(count, -1), stack;
    std::vector<bool> flipped(count);
    input.charts_.clear();
    input.skipped_ = 0;
    for (int seed : order) {
        if (chartId[seed] != -1) {
            continue;
        }
        const int index = static_cast<int>(input.charts_.size());
        stack.push_back(seed);
        chartId[seed]             = index;
        bool             boundary = false;
        std::vector<int> visited;
        while (!stack.empty()) {
            const int f = stack.back();
            stack.pop_back();
            visited.push_back(f);
            for (int e = f * 3; e < f * 3 + 3; ++e) {
                const int j = partner[e];
                if (j < 0) {
                    boundary = true;
                    continue;
                }
                const bool same    = corners[corner(e)].key_ == corners[corner(j)].key_;
                const bool reverse = flipped[f] != same;
                if (chartId[j / 3] < 0) {
                    flipped[j / 3] = reverse;
                    chartId[j / 3] = index;
                    stack.push_back(j / 3);
                } else if (flipped[j / 3] != reverse) {
                    boundary   = true;
                    partner[e] = partner[j] = -1;
                    continue;
                }
                vertices.Join(corner(e), same ? corner(j) : next(j));
                vertices.Join(next(e), same ? next(j) : corner(j));
            }
        }
        if (!boundary && !topologyFromUvs) {
            ++input.skipped_;
            for (int f : visited) {
                chartId[f] = -2;
            }
        } else {
            auto& chart = input.charts_.emplace_back();
            chart.triangles_.reserve(visited.size());
        }
    }
    std::vector<int>                 local(corners.size(), -1);
    std::unordered_map<UV::Key, int> fans;
    fans.reserve(corners.size() / 3);
    std::vector<int> oldest(corners.size(), count);
    for (int f : order) {
        const int index = chartId[f];
        if (index < 0) {
            continue;
        }
        auto& chart = input.charts_[index];
        auto  t     = triangles[f];
        if (flipped[f]) {
            std::swap(t[0], t[1]);
        }

        for (int& i : t) {
            auto& c  = corners[i];
            auto& id = local[vertices.Root(i)];
            Texel uv(c.original_.x() * input.aspect_, c.original_.y());
            if (id < 0) {
                id = static_cast<int>(chart.positions_.size());
                AddPoint(chart, c.point_, uv, c.pinned_, c.selected_, c.weight_);
                auto [it, unique] = fans.emplace(c.key_, i);
                chart.split_.push_back(!unique);
                if (!unique) {
                    const auto& other                                = corners[it->second];
                    input.charts_[other.chart_].split_[other.local_] = true;
                }
            } else {
                chart.selected_[id] = chart.selected_[id] || c.selected_;
                if (c.pinned_) {
                    chart.pinned_[id]      = true;
                    chart.fixed_           = true;
                    chart.coordinates_[id] = uv;
                }
            }
            const int root = vertices.Root(i);
            if (id == static_cast<int>(chart.start_.size())) {
                chart.start_.push_back(-1);
            }
            if (f < oldest[root]) {
                oldest[root] = f;
                chart.start_[id] =
                    static_cast<int>(chart.triangles_.size() * 3) + int(&i - t.data());
            }
            c.local_ = id;
            c.chart_ = index;
            i        = id;
        }
        chart.triangles_.push_back(t);
    }

    for (auto& chart : input.charts_) {
        std::reverse(chart.triangles_.begin(), chart.triangles_.end());
        for (auto& e : chart.start_) {
            e = (int(chart.triangles_.size()) - 1 - e / 3) * 3 + e % 3;
        }
        FindBoundaries(chart, fillHoles);
    }
    input.failed_ = input.skipped_;
}
}
