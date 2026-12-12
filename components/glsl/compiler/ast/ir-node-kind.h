/**
 * @file ir-node-kind.h
 * @brief Tags the concrete glslang intermediate node families without RTTI.
 */

#ifndef GLSL_IR_NODE_KIND_H
#define GLSL_IR_NODE_KIND_H

namespace GLSL {

/**
 * @brief Concrete node family; operator semantics remain in IrOperatorKind.
 */
enum class IrNodeKind {
    /**
     * @brief Identifies an IrSymbol node.
     */
    SYMBOL,
    /**
     * @brief Identifies an IrConstantUnion node.
     */
    CONSTANT_UNION,
    /**
     * @brief Identifies an IrUnary node.
     */
    UNARY,
    /**
     * @brief Identifies an IrBinary node.
     */
    BINARY,
    /**
     * @brief Identifies an IrAggregate node.
     */
    AGGREGATE,
    /**
     * @brief Identifies an IrSelection node.
     */
    SELECTION,
    /**
     * @brief Identifies an IrSwitch node.
     */
    SWITCH,
    /**
     * @brief Identifies an IrLoop node.
     */
    LOOP,
    /**
     * @brief Identifies an IrBranch node.
     */
    BRANCH,
    /**
     * @brief Identifies an IrMethod node.
     */
    METHOD,
    /**
     * @brief Identifies a structural link to a shared node or an empty sequence slot.
     */
    CHILD_OCCURRENCE,
};

}  // namespace GLSL

#endif
