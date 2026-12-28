/**
 * @file statements.h
 * @brief Expose shared statement traversal without device binding assumptions.
 */

#ifndef PARALLIX_CORE_IR_STATEMENTS_H
#define PARALLIX_CORE_IR_STATEMENTS_H

#include "../device.h"

#include "kernel.h"

namespace XOS::Parallix::Detail {

/**
 * @brief Supply scalar spellings from one backend. All strings are borrowed during emission.
 */
struct Syntax {
    /**
     * @brief Target for native atomic built-ins.
     */
    Backend backend_;

    /**
     * @brief Unsigned bit pattern to float conversion.
     */
    std::string_view bits_;

    /**
     * @brief Unsigned scalar type name.
     */
    std::string_view index_;

    /**
     * @brief Floating scalar type name.
     */
    std::string_view scalar_;

    /**
     * @brief Floating absolute function.
     */
    std::string_view absolute_;

    /**
     * @brief Floating minimum function.
     */
    std::string_view minimum_;

    /**
     * @brief Floating maximum function.
     */
    std::string_view maximum_;

    /**
     * @brief Use inferred let and var bindings and false-first select syntax.
     */
    bool inferred_ = false;

    /**
     * @brief Optional suffix for single-precision transcendental intrinsics.
     */
    std::string_view suffix_{};
};

/**
 * @brief Lower scalar expressions and ordered blocks to a target function body.
 * @param kernel Validated graph without extension operations.
 * @param syntax Target-owned type and intrinsic spelling.
 * @return Statements using the lane index, scalar parameters and numbered array slots.
 * @throws std::invalid_argument For an unlowered extension.
 */
[[nodiscard]] std::string EmitStatements(const Kernel& kernel, const Syntax& syntax);

}  // namespace XOS::Parallix::Detail

#endif
