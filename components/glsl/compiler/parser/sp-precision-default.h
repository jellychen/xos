/**
 * @file sp-precision-default.h
 * @brief Stores precision overrides and their scope restoration records.
 */

#ifndef GLSL_SP_PRECISION_DEFAULT_H
#define GLSL_SP_PRECISION_DEFAULT_H

#include "../ast/ir-semantic-kind.h"

namespace GLSL {

/**
 * @brief Links a sampler override or a scalar scope restoration record.
 */
struct ParserPrecisionDefault {
    /**
     * @brief Previous active override, or null at the bottom of the stack.
     */
    ParserPrecisionDefault* previous_;

    /**
     * @brief Sampler class or scalar precision slot governed by the declaration.
     */
    unsigned key_;

    /**
     * @brief Lexical scope in which the declaration was read.
     */
    unsigned scope_;

    /**
     * @brief Active sampler precision or the scalar value to restore when leaving a scope.
     */
    IrPrecisionQualifier precision_;
};

}

#endif
