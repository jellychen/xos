/**
 * @file array-storage.cc
 * @brief Pack typed array elements into portable low-word-first device storage.
 */

#include "array-storage.h"

#include "float16-access.h"
#include "float64-access.h"
#include "integer-access.h"
#include "../ir/recording.h"

#include <stdexcept>

namespace XOS::Parallix::Detail {

namespace {

/**
 * @brief Map an integer storage format to its arithmetic representation.
 * @param type Declared scalar format.
 * @return Integer width and sign.
 * @throws std::invalid_argument For a noninteger format.
 */
IntegerType Arithmetic(ScalarType type) {
    switch (type) {
    case ScalarType::I8:  return IntegerType::I8;
    case ScalarType::U8:  return IntegerType::U8;
    case ScalarType::I16: return IntegerType::I16;
    case ScalarType::U16: return IntegerType::U16;
    case ScalarType::I32: return IntegerType::I32;
    case ScalarType::U32: return IntegerType::U32;
    case ScalarType::I64: return IntegerType::I64;
    case ScalarType::U64: return IntegerType::U64;
    default:              throw std::invalid_argument("Expected integer array storage");
    }
}

}  // namespace

/**
 * @brief Count words per element without relying on platform scalar sizes.
 * @param type Declared scalar format.
 * @return Two for a 64-bit scalar or one for a narrower scalar.
 * @throws std::invalid_argument For an unknown format.
 */
std::uint32_t ElementWords(ScalarType type) {
    switch (type) {
    case ScalarType::I64:
    case ScalarType::U64:
    case ScalarType::F64:  return 2;
    case ScalarType::F16:
    case ScalarType::BF16:
    case ScalarType::F32:
    case ScalarType::I8:
    case ScalarType::U8:
    case ScalarType::I16:
    case ScalarType::U16:
    case ScalarType::I32:
    case ScalarType::U32:  return 1;
    }
    throw std::invalid_argument("Unknown array element type");
}

/**
 * @brief Compute the logical element count after checking the physical allocation.
 * @param shape Positive dimensions in row-major order.
 * @param type Element representation.
 * @return Number of scalar elements.
 * @throws std::invalid_argument For invalid rank, dimensions, type or word count.
 */
std::uint32_t ArrayElements(const ArrayShape& shape, ScalarType type) {
    if (shape.empty() || shape.size() > 4) {
        throw std::invalid_argument("Invalid array rank");
    }

    /*
     * The physical word count must also fit the unsigned address space.
     */
    const auto    limit = UINT32_MAX / ElementWords(type);
    std::uint32_t count = 1;
    for (const auto extent : shape) {
        if (extent < 1 || static_cast<std::uint32_t>(extent) > limit / count) {
            throw std::invalid_argument("Invalid fixed array extent");
        }
        count *= extent;
    }
    return count;
}

/**
 * @brief Enforce exact element types before storing values or comparing search keys.
 * @param value Scalar snapshot.
 * @param type Declared array type.
 * @throws std::logic_error For a type or scope mismatch.
 */
void CheckElement(Value value, ScalarType type) {
    /*
     * Never silently narrow another type just because it fits in the same word.
     */
    bool matches = false;
    switch (type) {
    case ScalarType::F16:  matches = IsBinary16(value); break;
    case ScalarType::BF16: matches = IsFloat16(value) && !IsBinary16(value); break;
    case ScalarType::F32:  matches = Recording::Current().Resolve(value).type_ == "f32"; break;
    case ScalarType::F64:  matches = IsFloat64(value); break;
    default:               matches = IntegerTypeOf(value) == Arithmetic(type); break;
    }
    if (!matches) {
        throw std::logic_error("Array element type mismatch");
    }
}

/**
 * @brief Interpret a checked scalar slot without a numeric conversion.
 * @param type Declared array type.
 * @param low First storage word.
 * @param high Most significant word, used only by wide elements.
 * @return Typed snapshot with the same payload.
 * @throws std::logic_error For invalid word types, format or scope.
 */
Value UnpackElement(ScalarType type, Value low, Value high) {
    switch (type) {
    case ScalarType::F16:  return AsFloat16(low);
    case ScalarType::BF16: return AsBFloat16(low);
    case ScalarType::F32:  return AsFloat(low);
    case ScalarType::F64:  return AsFloat64(low, high);
    case ScalarType::I64:
    case ScalarType::U64:  return Integer(Arithmetic(type), low, high);
    case ScalarType::U32:  return low;
    default:               return Integer(Arithmetic(type), low);
    }
}

/**
 * @brief Extract storage words for an already type-checked scalar snapshot.
 * @param type Declared array type.
 * @param value Matching scalar.
 * @return Low word first. The second handle is unused for a single-word element.
 * @throws std::logic_error For invalid scalar snapshots or format.
 */
std::array<Value, 2> PackElement(ScalarType type, Value value) {
    switch (type) {
    case ScalarType::F16:
    case ScalarType::BF16: return {Bits16(value), {}};
    case ScalarType::F32:  return {AsUInt(value), {}};
    case ScalarType::F64:  return Bits64(value);
    case ScalarType::I64:
    case ScalarType::U64:  return {LowWord(value), HighWord(value)};
    default:               return {LowWord(value), {}};
    }
}

}  // namespace XOS::Parallix::Detail
