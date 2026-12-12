/**
 * @file ir-constant.h
 * @brief Represents every upstream scalar constant and flattened composite array.
 */

#ifndef GLSL_IR_CONSTANT_H
#define GLSL_IR_CONSTANT_H

#include <cstddef>
#include <memory>
#include <string>
#include <variant>
#include <vector>
#include "ir-semantic-kind.h"

namespace GLSL {

/**
 * @brief Scalar storage alternatives in TConstUnion, using the upstream scalar widths.
 */
using IrConstantValue = std::variant<
    int,
    signed char,
    unsigned char,
    short,
    unsigned short,
    unsigned int,
    long long,
    unsigned long long,
    bool,
    double,
    const std::string*>;

/**
 * @brief A flattened scalar component. The payload fixes its tag, independently of node type.
 */
class IrConstant {
public:

    /**
     * @brief Initializes the signed int zero used for default upstream constant components.
     */
    IrConstant() noexcept = default;

    /**
     * @brief Initializes an EbtInt constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(int value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtInt8 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(signed char value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtUint8 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(unsigned char value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtInt16 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(short value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtUint16 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(unsigned short value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtUint constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(unsigned int value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtInt64 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(long long value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtUint64 constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(unsigned long long value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtBool constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(bool value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes an EbtDouble constant.
     * @param value Scalar payload in the corresponding upstream type.
     */
    explicit IrConstant(double value) noexcept : value_(value) {
    }

    /**
     * @brief Initializes a borrowed string constant.
     * @param value String storage that outlives all copies, or null.
     */
    explicit IrConstant(const std::string* value) noexcept : value_(value) {
    }

    /**
     * @brief Derives the exact TConstUnion tag from the active payload alternative.
     * @return Upstream basic type of the scalar component.
     */
    IrBasicType GetType() const noexcept {
        constexpr IrBasicType types[] = {
            IrBasicType::EbtInt,
            IrBasicType::EbtInt8,
            IrBasicType::EbtUint8,
            IrBasicType::EbtInt16,
            IrBasicType::EbtUint16,
            IrBasicType::EbtUint,
            IrBasicType::EbtInt64,
            IrBasicType::EbtUint64,
            IrBasicType::EbtBool,
            IrBasicType::EbtDouble,
            IrBasicType::EbtString,
        };
        static_assert(sizeof(types) / sizeof(types[0]) == std::variant_size_v<IrConstantValue>);
        return types[value_.index()];
    }

    /**
     * @brief Reads the active payload without allowing a separate tag or type to be assigned.
     * @return Scalar storage, valid for the lifetime of this component.
     */
    const IrConstantValue& GetValue() const noexcept {
        return value_;
    }

private:

    /**
     * @brief Active scalar payload. The variant's first alternative is the default signed int.
     */
    IrConstantValue value_ = {};
};

/**
 * @brief Flattened components with reference-sharing copy semantics, as in TConstUnionArray.
 *
 * An unallocated array and an allocated zero-element array are distinct. Copy and assignment
 * retain storage identity, so writes through a mutable copy are visible through its aliases.
 */
class IrConstantArray {
public:

    /**
     * @brief Initializes an unallocated array.
     */
    IrConstantArray() noexcept = default;

    /**
     * @brief Borrows a scalar stored in the owning AST arena without a heap control block.
     * @param value Scalar that outlives this handle and all its copies.
     */
    explicit IrConstantArray(IrConstant& value) noexcept : IrConstantArray(&value, 1) {
    }

    /**
     * @brief Borrows contiguous arena components without a separate control block.
     * @param values First component in a stable range.
     * @param size Number of components in that range.
     */
    IrConstantArray(IrConstant* values, std::size_t size) noexcept
        : borrowed_(values), borrowed_size_(size) {
    }

    /**
     * @brief Retains the same shared storage as an existing array handle.
     * @param source Array handle to copy.
     */
    IrConstantArray(const IrConstantArray& source) noexcept = default;

    /**
     * @brief Rebinds this handle to the same storage as the source.
     * @param source Array handle whose component storage is shared.
     * @return This handle after the assignment.
     */
    IrConstantArray& operator=(const IrConstantArray& source) noexcept = default;

    /**
     * @brief Allocates default int-zero components unless the size is zero.
     * @param size Number of scalar components.
     */
    explicit IrConstantArray(std::size_t size) {
        if (size != 0) {
            values_ = std::make_shared<std::vector<IrConstant>>(size);
        }
    }

    /**
     * @brief Allocates an independent array filled with copies of one component.
     * @param size Number of components, including zero for an allocated empty array.
     * @param value Component to repeat.
     */
    IrConstantArray(std::size_t size, const IrConstant& value)
        : values_(std::make_shared<std::vector<IrConstant>>(size, value)) {
    }

    /**
     * @brief Copies a range into independently allocated storage.
     * @param source Array providing the components.
     * @param start First component index. The requested range must be within source.
     * @param size Number of components, including zero for an allocated empty array.
     */
    IrConstantArray(const IrConstantArray& source, std::size_t start, std::size_t size)
        : IrConstantArray(size, IrConstant{}) {
        for (std::size_t index = 0; index < size; ++index) {
            (*values_)[index] = source[start + index];
        }
    }

    /**
     * @brief Returns the flattened component count.
     * @return Zero for either an unallocated or an allocated empty array.
     */
    std::size_t Size() const noexcept {
        return borrowed_ != nullptr ? borrowed_size_ : values_ != nullptr ? values_->size() : 0;
    }

    /**
     * @brief Distinguishes a null storage handle from allocated storage of any size.
     * @return True when there is no allocation.
     */
    bool IsUnallocated() const noexcept {
        return borrowed_ == nullptr && values_ == nullptr;
    }

    /**
     * @brief Reads a component by flattened position.
     * @param index Valid index below Size().
     * @return Borrowed immutable component.
     */
    const IrConstant& operator[](std::size_t index) const noexcept {
        return borrowed_ != nullptr ? borrowed_[index] : (*values_)[index];
    }

    /**
     * @brief Accesses a component through a mutable handle to shared storage.
     * @param index Valid index below Size().
     * @return Borrowed mutable component. Updates are visible to other handles.
     */
    IrConstant& operator[](std::size_t index) noexcept {
        return borrowed_ != nullptr ? borrowed_[index] : (*values_)[index];
    }

private:

    friend class IrArena;

    /**
     * @brief Shared component storage, or null for upstream's unallocated state.
     */
    std::shared_ptr<std::vector<IrConstant>> values_;

    /**
     * @brief Contiguous components in the owning AST arena, if supplied by the parser.
     */
    IrConstant* borrowed_ = nullptr;

    /**
     * @brief Number of arena-backed components.
     */
    std::size_t borrowed_size_ = 0;
};

}  // namespace GLSL

#endif
