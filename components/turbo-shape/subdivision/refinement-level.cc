/**
 * @file refinement-level.cc
 * @brief Constructs uniform subdivision stencils, preserving face and edge numbering.
 */

#include "refinement-level.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <numeric>
#include <cmath>

namespace XOS::TS::Parallel::Detail {
namespace {

/**
 * @brief Adds the supplied contribution to the running total.
 * @param value Value to store or compare.
 * @param weight Weight.
 * @param sum Sum.
 * @return Accumulate.
 */
PositionV3F32 Accumulate(const PositionV3F32& value, float weight, const PositionV3F32& sum) {
    return {
        std::fma(value.x, weight, sum.x),
        std::fma(value.y, weight, sum.y),
        std::fma(value.z, weight, sum.z)};
}

}

/**
 * @brief Builds the refinement level from the current inputs.
 * @param count Number of entries to process.
 * @param sizes Sizes.
 * @param corners Polygon corners in boundary order.
 * @param edgeOrder Edge order.
 * @param starts Starts.
 * @param output Destination for computed values.
 * @param childOrder Child order.
 * @return True on success, false if the input or operation is invalid.
 */
bool RefinementLevel::Build(
    Index                  count,
    std::span<const Index> sizes,
    std::span<const Index> corners,
    std::span<const Pair>  edgeOrder,
    std::vector<Index>&    starts,
    std::span<Index>       output,
    std::vector<Pair>*     childOrder) {
    if (count < 3 || sizes.empty() || output.size() != 4 * corners.size() ||
        corners.size() > UINT32_MAX / 4 ||
        uint64_t(count) + sizes.size() + corners.size() > UINT32_MAX) {
        return false;
    }
    vertex_count_ = count;
    corners_.assign(corners.begin(), corners.end());
    face_offsets_.assign(sizes.size() + 1, 0);
    std::partial_sum(sizes.begin(), sizes.end(), face_offsets_.begin() + 1);
    if (face_offsets_.back() != corners.size()) {
        return false;
    }
    const auto         edgeBase = static_cast<Index>(count + sizes.size());
    std::vector<Index> side(corners.size());
    /*
     * Count incidences first so each edge can be placed in the smaller endpoint
     * bucket. A high-valence pole then has no unbounded chain of spokes to search.
     */
    incident_offsets_.assign(size_t(count) + 1, 0);
    for (const Index vertex : corners) {
        if (vertex >= count) {
            return false;
        }
        ++incident_offsets_[vertex + 1];
    }
    {
        std::vector<Index> head(count, UINT32_MAX), lastFace(count, UINT32_MAX);
        std::vector<Index> link;
        std::vector<Index> firstFrom;
        const auto         capacity = edgeOrder.empty() ? corners.size() / 2 : edgeOrder.size();
        edges_.clear();
        edges_.reserve(capacity);
        link.reserve(capacity);
        firstFrom.reserve(capacity);
        const auto bucket = [&](Index a, Index b) {
            const auto left = incident_offsets_[a + 1], right = incident_offsets_[b + 1];
            return left == right ? std::min(a, b) : (left < right ? a : b);
        };
        const auto append = [&](Index key, Pair pair) {
            const auto id = static_cast<Index>(edges_.size());
            edges_.push_back({pair});
            link.push_back(head[key]);
            firstFrom.push_back(UINT32_MAX);
            head[key] = id;
            return id;
        };

        /*
         * Later levels inherit edge numbering from the parent refinement. New
         * control edges keep first-encounter order, independent of the bucket.
         */
        for (const auto pair : edgeOrder) {
            if (pair[0] >= count || pair[1] >= count || pair[0] == pair[1]) {
                return false;
            }
            append(bucket(pair[0], pair[1]), pair);
        }
        for (Index f = 0; f < sizes.size(); ++f) {
            const Index first = face_offsets_[f], last = face_offsets_[f + 1];
            if (sizes[f] < 3 || last < first || last > corners.size()) {
                return false;
            }
            for (Index i = first; i < last; ++i) {
                const Index a = corners[i], b = corners[i + 1 == last ? first : i + 1];
                if (a == b || lastFace[a] == f) {
                    return false;
                }
                lastFace[a]     = f;
                const Index key = bucket(a, b);
                Index       e   = head[key];
                while (e != UINT32_MAX) {
                    const auto ends = edges_[e].ends_;
                    if ((ends[0] == a && ends[1] == b) || (ends[0] == b && ends[1] == a)) {
                        break;
                    }
                    e = link[e];
                }
                if (e == UINT32_MAX) {
                    if (!edgeOrder.empty()) {
                        return false;
                    }
                    e = append(key, {a, b});
                }

                /*
                 * Two incident sides must traverse their common edge in opposite
                 * directions. Reject a third face before generating any children.
                 */
                auto& adjacent = edges_[e].faces_;
                if (adjacent[0] == UINT32_MAX) {
                    adjacent[0]  = f;
                    firstFrom[e] = a;
                } else if (adjacent[1] == UINT32_MAX && firstFrom[e] != a) {
                    adjacent[1] = f;
                } else {
                    return false;
                }
                side[i] = e;
            }
        }
    }
    if (!starts.empty()) {
        for (size_t e = 0; e < edges_.size(); ++e) {
            auto& pair = edges_[e].faces_;
            if (pair[1] != UINT32_MAX && pair[1] == starts[count + e]) {
                std::swap(pair[0], pair[1]);
            }
        }
    }
    std::partial_sum(incident_offsets_.begin(), incident_offsets_.end(), incident_offsets_.begin());
    auto               cursor = incident_offsets_;
    std::vector<Index> destinations;
    if (childOrder) {
        destinations.resize(OutputSize() + corners.size() + 2 * edges_.size(), UINT32_MAX);
    }
    std::vector<Index> previous(corners.size());
    incident_.resize(corners.size());
    boundary_.assign(count, Pair{UINT32_MAX, UINT32_MAX});
    if (childOrder) {
        childOrder->clear();
        childOrder->reserve(corners.size() + 2 * edges_.size());
    }

    for (Index f = 0; f < sizes.size(); ++f) {
        const auto first = face_offsets_[f], last = face_offsets_[f + 1];
        for (Index i = first; i < last; ++i) {
            const auto a = corners[i], b = corners[i + 1 == last ? first : i + 1];
            const auto prev = side[i == first ? last - 1 : i - 1], e = side[i];
            previous[cursor[a]]    = corners[i == first ? last - 1 : i - 1];
            incident_[cursor[a]++] = {f, b};
            if (childOrder) {
                if ((starts.empty() && destinations[a] == UINT32_MAX) ||
                    (!starts.empty() && starts[a] == f)) {
                    destinations[a] = i;
                }
                destinations[count + f]        = first;
                destinations[OutputSize() + i] = i;
                if ((starts.empty() && destinations[edgeBase + e] == UINT32_MAX) ||
                    (!starts.empty() && starts[count + e] == f)) {
                    const auto next            = i + 1 == last ? first : i + 1;
                    destinations[edgeBase + e] = next;
                    const size_t offset        = OutputSize() + corners.size() + 2 * e;
                    destinations[offset]       = edges_[e].ends_[0] == a ? i : next;
                    destinations[offset + 1]   = edges_[e].ends_[1] == a ? i : next;
                }
            }
            if (edges_[e].faces_[1] == UINT32_MAX) {
                if (boundary_[a][0] != UINT32_MAX || boundary_[b][1] != UINT32_MAX) {
                    return false;
                }
                boundary_[a][0] = b;
                boundary_[b][1] = a;
            }

            /*
             * Uniform quad children retain the corner's parameter-space quadrant.
             * Each extraordinary parent corner starts its own chart at slot zero.
             */
            const Index                slot = sizes[f] == 4 ? i - first : 0;
            const std::array<Index, 4> quad{a, edgeBase + e, count + f, edgeBase + prev};
            for (Index j = 0; j < 4; ++j) {
                output[4 * i + ((slot + j) & 3)] = quad[j];
            }
            if (childOrder) {
                childOrder->push_back({count + f, edgeBase + e});
            }
        }
    }

    for (const auto& ends : boundary_) {
        if ((ends[0] == UINT32_MAX) != (ends[1] == UINT32_MAX)) {
            return false;
        }
    }

    /*
     * Walk each fan from the inherited face. Keeping the cyclic order of the
     * control mesh also keeps floating point summation stable across levels.
     */
    for (Index v = 0; v < count; ++v) {
        const auto first = incident_offsets_[v], last = incident_offsets_[v + 1];
        if (first == last) {
            return false;
        }

        /*
         * Start an open fan at its outgoing boundary. A second cycle attached to
         * the same vertex cannot be reached from that rim and must be rejected.
         */
        const bool open = boundary_[v][0] != UINT32_MAX;
        for (Index i = first; i < last; ++i) {
            if (i == first && !open && starts.empty()) {
                continue;
            }
            Index match = i;
            if (i == first && !open) {
                while (match < last && incident_[match][0] != starts[v]) {
                    ++match;
                }
            } else {
                const auto next = i == first ? boundary_[v][0] : previous[i - 1];
                while (match < last && incident_[match][1] != next) {
                    ++match;
                }
            }
            if (match == last) {
                return false;
            }
            std::swap(incident_[i], incident_[match]);
            std::swap(previous[i], previous[match]);
        }
        if (previous[last - 1] != (open ? boundary_[v][1] : incident_[first][1])) {
            return false;
        }
    }
    if (childOrder) {
        starts = std::move(destinations);
        for (Index e = 0; e < edges_.size(); ++e) {
            for (auto endpoint : edges_[e].ends_) {
                childOrder->push_back({edgeBase + e, endpoint});
            }
        }
    }

    return true;
}

/**
 * @brief Evaluates the current representation at the requested input.
 * @param input Input.
 * @param output Destination for computed values.
 * @param parallel Flag controlling parallel.
 */
void RefinementLevel::Evaluate(const PositionV3F32* input, PositionV3F32* output, bool parallel)
    const {
    auto visit = [parallel](size_t count, auto work) {
        if (parallel) {
            Base::ParallelFor(count, 2048, work);
        } else {
            for (size_t i = 0; i < count; ++i) {
                work(i);
            }
        }
    };
    auto* faces     = output + vertex_count_;
    auto* midpoints = faces + face_offsets_.size() - 1;
    visit(face_offsets_.size() - 1, [&](size_t f) {
        const auto    first = face_offsets_[f], last = face_offsets_[f + 1];
        const float   weight = 1.f / float(last - first);
        PositionV3F32 sum(0);
        for (Index i = first; i < last; ++i) {
            sum = Accumulate(input[corners_[i]], weight, sum);
        }
        faces[f] = sum;
    });
    visit(edges_.size(), [&](size_t i) {
        const auto& e     = edges_[i];
        const auto [a, b] = e.ends_;
        const auto [f, g] = e.faces_;
        if (g == UINT32_MAX) {
            /*
             * Start from positive zero as the reference accumulator does. Summing
             * two negative zeros first would change the sign bit on open rims.
             */
            const auto first = Accumulate(input[a], 0.5f, PositionV3F32(0));
            midpoints[i]     = Accumulate(input[b], 0.5f, first);
        } else {
            midpoints[i] = ((input[a] + input[b]) + faces[f] + faces[g]) * 0.25f;
        }
    });
    visit(vertex_count_, [&](size_t v) {
        const auto [a, b] = boundary_[v];
        const Index first = incident_offsets_[v], last = incident_offsets_[v + 1];
        if (a != UINT32_MAX) {
            const auto left = Accumulate(input[a], 0.125f, PositionV3F32(0));
            const auto both = Accumulate(input[b], 0.125f, left);
            output[v]       = Accumulate(input[v], 0.75f, both);
            return;
        }
        if (last - first < 2) {
            output[v] = input[v];
            return;
        }
        const float   n = float(last - first), weight = 1.f / (n * n);
        PositionV3F32 sum(0);
        for (Index i = first; i < last; ++i) {
            sum = Accumulate(faces[incident_[i][0]], weight, sum);
        }

        for (Index i = first; i < last; ++i) {
            sum = Accumulate(input[incident_[i][1]], weight, sum);
        }
        output[v] = Accumulate(input[v], (n - 2) / n, sum);
    });
}
}
