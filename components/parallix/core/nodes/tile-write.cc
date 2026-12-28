/**
 * @file tile-write.cc
 * @brief Route indexed stores, atomic additions and workgroup scatter operations.
 */

#include "tile-write.h"

#include "tile-access.h"
#include "tile-view.h"
#include "../dispatch.h"
#include "../ir/recording.h"

#include <stdexcept>

namespace XOS::Parallix {

namespace {
/**
 * @brief Compose two signed array offsets without aliasing on overflow.
 * @param index Per-lane signed displacement encoded as an unsigned word.
 * @param offset Optional signed origin.
 * @return Absolute array index or an out-of-range word.
 * @throws std::logic_error For invalid index types.
 */
Value Address(Value index, std::optional<Value> offset) {
    if (!offset) {
        return index;
    }
    const auto sum      = index + *offset;
    const auto overflow = ((index ^ sum) & (*offset ^ sum)) >> UInt(31);
    return Select(overflow < UInt(1), sum, UInt(UINT32_MAX));
}

/**
 * @brief Gather enabled contributions in ascending source-lane order.
 * @param tile Original destination values.
 * @param index Target lane for this contribution.
 * @param value Per-lane update.
 * @param enabled Boolean predicate.
 * @param add Select addition instead of assignment.
 * @param includePadding Preserve intermediate adjoints carried by padding lanes.
 * @return Updated distributed destination.
 * @throws std::logic_error For invalid types or a nonuniform scope.
 */
Value Scatter(
    Value tile,
    Value index,
    Value value,
    Value enabled,
    bool  add,
    bool  includePadding = false) {
    auto& recording = Detail::Recording::Current();
    (void)recording.ReserveGroup(0);
    const auto lane        = TileLane();
    const auto miss        = UInt(UINT32_MAX);
    const auto destination = Select(enabled, index, miss);
    const auto valid   = includePadding ? destination : Select(Tid() < Count(), destination, miss);
    const auto width   = UInt(kGroupSize);
    const auto payload = AsUInt(Tile(value));

    if (!add) {
        /*
         * Active replacements have distinct destinations. Publish the input
         * first so inactive words survive. Fence the final read before any
         * subsequent exchange can reuse the same scratch space.
         */
        recording.Append(Op::GROUP_STORE, "void", std::array{lane, AsUInt(Tile(tile))}, 0);
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
        If(valid < width,
           [&] { recording.Append(Op::GROUP_STORE, "void", std::array{valid, payload}, 0); });
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
        const auto word = recording.Append(Op::GROUP_LOAD, "u32", std::array{lane}, 0);
        recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
        return AsFloat(word);
    }

    /*
     * Use one publication and one release barrier. Every writer owns its
     * mailbox. A single lane owns each destination, even under contention.
     */
    const auto result = Local(Tile(tile));
    recording.Append(Op::GROUP_STORE, "void", std::array{lane, valid}, 0);
    recording.Append(Op::GROUP_STORE, "void", std::array{width + lane, payload}, 0);
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    const auto load = [&](Value address) {
        return recording.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0);
    };
    ForRange(width, [&](Value source) {
        If((load(source) ^ lane) < UInt(1), [&] {
            const auto update = AsFloat(load(width + source));
            result.Set(result.Get() + update);
        });
    });
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    return result.Get();
}
}  // namespace

/**
 * @brief Gather a local tile by signed lane indices with Python-style negative indexing.
 * @param tile One f32 per lane.
 * @param index Signed index in two's complement representation.
 * @return Selected value, or zero outside the range [-64, 63].
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
Value TileSliceIndexed(Value tile, Value index) {
    return TileExtract(tile, Select(index < UInt(0x80000000u), index, index + UInt(kGroupSize)));
}

/**
 * @brief Add active contributions to a shared tile in lane order.
 * @param tile Current f32 elements.
 * @param index Unsigned workgroup destination, ignored when out of range.
 * @param value One f32 contribution per lane.
 * @param enabled Boolean contribution mask.
 * @return New distributed elements. The input handle remains unchanged.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
Value TileScatterAdd(Value tile, Value index, Value value, Value enabled) {
    const auto original = Tile(tile), update = Tile(value);
    const auto active = Select(enabled, Tid(), Count()) < Count();
    const auto result = Scatter(original, index, update, enabled, true);
    return Detail::Recording::Current().WithPullbacks(
        std::array{original, update}, result, [=](Value seed) {
            return std::vector<Value>{seed, Select(active, TileExtract(seed, index), Constant(0))};
        });
}

/**
 * @brief Assign active contributions to distinct shared tile elements.
 * @param tile Current f32 elements.
 * @param index Unsigned workgroup destination, ignored when out of range.
 * @param value One f32 contribution per lane.
 * @param enabled Boolean write mask.
 * @return New distributed elements. The input handle remains unchanged.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
Value TileScatterMasked(Value tile, Value index, Value value, Value enabled) {
    const auto original = Tile(tile), update = Tile(value);
    const auto active = Select(enabled, Tid(), Count()) < Count();
    const auto result = Scatter(original, index, update, enabled, false);
    return Detail::Recording::Current().WithPullbacks(
        std::array{original, update}, result, [=](Value seed) {
            /*
             * A replaced word sends its weight only to its active writer.
             * Clear the same positions before returning the old tile's weight.
             */
            const auto retained = Scatter(seed, index, Constant(0), enabled, false);
            return std::vector<Value>{
                retained, Select(active, TileExtract(seed, index), Constant(0))};
        });
}

/**
 * @brief Scatter into a zero-filled group-local destination before a tile store.
 * @param index Distinct unsigned destination for each lane.
 * @param value One input element per lane.
 * @return A distributed register tile with a gather as its pullback.
 * @throws std::logic_error For invalid operands or nonuniform participation.
 */
Value TileStoreIndexed(Value index, Value value) {
    const auto update = Tile(value);
    const auto result = Scatter(Constant(0), index, update, index < UInt(kGroupSize), false);
    return Detail::Recording::Current().WithPullback(update, result, [index](Value seed) {
        return Select(Tid() < Count(), TileExtract(seed, index), Constant(0));
    });
}

/**
 * @brief Address a multidimensional scatter without flattening invalid coordinates.
 * @param tile Target tile.
 * @param coordinates Unsigned graph indices, one per axis.
 * @param value One contribution per lane.
 * @param enabled Whether the lane writes a contribution.
 * @return Updated distributed register tile.
 * @throws std::logic_error For invalid shapes or nonuniform participation.
 */
Value TileScatterAdd(Value tile, std::span<const Value> coordinates, Value value, Value enabled) {
    return TileScatterAdd(tile, Detail::TileIndex(tile, coordinates), value, enabled);
}

/**
 * @brief Address a multidimensional scatter without flattening invalid coordinates.
 * @param tile Target tile.
 * @param coordinates Unsigned graph indices, one per axis.
 * @param value One contribution per lane.
 * @param enabled Whether the lane writes a contribution.
 * @return Updated distributed register tile.
 * @throws std::logic_error For invalid shapes or nonuniform participation.
 */
Value TileScatterMasked(
    Value                  tile,
    std::span<const Value> coordinates,
    Value                  value,
    Value                  enabled) {
    return TileScatterMasked(tile, Detail::TileIndex(tile, coordinates), value, enabled);
}

/**
 * @brief Store distributed f32 or u32 values to independent absolute word addresses.
 * @param target AtomicBuffer receiving one word per element.
 * @param index Signed index encoded as a word. Use a distinct destination per active lane.
 * @param value Value to store, preserving the original bits.
 * @param offset Optional signed origin in words. Out-of-range writes are ignored.
 * @throws std::logic_error For invalid operands or divergent control flow.
 */
void TileStoreIndexed(Value target, Value index, Value value, std::optional<Value> offset) {
    auto& recording = Detail::Recording::Current();
    recording.RequireGroup();
    const auto word = recording.Resolve(value).type_ == "f32" ? AsUInt(value) : value;
    (void)AtomicExchange(target, Address(index, offset), word);
}

namespace Detail {

/**
 * @brief Accumulate the transpose of an arbitrary lane gather in source order.
 * @param index Unsigned local source selected by this lane during the forward gather.
 * @param seed Output adjoint, already masked at the root of the reverse traversal.
 * @return Sum of all contributions targeting the current lane.
 * @throws std::logic_error For invalid operands or nonuniform group participation.
 */
Value TileGatherAdjoint(Value index, Value seed) {
    /*
     * A transpose can move a valid contribution into a padding lane.
     * Only mask the original output seed, never an intermediate register.
     */
    return Scatter(Constant(0), index, seed, index < UInt(kGroupSize), true, true);
}

}  // namespace Detail
}  // namespace XOS::Parallix
