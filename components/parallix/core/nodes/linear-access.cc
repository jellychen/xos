/**
 * @file linear-access.cc
 * @brief Store checked, immutable aggregates only for the lifetime of a recording.
 */

#include "linear-access.h"

#include "float16-access.h"
#include "float64-access.h"
#include "index.h"
#include "integer-access.h"
#include "linear.h"
#include "../ir/recording.h"

#include <algorithm>
#include <stdexcept>
#include <utility>

namespace XOS::Parallix::Detail {

/**
 * @brief Check each dimension before multiplying a static shape.
 * @param rows Positive row count.
 * @param columns Positive column count.
 * @return Validated number of scalar handles.
 * @throws std::invalid_argument For an empty dimension.
 * @throws std::length_error If the recorder would expand an oversized aggregate.
 */
std::size_t LinearCount(std::size_t rows, std::size_t columns) {
    /*
     * These values are unrolled into scalar IR. Keep accidental dynamic
     * allocation sizes out of the recorder before reserving any storage.
     */
    constexpr std::size_t kMaxComponents = 65536;
    if (!rows || !columns) {
        throw std::invalid_argument("Expected nonempty linear dimensions");
    }
    if (rows > kMaxComponents / columns) {
        throw std::length_error("A linear value may contain at most 65536 scalar nodes");
    }
    return rows * columns;
}

/**
 * @brief Detect a shaped aggregate without copying any of its components.
 * @param value Candidate graph handle.
 * @return True if the current recording owns a linear handle at this index.
 * @throws std::logic_error Outside of graph recording.
 */
bool IsLinear(Value value) {
    return Recording::Current().Holds<LinearRef>(value);
}

/**
 * @brief Recover immutable component storage with a fresh scope check.
 * @param value Opaque linear handle.
 * @return Shared, read-only recording data.
 * @throws std::logic_error For an expired or mismatched handle.
 */
LinearRef ReadLinear(Value value) {
    return Recording::Current().Recall<LinearRef>(value);
}

/**
 * @brief Validate every scalar before publishing a scoped aggregate.
 * @param rows Vector length or matrix row count.
 * @param columns Matrix width, zero for vectors.
 * @param elements Component handles transferred into the recording.
 * @param kind Algebraic interpretation of the components.
 * @return Handle with the scope of the construction site.
 * @throws std::logic_error For an invalid shape, type or component lifetime.
 */
Value PackLinear(
    std::size_t          rows,
    std::size_t          columns,
    std::vector<Value>&& elements,
    LinearKind           kind) {
    if ((kind == LinearKind::QUATERNION && (columns || rows != 4)) ||
        (kind == LinearKind::TRANSFORM && (columns || rows != 7))) {
        throw std::invalid_argument("Rigid value has an invalid component layout");
    }
    auto& recording = Recording::Current();
    if (elements.size() != LinearCount(rows, columns ? columns : 1)) {
        throw std::invalid_argument("Linear component count does not match the shape");
    }
    /*
     * Plain vectors and matrices retain the signedness and exact width
     * of each integer component. Rigid types require floating components,
     * including when all elements are backed by integer storage words.
     */
    if (kind == LinearKind::PLAIN && IsInteger(elements.front())) {
        const auto type = IntegerTypeOf(elements.front());
        for (auto element : elements) {
            if (IntegerTypeOf(element) != type) {
                throw std::invalid_argument("Linear components must have one integer type");
            }
        }
    } else if (IsFloat64(elements.front())) {
        for (auto element : elements) {
            (void)Bits64(element);
        }
    } else if (IsBinary16(elements.front())) {
        for (auto element : elements) {
            CheckFloat16(elements.front(), element);
        }
    } else {
        for (auto element : elements) {
            if (recording.Resolve(element).type_ != "f32") {
                throw std::invalid_argument("Expected homogeneous f32 components");
            }
        }
    }

    /*
     * A matrix assembled in a branch must not escape even if every input
     * came from the parent. Anchor the handle at its construction site.
     */
    const auto data =
        std::make_shared<const Linear>(Linear{rows, columns, std::move(elements), kind});
    return recording.Keep(data, UInt(0));
}

/**
 * @brief Lower lane-dependent indexing to a bounded selection tree.
 * @param value Vector or matrix.
 * @param index Scalar u32 node.
 * @return Scalar component or vector row. Invalid dynamic indices select zero.
 * @throws std::logic_error For a bad index type or inaccessible aggregate.
 */
Value LinearIndex(Value value, Value index) {
    const auto  shape = ReadLinear(value);
    const auto& node  = Recording::Current().Resolve(index);
    if (node.type_ != "u32") {
        throw std::invalid_argument("Dynamic linear index must be u32");
    }
    if (node.op_ == Op::UINT && node.data_ < shape->rows_) {
        return value[node.data_];
    }
    const auto width = shape->columns_ ? shape->columns_ : 1;
    const auto first = shape->elements_.front();
    const auto zero  = IsInteger(first) ? IntegerLike(first, 0) : FloatLike(first, 0);
    if (Recording::Current().Resolve(index).op_ == Op::UINT) {
        return shape->columns_ ? Vec(width, zero) : zero;
    }

    /*
     * Share each row predicate across every returned column. Each select
     * carries the gradient only to its chosen source component.
     */
    std::vector<Value> result(width, zero);
    for (auto row = shape->rows_; row-- > 0;) {
        const auto take = index < UInt(static_cast<std::uint32_t>(row + 1));
        for (std::size_t j = 0; j < width; ++j) {
            result[j] = Select(take, shape->elements_[row * width + j], result[j]);
        }
    }
    return shape->columns_ ? PackLinear(width, 0, std::move(result)) : result[0];
}

}  // namespace XOS::Parallix::Detail
