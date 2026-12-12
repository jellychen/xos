/**
 * @file ir-value-type.h
 * @brief Compares value type identity independently of storage and precision.
 */

#ifndef GLSL_IR_VALUE_TYPE_H
#define GLSL_IR_VALUE_TYPE_H

namespace GLSL {

struct IrType;

/**
 * @brief Finds opaque handles nested inside aggregate uniform types.
 * @param type Resource or ordinary data type.
 * @return True if at least one member requires an opaque resource binding.
 */
bool IrContainsResource(const IrType& type) noexcept;

/**
 * @brief Checks nominal value type identity within one translation unit.
 * @param argument First value type.
 * @param parameter Second value type.
 * @return True when the shapes, array dimensions and referred types match.
 */
bool IrSameValueType(const IrType& argument, const IrType& parameter) noexcept;

/**
 * @brief Checks the underlying shape and type parameters through the AST type payload.
 * @param argument First type.
 * @param parameter Second type.
 * @return True when the element types match, excluding array dimensions, structure and
 * reference identities.
 */
bool IrSameValueElement(const IrType& argument, const IrType& parameter) noexcept;

}

#endif
