/**
 * @file index.cc
 * @brief Record unsigned operations, logical coordinates and packed read-only data.
 */

#include "index.h"

#include "integer-access.h"
#include "linear-access.h"

#include "array-access.h"
#include "array-storage.h"
#include "fabric-access.h"
#include "../ir/recording.h"
#include "../view-layout.h"

#include <stdexcept>

namespace XOS::Parallix {

namespace {

/**
 * @brief Record checked array metadata without reading its contents.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @param op Metadata instruction.
 * @param field Descriptor word or checked axis.
 * @return A u32 graph value.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
Value ArrayField(Value array, Op op, std::uint32_t field) {
    auto&      context = Detail::Recording::Current();
    const auto binding = context.Resolve(array).op_;
    if (binding != Op::INPUT && binding != Op::BUFFER) {
        throw std::logic_error("Expected a float array");
    }
    return context.Append(op, "u32", {&array, 1}, field);
}

}

/**
 * @brief Record the width of a thread block, including a partial final block.
 * @return Explicit width, one for independent Warp lanes or 64 for implicit tile groups.
 * @throws std::logic_error Outside an active recording.
 */
Value BlockDim() {
    auto&      graph = Detail::Recording::Current();
    const auto width = graph.Program().BlockSize();
    return width ? UInt(width) : graph.Append(Op::BLOCK_DIM, "u32", {}, 0);
}

/**
 * @brief Record a 32-bit word without a floating conversion.
 * @param value Exact literal bits.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value UInt(std::uint32_t value) {
    return Detail::Recording::Current().Append(Op::UINT, "u32", {}, value);
}

/**
 * @brief Truncate an f32 to u32, saturating overflow and mapping negatives and NaN to zero.
 * @param value Floating source.
 * @return Unsigned result.
 * @throws std::logic_error For an invalid recording or input type.
 */
Value ToUInt(Value value) {
    /*
     * Selection may evaluate both branches. Guard the conversion itself to keep
     * the operand in range even on targets with undefined overflow behavior.
     */
    const auto high = 4294967296.0f <= value;
    const auto zero = Constant(0);
    const auto safe = Select(high, zero, Select(0.0f < value, value, zero));
    return Select(high, UInt(0xffffffffu), Detail::Emit(Op::TO_UINT, {safe}));
}

/**
 * @brief Resolve an array predicate before scalar or componentwise selection.
 * @param condition Candidate array or regular scalar predicate.
 * @return A presence test for arrays, otherwise the original predicate.
 * @throws std::logic_error For stale or inaccessible handles.
 */
Value Detail::ArrayCondition(Value condition) {
    auto& graph = Recording::Current();
    if (graph.Holds<ArrayStorage>(condition)) {
        /*
         * Private arrays have positive extents. Fixed aliases of packed
         * tables and atomic allocations always have device storage.
         * Float views inherit presence from the original input binding.
         */
        const auto storage = graph.Recall<ArrayStorage>(condition);
        if (!storage.binding_ || graph.Resolve(*storage.binding_).op_ != Op::INPUT) {
            return UInt(0) < UInt(1);
        }
        condition = *storage.binding_;
    } else if (graph.IsObject(condition)) {
        return condition;
    }
    const auto op = graph.Resolve(condition).op_;
    if (op == Op::INPUT || op == Op::BUFFER) {
        return UInt(0) < ArrayField(condition, Op::ARRAY_FIELD, kViewPresent);
    }
    return condition;
}

/**
 * @brief Read the logical element count independently of the launch size.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @return Unsigned element count.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
Value Size(Value array) {
    if (Detail::IsFabric(array)) {
        return Detail::FabricSize(array);
    }
    if (Detail::IsLinear(array)) {
        return UInt(static_cast<std::uint32_t>(Detail::ReadLinear(array)->elements_.size()));
    }
    if (Detail::IsArray(array)) {
        return Detail::ArraySize(array);
    }
    return ArrayField(array, Op::ARRAY_FIELD, Detail::kViewSize);
}

/**
 * @brief Read the number of logical dimensions.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @return Unsigned rank from one through four.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
Value Rank(Value array) {
    if (Detail::IsFabric(array)) {
        return UInt(Detail::HasFabricRows(array) ? 2u : 1u);
    }
    if (Detail::IsLinear(array)) {
        return UInt(Detail::ReadLinear(array)->columns_ ? 2u : 1u);
    }
    if (Detail::IsArray(array)) {
        return UInt(static_cast<std::uint32_t>(Detail::ArrayDimensions(array).size()));
    }
    return ArrayField(array, Op::ARRAY_FIELD, Detail::kViewRank);
}

/**
 * @brief Read a logical array dimension.
 * @param array Bound array, private array, pointer view, vector or matrix.
 * @param axis Zero-based axis that must exist at launch.
 * @return Unsigned length of the requested axis.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
Value Extent(Value array, std::uint32_t axis) {
    if (Detail::IsFabric(array)) {
        if (axis != 0) {
            throw std::out_of_range("Select an inner Fabric row for its length");
        }
        return Detail::FabricSize(array);
    }
    if (Detail::IsLinear(array)) {
        const auto shape = Detail::ReadLinear(array);
        if (axis > 1 || (axis == 1 && !shape->columns_)) {
            throw std::out_of_range("Linear axis out of range");
        }
        return UInt(static_cast<std::uint32_t>(axis ? shape->columns_ : shape->rows_));
    }
    if (Detail::IsArray(array)) {
        const auto shape = Detail::ArrayDimensions(array);
        if (axis >= shape.size()) {
            throw std::out_of_range("Array axis out of range");
        }
        return UInt(shape[axis]);
    }
    if (axis >= 4) {
        throw std::invalid_argument("At most four array axes");
    }
    return ArrayField(array, Op::ARRAY_EXTENT, axis);
}

/**
 * @brief Gather from an input or fixed array using one coordinate per axis.
 * @param array Read-only input, private array or pointer view.
 * @param coordinates One to four unsigned indices in logical axis order.
 * @return The typed element or zero outside the array.
 * @throws std::logic_error For invalid scope, types or arguments.
 */
Value At(Value array, std::initializer_list<Value> coordinates) {
    if (Detail::IsFabric(array)) {
        if (coordinates.size() == 1 && Detail::HasFabricRows(array)) {
            return Detail::FabricRow(array, *coordinates.begin());
        }
        return AtomicLoad(array, coordinates);
    }
    if (Detail::IsLinear(array)) {
        const auto data = Detail::ReadLinear(array);
        if (coordinates.size() != (data->columns_ ? 2u : 1u)) {
            throw std::invalid_argument("Linear coordinate count must match the rank");
        }
        for (auto index : coordinates) {
            array = array[index];
        }
        return array;
    }
    if (Detail::IsArray(array)) {
        return Detail::ArrayAt(array, coordinates);
    }
    if (coordinates.size() == 0 || coordinates.size() > 4 ||
        Detail::Recording::Current().Resolve(array).op_ != Op::INPUT) {
        throw std::logic_error("Expected a read-only array and one to four coordinates");
    }

    /*
     * Check every coordinate before linearizing. An invalid column must never
     * alias the next row. The logical size serves as the invalid index sentinel.
     */
    const auto    zero    = UInt(0);
    auto          invalid = Rank(array) ^ UInt(static_cast<std::uint32_t>(coordinates.size()));
    auto          index   = zero;
    std::uint32_t axis    = 0;
    for (auto coordinate : coordinates) {
        const auto length = Extent(array, axis++);
        invalid           = Select(coordinate < length, invalid, UInt(1));
        index             = index * length + coordinate;
    }
    return array[Select(invalid <= zero, index, Size(array))];
}

/**
 * @brief Record a dynamic half-open loop from zero to an unsigned bound.
 * @param end Exclusive u32 upper bound evaluated before the loop.
 * @param body Synchronous builder receiving the scoped u32 counter.
 * @throws std::logic_error For invalid operands or recording scope.
 */
void ForRange(Value end, const std::function<void(Value)>& body) {
    /*
     * A local counter permits zero iterations without evaluating array loads.
     */
    const auto i = Local(UInt(0));
    While(
        [&] { return i.Get() < end; },
        [&] {
            const auto index = i.Get();
            body(index);
            i.Set(index + UInt(1));
        });
}

/**
 * @brief Read a launch dimension.
 * @param axis Zero-based logical dimension, at most three.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value Extent(std::uint32_t axis) {
    if (axis >= 4) {
        throw std::invalid_argument("At most four axes");
    }
    return Detail::Recording::Current().Append(Op::EXTENT, "u32", {}, axis);
}

/**
 * @brief Unflatten a row-major coordinate with the last axis varying fastest.
 * @param axis Zero-based logical dimension, at most three.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value Tid(std::uint32_t axis) {
    /*
     * Later dimensions default to one in the launch header. The requested
     * dimension must still exist, which is checked by Extent at dispatch.
     */
    const auto size  = Extent(axis);
    auto       index = Tid();
    for (auto next = axis + 1; next < 4; ++next) {
        const auto stride = Detail::Recording::Current().Append(Op::PADDED_EXTENT, "u32", {}, next);
        index             = index / stride;
    }
    return index % size;
}

/**
 * @brief Decode one prefix of a row-major launch, reusing the quotient at each step.
 * @param axes One through four output slots, listed most significant axis first.
 * @throws std::logic_error For an invalid count or recording scope.
 */
void ThreadCoordinates(std::span<Value> axes) {
    if (axes.empty() || axes.size() > 4) {
        throw std::invalid_argument("Expected one to four thread coordinates");
    }

    /*
     * Skip the unrequested trailing coordinates. Missing launch dimensions
     * have extent one. Every requested axis after zero uses a strict extent,
     * so a launch of insufficient rank fails validation before dispatch.
     */
    auto index = Tid();
    for (unsigned axis = 3; axis > 0; --axis) {
        const auto width = axis < axes.size() ? Extent(axis)
                                              : Detail::Recording::Current().Append(
                                                    Op::PADDED_EXTENT, "u32", {}, axis);
        if (axis < axes.size()) {
            axes[axis] = index % width;
        }
        index = index / width;
    }
    axes.front() = index;
}

/**
 * @brief Bind an immutable word table of arbitrary length.
 * @param name Unique root binding copied during recording.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value Table(std::string_view name) {
    return Detail::Recording::Current().Bind(Op::TABLE, name);
}

/**
 * @brief Read the word count of a packed table.
 * @param table Immutable table or atomic word buffer.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value WordCount(Value table) {
    return Detail::Emit(Op::TABLE_SIZE, {table});
}

/**
 * @brief Read a table word, using zero outside its bounds.
 * @param table Immutable table or atomic word buffer.
 * @param index Unsigned zero-based offset.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value ReadWord(Value table, Value index) {
    return Detail::Emit(Op::READ_WORD, {table, index});
}

/**
 * @brief Interpret a word as an IEEE f32 bit pattern.
 * @param bits Unsigned source word.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value AsFloat(Value bits) {
    return Detail::Emit(Op::AS_FLOAT, {bits});
}

/**
 * @brief Compute unsigned bitwise AND.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator&(Value left, Value right) {
    return Detail::Emit(Op::BIT_AND, {left, right});
}

/**
 * @brief Compute unsigned bitwise OR.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator|(Value left, Value right) {
    return Detail::Emit(Op::BIT_OR, {left, right});
}

/**
 * @brief Compute unsigned bitwise XOR.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator^(Value left, Value right) {
    return Detail::Emit(Op::BIT_XOR, {left, right});
}

/**
 * @brief Compute unsigned left shift modulo 32.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator<<(Value left, Value right) {
    return Detail::Emit(Op::SHL, {left, right});
}

/**
 * @brief Compute unsigned logical right shift modulo 32.
 * @param left Unsigned left operand.
 * @param right Unsigned right operand.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator>>(Value left, Value right) {
    return Detail::Emit(Op::SHR, {left, right});
}

/**
 * @brief Compute integer or floating remainder with truncation toward zero.
 * @param left Dividend.
 * @param right Divisor of matching precision. Integer zero divisors return zero.
 * @return A typed graph handle.
 * @throws std::logic_error For invalid scope, type or arguments.
 */
Value operator%(Value left, Value right) {
    return Detail::Emit(Op::REM, {left, right});
}

namespace {

/**
 * @brief Compare binary32 keys using their payloads on devices that flush subnormals.
 * @param left Array element.
 * @param right Search key in the same format.
 * @return Ordered less-than with both zeros equal and unordered NaNs.
 * @throws std::logic_error For stale or mismatched operands.
 */
Value SearchLess(Value left, Value right) {
    auto& graph = Detail::Recording::Current();
    if (graph.IsObject(left) || graph.Resolve(left).type_ != "f32") {
        return left < right;
    }

    /*
     * IEEE magnitudes increase away from zero. Reflect negative values
     * around the shared key of both zero encodings.
     */
    const auto a = AsUInt(left), b = AsUInt(right);
    const auto sign = UInt(0x80000000u), mask = UInt(0x7fffffffu);
    const auto key = [&](Value bits) {
        return Select(bits < sign, sign + bits, sign - (bits & mask));
    };
    const auto valid = Max(a & mask, b & mask) <= UInt(0x7f800000u);
    return UInt(0) < Select(valid, Select(key(a) < key(b), UInt(1), UInt(0)), UInt(0));
}

}  // namespace

/**
 * @brief Search an ascending subrange using Warp endpoint semantics.
 * @param array Sorted rank-one typed array or binary32 input.
 * @param begin Inclusive nonnegative i32 or u32 start.
 * @param end Exclusive end of the same type, at most the array size.
 * @param value Lookup key matching the element type.
 * @return First qualifying index, clamped to the last entry, or begin for an empty range.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
Value LowerBound(Value array, Value begin, Value end, Value value) {
    if (Detail::IsArray(array)) {
        const auto storage = Detail::Recording::Current().Recall<Detail::ArrayStorage>(array);
        if (storage.shape_.size() != 1) {
            throw std::invalid_argument("LowerBound requires a rank-one array");
        }
        Detail::CheckElement(value, storage.type_);
    } else {
        /*
         * An input acquires its shape only at launch. A matrix with
         * sorted backing memory is still not a rank-one search table.
         */
        Detail::CheckElement(value, ScalarType::F32);
        Detail::Recording::Current().RequireRank(array, 1);
    }
    const auto bound = Detail::IntegerTypeOf(begin);
    if ((bound != IntegerType::U32 && bound != IntegerType::I32) ||
        Detail::IntegerTypeOf(end) != bound) {
        throw std::invalid_argument("LowerBound requires matching 32-bit endpoints");
    }
    begin = LowWord(begin);
    end   = LowWord(end);

    /*
     * Use a closed upper bound. Prevent unsigned wrap for empty ranges and
     * snapshot both endpoints before updating either of the loop locals.
     */
    const auto lower = Local(begin);
    const auto upper = Local(Select(begin < end, end - UInt(1), begin));
    While(
        [&] { return lower.Get() < upper.Get(); },
        [&] {
            const auto first  = lower.Get();
            const auto last   = upper.Get();
            const auto middle = first + ((last - first) >> UInt(1));
            const auto less   = SearchLess(array[middle], value);
            lower.Set(Select(less, middle + UInt(1), first));
            upper.Set(Select(less, last, middle));
        });
    return lower.Get();
}

/**
 * @brief Search a sorted input using Warp endpoint semantics.
 * @param array Sorted rank-one typed array or binary32 input.
 * @param value Lookup key matching the element type.
 * @return First qualifying index, clamped to the last entry, or zero for an empty array.
 * @throws std::logic_error For invalid operand kinds or scope.
 */
Value LowerBound(Value array, Value value) {
    return LowerBound(array, UInt(0), Size(array), value);
}

/**
 * @brief Preserve the IEEE bits of an f32 as an unsigned integer.
 * @param value Source f32.
 * @return A u32 word.
 * @throws std::logic_error For invalid types or scope.
 */
Value AsUInt(Value value) {
    return Detail::Emit(Op::AS_UINT, {value});
}

/**
 * @brief Count set bits within the source integer width.
 * @param value Integer scalar.
 * @return Native unsigned count from zero to 64.
 * @throws std::logic_error For invalid types or scope.
 */
Value BitCount(Value value) {
    if (Detail::IsTaggedInteger(value)) {
        return Detail::IntegerCount(value);
    }

    /*
     * Sum adjacent bit pairs, then nibbles and bytes without a lane loop.
     */
    const auto pairs  = value - ((value >> UInt(1)) & UInt(0x55555555u));
    const auto mask   = UInt(0x33333333u);
    const auto groups = (pairs & mask) + ((pairs >> UInt(2)) & mask);
    const auto bytes  = (groups + (groups >> UInt(4))) & UInt(0x0f0f0f0fu);
    return (bytes * UInt(0x01010101u)) >> UInt(24);
}

}  // namespace XOS::Parallix
