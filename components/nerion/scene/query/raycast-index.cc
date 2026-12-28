/**
 * @file raycast-index.cc
 * @brief Build local range bounds in parallel without copying vertex or index buffers.
 */
#include "raycast-index.h"

#include "../geometry.h"
#include "../../../../common/threading/parallel.h"

#include <algorithm>
#include <bit>

namespace XOS::Nerion {

/**
 * @brief One immutable published vertex revision and its implicit binary tree.
 */
struct RaycastIndex::Tree {
    /**
     * @brief A recycled address cannot reuse another generation's bounds.
     */
    std::weak_ptr<const Geometry> version_;
    std::uint64_t                 used_{};
    /**
     * @brief One builder publishes all bounds before any visitor reads them.
     */
    std::once_flag              ready_;
    std::size_t                 capacity_{};
    std::vector<GeometryBounds> bounds_;
};

namespace {
/**
 * @brief Merge two occupied bounds in the same mesh-local coordinate frame.
 * @param box Destination, initialized to a vertex or a child.
 * @param low Lower corner of the next child.
 * @param high Upper corner of the next child.
 */
void Extend(GeometryBounds& box, Vec3 low, Vec3 high) noexcept {
    auto& a = box.minimum_;
    auto& b = box.maximum_;
    a       = {std::min(a.x_, low.x_), std::min(a.y_, low.y_), std::min(a.z_, low.z_)};
    b       = {std::max(b.x_, high.x_), std::max(b.y_, high.y_), std::max(b.z_, high.z_)};
}
}

/**
 * @brief Reuse a range hierarchy for one immutable geometry publication.
 * @param geometry Source with either indexed or sequential triangles.
 * @param first First triangle in the material range.
 * @param count Number of triangles to test.
 * @param overlaps Local-space box predicate consuming only the two corners.
 * @return Intersecting leaf ids in source order, including partially drawn leaves.
 */
std::vector<std::uint32_t> RaycastIndex::Blocks(
    const std::shared_ptr<const Geometry>&            geometry,
    std::uint32_t                                     first,
    std::uint32_t                                     count,
    const std::function<bool(const GeometryBounds&)>& overlaps) {
    const auto version = Geometry::Snapshot(geometry);
    if (!version || !count) {
        return {};
    }
    const auto vertices  = version->Vertices();
    const auto indices   = version->Indices();
    const auto triangles = (indices.empty() ? vertices.size() : indices.size()) / 3;
    if (first >= triangles || count > triangles - first) {
        return {};
    }

    /*
     * Keep the cache independent of history ownership. Large entries may live for
     * the duration of a query even if a concurrent query evicts their map slot.
     */
    const auto            blocks = (triangles + block_size_ - 1) / block_size_;
    const auto            base   = std::bit_ceil(blocks);
    std::shared_ptr<Tree> tree;
    {
        std::lock_guard lock(mutex_);
        const auto      it = trees_.find(version.get());
        if (it != trees_.end()) {
            if (it->second->version_.lock() == version) {
                tree = it->second;
            } else {
                nodes_ -= it->second->capacity_;
                trees_.erase(it);
            }
        }
        if (!tree) {
            constexpr std::size_t kBudget = (64u << 20) / sizeof(GeometryBounds);
            tree                          = std::make_shared<Tree>();
            tree->capacity_               = 2 * base;
            tree->version_                = version;
            if (tree->capacity_ <= kBudget) {
                while (trees_.size() >= 256 || nodes_ + tree->capacity_ > kBudget) {
                    const auto oldest = std::min_element(
                        trees_.begin(), trees_.end(), [](const auto& a, const auto& b) {
                            return a.second->used_ < b.second->used_;
                        });
                    nodes_ -= oldest->second->capacity_;
                    trees_.erase(oldest);
                }
                trees_.emplace(version.get(), tree);
                nodes_ += tree->capacity_;
            }
        }
        tree->used_ = ++clock_;
    }

    const auto build = [&] {
        auto& bounds = tree->bounds_;
        bounds.resize(tree->capacity_);
        const auto at = [&](std::size_t i) {
            return vertices[indices.empty() ? i : indices[i]].position_;
        };

        /*
         * Use disjoint contiguous runs so no atomics or face permutation are needed.
         * Reduce complete levels only after their children have joined.
         */
        Common::Threading::ParallelFor(
            std::size_t{0},
            blocks,
            [&](std::size_t block) {
                const auto     start = 3 * block * block_size_;
                const auto     stop  = std::min(3 * triangles, start + 3 * block_size_);
                GeometryBounds box{};
                box.minimum_ = box.maximum_ = at(start);
                for (auto i = start + 1; i < stop; ++i) {
                    const auto p = at(i);
                    Extend(box, p, p);
                }
                bounds[base + block] = box;
            },
            {.grain_size_ = 32});
        auto n = blocks;
        for (auto level = base / 2; level; level /= 2) {
            Common::Threading::ParallelFor(
                std::size_t{0},
                (n + 1) / 2,
                [&](std::size_t i) {
                    const auto child = 2 * (level + i);
                    auto       box   = bounds[child];
                    if (2 * i + 1 < n) {
                        const auto& other = bounds[child + 1];
                        Extend(box, other.minimum_, other.maximum_);
                    }
                    bounds[level + i] = box;
                },
                {.grain_size_ = 2048});
            n = (n + 1) / 2;
        }
    };
    // Outer instance tasks may need this very tree while the builder joins its children.
    std::call_once(tree->ready_, [&] { Common::Threading::RunIsolated(build); });

    std::vector<std::uint32_t> hits;
    const auto                 visit =
        [&](auto&& self, std::size_t node, std::size_t begin, std::size_t span) -> void {
        if (begin * block_size_ >= first + count || (begin + span) * block_size_ <= first ||
            !overlaps(tree->bounds_[node])) {
            return;
        }
        if (span == 1) {
            hits.push_back(static_cast<std::uint32_t>(begin));
            return;
        }
        self(self, 2 * node, begin, span / 2);
        self(self, 2 * node + 1, begin + span / 2, span / 2);
    };
    visit(visit, 1, 0, base);
    return hits;
}
}
