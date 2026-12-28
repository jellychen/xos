/**
 * @file instruction.h
 * @brief Describe a frontend operation using graph-local references and owned data.
 */

#ifndef PARALLIX_CORE_IR_INSTRUCTION_H
#define PARALLIX_CORE_IR_INSTRUCTION_H

#include "node.h"
#include "../nodes/element.h"

#include <cstdint>
#include <optional>

namespace XOS::Parallix::IR {

/**
 * @brief Address an earlier operation by its zero-based insertion position.
 */
using Id = std::uint32_t;

/**
 * @brief Provide an operation before type inference, differentiation and optimization.
 */
struct Instruction {
    /**
     * @brief Frontend opcode. Internal lowering instructions are rejected.
     */
    Op op_;

    /**
     * @brief Ordered input references in the same instruction list.
     */
    std::vector<Id> inputs_{};

    /**
     * @brief Owned binding or operation name, empty for primitive expressions.
     */
    std::string name_{};

    /**
     * @brief Literal bits, raw atomic word count, indexed axis or component index.
     */
    std::uint32_t bits_ = 0;

    /**
     * @brief Request a checked component list for CALL. Zero denotes an effect.
     * An absent count retains the native single handle, including shaped values.
     */
    std::optional<std::uint32_t> results_{};

    /**
     * @brief Scalar encoding for shaped storage or an exact word conversion.
     */
    std::optional<ScalarType> element_{};

    /**
     * @brief Owned logical extents for a shaped allocation or view.
     */
    ArrayShape shape_{};
};

}  // namespace XOS::Parallix::IR

#endif
