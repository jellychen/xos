/**
 * @file bvh-refit.cc
 * @brief Update leaf geometry and propagate bounds on the resident device queue.
 */

#include "bvh-refit.h"

#include "bvh-layout.h"
#include "computer.h"
#include "device-memory.h"
#include "invocation.h"
#include "nodes/atomic.h"
#include "nodes/index.h"

#include <algorithm>
#include <array>
#include <stdexcept>

namespace XOS::Parallix::Detail {

/**
 * @brief Address a leaf without sorting or materializing a rank table.
 * @param rank Zero-based rank in the original Morton order.
 * @param count Positive leaf count.
 * @return Node index in compact preorder.
 */
Value LeafIndex(Value rank, std::uint32_t count) {
    const auto groups = std::bit_floor(count);
    const auto extra  = count - groups;
    const auto depth  = std::bit_width(groups) - 1;
    const auto pair   = rank < UInt(2 * extra);
    const auto group  = Select(pair, rank >> UInt(1), rank - UInt(extra));
    return UInt(2) * rank + UInt(depth) - BitCount(group) +
           Select(pair, UInt(1) - (rank & UInt(1)), UInt(0));
}

/**
 * @brief Propagate the bounds of two completed child subtrees.
 * @param tree Packed hierarchy.
 * @param count Nonzero primitive count.
 * @param refit Leave topology untouched and retain the first operand on ties.
 * @throws std::logic_error For invalid graph operands.
 */
void MergeBounds(Value tree, std::uint32_t count, bool refit) {
    const auto extra = count - std::bit_floor(count);
    const auto width = ToUInt(Param("width")), level = ToUInt(Param("level"));
    const auto start  = Tid() * width;
    const auto before = [&](Value index) {
        return index + Select(index < UInt(extra), index, UInt(extra));
    };
    const auto first  = before(start);
    const auto parent = UInt(2) * first + level - BitCount(start);
    const auto base   = UInt(kHeaderWords) + parent * UInt(kNodeWords);
    const auto left   = base + UInt(kNodeWords);
    const auto right  = UInt(kHeaderWords) + ReadWord(tree, left + UInt(6)) * UInt(kNodeWords);
    for (std::uint32_t j = 0; j < 6; ++j) {
        const auto a = AsFloat(ReadWord(tree, left + UInt(j)));
        const auto b = AsFloat(ReadWord(tree, right + UInt(j)));
        const auto value =
            refit ? Select(j < 3 ? b < a : a < b, b, a) : (j < 3 ? Min(a, b) : Max(a, b));
        (void)AtomicExchange(tree, base + UInt(j), AsUInt(value));
    }
    if (!refit) {
        const auto length = before(start + width) - first;
        (void)AtomicExchange(tree, base + UInt(6), parent + UInt(2) * length - UInt(1));
        (void)AtomicExchange(tree, base + UInt(7), UInt(0));
    }
}

/**
 * @brief Cache the scene-specific kernels on first use under the queue lock.
 * @param words Number of packed words in the existing allocation.
 * @throws std::logic_error For invalid graph operands.
 */
void BvhRefit::Prepare(std::uint32_t words) {
    if (count_ > 1 && !merge_) {
        merge_.emplace([&] { MergeBounds(AtomicBuffer(kScene, words), count_, true); });
    }
    if (update_) {
        return;
    }

    /*
     * One thread per leaf plus any extra indexed points. Positions are
     * gathered from the new source, never from concurrently written bytes.
     * The retained corner IDs, escape links and leaf IDs are read-only.
     */
    const auto nodes    = count_ ? count_ * 2 - 1 : 0;
    const auto payload  = kHeaderWords + nodes * kNodeWords;
    const auto vertices = payload + count_ * stride_;
    const bool indexed  = stride_ == kIndexedFaceWords;
    update_.emplace([&] {
        const auto positions = Input("positions");
        const auto velocity  = velocities_ ? Input("velocities") : Value{};
        const auto tree = AtomicBuffer(kScene, words), lane = Tid();
        if (indexed) {
            If(lane < UInt(points_), [&] {
                for (unsigned j = 0; j < 3; ++j) {
                    const auto source  = lane * UInt(3) + UInt(j);
                    const auto address = UInt(vertices + 1) + source;
                    (void)AtomicExchange(tree, address, AsUInt(positions[source]));
                    if (velocities_) {
                        (void)AtomicExchange(
                            tree, address + UInt(points_ * 3), AsUInt(velocity[source]));
                    }
                }
            });
        }
        if (!count_) {
            return;
        }
        const auto refresh = [&] {
            const auto base = UInt(kHeaderWords) + LeafIndex(lane, count_) * UInt(kNodeWords);
            const auto id   = ReadWord(tree, base + UInt(7)) - UInt(1);
            if (!stride_) {
                for (unsigned j = 0; j < 6; ++j) {
                    (void)AtomicExchange(
                        tree, base + UInt(j), AsUInt(positions[id * UInt(6) + UInt(j)]));
                }
                return;
            }

            /*
             * Emit each face in original ID order and use strict comparisons
             * to keep signed-zero ties identical to host Bvh::RefitIndexed.
             */
            const auto           face = id * UInt(kFaceWords);
            std::array<Value, 3> corner;
            for (unsigned j = 0; j < 3; ++j) {
                corner[j] =
                    indexed
                        ? UInt(3) *
                              ReadWord(tree, UInt(payload + count_ * kFaceWords + j) + id * UInt(3))
                        : face + UInt(3 * j);
            }
            for (unsigned axis = 0; axis < 3; ++axis) {
                Value low{}, high{};
                for (unsigned j = 0; j < 3; ++j) {
                    const auto value = positions[corner[j] + UInt(axis)];
                    (void)AtomicExchange(tree, UInt(payload + 3 * j + axis) + face, AsUInt(value));
                    low  = j ? Select(value < low, value, low) : value;
                    high = j ? Select(high < value, value, high) : value;
                }
                (void)AtomicExchange(tree, base + UInt(axis), AsUInt(low));
                (void)AtomicExchange(tree, base + UInt(axis + 3), AsUInt(high));
            }
        };
        if (points_ > count_) {
            If(lane < UInt(count_), refresh);
        } else {
            refresh();
        }
    });
}

}  // namespace XOS::Parallix::Detail

namespace XOS::Parallix {

/**
 * @brief Queue one geometry pass and one merge per occupied internal level.
 * @param tree Scene shared by all copies from the same computer.
 * @param positions Updated device coordinates in original primitive or vertex order.
 * @param velocities Matching device velocities or null for a layout without them.
 * @throws std::invalid_argument For an incompatible layout or owner.
 * @throws std::runtime_error On submission failure.
 */
void Computer::RefitArrays(
    const ResidentBvh& tree,
    const DeviceArray& positions,
    const DeviceArray* velocities) const {
    if (tree.owner_ != resident_ || !tree.refit_) {
        throw std::invalid_argument("Expected a resident hierarchy from this computer");
    }
    auto&      plan    = *tree.refit_;
    const bool indexed = plan.stride_ == Detail::kIndexedFaceWords;
    const auto rows    = indexed ? plan.points_ : plan.count_;
    const auto width   = indexed ? 3u : (plan.stride_ ? 9u : 6u);
    const auto check   = [&](const DeviceArray& array) {
        const auto view  = ReadOnlyView(array);
        const auto shape = array.Shape();
        if (array.Size() != rows * width ||
            (shape.size() != 1 && (shape.size() != 2 || shape[0] != rows || shape[1] != width))) {
            throw std::invalid_argument("Refit must preserve the original coordinate layout");
        }
        return view;
    };
    const auto positionView = check(positions);
    if (plan.velocities_ != (velocities != nullptr)) {
        throw std::invalid_argument("Refit must preserve the original velocity layout");
    }
    const std::array inputs{positionView, velocities ? check(*velocities) : positionView};
    const auto       lanes = std::max(plan.points_, plan.count_);
    if (!lanes) {
        return;
    }

    /*
     * Keep addresses stable until submission returns. A 32-bit packed tree
     * has fewer than 32 internal levels, including the partial bottom level.
     */
    const std::lock_guard lock(resident_->mutex_);
    resident_->Retire(false);
    plan.Prepare(tree.Words());
    const std::array slots{tree.host_ ? std::span(*tree.host_) : std::span<std::uint32_t>{}};
    std::array<std::array<float, 2>, 32> parameters;
    std::array<Dispatch, 33>             launches{};
    std::vector<Detail::Invocation>      batch;
    batch.reserve(1 + std::bit_width(plan.count_));
    launches[0] = {lanes, {}, {}, {}, {}, slots, std::span(inputs).first(velocities ? 2 : 1)};
    batch.push_back({*plan.update_, launches[0], {}, {}, nullptr, tree.native_.get()});
    Detail::MergeLevels(plan.count_, [&](std::uint32_t n, float span, float level) {
        const auto index = batch.size();
        auto&      args  = parameters[index - 1];
        args             = {span, level};
        launches[index]  = {n, {}, args, {}, {}, slots};
        batch.push_back({*plan.merge_, launches[index], {}, {}, nullptr, tree.native_.get()});
    });
    resident_->submit_(batch, 1);
}

}  // namespace XOS::Parallix
