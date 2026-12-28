/**
 * @file tile-atomic.cc
 * @brief Route cooperative additions and their destination adjoints through the same coordinates.
 */

#include "tile-write.h"

#include "array-access.h"
#include "array-storage.h"
#include "float16-access.h"
#include "integer-access.h"
#include "tile-access.h"
#include "tile-view.h"
#include "tuple-access.h"
#include "../dispatch.h"
#include "../ir/recording.h"

#include <array>
#include <numeric>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Borrow a tuple, a scalar origin or an omitted origin during graph construction.
 * @param offset Optional handle containing one scalar or a graph tuple.
 * @param apply Operation consuming the borrowed coordinates before returning.
 * @return Graph result of the selected operation.
 * @throws std::logic_error For an invalid tuple or operation.
 */
Value WithOffsets(std::optional<Value> offset, const auto& apply) {
    if (offset) {
        if (const auto tuple = Detail::ReadTuple(*offset)) {
            return apply(std::span<const Value>(*tuple));
        }
    }
    return apply(offset ? std::span<const Value>(&*offset, 1) : std::span<const Value>{});
}

/**
 * @brief Interpret a signed or unsigned 32-bit graph index without negative wrapping.
 * @param value Offset or mapped coordinate supplied by the caller.
 * @return Raw two's complement bits.
 * @throws std::invalid_argument For a non-integral or incorrectly sized index.
 */
Value IndexWord(Value value) {
    if (Detail::IsInteger(value)) {
        const auto type = Detail::IntegerTypeOf(value);
        if (type == IntegerType::U32 || type == IntegerType::I32) {
            return LowWord(value);
        }
    }
    throw std::invalid_argument("Tile atomic coordinates require 32-bit integers");
}

/**
 * @brief Resolve a workgroup lane to a checked flat element of a destination or seed array.
 * @param shape Shape of the source tile, one element per participating lane.
 * @param extent Destination dimensions, or empty for a raw one-dimensional buffer.
 * @param indices Optional shared one-dimensional index tile or distributed index words.
 * @param offsets Signed per-axis origins, empty for all zeros.
 * @param axis Dimension remapped by the index tile.
 * @param boundsCheck False permits omitting statically redundant axis checks.
 * @return Logical array index or the invalid word for a clipped or padding lane.
 * @throws std::logic_error For incorrect dimensions, mappings or recording scopes.
 */
Value Destination(
    const TileShape&       shape,
    const ArrayShape&      extent,
    std::optional<Value>   indices,
    std::span<const Value> offsets,
    unsigned               axis,
    bool                   boundsCheck) {
    const auto rank = shape.size();
    if (!rank || rank > 4 || rank != (extent.empty() ? 1 : extent.size()) ||
        (!offsets.empty() && offsets.size() != rank) || (indices && axis >= rank)) {
        throw std::invalid_argument("Tile atomic rank, axis or offset mismatch");
    }

    /*
     * A one-dimensional mapping is shared across all other axes. Publish
     * register mappings once when a different lane has to consume them.
     */
    if (indices) {
        if (Detail::IsTile(*indices)) {
            if (TileShapeOf(*indices) != TileShape{shape[axis]}) {
                throw std::invalid_argument(
                    "Tile atomic index length must match the selected axis");
            }
        } else {
            indices = IndexWord(*indices);
            if (rank != 1) {
                indices = TileFromLanes({shape[axis]}, *indices);
            }
        }
    }

    /*
     * Never allow the signed sum to wrap into a valid row. A negative
     * mapped index can become valid after adding a positive origin.
     */
    auto&      graph = Detail::Recording::Current();
    const auto count = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
    const auto lane = TileLane(), zero = UInt(0), miss = UInt(UINT32_MAX);
    auto       flat    = zero;
    auto       invalid = count == kGroupSize ? zero : Select(lane < UInt(count), zero, UInt(1));
    unsigned   stride  = count;
    for (std::size_t i = 0; i < rank; ++i) {
        stride /= shape[i];
        auto       coord  = rank == 1 ? lane : (lane / UInt(stride)) % UInt(shape[i]);
        const bool mapped = indices && i == axis;
        if (mapped) {
            coord = Detail::IsTile(*indices) ? IndexWord(TileExtract(*indices, coord)) : *indices;
        }
        const auto origin = offsets.empty() ? zero : IndexWord(offsets[i]);
        const auto sum    = origin + coord;
        if (mapped) {
            invalid = invalid | (((coord ^ sum) & (origin ^ sum)) >> UInt(31));
        }
        if (extent.empty()) {
            flat    = sum;
            invalid = invalid | (sum >> UInt(31));
            continue;
        }
        const auto  width = static_cast<unsigned>(extent[i]);
        const auto& base  = graph.Resolve(origin);
        const bool  fits  = !mapped && base.op_ == Op::UINT && base.data_ <= width &&
                            static_cast<unsigned>(shape[i]) <= width - base.data_;
        if (boundsCheck || !fits) {
            invalid = Select(sum < UInt(width), invalid, UInt(1));
        }
        flat = i ? flat * UInt(width) + sum : sum;
    }
    return Select(invalid < UInt(1), flat, miss);
}

/**
 * @brief Add one tile or gather the final destination gradient without repeating the write.
 * @param target Atomic array in forward mode or a matching array of destination weights in reverse.
 * @param indices Optional coordinate mapping shared along one axis.
 * @param value Original typed tile or distributed scalar.
 * @param offsets Borrowed logical origins, one per axis or empty.
 * @param axis Dimension selected for indexed updates.
 * @param reverse Read the destination weights instead of updating the target.
 * @param boundsCheck Allow static elimination of redundant checks when false.
 * @return A tile of previous values or the contribution weight for each source lane.
 * @throws std::logic_error For incompatible layouts, encodings, storage or scope.
 */
Value ApplyAddition(
    Value                  target,
    std::optional<Value>   indices,
    Value                  value,
    std::span<const Value> offsets,
    unsigned               axis,
    bool                   reverse,
    bool                   boundsCheck) {
    auto& graph = Detail::Recording::Current();
    graph.RequireGroup();
    const auto shape   = TileShapeOf(value);
    const auto typed   = Detail::IsArray(target);
    const auto extent  = typed ? Detail::ArrayDimensions(target) : ArrayShape{};
    const auto at      = Destination(shape, extent, indices, offsets, axis, boundsCheck);
    const auto element = TileRead(value);

    /*
     * Only the final array contributes a weight. The returned old value
     * has no reverse dependency on the addend, even with a nonzero seed.
     */
    if (reverse) {
        if (!typed) {
            throw std::invalid_argument("Tile atomic gradients require a shaped seed array");
        }
        const auto storage = graph.Recall<Detail::ArrayStorage>(target);
        if (storage.type_ != ScalarType::F32 && storage.type_ != ScalarType::F16) {
            throw std::invalid_argument("Tile atomic gradients require floating seeds");
        }
        Detail::CheckElement(element, storage.type_);
        return Detail::FloatLike(element, 0) + Detail::ArrayLoad(target, at);
    }

    auto previous = Detail::AddTileWord(target, at, element);
    if (!Detail::IsInteger(element)) {
        previous = graph.WithPullback(
            element, previous, [](Value seed) { return Detail::FloatLike(seed, 0); });
    }
    return Detail::IsTile(value) ? TileFromLanes(shape, previous) : previous;
}

}  // namespace

/**
 * @brief Atomically add a tile using a scalar or tuple origin.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param value Shared tile or a distributed scalar.
 * @param offset Signed word, Tuple of words or implicit zero origin.
 * @param boundsCheck False permits elimination of provably redundant checks.
 * @return Original values with the source shape, zero at clipped coordinates.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
Value TileAtomicAdd(Value target, Value value, std::optional<Value> offset, bool boundsCheck) {
    return WithOffsets(
        offset, [&](auto origin) { return TileAtomicAdd(target, value, origin, boundsCheck); });
}

/**
 * @brief Atomically add a tile at per-axis signed origins.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Borrowed coordinates, empty for a zero origin.
 * @param boundsCheck False permits elimination of provably redundant checks.
 * @return Original values with the source shape, zero at clipped coordinates.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
Value TileAtomicAdd(Value target, Value value, std::span<const Value> offsets, bool boundsCheck) {
    return ApplyAddition(target, std::nullopt, value, offsets, 0, false, boundsCheck);
}

/**
 * @brief Atomically scatter a tile with a scalar or tuple origin.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param index One signed word per position of the selected axis.
 * @param value Shared tile or a distributed scalar.
 * @param offset Signed word, Tuple of words or implicit zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Previous values in source order. Conflicting lanes may arrive in any order.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
Value TileAtomicAddIndexed(
    Value                target,
    Value                index,
    Value                value,
    std::optional<Value> offset,
    unsigned             axis) {
    return WithOffsets(offset, [&](auto origin) {
        return TileAtomicAddIndexed(target, index, value, origin, axis);
    });
}

/**
 * @brief Atomically scatter a tile by remapping one axis before applying the offset.
 * @param target Shaped atomic array or rank-one raw atomic buffer.
 * @param index One signed word per position of the selected axis.
 * @param value Shared tile or a distributed scalar.
 * @param offsets Borrowed coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Previous values in source order. Conflicting lanes may arrive in any order.
 * @throws std::logic_error For invalid types, dimensions or recording scope.
 */
Value TileAtomicAddIndexed(
    Value                  target,
    Value                  index,
    Value                  value,
    std::span<const Value> offsets,
    unsigned               axis) {
    return ApplyAddition(target, index, value, offsets, axis, false, true);
}

/**
 * @brief Gather a completed atomic sum's destination gradients without replaying its writes.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Borrowed forward coordinates, empty for a zero origin.
 * @return Source weight per lane for Grad(value, input, weight). Old values have zero weight.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
Value TileAtomicAddGrad(Value seeds, Value value, std::span<const Value> offsets) {
    return ApplyAddition(seeds, std::nullopt, value, offsets, 0, true, true);
}

/**
 * @brief Gather indexed atomic weights. Every contributor receives the destination weight.
 * @param seeds Floating array of destination weights with the original destination shape.
 * @param index Original signed index tile.
 * @param value Original source tile or distributed floating scalar.
 * @param offsets Borrowed forward coordinates, empty for a zero origin.
 * @param axis Remapped dimension, counting from zero.
 * @return Source weight per lane for Grad(value, input, weight). Clipped lanes receive zero.
 * @throws std::logic_error For incorrect types, shapes or recording scope.
 */
Value TileAtomicAddIndexedGrad(
    Value                  seeds,
    Value                  index,
    Value                  value,
    std::span<const Value> offsets,
    unsigned               axis) {
    return ApplyAddition(seeds, index, value, offsets, axis, true, true);
}

}  // namespace XOS::Parallix
