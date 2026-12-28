/**
 * @file tile.cc
 * @brief Lower block-wide operations to scalar arithmetic and shared word exchanges.
 */

#include "tile.h"
#include "tile-access.h"
#include "tile-view.h"
#include "tile-write.h"

#include "../dispatch.h"
#include "../ir/recording.h"

#include <array>
#include <bit>
#include <numeric>
#include <stdexcept>
#include <vector>

namespace XOS::Parallix {

static_assert(kGroupSize == 64 && std::has_single_bit(kGroupSize));

namespace {
/**
 * @brief Publish one word per lane and read from a peer in the same block.
 * @param word Unsigned payload, including bit-preserving floating encodings.
 * @param index Logical source lane, wrapped for internal butterfly stages.
 * @return Word read after the publishing barrier.
 * @throws std::logic_error For nonuniform control flow or invalid types.
 */
Value Exchange(Value word, Value index) {
    auto& recording = Detail::Recording::Current();
    if (recording.Resolve(word).type_ != "u32" || recording.Resolve(index).type_ != "u32") {
        throw std::logic_error("Tile exchange requires unsigned words and lane indices");
    }
    const auto peer = index & UInt(kGroupSize - 1);
    return recording.Append(Op::EXCHANGE, "u32", std::array{word, peer}, 0);
}

/**
 * @brief Accumulate register cotangents in source order at a uniform gather owner.
 * @param seed Incoming weight per lane with inactive outputs already suppressed.
 * @param owner Static source lane, possibly out of range.
 * @return The ordered sum at the source and positive zero everywhere else.
 * @throws std::logic_error For nonuniform participation or incompatible operands.
 */
Value GatherSum(Value seed, Value owner) {
    /*
     * Scalar cotangents from tile division are sensitive to reassociation.
     * Only the owner runs the loop. All lanes publish and release the same
     * scratch region, independently of whether the source exists.
     */
    auto& graph = Detail::Recording::Current();
    (void)graph.ReserveGroup(0);
    const auto lane  = TileLane();
    const auto accum = Local(Constant(0));
    graph.Append(Op::GROUP_STORE, "void", std::array{lane, AsUInt(seed)}, 0);
    graph.Append(Op::GROUP_BARRIER, "void", {}, 0);
    If((lane ^ owner) < UInt(1), [&] {
        ForRange(UInt(kGroupSize), [&](Value i) {
            const auto word = graph.Append(Op::GROUP_LOAD, "u32", std::array{i}, 0);
            accum.Set(accum.Get() + AsFloat(word));
        });
    });
    graph.Append(Op::GROUP_BARRIER, "void", {}, 0);
    return accum.Get();
}

/**
 * @brief Exchange a float without converting its payload.
 * @param value Local element.
 * @param index Lane supplying the result.
 * @return Selected floating element.
 * @throws std::logic_error For invalid operands or divergent participation.
 */
Value Peer(Value value, Value index) {
    return AsFloat(Exchange(AsUInt(value), index));
}

/**
 * @brief Evaluate a doubling inclusive prefix network.
 * @param value Distributed scalar.
 * @param combine Binary prefix operation.
 * @return Ordered prefix ending at the caller.
 * @throws std::logic_error For invalid graph operations.
 */
Value Scan(Value value, const std::function<Value(Value, Value)>& combine) {
    const auto lane   = TileLane();
    auto       result = Tile(value);
    for (std::uint32_t distance = 1; distance < kGroupSize; distance *= 2) {
        const auto step  = UInt(distance);
        const auto prior = Peer(result, lane - step);
        result           = Select(lane < step, result, combine(prior, result));
    }
    return result;
}

/**
 * @brief Pick the leftmost ordered extremum by reducing candidate indices.
 * @param value Distributed element.
 * @param minimum Choose the minimum when true and maximum otherwise.
 * @return An unsigned lane index, or zero for an all-NaN tile.
 * @throws std::logic_error For invalid graph operations.
 */
Value ArgExtreme(Value value, bool minimum) {
    const auto element = Tile(value);
    const auto best    = minimum ? TileMin(value) : TileMax(value);
    const auto lane    = TileLane();
    const auto match   = minimum ? element <= best : best <= element;
    auto       index   = Select(match, lane, UInt(kGroupSize));
    if (Detail::Recording::Current().IsObject(value)) {
        const auto shape = TileShapeOf(value);
        const auto count = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
        index            = Select(lane < UInt(count), index, UInt(kGroupSize));
    }
    for (std::uint32_t distance = 1; distance < kGroupSize; distance *= 2) {
        const auto other = Exchange(index, lane ^ UInt(distance));
        index            = Select(other < index, other, index);
    }
    return Select(index < UInt(kGroupSize), index, UInt(0));
}
}

/**
 * @brief Identify the current thread within a flat workgroup.
 * @return Unsigned index within the current block, starting at zero.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileLane() {
    const auto width = Detail::Recording::Current().LaneWidth();
    return std::has_single_bit(width) ? Tid() & UInt(width - 1) : Tid() % UInt(width);
}

/**
 * @brief Evaluate an ordered butterfly reduction.
 * @param value Register or shared f32 or u32 tile. Padding is excluded.
 * @param combine Pure associative binary operation on two elements.
 * @return One scalar result replicated to every lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileReduce(Value value, const std::function<Value(Value, Value)>& combine) {
    if (!combine) {
        throw std::invalid_argument("Missing tile reduction operation");
    }
    const auto shape     = TileShapeOf(value);
    const auto count     = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
    const auto lane      = TileLane();
    auto       result    = TileRead(value);
    auto&      recording = Detail::Recording::Current();
    const bool integer   = recording.Resolve(result).type_ == "u32";

    /*
     * In an incomplete subtree only one half may have data. Keep that
     * half without assuming zero is an identity for the callback.
     */
    for (std::uint32_t distance = 1; distance < kGroupSize; distance *= 2) {
        const auto mask  = UInt(distance);
        const auto other = integer ? Exchange(result, lane ^ mask) : Peer(result, lane ^ mask);
        const auto low   = (lane & mask) < UInt(1);
        const auto left  = Select(low, result, other);
        const auto right = Select(low, other, result);
        if (distance >= count) {
            result = left;
            continue;
        }
        const auto merged = combine(left, right);
        if (recording.Resolve(merged).type_ != (integer ? "u32" : "f32")) {
            throw std::invalid_argument("TileReduce must preserve the element type");
        }
        if (count % (distance * 2) == 0) {
            result = merged;
        } else {
            const auto sibling = (lane & UInt(~(distance * 2 - 1))) + mask;
            result             = Select(sibling < UInt(count), merged, left);
        }
    }
    return result;
}

/**
 * @brief Collect one floating register per lane or read a shared tile snapshot.
 * @param value Floating value supplied by the current lane.
 * @return Current distributed element.
 * @throws std::logic_error For invalid graph operations.
 */
Value Tile(Value value) {
    auto& recording = Detail::Recording::Current();
    value           = TileRead(value);
    if (recording.Resolve(value).type_ != "f32") {
        throw std::logic_error("Expected an f32 tile element");
    }
    return value;
}

/**
 * @brief Return the element owned by this lane.
 * @param value One f32 element or unsigned query ID per lane.
 * @return Per-thread value with its original type.
 * @throws std::logic_error For invalid graph operations.
 */
Value Untile(Value value) {
    /*
     * A traversal has already distributed its integer results. Reading
     * those registers inside the traversal loop needs no group exchange.
     */
    if (Detail::Recording::Current().IsObject(value)) {
        return TileRead(value);
    }
    if (Detail::Recording::Current().Resolve(value).type_ == "u32") {
        return value;
    }
    return Tile(value);
}

/**
 * @brief Load the current block of 64 consecutive logical elements.
 * @param input Read-only float binding with a linear or strided layout.
 * @return Lane element or zero beyond the end of the input view.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileLoad(Value input) {
    if (Detail::Recording::Current().Resolve(input).op_ != Op::INPUT) {
        throw std::logic_error("TileLoad requires an input binding");
    }
    return Tile(input[Tid()]);
}

/**
 * @brief Store one distributed element per lane, skipping padding on short views.
 * @param output Writable float binding.
 * @param value One f32 element per lane.
 * @throws std::logic_error For invalid graph operations.
 */
void TileStore(Value output, Value value) {
    const auto element = Tile(value);
    if (Detail::Recording::Current().IsObject(value)) {
        const auto shape = TileShapeOf(value);
        const auto count = std::accumulate(shape.begin(), shape.end(), 1u, std::multiplies<>{});
        if (count < kGroupSize) {
            If(TileLane() < UInt(count), [&] { output.Store(Tid(), element); });
            return;
        }
    }
    output.Store(Tid(), element);
}

/**
 * @brief Gather one element per lane from independent positions.
 * @param input Read-only float binding.
 * @param index Absolute logical array index supplied by this lane.
 * @return Lane element or zero for an out-of-bounds index.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileLoadIndexed(Value input, Value index) {
    auto& graph = Detail::Recording::Current();
    if (Detail::IsTile(input) || graph.Resolve(input).type_ == "f32") {
        return TileExtract(input, index);
    }
    if (graph.Resolve(input).op_ != Op::INPUT) {
        throw std::logic_error("TileLoadIndexed requires an input binding or floating tile");
    }
    return Tile(input[index]);
}

/**
 * @brief Fill a distributed tile with positive zero.
 * @return Zero in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileZeros() {
    return Tile(Constant(0));
}

/**
 * @brief Fill a distributed tile with one.
 * @return One in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileOnes() {
    return Tile(Constant(1));
}

/**
 * @brief Replicate a uniform value throughout a tile.
 * @param value Scalar literal or launch parameter.
 * @return The same element in every lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileFull(Value value) {
    const auto op = Detail::Recording::Current().Resolve(value).op_;
    if (op != Op::LITERAL && op != Op::PARAM) {
        throw std::logic_error("TileFull expects a scalar constant or parameter");
    }
    return Tile(value);
}

/**
 * @brief Generate the unit range from zero through 63.
 * @return Block-local index as a floating value.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileArange() {
    return Tile(Float(TileLane()));
}

/**
 * @brief Read a lane from a complete tile. Each caller can choose a different index.
 * @param value One f32 element per lane.
 * @param index Unsigned block-local lane index.
 * @return Selected element or zero for an invalid lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileExtract(Value value, Value index) {
    if (Detail::IsTile(value)) {
        return Detail::ExtractView(value, index);
    }
    const auto input  = Tile(value);
    const auto valid  = index < UInt(kGroupSize);
    const auto peer   = Peer(input, index);
    const auto result = Select(valid, peer, Constant(0));
    auto&      graph  = Detail::Recording::Current();
    const bool fixed  = graph.Resolve(index).op_ == Op::UINT;
    return graph.WithPullback(input, result, [=](Value seed) {
        /*
         * Constant gathers need one owner. Arbitrary indices may have
         * multiple owners and require a deterministic scatter.
         */
        if (fixed) {
            return GatherSum(seed, index);
        }
        return Detail::TileGatherAdjoint(index, seed);
    });
}

/**
 * @brief Fill a tile from a specified thread within each workgroup.
 * @param value Floating value supplied by the current lane.
 * @param index Unsigned block-local lane index.
 * @return Selected thread value replicated for a uniform index.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileFromThread(Value value, Value index) {
    return TileExtract(value, index);
}

/**
 * @brief Broadcast the first element of a singleton tile to 64 lanes.
 * @param value Singleton tile stored in lane zero.
 * @return The first lane value in the entire workgroup.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileBroadcast(Value value) {
    const auto input  = Tile(value);
    const auto output = Peer(input, UInt(0));
    return Detail::Recording::Current().WithPullback(
        input, output, [](Value seed) { return GatherSum(seed, UInt(0)); });
}

/**
 * @brief Compute the tile sum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileSum(Value value) {
    if (Detail::IsTile(value)) {
        return TileSum(TileRead(value));
    }
    const auto result = TileReduce(value, [](Value a, Value b) { return a + b; });
    auto&      graph  = Detail::Recording::Current();
    if (graph.Resolve(result).type_ != "f32") {
        return result;
    }

    /*
     * Every lane receives the sum. Its transpose sums all output weights
     * and broadcasts that one scalar back to the inputs.
     */
    return graph.WithPullback(value, result, [](Value seed) { return TileSum(seed); });
}

/**
 * @brief Compute the inclusive prefix sum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileScanInclusive(Value value) {
    return Scan(value, [](Value a, Value b) { return a + b; });
}

/**
 * @brief Compute the tile minimum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileMin(Value value) {
    return TileReduce(value, [](Value a, Value b) { return Min(a, b); });
}

/**
 * @brief Compute the inclusive prefix minimum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileScanMinInclusive(Value value) {
    return Scan(value, [](Value a, Value b) { return Min(a, b); });
}

/**
 * @brief Compute the tile maximum in a fixed binary tree.
 * @param value One f32 element per lane.
 * @return Reduction result replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileMax(Value value) {
    return TileReduce(value, [](Value a, Value b) { return Max(a, b); });
}

/**
 * @brief Compute the inclusive prefix maximum in six communication rounds.
 * @param value One f32 element per lane.
 * @return Prefix through the current element.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileScanMaxInclusive(Value value) {
    return Scan(value, [](Value a, Value b) { return Max(a, b); });
}

/**
 * @brief Compute the exclusive prefix sum.
 * @param value One f32 element per lane.
 * @return Sum of preceding elements, zero at the first lane.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileScanExclusive(Value value) {
    const auto lane  = TileLane();
    const auto prior = Peer(TileScanInclusive(value), lane - UInt(1));
    return Select(UInt(0) < lane, prior, Constant(0));
}

/**
 * @brief Find the first index of the tile minimum.
 * @param value One f32 element per lane.
 * @return Unsigned local index replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileArgMin(Value value) {
    return ArgExtreme(value, true);
}

/**
 * @brief Find the first index of the tile maximum.
 * @param value One f32 element per lane.
 * @return Unsigned local index replicated across the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileArgMax(Value value) {
    return ArgExtreme(value, false);
}

/**
 * @brief Contract the corresponding elements of two tiles.
 * @param left One f32 element per lane.
 * @param right One f32 element per lane.
 * @return Floating dot product replicated throughout the group.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileDot(Value left, Value right) {
    return TileSum(TileMap(left, right, [](Value a, Value b) { return a * b; }));
}

/**
 * @brief Add a scaled source tile to a destination tile.
 * @param alpha Scalar multiplier.
 * @param source One f32 element per lane.
 * @param destination Previous destination element.
 * @return Updated destination, leaving the input handle unchanged.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileAxpy(Value alpha, Value source, Value destination) {
    return TileMap(source, destination, [alpha](Value x, Value y) { return y + alpha * x; });
}

/**
 * @brief Transpose a shared matrix view or a distributed square matrix.
 * @param value Rank-two shared tile or row-major 8 by 8 register tile.
 * @return Mutable transposed alias for shared storage or a transposed lane snapshot.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileTranspose(Value value) {
    if (Detail::IsTile(value)) {
        return Detail::TransposeView(value);
    }
    const auto lane   = TileLane();
    const auto input  = Tile(value);
    const auto output = Peer(input, (lane % UInt(8)) * UInt(8) + lane / UInt(8));
    return Detail::Recording::Current().WithPullback(
        input, output, [](Value seed) { return TileTranspose(seed); });
}

/**
 * @brief Add the first eight elements of a vector tile to the diagonal.
 * @param matrix Row-major 8 by 8 matrix.
 * @param diagonal Distributed vector containing the eight adjustments.
 * @return Updated matrix element.
 * @throws std::logic_error For invalid graph operations.
 */
Value TileDiagAdd(Value matrix, Value diagonal) {
    const auto lane     = TileLane();
    const auto addition = Peer(Tile(diagonal), lane / UInt(8));
    const auto element  = Tile(matrix);
    return Select(lane % UInt(9) < UInt(1), element + addition, element);
}

/**
 * @brief Sort finite keys and their payloads with a bitonic network.
 * @param keys Distributed floating keys.
 * @param values Payload paired with each key.
 * @return Sorted key and payload at the current lane.
 * @throws std::logic_error For invalid graph operations.
 */
std::array<Value, 2> TileSort(Value keys, Value values) {
    const auto lane    = TileLane();
    auto       key     = Tile(keys);
    auto       payload = Tile(values);
    for (std::uint32_t width = 2; width <= kGroupSize; width *= 2) {
        for (auto step = width / 2; step; step /= 2) {
            const auto peer      = lane ^ UInt(step);
            const auto other     = Peer(key, peer);
            const auto paired    = Peer(payload, peer);
            const auto ascending = ((lane / UInt(step) ^ lane / UInt(width)) & UInt(1)) < UInt(1);
            const auto swap      = Select(ascending, other, key) < Select(ascending, key, other);
            key                  = Select(swap, other, key);
            payload              = Select(swap, paired, payload);
        }
    }
    return {key, payload};
}

}  // namespace XOS::Parallix
