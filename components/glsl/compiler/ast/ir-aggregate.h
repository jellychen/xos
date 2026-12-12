/**
 * @file ir-aggregate.h
 * @brief Ordered SEQUENCE children represent blocks, functions, calls, constructors and parameter
 * lists.
 */

#ifndef GLSL_IR_AGGREGATE_H
#define GLSL_IR_AGGREGATE_H

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>
#include "ir-operator.h"
#include "ir-syntax-kind.h"
#include "ir-spirv.h"

namespace GLSL {

/**
 * @brief Ordered SEQUENCE children represent blocks, functions, calls, constructors and parameter
 * lists.
 *
 * @par GLSL examples
 * @code{.glsl}
 * float blend(float x, float y) {
 *     return mix(x, y, 0.5);
 * }
 * @endcode
 * The function is a FUNCTION_DEFINITION aggregate with a PARAMETER_LIST and a
 * COMPOUND_STATEMENT body. The mix call is a CALL aggregate that retains the callee and the
 * arguments in source order. A vector constructor such as vec2(x, y) uses a CONSTRUCTOR aggregate
 * while it remains an executable expression.
 */
class IrAggregate final : public IrOperator {
public:

    /**
     * @brief Source grammar production if this aggregate precedes semantic lowering.
     */
    IrSyntaxKind syntax_ = IrSyntaxKind::NONE;

    /**
     * @brief Concrete family tag used by IrNode::As.
     */
    static constexpr IrNodeKind KIND = IrNodeKind::AGGREGATE;

    /**
     * @brief Initializes a detached node with deterministic semantic defaults.
     * @param op Exact upstream operation retained without normalization.
     */
    explicit IrAggregate(IrOperatorKind op = IrOperatorKind::EOpNull) noexcept
        : IrOperator(KIND, op) {
    }

    /**
     * @brief Ordered parameter storage qualifiers, preserving in/out/inout distinctions.
     */
    std::vector<IrStorageQualifier> qualifier_ = {};

    /**
     * @brief Function, constructor or aggregate name, including mangling where applicable.
     */
    std::string name_ = {};

    /**
     * @brief Distinguishes user-defined function calls from built-in operations.
     */
    bool user_defined_ = false;

    /**
     * @brief Precise flag of the runtime initialization assignment represented by a declarator.
     */
    bool initializer_no_contraction_ = false;

    /**
     * @brief Sentinel outside the range of all built-in output operand positions.
     */
    static constexpr std::uint8_t NO_BUILTIN_OUTPUT = 255;

    /**
     * @brief Zero-based position of the writable result operand of a built-in call.
     */
    std::uint8_t builtin_output_argument_ = NO_BUILTIN_OUTPUT;

    /**
     * @brief Arena-owned declaration selected by overload resolution, if available.
     */
    const IrAggregate* resolved_function_ = nullptr;

    /**
     * @brief Optimization pragma captured for this aggregate.
     */
    bool optimize_ = true;

    /**
     * @brief Debug pragma captured for this aggregate.
     */
    bool debug_ = false;

    /**
     * @brief Optional owned pragma table; absence differs from an allocated empty table.
     */
    std::optional<std::map<std::string, std::string>> pragma_table_ = {};

    /**
     * @brief Explicit SPIR-V instruction metadata.
     */
    IrSpirvInstruction spirv_inst_ = {};

    /**
     * @brief Optional SPIR-V requirements and execution modes of the translation unit.
     */
    const IrSpirvModule* spirv_module_ = nullptr;

    /**
     * @brief Export/linkage classification.
     */
    IrLinkType link_type_ = IrLinkType::ELinkNone;

    /**
     * @brief Closing brace location for a block or function body.
     */
    IrSourceLocation end_location_ = {};
};

}  // namespace GLSL

#endif
