/**
 * @file fabric.cc
 * @brief Address segmented and ragged word arrays in portable device programs.
 */

#include "fabric.h"

#include "fabric-access.h"
#include "integer-access.h"
#include "../ir/recording.h"

#include <optional>
#include <stdexcept>

namespace XOS::Parallix {
namespace {

/**
 * @brief Keep only graph handles. Buckets and optional row indices live on the device.
 */
struct Fabric {
    /**
     * @brief Table or atomic allocation containing the physical data.
     */
    Value data_;

    /**
     * @brief Pairs of exclusive logical end and physical start.
     */
    Value buckets_;

    /**
     * @brief Scalar interpretation of the backing words.
     */
    ScalarType type_;

    /**
     * @brief Interpret each bucket as one inner array.
     */
    bool rows_;

    /**
     * @brief Optional permutation or subset of the leading axis.
     */
    std::optional<Value> indices_;

    /**
     * @brief Resolved bucket for a scoped inner array.
     */
    std::optional<Value> row_;
};

/**
 * @brief Require word-addressable storage accessible from the active scope.
 * @param value Candidate data or metadata binding.
 * @throws std::logic_error For any other kind of value.
 */
void CheckBinding(Value value) {
    const auto op = Detail::Recording::Current().Resolve(value).op_;
    if (op != Op::TABLE && op != Op::ATOMIC_BUFFER) {
        throw std::invalid_argument("Expected a word table or atomic buffer for Fabric storage");
    }
}

/**
 * @brief Convert nonnegative coordinates without truncating or wrapping into another bucket.
 * @param value Integer graph snapshot.
 * @return Unsigned offset or an out-of-range sentinel.
 * @throws std::logic_error For a non-integer or expired snapshot.
 */
Value Coordinate(Value value) {
    const auto type = Detail::IntegerTypeOf(value);
    const auto low  = LowWord(value);
    switch (type) {
    case IntegerType::U64:
    case IntegerType::I64: return Select(HighWord(value) < UInt(1), low, UInt(UINT32_MAX));
    case IntegerType::I32: return Select(low < UInt(1u << 31), low, UInt(UINT32_MAX));
    case IntegerType::I16: return Select(low < UInt(1u << 15), low, UInt(UINT32_MAX));
    case IntegerType::I8:  return Select(low < UInt(1u << 7), low, UInt(UINT32_MAX));
    default:               return low;
    }
}

/**
 * @brief Reject truncated layouts before calculating a metadata address.
 * @param buckets Table of complete end-offset pairs.
 * @return Bucket count or zero on malformed length.
 * @throws std::logic_error For inaccessible storage.
 */
Value BucketCount(Value buckets) {
    const auto words = WordCount(buckets);
    return Select((words & UInt(1)) < UInt(1), words >> UInt(1), UInt(0));
}

/**
 * @brief Map the outer coordinate before searching for a bucket.
 * @param view Segmented array or indexed alias.
 * @param index Unsigned logical position.
 * @return Underlying logical position or the invalid sentinel.
 * @throws std::logic_error For inaccessible storage.
 */
Value Redirect(const Fabric& view, Value index) {
    if (!view.indices_) {
        return index;
    }
    const auto order = *view.indices_;
    return Select(index < WordCount(order), ReadWord(order, index), UInt(UINT32_MAX));
}

/**
 * @brief Find the first exclusive end strictly greater than the requested position.
 * @param buckets Device layout with nondecreasing logical ends.
 * @param count Number of complete bucket descriptors.
 * @param index Outer coordinate after optional indirection.
 * @return First matching bucket or count. Empty buckets are skipped.
 * @throws std::logic_error For inaccessible storage.
 */
Value FindBucket(Value buckets, Value count, Value index) {
    const auto first = Local(UInt(0)), last = Local(count);
    While(
        [&] { return first.Get() < last.Get(); },
        [&] {
            const auto lo = first.Get(), hi = last.Get();
            const auto middle = lo + ((hi - lo) >> UInt(1));
            const auto left   = index < ReadWord(buckets, middle * UInt(2));
            first.Set(Select(left, lo, middle + UInt(1)));
            last.Set(Select(left, middle, hi));
        });
    return first.Get();
}

/**
 * @brief Resolve one validated bucket without ever indexing a wrapped metadata offset.
 * @param view Array sharing the physical word allocation.
 * @param count Number of complete buckets.
 * @param bucket Candidate bucket after search or row selection.
 * @return Logical start, safe length and physical start in words.
 * @throws std::logic_error For inaccessible storage.
 */
std::tuple<Value, Value, Value> Bounds(const Fabric& view, Value count, Value bucket) {
    const auto zero = UInt(0), two = UInt(2);
    const auto descriptor = Select(bucket < count, bucket * two, zero);
    const auto begin      = ReadWord(view.buckets_, descriptor - two);
    const auto end        = ReadWord(view.buckets_, descriptor);
    const auto base       = ReadWord(view.buckets_, descriptor + UInt(1));
    const auto length     = end - begin;
    const auto capacity   = WordCount(view.data_);
    const auto valid =
        Select(base <= capacity, Select(length <= capacity - base, length, zero), zero);
    return {begin, Select(bucket < count, Select(begin <= end, valid, zero), zero), base};
}

}  // namespace

/**
 * @brief Encode disjoint or aliased segments in device order. Empty segments are preserved.
 * @param buckets Borrowed physical offsets and lengths in logical order.
 * @param capacity Number of words in the backing storage.
 * @return Pairs of exclusive logical end and physical start, shared by both Fabric layouts.
 * @throws std::invalid_argument For a segment outside storage or a 32-bit size overflow.
 */
std::vector<std::uint32_t> PackFabric(
    std::span<const FabricBucket> buckets,
    std::uint32_t                 capacity) {
    if (buckets.size() > UINT32_MAX / 2) {
        throw std::invalid_argument("Fabric bucket table is too large");
    }
    std::vector<std::uint32_t> words;
    words.reserve(buckets.size() * 2);
    std::uint32_t end = 0;
    for (const auto& bucket : buckets) {
        if (bucket.offset_ > capacity || bucket.count_ > capacity - bucket.offset_ ||
            bucket.count_ > UINT32_MAX - end) {
            throw std::invalid_argument("Fabric bucket exceeds storage or logical extent");
        }
        end += bucket.count_;
        words.push_back(end);
        words.push_back(bucket.offset_);
    }
    return words;
}

/**
 * @brief Record a one-dimensional segmented view without copying its backing storage.
 * @param data Immutable table or mutable atomic word buffer.
 * @param buckets Table or atomic buffer of PackFabric pairs, stable during access.
 * @param type Scalar interpretation of each word.
 * @return Scoped view for indexed loads, stores and atomic updates.
 * @throws std::logic_error For invalid storage, scope or element type.
 */
Value FabricArray(Value data, Value buckets, ScalarType type) {
    CheckBinding(data);
    CheckBinding(buckets);
    if (type != ScalarType::U32 && type != ScalarType::I32 && type != ScalarType::F32) {
        throw std::invalid_argument("Unsupported Fabric element type");
    }
    return Detail::Recording::Current().Keep(Fabric{data, buckets, type, false, {}, {}}, UInt(0));
}

/**
 * @brief Record a ragged array with one inner array per bucket.
 * @param data Immutable table or mutable atomic word buffer.
 * @param buckets Table or atomic buffer of PackFabric pairs, stable during access.
 * @param type Scalar interpretation of each word.
 * @return Scoped two-dimensional view supporting rows of independent lengths.
 * @throws std::logic_error For invalid storage, scope or element type.
 */
Value FabricRows(Value data, Value buckets, ScalarType type) {
    const auto flat  = FabricArray(data, buckets, type);
    auto&      graph = Detail::Recording::Current();
    auto       view  = graph.Recall<Fabric>(flat);
    view.rows_       = true;
    return graph.Keep(view, UInt(0));
}

/**
 * @brief Redirect the outer axis through device-resident indices.
 * @param array Unmapped Fabric array or ragged array.
 * @param indices Table or atomic buffer of nonnegative indices, stable during access.
 * @return Scoped alias with one outer element per index, including repeated indices.
 * @throws std::logic_error For invalid bindings, inner rows, repeated mapping or expired scope.
 */
Value IndexedFabricArray(Value array, Value indices) {
    auto& graph = Detail::Recording::Current();
    auto  view  = graph.Recall<Fabric>(array);
    if (view.indices_ || view.row_) {
        throw std::invalid_argument("Expected an unmapped outer Fabric array");
    }
    CheckBinding(indices);
    view.indices_ = indices;
    return graph.Keep(view, UInt(0));
}

namespace Detail {

/**
 * @brief Identify a Fabric handle before routing an array operation.
 * @param array Candidate handle.
 * @return True for segmented arrays and inner rows.
 * @throws std::logic_error Outside a recording.
 */
bool IsFabric(Value array) {
    return Recording::Current().Holds<Fabric>(array);
}

/**
 * @brief Identify a ragged outer array.
 * @param array Scoped Fabric handle.
 * @return True when one subscript yields another array.
 * @throws std::logic_error For an invalid handle.
 */
bool HasFabricRows(Value array) {
    return Recording::Current().Recall<Fabric>(array).rows_;
}

/**
 * @brief Create a scoped row alias, including an empty view for an invalid row.
 * @param array Ragged outer array.
 * @param index Integer row number.
 * @return Rank-one view of the selected bucket.
 * @throws std::logic_error For an invalid handle, rank or coordinate type.
 */
Value FabricRow(Value array, Value index) {
    auto& graph = Recording::Current();
    auto  view  = graph.Recall<Fabric>(array);
    if (!view.rows_) {
        throw std::invalid_argument("Expected a ragged Fabric array");
    }
    view.row_  = Redirect(view, Coordinate(index));
    view.rows_ = false;
    view.indices_.reset();
    return graph.Keep(view, UInt(0));
}

/**
 * @brief Read the leading extent or the length of an individual inner row.
 * @param array Scoped Fabric handle.
 * @return Number of accessible logical positions on the first axis.
 * @throws std::logic_error For an invalid handle.
 */
Value FabricSize(Value array) {
    const auto view = Recording::Current().Recall<Fabric>(array);
    if (view.indices_) {
        return WordCount(*view.indices_);
    }
    const auto count = BucketCount(view.buckets_);
    if (view.row_) {
        return std::get<1>(Bounds(view, count, *view.row_));
    }
    return view.rows_ ? count : ReadWord(view.buckets_, count * UInt(2) - UInt(2));
}

/**
 * @brief Check a root Fabric reduction without emitting a device address calculation.
 * @param array Mutable F32 segmented array or its indexed alias.
 * @param indices One matching integer coordinate for each logical axis.
 * @throws std::logic_error For an incompatible layout, read-only data or invalid operands.
 */
void CheckFabricAdjoint(Value array, std::span<const Value> indices) {
    const auto& graph = Recording::Current();
    const auto  view  = graph.Recall<Fabric>(array);
    if (view.row_ || view.type_ != ScalarType::F32 ||
        graph.Resolve(view.data_).op_ != Op::ATOMIC_BUFFER ||
        indices.size() != (view.rows_ ? 2u : 1u)) {
        throw std::invalid_argument("Expected a writable F32 Fabric view of matching rank");
    }
    const auto type = IntegerTypeOf(indices.front());
    if (view.rows_ && IntegerTypeOf(indices.back()) != type) {
        throw std::invalid_argument("Fabric index type mismatch");
    }
}

/**
 * @brief Share exactly one address rule across reads, writes and atomic operations.
 * @param array Scoped Fabric handle.
 * @param indices One integer per axis, with the same representation.
 * @return Data binding, guarded physical offset and declared scalar type.
 * @throws std::logic_error For an invalid handle, rank or coordinate type.
 */
std::tuple<Value, Value, ScalarType> FabricAddress(Value array, std::span<const Value> indices) {
    const auto view = Recording::Current().Recall<Fabric>(array);
    if (indices.size() != (view.rows_ ? 2u : 1u) ||
        (view.rows_ && IntegerTypeOf(indices[0]) != IntegerTypeOf(indices[1]))) {
        throw std::invalid_argument("Fabric index rank or type mismatch");
    }
    const auto count                 = BucketCount(view.buckets_);
    const auto index                 = Redirect(view, Coordinate(indices.front()));
    const auto bucket                = view.row_    ? *view.row_
                                       : view.rows_ ? index
                                                    : FindBucket(view.buckets_, count, index);
    const auto [begin, length, base] = Bounds(view, count, bucket);
    const auto local = view.rows_ ? Coordinate(indices.back()) : view.row_ ? index : index - begin;
    const auto miss  = UInt(UINT32_MAX);
    auto       address = Select(local < length, base + local, miss);
    if (!view.row_ && !view.rows_) {
        address = Select(begin <= index, address, miss);
    }
    return {view.data_, address, view.type_};
}

}  // namespace Detail
}  // namespace XOS::Parallix
