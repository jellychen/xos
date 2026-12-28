/**
 * @file hash-grid.cc
 * @brief Record portable particle candidate iteration and spherical neighbor searches.
 */

#include "hash-grid.h"

#include "../hash-grid-layout.h"
#include "../ir/kernel.h"
#include "float16-access.h"
#include "float64-access.h"
#include "scalar.h"

#include <optional>

namespace XOS::Parallix {

namespace {

using namespace Detail::Grid;

/**
 * @brief Read the signed floor of a double without narrowing through float.
 * @param coordinate Scaled binary64 world coordinate.
 * @return Saturated two's complement cell. NaN maps to zero.
 * @throws std::logic_error For an invalid binary64 handle.
 */
Value DoubleCell(Value coordinate) {
    /*
     * For exponents 0 through 30 take the integer bits from the high
     * significand and, above 20, the leading bits of the low word.
     * Keep every dynamic shift defined even on a discarded select arm.
     */
    const auto [low, high] = Bits64(coordinate);
    const auto zero = UInt(0), one = UInt(1);
    const auto exponent    = (high >> UInt(20)) & UInt(2047);
    const auto top         = high & UInt(0xfffff);
    const auto significand = top | UInt(0x100000);
    const auto power       = (exponent - UInt(1023)) & UInt(31);
    const auto shortPart   = power <= UInt(20);
    const auto remove      = Select(shortPart, UInt(20) - power, zero);
    const auto take        = Select(shortPart, one, power - UInt(20));
    const auto whole       = Select(
        shortPart, significand >> remove, (significand << take) | (low >> (UInt(32) - take)));
    const auto fraction = Select(shortPart, (top & ((one << remove) - one)) | low, low << take);

    /*
     * Negative non-integral values round one cell below truncation.
     * Clamp before converting the two endpoints reserved by traversal.
     */
    const auto negative = UInt(0x80000000u) <= high;
    const auto normal  = Select(negative, zero - whole - Select(zero < fraction, one, zero), whole);
    const auto nonzero = (high & UInt(0x7fffffffu)) | low;
    const auto tiny    = Select(negative, Select(zero < nonzero, UInt(UINT32_MAX), zero), zero);
    const auto edge    = Select(negative, UInt(0x80000000u), UInt(0x7ffffffeu));
    const auto finite  = Select(negative, normal, Select(UInt(0x7ffffffeu) < whole, edge, whole));
    const auto result =
        Select(exponent < UInt(1023), tiny, Select(UInt(1053) < exponent, edge, finite));
    return Select(UInt(2047) <= exponent, Select(zero < (top | low), zero, result), result);
}

/**
 * @brief Convert a scaled position to a saturated signed cell encoded as a word.
 * @param coordinate Scaled floating coordinate.
 * @return Two's complement bits of the floored coordinate.
 * @throws std::logic_error For invalid graph types or scope.
 */
Value Cell(Value coordinate) {
    if (Detail::IsFloat64(coordinate)) {
        return DoubleCell(coordinate);
    }
    if (Detail::IsBinary16(coordinate)) {
        coordinate = Float(coordinate);
    }
    /*
     * Preserve the asymmetric signed bounds without converting a negative
     * floating value to an unsigned integer.
     */
    const auto value     = Floor(coordinate);
    const auto magnitude = ToUInt(Abs(value));
    const auto negative  = Select(UInt(0x80000000u) < magnitude, UInt(0x80000000u), magnitude);
    const auto positive  = Select(UInt(0x7ffffffeu) < magnitude, UInt(0x7ffffffeu), magnitude);
    return Select(value < 0.0f, UInt(0) - negative, positive);
}

/**
 * @brief Prepare bounded cell ranges and an initially empty candidate cursor.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param filter Optional group expression.
 * @return A query usable by HashGridQueryNext.
 * @throws std::logic_error For invalid graph types or scope.
 */
GridQuery Begin(Value table, const Vector3& center, Value radius, std::optional<Value> filter) {
    /*
     * Verify the size budget before trusting offsets or iteration counts.
     * Division by zero is defined as zero for unsigned graph expressions.
     */
    const auto       read   = [&](auto index) { return ReadWord(table, UInt(index)); };
    const auto       zero   = UInt(0);
    const auto       one    = UInt(1);
    const auto       words  = WordCount(table);
    const auto       ids    = read(kIds);
    const auto       count  = read(kSize);
    const bool       wide   = Detail::IsFloat64(radius);
    const bool       half   = Detail::IsBinary16(radius);
    const auto       kind   = wide ? ScalarType::F64 : half ? ScalarType::F16 : ScalarType::F32;
    const auto       magic  = wide ? kDoubleMagic : half ? kHalfMagic : kMagic;
    const auto       stride = wide ? kDoubleStride : kStride;
    const auto       header = wide ? kDoubleCells : kCells;
    const auto       scale  = wide   ? AsFloat64(read(kScale), read(kScaleHigh))
                              : half ? AsFloat16(read(kScale))
                                     : AsFloat(read(kScale));
    const std::array dims{read(kDimX), read(kDimY), read(kDimZ)};
    const auto       cells = dims[0] * dims[1] * dims[2];
    auto             valid = Select((read(0) ^ UInt(magic)) <= zero, one, zero);
    valid                  = Select(ids <= words, valid, zero);
    valid                  = Select(count <= (words - ids) / UInt(stride + 1), valid, zero);
    valid                  = Select(UInt(header + 1) <= ids, valid, zero);
    valid = Select(dims[2] <= (ids - UInt(header + 1)) / dims[0] / dims[1], valid, zero);
    valid = Select(((cells + UInt(header + 1)) ^ ids) <= zero, valid, zero);
    valid = Select(zero < count, valid, zero);
    valid = Select(Detail::FloatLike(radius, 0) <= radius, valid, zero);

    /*
     * Convert each negative start into a Euclidean remainder. The signed
     * end minus start fits in one unsigned word even across the origin.
     */
    const std::array     coordinates{center.x_, center.y_, center.z_};
    std::array<Value, 3> start{}, extent{};
    for (std::size_t axis = 0; axis < 3; ++axis) {
        const auto dim       = dims[axis];
        const auto first     = Cell((coordinates[axis] - radius) * scale);
        const auto last      = Cell((coordinates[axis] + radius) * scale);
        const auto remainder = (zero - first) % dim;
        start[axis]     = Select(first < UInt(0x80000000u), first % dim, (dim - remainder) % dim);
        const auto span = last - first;
        extent[axis]    = Select(span < dim, span + one, dim);
    }

    /*
     * Aliased cells are visited once, even for radii exceeding a full period.
     */
    const auto limit = extent[0] * extent[1] * extent[2] * valid;
    const auto mask  = filter ? Select(zero < read(kGrouped), UInt(0xffffffffu), zero) : zero;
    return {
        table,
        dims,
        start,
        extent,
        limit,
        count,
        ids,
        filter.value_or(zero),
        mask,
        Local(zero),
        Local(zero),
        Local(zero),
        kind,
        filter.has_value()};
}

/**
 * @brief Bound one unsigned group key within a sorted cell.
 * @param query Active group filter and record encoding.
 * @param first Start of the sorted interval.
 * @param last Exclusive end of the sorted interval.
 * @param upper Select the first strictly greater key, including for UINT32_MAX.
 * @return Absolute slot in the sorted ID array.
 * @throws std::logic_error For invalid graph operands or scope.
 */
Value GroupBound(const GridQuery& query, Value first, Value last, bool upper) {
    const auto lo = Local(first), hi = Local(last);
    const auto stride = UInt(query.type_ == ScalarType::F64 ? kDoubleStride : kStride);
    const auto base   = query.ids_ + query.count_ + stride - UInt(1);
    While(
        [&] { return lo.Get() < hi.Get(); },
        [&] {
            const auto low = lo.Get(), high = hi.Get();
            const auto mid   = low + ((high - low) >> UInt(1));
            const auto id    = ReadWord(query.table_, query.ids_ + mid);
            const auto label = ReadWord(query.table_, base + id * stride);
            const auto skip  = upper ? label <= query.group_ : label < query.group_;
            lo.Set(Select(skip, mid + UInt(1), low));
            hi.Set(Select(skip, high, mid));
        });
    return lo.Get();
}

/**
 * @brief Move to the next physical bucket in X-major traversal order.
 * @param query Active cursor with at least one unvisited bucket.
 * @throws std::logic_error For invalid graph types or scope.
 */
void Advance(const GridQuery& query) {
    /*
     * Unflatten the bounded logical cursor before wrapping the physical indices.
     */
    const auto  offset = query.bucket_.Get();
    const auto& dims   = query.dimensions_;
    const auto& extent = query.extent_;
    const auto  x      = (query.start_[0] + offset % extent[0]) % dims[0];
    const auto  row    = offset / extent[0];
    const auto  y      = (query.start_[1] + row % extent[1]) % dims[1];
    const auto  z      = (query.start_[2] + row / extent[1]) % dims[2];
    const auto  base   = UInt(query.type_ == ScalarType::F64 ? kDoubleCells : kCells) + x +
                         dims[0] * (y + dims[1] * z);
    const auto  end    = ReadWord(query.table_, base + UInt(1));
    query.cursor_.Set(ReadWord(query.table_, base));
    query.end_.Set(Select(end <= query.count_, end, UInt(0)));
    /*
     * Only search sorted keys for a grouped build. A later ungrouped
     * rebuild reuses the same program and ignores the supplied filter.
     */
    if (query.filtered_) {
        If(UInt(0) < query.mask_, [&] {
            const auto first = GroupBound(query, query.cursor_.Get(), query.end_.Get(), false);
            const auto last  = GroupBound(query, first, query.end_.Get(), true);
            query.cursor_.Set(first);
            query.end_.Set(last);
        });
    }
    query.bucket_.Set(offset + UInt(1));
}

/**
 * @brief Visit only points in the closed search sphere.
 * @param query Candidate cursor.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param visit Synchronous graph builder receiving each matching original ID, including self.
 * @throws std::logic_error For invalid graph types or scope.
 */
void Neighbors(
    const GridQuery&                  query,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit) {
    /*
     * A wrapping cell can contain distant points. Test positions in world space.
     */
    const auto id      = Local(UInt(0));
    const auto squared = radius * radius;
    While(
        [&] { return HashGridQueryNext(query, id); },
        [&] {
            const auto index = id.Get();
            const auto delta = HashGridPoint(query.table_, index, query.type_) - center;
            If(Dot(delta, delta) <= squared, [&] { visit(index); });
        });
}

}

/**
 * @brief Map a cell-sorted slot back to its input point.
 * @param table Packed HashGrid table.
 * @param sorted Unsigned sorted slot.
 * @return Original ID, or UINT32_MAX outside the grid.
 * @throws std::logic_error For invalid graph types or scope.
 */
Value HashGridPointId(Value table, Value sorted) {
    const auto ids = ReadWord(table, UInt(kIds));
    return Select(
        sorted < ReadWord(table, UInt(kSize)), ReadWord(table, ids + sorted), UInt(0xffffffffu));
}

/**
 * @brief Load an original position from a packed grid.
 * @param table Packed HashGrid table.
 * @param id Original unsigned point ID.
 * @return Position, or the zero vector for an invalid ID.
 * @throws std::logic_error For invalid graph types or scope.
 */
Vector3 HashGridPoint(Value table, Value id) {
    return HashGridPoint(table, id, ScalarType::F32);
}

/**
 * @brief Read one position at the requested grid precision.
 * @param table Packed grid matching the requested element type.
 * @param id Original unsigned point ID.
 * @param type F16, F32 or F64 point encoding.
 * @return Three typed coordinates, or zeros on a format mismatch or invalid ID.
 * @throws std::logic_error For unsupported types or an invalid graph.
 */
Vector3 HashGridPoint(Value table, Value id, ScalarType type) {
    /*
     * Positions follow the sorted permutation and retain original indexing.
     */
    const auto count = ReadWord(table, UInt(kSize));
    const bool wide = type == ScalarType::F64, half = type == ScalarType::F16;
    if (!wide && !half && type != ScalarType::F32) {
        throw std::invalid_argument("Expected a floating grid type");
    }
    const auto magic = wide ? kDoubleMagic : half ? kHalfMagic : kMagic;
    const auto base =
        ReadWord(table, UInt(kIds)) + count + id * UInt(wide ? kDoubleStride : kStride);
    const auto correct = (ReadWord(table, UInt(0)) ^ UInt(magic)) < UInt(1);
    const auto valid   = id < Select(correct, count, UInt(0));
    const auto word    = [&](unsigned offset) {
        return Select(valid, ReadWord(table, base + UInt(offset)), UInt(0));
    };
    const auto component = [&](unsigned offset) {
        if (wide) {
            return AsFloat64(word(2 * offset), word(2 * offset + 1));
        }
        return half ? AsFloat16(word(offset)) : AsFloat(word(offset));
    };
    return {component(0), component(1), component(2)};
}

/**
 * @brief Begin a cell candidate query without distance rejection.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @return A resumable lane-local cursor.
 * @throws std::logic_error For invalid graph types or scope.
 */
GridQuery HashGridQuery(Value table, const Vector3& center, Value radius) {
    return Begin(table, center, radius, std::nullopt);
}

/**
 * @brief Begin a cell candidate query without distance rejection.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param group Group ID as u32 bits. Ignored for an ungrouped grid.
 * @return A resumable lane-local cursor.
 * @throws std::logic_error For invalid graph types or scope.
 */
GridQuery HashGridQuery(Value table, const Vector3& center, Value radius, Value group) {
    return Begin(table, center, radius, group);
}

/**
 * @brief Advance the query to the next matching candidate.
 * @param query Lane-local cursor returned by HashGridQuery.
 * @param id Writable u32 local. Unchanged when exhausted.
 * @return Boolean graph value indicating whether an ID was written.
 * @throws std::logic_error For invalid graph types or scope.
 */
Value HashGridQueryNext(const GridQuery& query, Value id) {
    /*
     * A call either consumes a point or advances to a new bucket on each pass.
     * The local is reset for every call, including inside a graph loop condition.
     */
    const auto zero  = UInt(0);
    const auto one   = UInt(1);
    const auto found = Local(zero);
    While(
        [&] {
            const auto pending = Select(
                query.cursor_.Get() < query.end_.Get(),
                one,
                Select(query.bucket_.Get() < query.limit_, one, zero));
            return found.Get() < pending;
        },
        [&] {
            If(query.end_.Get() <= query.cursor_.Get(), [&] { Advance(query); });
            const auto slot = query.cursor_.Get();
            If(slot < query.end_.Get(), [&] {
                /*
                 * The bounded interval already satisfies the group filter.
                 * Consume a slot even if the stored point ID is invalid.
                 */
                const auto point = ReadWord(query.table_, query.ids_ + slot);
                query.cursor_.Set(slot + one);
                If(point < query.count_, [&] {
                    id.Set(point);
                    found.Set(one);
                });
            });
        });
    return zero < found.Get();
}

/**
 * @brief Visit original point IDs within the closed radius.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param visit Synchronous graph builder receiving each matching original ID, including self.
 * @throws std::logic_error For invalid graph types or scope.
 */
void HashGridNeighbors(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    const std::function<void(Value)>& visit) {
    Neighbors(HashGridQuery(table, center, radius), center, radius, visit);
}

/**
 * @brief Visit original point IDs within the closed radius.
 * @param table Packed HashGrid table.
 * @param center Query position.
 * @param radius Nonnegative radius of the same precision as the grid and query position.
 * @param group Group ID as u32 bits. Ignored for an ungrouped grid.
 * @param visit Synchronous graph builder receiving each matching original ID, including self.
 * @throws std::logic_error For invalid graph types or scope.
 */
void HashGridNeighbors(
    Value                             table,
    const Vector3&                    center,
    Value                             radius,
    Value                             group,
    const std::function<void(Value)>& visit) {
    Neighbors(HashGridQuery(table, center, radius, group), center, radius, visit);
}

}  // namespace XOS::Parallix
