/**
 * @file normal-fans.cc
 * @brief Pair triangle edges, measure the dihedral once and accumulate normals by corner angle.
 */

#include "normal-fans.h"
#include "tile-layout.h"
#include "components/nerion/scene/geometry.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <glm/geometric.hpp>
#include <glm/vec3.hpp>

namespace XOS::Sr3d::Detail {
namespace {

using Index              = std::uint32_t;
using Vec                = Nerion::Vec3;
constexpr Index kNone    = std::numeric_limits<Index>::max();
constexpr Index kBlocked = kNone - 1;
constexpr int   kHard    = SurfaceShading::kMaximum + 1;

/** @brief Advance in the same triangle, wrapping at its third corner. */
constexpr Index Next(Index i) noexcept {
    return i % 3 == 2 ? i - 2 : i + 1;
}

/** @brief Mix two integer ids before masking into a power-of-two table. */
std::uint64_t Hash(std::uint64_t key) noexcept {
    key ^= key >> 30;
    key *= 0xbf58476d1ce4e5b9ULL;
    key ^= key >> 27;
    key *= 0x94d049bb133111ebULL;
    return key ^ (key >> 31);
}

/** @brief Treat positive and negative zero as the same position in triangle soup. */
Index Bits(float value) noexcept {
    return value == 0.f ? 0u : std::bit_cast<Index>(value);
}

/**
 * @brief Recover exact shared positions in non-indexed triangle soup without merging its UVs.
 * @param vertices Unindexed vertices, already checked against the corner count limit.
 * @param ids Destination topology identities, local to this mesh.
 * @param stop Cancellation for a replaced geometry.
 */
void IndexSoup(
    std::span<const Nerion::Vertex> vertices,
    std::span<Index>                ids,
    std::stop_token                 stop) {
    std::vector<Index> slots(std::bit_ceil(vertices.size() + vertices.size() / 2 + 1), kNone);
    for (Index i = 0; i < vertices.size(); ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return;
        }
        const auto p    = vertices[i].position_;
        auto       slot = Hash(Hash((std::uint64_t(Bits(p.x_)) << 32) | Bits(p.y_)) ^ Bits(p.z_));
        for (;; ++slot) {
            auto& match = slots[slot & (slots.size() - 1)];
            if (match == kNone) {
                match = i;
            }
            const auto q = vertices[match].position_;
            if (match == i || (p.x_ == q.x_ && p.y_ == q.y_ && p.z_ == q.z_)) {
                ids[i] = match;
                break;
            }
        }
    }
}

/** @brief Use double precision for very small and very large printable parts. */
glm::dvec3 Point(const Vec& p) noexcept {
    return {p.x_, p.y_, p.z_};
}

/** @brief Return the first slider tick at which two oriented faces become smooth. */
int Cutoff(const Vec& first, const Vec& second) noexcept {
    const auto   a       = Point(first);
    const auto   b       = Point(second);
    const double radians = std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b));
    return std::clamp(int(std::ceil(radians * (1800. / std::numbers::pi) - 1.e-4)), 0, 1800);
}

/** @brief Remap a populated vertex channel while leaving missing channels empty. */
template <class T>
std::vector<T> CopyChannel(std::span<const T> source, std::span<const Index> from) {
    std::vector<T> result;
    if (!source.empty()) {
        result.reserve(from.size());
        for (auto id : from) {
            result.push_back(source[id]);
        }
    }
    return result;
}

/** @brief Let the renderer derive a new tangent frame from the original UV derivatives. */
Nerion::Vertex Shaded(Nerion::Vertex v, const Vec& normal) noexcept {
    v.normal_       = normal;
    v.tangent_      = {};
    v.tangent_sign_ = 0;
    return v;
}

/**
 * @brief Preserve element order, material slots and all vertex streams during a display split.
 * @param source Immutable authored mesh.
 * @param vertices Vertices with the new local normals.
 * @param indices Identical triangle order using the new render vertex ids.
 * @param from Source id of each render vertex. Empty when vertex order has not changed.
 * @return An independent geometry with matching draw groups.
 */
NormalFans::Geometry MakeGeometry(
    const Nerion::Geometry&     source,
    std::vector<Nerion::Vertex> vertices,
    std::vector<Index>          indices,
    std::span<const Index>      from) {
    const auto copy = [from]<class T>(std::span<const T> values) {
        return from.empty() ? std::vector<T>(values.begin(), values.end())
                            : CopyChannel(values, from);
    };
    std::vector<Nerion::MorphTarget> morphs;
    for (const auto& target : source.MorphTargets()) {
        auto& item      = morphs.emplace_back();
        item.name_      = target.name_;
        item.positions_ = copy(std::span(target.positions_));
        item.normals_   = copy(std::span(target.normals_));
        item.tangents_  = copy(std::span(target.tangents_));
        item.colors_    = copy(std::span(target.colors_));
    }
    auto result = std::make_shared<Nerion::Geometry>(
        std::move(vertices),
        std::move(indices),
        copy(source.SkinVertices()),
        std::move(morphs),
        copy(source.SecondaryUvs()),
        copy(source.Colors()));
    const auto range = source.GetDrawRange();
    result->SetDrawRange(range.first_, range.count_);
    for (const auto& group : source.Groups()) {
        result->AddGroup(group.range_.first_, group.range_.count_, group.material_index_);
    }
    return result;
}

/**
 * @brief Zero normals request face derivatives on every Nerion backend. Reuse flat imports.
 * @param source Authored render geometry, never modified in place.
 * @return Shared input when already flat, otherwise an indexed flat display copy.
 */
NormalFans::Geometry Flat(const NormalFans::Geometry& source) {
    const auto vertices = source->Vertices();
    if (std::ranges::none_of(
            vertices, [](const auto& v) { return v.normal_.x_ || v.normal_.y_ || v.normal_.z_; })) {
        return source;
    }
    std::vector<Nerion::Vertex> flat(vertices.begin(), vertices.end());
    for (auto& v : flat) {
        v = Shaded(v, {});
    }
    const auto ids = source->Indices();
    return MakeGeometry(*source, std::move(flat), {ids.begin(), ids.end()}, {});
}
}

/** @brief Each instance belongs to one immutable source revision. */
NormalFans::NormalFans(Pieces sources, std::shared_ptr<const TileLayout> layout)
    : sources_(std::move(sources)), layout_(std::move(layout)) {
}

/**
 * @brief Build directed edge partners without allocating a node per edge.
 * @param stop Cancellation for replacement or document close.
 * @return True when every triangle has been indexed.
 */
bool NormalFans::Prepare(std::stop_token stop) {
    size_t count = 0;
    for (const auto& source : sources_) {
        const auto size =
            source->Indices().empty() ? source->Vertices().size() : source->Indices().size();
        if (size % 3 || source->IsLine() || size >= kBlocked - count) {
            throw std::invalid_argument("Invalid triangle buffer for shading");
        }
        count += size;
    }
    std::vector<Index> ids(count);
    faces_.resize(count / 3);
    weights_.resize(count);
    opposite_.assign(count, kNone);
    cutoffs_.assign(count, kHard);
    intervals_.fill(0);
    Index         start = 0;
    std::uint64_t base  = 0;
    size_t        tile  = 0;
    for (const auto& source : sources_) {
        const auto vertices = source->Vertices();
        const auto indices  = source->Indices();
        const auto n        = indices.empty() ? vertices.size() : indices.size();
        if (layout_) {
            while (tile < layout_->index_.sources_.size() && layout_->index_.sources_[tile].empty()) {
                ++tile;
            }
            if (tile >= layout_->index_.sources_.size() ||
                layout_->index_.sources_[tile].size() != vertices.size() || indices.empty()) {
                throw std::invalid_argument("Sculpt layout does not match the displayed tiles");
            }
        } else if (base + vertices.size() >= kBlocked) {
            throw std::length_error("Too many vertices for shading");
        }
        if (indices.empty()) {
            IndexSoup(vertices, std::span(ids).subspan(start, n), stop);
        }
        for (Index i = 0; i < n; i += 3) {
            if ((i & 4095) == 0 && stop.stop_requested()) {
                return false;
            }
            const Index c = start + i;
            glm::dvec3  p[3];
            for (Index j = 0; j < 3; ++j) {
                const Index id = indices.empty() ? i + j : indices[i + j];
                if (id >= vertices.size()) {
                    throw std::invalid_argument("Invalid triangle vertex");
                }
                ids[c + j] = layout_ ? layout_->index_.sources_[tile][id]
                                     : Index(base) + (indices.empty() ? ids[c + j] : id);
                p[j]       = Point(vertices[id].position_);
            }
            const auto a = p[1] - p[0], b = p[2] - p[0];
            const auto normal = glm::cross(a, b);
            const auto area   = glm::length(normal);
            if (!(area > 0.) || !std::isfinite(area)) {
                faces_[c / 3] = {};
                weights_[c] = weights_[c + 1] = weights_[c + 2] = 0;
                continue;
            }
            const auto unit     = normal / area;
            faces_[c / 3]       = {float(unit.x), float(unit.y), float(unit.z)};
            const double first  = std::atan2(area, glm::dot(a, b));
            const double second = std::atan2(area, glm::dot(-a, b - a));
            weights_[c]         = float(first);
            weights_[c + 1]     = float(second);
            weights_[c + 2]     = float(std::max(0., std::numbers::pi - first - second));
        }
        start += n;
        base += vertices.size();
        ++tile;
    }
    // A third incident face invalidates the first pair, regardless of insertion order.
    std::vector<Index> slots(std::bit_ceil(count + count / 4 + 1), kNone);
    for (Index i = 0; i < count; ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return false;
        }
        const Index a = ids[i], b = ids[Next(i)];
        const auto  key  = (std::uint64_t(std::min(a, b)) << 32) | std::max(a, b);
        auto        slot = Hash(key);
        for (;; ++slot) {
            auto& first = slots[slot & (slots.size() - 1)];
            if (first == kNone) {
                first = i;
                break;
            }
            const auto x = ids[first], y = ids[Next(first)];
            if ((a == x && b == y) || (a == y && b == x)) {
                auto& partner = opposite_[first];
                if (partner != kNone || a == x || i / 3 == first / 3 || !weights_[i] ||
                    !weights_[first]) {
                    if (partner < kBlocked) {
                        opposite_[partner] = kBlocked;
                    }
                    partner = kBlocked;
                } else {
                    partner      = i;
                    opposite_[i] = first;
                }
                break;
            }
        }
    }
    for (Index i = 0; i < count; ++i) {
        if ((i & 4095) == 0 && stop.stop_requested()) {
            return false;
        }
        const auto twin = opposite_[i];
        if (twin > i && twin < kBlocked) {
            const int limit = Cutoff(faces_[i / 3], faces_[twin / 3]);
            cutoffs_[i] = cutoffs_[twin] = limit;
            intervals_[limit]            = 1;
        }
    }
    for (size_t i = 1; i < intervals_.size(); ++i) {
        intervals_[i] += intervals_[i - 1];
    }
    return true;
}

/**
 * @brief Walk both ways around each vertex. Stop at a hard, open or non-manifold edge.
 * @param angle Maximum smooth dihedral in tenths of a degree.
 * @param stop Cancellation for a superseded evaluation.
 * @return Only render vertices with distinct smoothing fans are split.
 */
NormalFans::Pieces NormalFans::Split(int angle, std::stop_token stop) const {
    // For a single indexed mesh, the fan number IS the final vertex id. Reuse the
    // traversal array as the index buffer and avoid an extra remap of every corner.
    const auto direct =
        sources_.size() == 1 ? sources_.front()->Indices() : std::span<const Index>{};
    std::vector<Index> fans(opposite_.size(), kNone);
    std::vector<Index> originals;
    std::vector<Vec>   normals;
    if (!direct.empty()) {
        originals.reserve(std::min(direct.size(), sources_.front()->Vertices().size()));
    }
    normals.reserve(std::max(faces_.size() / 2, originals.capacity()));
    for (Index seed = 0; seed < fans.size(); ++seed) {
        if ((seed & 4095) == 0 && stop.stop_requested()) {
            return {};
        }
        if (fans[seed] != kNone) {
            continue;
        }
        const Index group = normals.size();
        if (!direct.empty()) {
            originals.push_back(direct[seed]);
        }
        glm::dvec3 sum(0.);
        auto       visit = [&](Index c) {
            fans[c] = group;
            sum += Point(faces_[c / 3]) * double(weights_[c]);
        };
        visit(seed);
        for (Index c = seed; cutoffs_[c] <= angle;) {
            c = Next(opposite_[c]);
            if (fans[c] != kNone) {
                break;
            }
            visit(c);
        }
        for (Index c = seed;;) {
            const Index incoming = Next(Next(c));
            if (cutoffs_[incoming] > angle) {
                break;
            }
            c = opposite_[incoming];
            if (fans[c] != kNone) {
                break;
            }
            visit(c);
        }
        const auto length = glm::length(sum);
        const auto unit   = length > 1.e-12 ? sum / length : Point(faces_[seed / 3]);
        normals.push_back({float(unit.x), float(unit.y), float(unit.z)});
    }

    if (!direct.empty()) {
        const auto&                 source   = *sources_.front();
        const auto                  vertices = source.Vertices();
        std::vector<Nerion::Vertex> output;
        output.reserve(normals.size());
        for (Index i = 0; i < normals.size(); ++i) {
            if ((i & 4095) == 0 && stop.stop_requested()) {
                return {};
            }
            output.push_back(Shaded(vertices[originals[i]], normals[i]));
        }
        return {MakeGeometry(source, std::move(output), std::move(fans), originals)};
    }

    Pieces result;
    result.reserve(sources_.size());
    std::vector<Index> emitted(normals.size(), kNone);
    Index              start = 0;
    for (const auto& source : sources_) {
        const auto                  vertices = source->Vertices();
        const auto                  indices  = source->Indices();
        const auto                  n        = indices.empty() ? vertices.size() : indices.size();
        std::vector<Index>          from;
        std::vector<Index>          elements;
        std::vector<Nerion::Vertex> output;
        output.reserve(vertices.size());
        if (!indices.empty()) {
            from.reserve(output.capacity());
            elements.reserve(n);
        }
        for (Index i = 0; i < n; ++i) {
            if ((i & 4095) == 0 && stop.stop_requested()) {
                return {};
            }
            const auto group = fans[start + i];
            if (!indices.empty()) {
                auto& id = emitted[group];
                if (id != kNone) {
                    elements.push_back(id);
                    continue;
                }
                id = output.size();
                elements.push_back(id);
                from.push_back(indices[i]);
            }
            output.push_back(Shaded(vertices[indices.empty() ? i : indices[i]], normals[group]));
        }
        if (sources_.size() > 1) {
            for (Index i = 0; i < n; ++i) {
                emitted[fans[start + i]] = kNone;
            }
        }
        result.push_back(MakeGeometry(*source, std::move(output), std::move(elements), from));
        start += n;
    }
    return result;
}

/**
 * @brief Reuse the last geometry across the entire interval between successive crease angles.
 * @param angle Threshold in tenths of degrees, with -1 reserved for flat.
 * @param stop Worker cancellation token.
 * @return One display buffer per input buffer or an empty result on cancellation.
 */
NormalFans::Pieces NormalFans::Evaluate(int angle, std::stop_token stop) {
    if (angle < -1 || angle > SurfaceShading::kMaximum) {
        throw std::out_of_range("Invalid shading angle");
    }
    if (stop.stop_requested()) {
        return {};
    }
    if (angle == last_ || (angle >= 0 && last_ >= 0 && intervals_[angle] == intervals_[last_])) {
        return result_;
    }
    Pieces next;
    if (angle < 0) {
        for (const auto& source : sources_) {
            if (stop.stop_requested()) {
                return {};
            }
            next.push_back(Flat(source));
        }
    } else {
        if (!prepared_) {
            prepared_ = Prepare(stop);
            if (!prepared_) {
                return {};
            }
        }
        next = Split(angle, stop);
    }
    if (stop.stop_requested() || next.empty()) {
        return {};
    }
    last_   = angle;
    result_ = std::move(next);
    return result_;
}

}
