/**
 * @file tile-stack.cc
 * @brief Build a bounded typed stack shared by the active lanes of one workgroup.
 */

#include "tile-stack.h"
#include "array-storage.h"
#include "tile-access.h"
#include "tile-view.h"

#include "../dispatch.h"
#include "../ir/recording.h"

#include <stdexcept>

namespace XOS::Parallix {

namespace {
/**
 * @brief Immutable workgroup address range and replicated mutable slot count.
 */
struct Stack {
    /**
     * @brief First permanent shared word following the exchange space.
     */
    std::uint32_t base_;

    /**
     * @brief Number of addressable elements.
     */
    std::uint32_t capacity_;

    /**
     * @brief Exact element format, with separate low and high planes for wide types.
     */
    ScalarType type_;

    /**
     * @brief Uniform count stored in one u32 local per lane.
     */
    Value count_;
};
}  // namespace

/**
 * @brief Allocate an empty scalar stack for each workgroup.
 * @param capacity Positive slot count, fixed at graph construction.
 * @param type Scalar format of each slot.
 * @return Opaque recording-local handle. Copies refer to the same storage.
 * @throws std::logic_error For divergent construction or invalid capacity.
 * @throws std::invalid_argument For an unknown scalar format.
 */
Value TileStack(std::uint32_t capacity, ScalarType type) {
    const auto words = Detail::ElementWords(type);
    if (!capacity || capacity > UINT32_MAX / words) {
        throw std::logic_error("TileStack requires a representable positive capacity");
    }
    auto&      recording = Detail::Recording::Current();
    const auto base      = recording.ReserveGroup(capacity * words);
    const auto count     = Local(UInt(0));
    return recording.Keep(Stack{base, capacity, type, count}, count);
}

/**
 * @brief Push enabled values in ascending lane order, dropping excess elements.
 * @param stack Current stack handle.
 * @param value One scalar of the declared type per lane.
 * @param enabled Boolean contribution mask.
 * @return Assigned slot or UINT32_MAX for disabled or rejected contributions.
 * @throws std::logic_error For invalid operands or a divergent call.
 */
Value TileStackPush(Value stack, Value value, Value enabled) {
    auto&      recording = Detail::Recording::Current();
    const auto state     = recording.Recall<Stack>(stack);
    recording.RequireGroup();
    if (Detail::IsTile(value)) {
        value = TileRead(value);
    }
    Detail::CheckElement(value, state.type_);
    const auto payload = Detail::PackElement(state.type_, value);
    const auto zero    = Constant(0);
    const auto flag    = Select(Tid() < Count(), Select(enabled, Constant(1), zero), zero);
    const auto prefix  = TileScanInclusive(flag);
    const auto total   = ToUInt(TileExtract(prefix, UInt(kGroupSize - 1)));
    const auto size    = state.count_.Get();
    const auto limit   = UInt(state.capacity_);
    const auto slot    = Select(zero < flag, size + ToUInt(prefix) - UInt(1), UInt(UINT32_MAX));
    If(slot < limit, [&] {
        for (unsigned i = 0; i < Detail::ElementWords(state.type_); ++i) {
            const auto address = UInt(state.base_ + i * state.capacity_) + slot;
            recording.Append(Op::GROUP_STORE, "void", std::array{address, payload[i]}, 0);
        }
    });
    const auto next = size + total;
    state.count_.Set(Select(next < limit, next, limit));
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    return Select(slot < limit, slot, UInt(UINT32_MAX));
}

/**
 * @brief Pop the newest elements, at most one per active lane.
 * @param stack Current stack handle.
 * @return Value and original slot. Empty lanes receive zero and UINT32_MAX.
 * @throws std::logic_error For an invalid handle or a divergent call.
 */
std::array<Value, 2> TileStackPop(Value stack) {
    auto& recording = Detail::Recording::Current();
    recording.RequireGroup();
    const auto           state     = recording.Recall<Stack>(stack);
    const auto           size      = state.count_.Get();
    const auto           lane      = TileLane();
    const auto           remaining = Count() - (Tid() - lane);
    const auto           width  = Select(remaining < UInt(kGroupSize), remaining, UInt(kGroupSize));
    const auto           amount = Select(size < width, size, width);
    const auto           slot   = Select(lane < amount, size - UInt(1) - lane, UInt(UINT32_MAX));
    const auto           words  = Detail::ElementWords(state.type_);
    std::array<Value, 2> payload{};
    for (unsigned i = 0; i < words; ++i) {
        payload[i] = Local(UInt(0));
    }
    If(lane < amount, [&] {
        for (unsigned i = 0; i < words; ++i) {
            const auto address = UInt(state.base_ + i * state.capacity_) + slot;
            payload[i].Set(recording.Append(Op::GROUP_LOAD, "u32", std::array{address}, 0));
        }
    });
    state.count_.Set(size - amount);
    recording.Append(Op::GROUP_BARRIER, "void", {}, 0);
    const auto high = words == 2 ? payload[1].Get() : Value{};
    return {Detail::UnpackElement(state.type_, payload[0].Get(), high), slot};
}

/**
 * @brief Remove every element without reading or clearing stale storage.
 * @param stack Current stack handle.
 * @throws std::logic_error For an invalid handle or a divergent call.
 */
void TileStackClear(Value stack) {
    auto& recording = Detail::Recording::Current();
    recording.RequireGroup();
    recording.Recall<Stack>(stack).count_.Set(UInt(0));
}

/**
 * @brief Read the current count, including from a lane-local conditional.
 * @param stack Current stack handle.
 * @return Number of valid elements in the stack.
 * @throws std::logic_error For an invalid or expired handle.
 */
Value TileStackCount(Value stack) {
    return Detail::Recording::Current().Recall<Stack>(stack).count_.Get();
}

}  // namespace XOS::Parallix
