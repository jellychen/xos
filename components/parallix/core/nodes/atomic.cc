/**
 * @file atomic.cc
 * @brief Lower checked scalar atomics to device word operations or lane-private storage.
 */

#include "atomic.h"

#include "atomic-float16.h"
#include "float16.h"

#include "array-access.h"
#include "fabric-access.h"
#include "array-storage.h"
#include "integer-access.h"
#include "tile-access.h"
#include "../ir/recording.h"

#include <array>
#include <stdexcept>
#include <tuple>

namespace XOS::Parallix {
namespace {

/**
 * @brief Retain independent lookup tables for each indexed axis in a recording.
 */
struct Mapping {
    /**
     * @brief Mutable array or raw atomic binding before indirection.
     */
    Value target_;

    /**
     * @brief Optional table of physical indices per axis, in row-major order.
     */
    std::array<std::optional<Value>, 4> tables_{};
};

/**
 * @brief Inspect the base storage without emitting address calculations.
 * @param target Unmapped array or raw binding.
 * @return Validated storage. A raw binding uses its whole unsigned extent.
 * @throws std::logic_error For inaccessible or read-only bindings.
 */
Detail::ArrayStorage Storage(Value target) {
    auto& graph = Detail::Recording::Current();
    if (Detail::IsArray(target)) {
        const auto storage = graph.Recall<Detail::ArrayStorage>(target);
        if (storage.binding_ && graph.Resolve(*storage.binding_).op_ != Op::ATOMIC_BUFFER) {
            throw std::logic_error("Cannot update a read-only array");
        }
        if (storage.binding_ && Detail::ElementWords(storage.type_) != 1) {
            throw std::invalid_argument("A shared atomic element must fit in one word");
        }
        return storage;
    }
    const auto& binding = graph.Resolve(target);
    if (binding.op_ != Op::ATOMIC_BUFFER) {
        throw std::logic_error("Expected an atomic binding or a mutable array");
    }
    return {target, 0, {}, graph.Program().AtomicLengths()[binding.data_], {}, ScalarType::U32};
}

/**
 * @brief Normalize a signed coordinate relative to the logical end of one axis.
 * @param value Integer coordinate before any table lookup.
 * @param type Verified index type.
 * @param extent Logical length in elements.
 * @return Unsigned coordinate or an invalid word for an unrepresentable address.
 * @throws std::logic_error For invalid snapshots.
 */
Value NormalizeIndex(Value value, IntegerType type, Value extent) {
    const auto low = LowWord(value);
    if (type == IntegerType::U64 || type == IntegerType::I64) {
        /*
         * A nonzero high word must never alias a valid low offset. Only
         * negative signed offsets within one full extent can wrap once.
         */
        const auto high = HighWord(value), miss = UInt(UINT32_MAX);
        const auto negative =
            type == IntegerType::I64 ? Select((high ^ miss) < UInt(1), extent + low, miss) : miss;
        return Select(high < UInt(1), low, negative);
    }
    if (type == IntegerType::I8 || type == IntegerType::I16 || type == IntegerType::I32) {
        const auto sign = UInt(
            type == IntegerType::I8    ? 128
            : type == IntegerType::I16 ? 32768
                                       : 0x80000000u);
        return Select(low < sign, low, extent + ((low ^ sign) - sign));
    }
    return low;
}

/**
 * @brief Resolve logical coordinates before performing a single read or update.
 * @param target Raw binding, shaped array, or indexed view.
 * @param indices One same-type integer per axis.
 * @return Backing binding or private array, safe flat offset and element type.
 * @throws std::logic_error For invalid handles, rank or index type.
 */
std::tuple<Value, Value, ScalarType> Address(Value target, std::span<const Value> indices) {
    if (Detail::IsFabric(target)) {
        return Detail::FabricAddress(target, indices);
    }
    auto&      graph = Detail::Recording::Current();
    const auto view =
        graph.Holds<Mapping>(target) ? graph.Recall<Mapping>(target) : Mapping{target};
    const auto storage = Storage(view.target_);
    const auto raw     = storage.shape_.empty();
    if (indices.size() != (raw ? 1 : storage.shape_.size())) {
        throw std::invalid_argument("Atomic index rank mismatch");
    }
    const auto type = Detail::IntegerTypeOf(indices.front());
    /*
     * A rank-one view spanning its full allocation needs only the final
     * physical guard. Avoid emitting redundant multiply, add and selects
     * in loops that use the typed binding directly.
     */
    if (indices.size() == 1 && !view.tables_[0]) {
        const auto base = storage.binding_.value_or(view.target_);
        const bool complete =
            raw || !storage.binding_ ||
            (graph.Resolve(storage.offset_).op_ == Op::UINT &&
             graph.Resolve(storage.offset_).data_ == 0 &&
             storage.count_ == graph.Program().AtomicLengths()[graph.Resolve(base).data_]);
        if (complete) {
            const auto index = type == IntegerType::U32
                                   ? indices.front()
                                   : NormalizeIndex(indices.front(), type, UInt(storage.count_));
            return {base, index, storage.type_};
        }
    }

    /*
     * Check logical and physical bounds independently. A bad column or
     * overflowing base offset must never redirect a write to a valid row.
     */
    const auto zero = UInt(0), one = UInt(1), miss = UInt(UINT32_MAX);
    auto       flat = zero, invalid = zero;
    for (std::size_t axis = 0; axis < indices.size(); ++axis) {
        if (Detail::IntegerTypeOf(indices[axis]) != type) {
            throw std::invalid_argument("Atomic indices must have the same integer type");
        }
        const auto table = view.tables_[axis];
        const auto width =
            UInt(raw ? storage.count_ : static_cast<std::uint32_t>(storage.shape_[axis]));
        const auto length = table ? WordCount(*table) : width;
        auto       index  = NormalizeIndex(indices[axis], type, length);
        if (table) {
            invalid = Select(index < length, invalid, one);
            index   = ReadWord(*table, index);
        }
        invalid = Select(index < width, invalid, one);
        flat    = flat * width + index;
    }
    if (!raw && storage.binding_) {
        const auto address = storage.offset_ + flat;
        invalid            = Select(address < flat, one, invalid);
        flat               = address;
    }
    return {
        storage.binding_.value_or(view.target_), Select(invalid < one, flat, miss), storage.type_};
}

/**
 * @brief Compute one replacement word in the declared arithmetic type.
 * @param op Requested update.
 * @param type Arithmetic representation in the destination.
 * @param old Previous scalar.
 * @param value Operand with the same representation.
 * @param expected Required bit pattern for compare-and-swap only.
 * @return New typed scalar.
 * @throws std::logic_error For unsupported operands.
 */
Value Replacement(
    AtomicOp             op,
    ScalarType           type,
    Value                old,
    Value                value,
    std::optional<Value> expected) {
    if (type == ScalarType::F16 || type == ScalarType::BF16) {
        return Detail::AtomicFloat16(op, type, old, value);
    }
    switch (op) {
    case AtomicOp::ADD:      return old + value;
    case AtomicOp::SUB:      return old - value;
    case AtomicOp::MIN:      return Min(old, value);
    case AtomicOp::MAX:      return Max(old, value);
    case AtomicOp::AND:      return old & value;
    case AtomicOp::OR:       return old | value;
    case AtomicOp::XOR:      return old ^ value;
    case AtomicOp::EXCHANGE: return value;
    case AtomicOp::CAS:      {
        const auto before  = Detail::PackElement(type, old);
        const auto compare = Detail::PackElement(type, *expected);
        auto       diff    = before[0] ^ compare[0];
        if (Detail::ElementWords(type) == 2) {
            diff = diff | (before[1] ^ compare[1]);
        }
        return Select(diff < UInt(1), value, old);
    }
    }
    throw std::invalid_argument("Unknown atomic operation");
}

/**
 * @brief Emit one native operation or retry a typed update using strong word CAS.
 * @param op Validated operation.
 * @param binding Shared atomic allocation.
 * @param index Checked physical word address.
 * @param type Arithmetic element representation.
 * @param value Typed operand.
 * @param expected Comparison operand for CAS.
 * @return Previous raw word at the successful update.
 * @throws std::logic_error For invalid scope or operands.
 */
Value UpdateShared(
    AtomicOp             op,
    Value                binding,
    Value                index,
    ScalarType           type,
    Value                value,
    std::optional<Value> expected) {
    auto&      graph = Detail::Recording::Current();
    const auto cas   = [&](Value before, Value after) {
        return graph.Append(
            Op::ATOMIC,
            "u32",
            std::array{binding, index, before, after},
            static_cast<std::size_t>(AtomicOp::CAS));
    };
    /*
     * Narrow slots may contain arbitrary padding on entry. Compare only their
     * payload, but guard the complete physical word against concurrent changes.
     */
    const bool narrow = type == ScalarType::F16 || type == ScalarType::BF16;
    if (op == AtomicOp::CAS) {
        return cas(Cast(*expected, ScalarType::U32), Cast(value, ScalarType::U32));
    }
    const bool extrema = op == AtomicOp::MIN || op == AtomicOp::MAX;
    if (op == AtomicOp::EXCHANGE || type == ScalarType::U32 ||
        (type == ScalarType::I32 && !extrema)) {
        return graph.Append(
            Op::ATOMIC,
            "u32",
            std::array{binding, index, Cast(value, ScalarType::U32)},
            static_cast<std::size_t>(op));
    }

    /*
     * Equality must include signed zero and NaN payloads. A failed CAS
     * supplies the new candidate directly, without a second global read.
     */
    const auto candidate =
        Local(graph.Append(Op::ATOMIC_LOAD, "u32", std::array{binding, index}, 0));
    const auto retry = Local(UInt(1));
    While(
        [&] { return UInt(0) < retry.Get(); },
        [&] {
            const auto before = candidate.Get();
            const auto after =
                Replacement(op, type, Detail::UnpackElement(type, before), value, expected);
            auto bits = Detail::PackElement(type, after)[0];
            if (narrow) {
                bits = bits | (before & UInt(0xffff0000u));
            }
            const auto seen = cas(before, bits);
            candidate.Set(seen);
            retry.Set(before ^ seen);
        });
    return candidate.Get();
}

}  // namespace

/**
 * @brief Declare an unsigned array used only by atomic operations.
 * @param name Unique root binding name.
 * @param count Positive number of words independent of the launch size.
 * @return A handle for atomic calls.
 * @throws std::logic_error For an empty extent or invalid scope.
 */
Value AtomicBuffer(std::string_view name, std::uint32_t count) {
    if (!count) {
        throw std::invalid_argument("Atomic storage cannot be empty");
    }
    return Detail::Recording::Current().Bind(Op::ATOMIC_BUFFER, name, {}, count);
}

/**
 * @brief Allocate an atomic array with a checked element representation.
 * @param name Unique root binding name.
 * @param shape One to four positive row-major dimensions.
 * @param type Element type up to 32 bits. Narrow updates preserve unused high bits.
 * @return A mutable array sharing its allocation with atomic calls.
 * @throws std::logic_error For invalid dimensions, type or scope.
 */
Value AtomicBuffer(std::string_view name, const ArrayShape& shape, ScalarType type) {
    if (Detail::ElementWords(type) != 1) {
        throw std::invalid_argument("A shared atomic element must fit in one word");
    }
    return Array(AtomicBuffer(name, Detail::ArrayElements(shape, type)), shape, type);
}

/**
 * @brief Allocate a typed rank-one atomic array.
 * @param name Unique root binding name.
 * @param count Positive element count.
 * @param type Arithmetic representation up to 32 bits.
 * @return Mutable array with one word per element.
 * @throws std::logic_error For an invalid count, type or scope.
 */
Value AtomicBuffer(std::string_view name, int count, ScalarType type) {
    return AtomicBuffer(name, ArrayShape{count}, type);
}

/**
 * @brief Redirect one logical axis through a table of physical indices.
 * @param target Atomic allocation or an existing indexed atomic view.
 * @param table Read-only table of zero-based word indices. Its length defines the logical extent.
 * @param axis Zero-based dimension to redirect, once per axis.
 * @return An alias for atomic loads and updates. The underlying data stays on device.
 * @throws std::logic_error For a private allocation, invalid table, rank or scope.
 */
Value IndexedAtomic(Value target, Value table, unsigned axis) {
    auto& graph = Detail::Recording::Current();
    auto  view  = graph.Holds<Mapping>(target) ? graph.Recall<Mapping>(target) : Mapping{target};
    const auto storage = Storage(view.target_);
    const auto rank    = storage.shape_.empty() ? 1 : storage.shape_.size();
    if (!storage.binding_ || axis >= rank || view.tables_[axis] ||
        graph.Resolve(table).op_ != Op::TABLE) {
        throw std::invalid_argument("Invalid atomic axis or index table");
    }
    view.tables_[axis] = table;
    return graph.Keep(view, UInt(0));
}

/**
 * @brief Read a typed element using the same address checks as an atomic update.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer coordinate per axis.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value AtomicLoad(Value target, std::span<const Value> indices) {
    const auto [base, offset, type] = Address(target, indices);
    return Detail::IsArray(base) ? base[offset]
                                 : Detail::UnpackElement(type, ReadWord(base, offset));
}

/**
 * @brief Read a typed atomic snapshot at an inline coordinate tuple.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer per axis, all with the same type.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or scope.
 */
Value AtomicLoad(Value target, std::initializer_list<Value> indices) {
    return AtomicLoad(target, std::span<const Value>(indices));
}

/**
 * @brief Read one element of a rank-one atomic array.
 * @param target Mutable array, indexed view or raw binding.
 * @param index Integer coordinate.
 * @return Typed snapshot or zero out of range.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value AtomicLoad(Value target, Value index) {
    return AtomicLoad(target, std::array{index});
}

/**
 * @brief Update a scalar element at a tuple of integer coordinates.
 * @param op Operation applied at the destination.
 * @param target Mutable array, indexed view or raw binding.
 * @param indices One integer per axis, all with the same type.
 * @param value New value or arithmetic operand matching the array type.
 * @param expected Required old bits for CAS only.
 * @return Original scalar, or zero with no write outside the logical or physical bounds.
 * @throws std::logic_error For invalid operation, operands or scope.
 */
Value AtomicUpdate(
    AtomicOp               op,
    Value                  target,
    std::span<const Value> indices,
    Value                  value,
    std::optional<Value>   expected) {
    const auto [base, offset, type] = Address(target, indices);
    if (!Detail::IsArray(base) &&
        Detail::Recording::Current().Resolve(base).op_ != Op::ATOMIC_BUFFER) {
        throw std::logic_error("Cannot update a read-only binding");
    }
    if (op < AtomicOp::ADD || op > AtomicOp::CAS || expected.has_value() != (op == AtomicOp::CAS) ||
        type == ScalarType::I8 || type == ScalarType::U8 || type == ScalarType::I16 ||
        type == ScalarType::U16 || (type == ScalarType::F16 && op > AtomicOp::SUB) ||
        (type == ScalarType::BF16 && op > AtomicOp::MAX) ||
        ((type == ScalarType::F32 || type == ScalarType::F64) &&
         (op == AtomicOp::AND || op == AtomicOp::OR || op == AtomicOp::XOR))) {
        throw std::invalid_argument("Invalid operation for atomic storage");
    }
    Detail::CheckElement(value, type);
    if (expected) {
        Detail::CheckElement(*expected, type);
    }

    /*
     * No other lane can observe private state. Preserve the snapshot
     * ordering without issuing a device atomic to a thread-local address.
     */
    if (Detail::IsArray(base)) {
        const auto before = base[offset];
        base.Store(offset, Replacement(op, type, before, value, expected));
        return before;
    }

    /*
     * The physical bound may be smaller than a shaped alias. Keep the
     * guard structural so an invalid address cannot execute a write.
     */
    const auto old = Local(UInt(0));
    If(offset < WordCount(base),
       [&] { old.Set(UpdateShared(op, base, offset, type, value, expected)); });
    return Detail::UnpackElement(type, old.Get());
}

/**
 * @brief Add with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicAdd(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::ADD, target, std::array{index}, value);
}

/**
 * @brief Add with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicAdd(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::ADD, target, indices, value);
}

/**
 * @brief Subtract with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicSub(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::SUB, target, std::array{index}, value);
}

/**
 * @brief Subtract with integer wrapping as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicSub(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::SUB, target, indices, value);
}

/**
 * @brief Store the minimum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicMin(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::MIN, target, std::array{index}, value);
}

/**
 * @brief Store the minimum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicMin(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::MIN, target, indices, value);
}

/**
 * @brief Store the maximum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicMax(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::MAX, target, std::array{index}, value);
}

/**
 * @brief Store the maximum as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicMax(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::MAX, target, indices, value);
}

/**
 * @brief Apply bitwise AND as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicAnd(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::AND, target, std::array{index}, value);
}

/**
 * @brief Apply bitwise AND as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicAnd(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::AND, target, indices, value);
}

/**
 * @brief Apply bitwise OR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicOr(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::OR, target, std::array{index}, value);
}

/**
 * @brief Apply bitwise OR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicOr(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::OR, target, indices, value);
}

/**
 * @brief Apply bitwise XOR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicXor(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::XOR, target, std::array{index}, value);
}

/**
 * @brief Apply bitwise XOR as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicXor(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::XOR, target, indices, value);
}

/**
 * @brief Replace the current word as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicExchange(Value target, Value index, Value value) {
    return AtomicUpdate(AtomicOp::EXCHANGE, target, std::array{index}, value);
}

/**
 * @brief Replace the current word as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicExchange(Value target, std::initializer_list<Value> indices, Value value) {
    return AtomicUpdate(AtomicOp::EXCHANGE, target, indices, value);
}

/**
 * @brief Replace only when the old word equals the expected value as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param index Integer coordinate, relative to the end when negative.
 * @param expected Required old bit pattern.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicCas(Value target, Value index, Value expected, Value value) {
    return AtomicUpdate(AtomicOp::CAS, target, std::array{index}, value, expected);
}

/**
 * @brief Replace only when the old word equals the expected value as an indivisible update.
 * @param target Atomic buffer, indexed view or private array.
 * @param indices One same-type integer per axis.
 * @param expected Required old bit pattern.
 * @param value Operand matching the target element type.
 * @return Previous scalar, or zero with no update outside the binding.
 * @throws std::logic_error For invalid types or scope.
 */
Value AtomicCas(Value target, std::initializer_list<Value> indices, Value expected, Value value) {
    return AtomicUpdate(AtomicOp::CAS, target, indices, value, expected);
}

/**
 * @brief Add a floating-point value atomically to an IEEE f32 word.
 * @param target AtomicBuffer storing f32 bit patterns.
 * @param index Unsigned destination index.
 * @param value Floating addend.
 * @return Previous float or zero for an out-of-range index.
 * @throws std::logic_error For invalid operands or recording scope.
 */
Value AtomicAddF(Value target, Value index, Value value) {
    /*
     * Preserve the raw-word interface used by cooperative tile updates.
     */
    auto& graph = Detail::Recording::Current();
    if (graph.Resolve(target).op_ != Op::ATOMIC_BUFFER || graph.Resolve(index).type_ != "u32") {
        throw std::logic_error("Expected a raw atomic buffer and unsigned index");
    }
    Detail::CheckElement(value, ScalarType::F32);
    const auto old = Local(UInt(0));
    If(index < WordCount(target), [&] {
        old.Set(UpdateShared(AtomicOp::ADD, target, index, ScalarType::F32, value, std::nullopt));
    });
    return AsFloat(old.Get());
}

/**
 * @brief Return the contribution gradient of a completed floating atomic reduction.
 * @param op ADD, SUB, MIN or MAX from the forward launch.
 * @param target F32 or BF16 array. F16 arrays and F32 views support ADD and SUB only.
 * @param indices One same-type integer coordinate per axis, as in the forward update.
 * @param value Original same-format contribution, recomputed or loaded by the reverse task.
 * @param seed Upstream same-format derivative at the destination element.
 * @return Derivative with respect to value, or positive zero for a missing destination.
 * @throws std::logic_error For unsupported operations, storage, values or index types.
 * @details For shared arrays, execute after all contributions finish. Tied winners
 * receive the full seed. The returned old word has no weight. For private F32 arrays,
 * ADD and SUB use the destination seed. MIN and MAX require Zeros or an alias and
 * compare the operand with replayed zero, including both signs of zero.
 * For indexed and Fabric views, Warp 1.20.1's explicit ADD and SUB adjoints leave
 * the operand adjoint unchanged, so their contribution is zero even for a live seed.
 */
Value AtomicGrad(
    AtomicOp               op,
    Value                  target,
    std::span<const Value> indices,
    Value                  value,
    Value                  seed) {
    auto&      graph   = Detail::Recording::Current();
    const bool indexed = graph.Holds<Mapping>(target);
    if (indexed || Detail::IsFabric(target)) {
        Detail::CheckElement(value, ScalarType::F32);
        Detail::CheckElement(seed, ScalarType::F32);

        /*
         * Warp's generic view adjoint for addition and subtraction is empty.
         * Check the forward contract without emitting a table lookup or a
         * bucket search. Extrema need a different rule that Warp cannot
         * instantiate for these descriptors.
         */
        if (op != AtomicOp::ADD && op != AtomicOp::SUB) {
            throw std::invalid_argument("AtomicGrad only supports ADD and SUB on views");
        }
        if (indexed) {
            const auto storage = Storage(graph.Recall<Mapping>(target).target_);
            if (storage.type_ != ScalarType::F32 || indices.empty() ||
                indices.size() != storage.shape_.size()) {
                throw std::invalid_argument("Expected matching indexed F32 storage");
            }
            const auto type = Detail::IntegerTypeOf(indices.front());
            for (const auto coordinate : indices.subspan(1)) {
                if (Detail::IntegerTypeOf(coordinate) != type) {
                    throw std::invalid_argument("Atomic indices must have the same integer type");
                }
            }
        } else {
            Detail::CheckFabricAdjoint(target, indices);
        }
        return Constant(0);
    }
    if (!Detail::IsArray(target) || op < AtomicOp::ADD || op > AtomicOp::MAX) {
        throw std::invalid_argument("AtomicGrad requires a floating reduction");
    }

    /*
     * An uninitialized private allocation has no reproducible initial value
     * for an extremum. Addition and subtraction do not inspect that value.
     */
    const auto storage = Storage(target);
    const bool local   = !storage.binding_;
    if (local &&
        (storage.type_ != ScalarType::F32 || (op > AtomicOp::SUB && !storage.zero_initialized_))) {
        throw std::invalid_argument("Private AtomicGrad requires F32 and Zeros for extrema");
    }
    const auto [base, offset, type] = Address(target, indices);
    const bool narrow               = type == ScalarType::F16 || type == ScalarType::BF16;
    if ((!narrow && type != ScalarType::F32) || (type == ScalarType::F16 && op > AtomicOp::SUB)) {
        throw std::invalid_argument("Unsupported atomic gradient type or operation");
    }
    Detail::CheckElement(value, type);
    Detail::CheckElement(seed, type);

    /*
     * Use exactly the same physical bounds as the update, including the
     * effective origin of a shaped alias. The sign of a zero seed follows
     * accumulation into a freshly zeroed operand adjoint.
     */
    const auto valid = offset < (local ? UInt(storage.count_) : WordCount(base));
    const auto zero  = Detail::UnpackElement(type, UInt(0));
    const auto slope =
        narrow ? Detail::AtomicFloat16(op == AtomicOp::SUB ? op : AtomicOp::ADD, type, zero, seed)
        : op == AtomicOp::SUB ? zero - seed
                              : zero + seed;
    if (op == AtomicOp::ADD || op == AtomicOp::SUB) {
        return Select(valid, slope, zero);
    }

    /*
     * Compare encodings so flushing subnormals cannot change the winner.
     * Both signed zeros compare equal, as do any two NaNs in this rule.
     * Shared arrays retain the final word. Warp's reverse kernel instead
     * reconstructs private Zeros storage and skips the stores and atomics.
     * No forward snapshot of a private extremum participates in this test.
     */
    const auto slot      = local ? UInt(0) : ReadWord(base, offset);
    const auto stored    = narrow ? slot & UInt(0xffff) : slot;
    const auto incoming  = narrow ? Bits16(value) : AsUInt(value);
    const auto magnitude = UInt(narrow ? 0x7fffu : 0x7fffffffu);
    const auto infinity  = UInt(narrow ? 0x7f80u : 0x7f800000u);
    const auto same      = (stored ^ incoming) < UInt(1);
    const auto bothZero  = ((stored | incoming) & magnitude) < UInt(1);
    const auto bothNan   = Select(
        infinity < (stored & magnitude),
        Select(infinity < (incoming & magnitude), slope, zero),
        zero);
    return Select(valid, Select(same, slope, Select(bothZero, slope, bothNan)), zero);
}

/**
 * @brief Differentiate a completed floating reduction at an inline coordinate tuple.
 * @param op Forward reduction operation.
 * @param target Shared F32 or BF16 array, private F32 array (Zeros for extrema),
 * or F16 array or F32 view for ADD and SUB.
 * @param indices Original coordinates, one integer per axis.
 * @param value Original operand matching the destination.
 * @param seed Same-format derivative of the destination element.
 * @return Contribution gradient with ties included, or zero for supported views.
 * @throws std::logic_error For invalid storage, operation, rank or type.
 */
Value AtomicGrad(
    AtomicOp                     op,
    Value                        target,
    std::initializer_list<Value> indices,
    Value                        value,
    Value                        seed) {
    return AtomicGrad(op, target, std::span<const Value>(indices), value, seed);
}

/**
 * @brief Differentiate a completed rank-one floating atomic reduction.
 * @param op Forward reduction operation.
 * @param target Shared F32 or BF16 array, private F32 array (Zeros for extrema),
 * or F16 array or F32 view for ADD and SUB.
 * @param index Original destination coordinate.
 * @param value Original operand matching the destination.
 * @param seed Same-format derivative of the destination element.
 * @return Contribution gradient with ties included, or zero for supported views.
 * @throws std::logic_error For invalid storage, operation, rank or type.
 */
Value AtomicGrad(AtomicOp op, Value target, Value index, Value value, Value seed) {
    return AtomicGrad(op, target, std::array{index}, value, seed);
}

namespace Detail {

/**
 * @brief Update one logical element after a cooperative operation checked each dimension.
 * @param target Raw atomic binding or typed atomic array.
 * @param index Flat logical slot or the out-of-range sentinel.
 * @param value Contribution matching the destination format.
 * @return Previous scalar, or zero outside the view or physical allocation.
 * @throws std::logic_error For invalid storage or mismatched formats.
 */
Value AddTileWord(Value target, Value index, Value value) {
    auto& graph = Recording::Current();
    if (!IsArray(target)) {
        return graph.Resolve(value).type_ == "f32" ? AtomicAddF(target, index, value)
                                                   : AtomicAdd(target, index, value);
    }
    const auto storage = Storage(target);
    if (!storage.binding_ ||
        (storage.type_ != ScalarType::F32 && storage.type_ != ScalarType::U32 &&
         storage.type_ != ScalarType::F16)) {
        throw std::invalid_argument("Expected a shared f32, u32 or f16 atomic array");
    }
    CheckElement(value, storage.type_);

    /*
     * Preserve the unsigned address space of a multidimensional view.
     * A dynamic base must never wrap back into a live allocation.
     */
    const auto binding = *storage.binding_;
    const auto at      = storage.offset_ + index;
    const auto valid =
        Select(index < UInt(storage.count_), Select(at < index, UInt(0), UInt(1)), UInt(0));
    const auto old = Local(UInt(0));
    If(UInt(0) < (valid & Select(at < WordCount(binding), UInt(1), UInt(0))), [&] {
        old.Set(UpdateShared(AtomicOp::ADD, binding, at, storage.type_, value, std::nullopt));
    });
    return UnpackElement(storage.type_, old.Get());
}

}  // namespace Detail
}  // namespace XOS::Parallix
