/**
 * @file math.h
 * @brief Uniform scalar and vector math operations for the native graph compiler.
 */

#ifndef NXR_NERION_RENDER_SVM_NODES_MATH_H
#define NXR_NERION_RENDER_SVM_NODES_MATH_H

#include "inputs.h"

namespace XOS::Nerion::Detail {

/**
 * @brief Resolve all Math and Vector Math operations over uniform inputs.
 * @param inputs Socket values in dependency order.
 * @return Finite floating point or XYZ result for the selected operation.
 * @throws std::domain_error For varying inputs or nonfinite results.
 */
[[nodiscard]] Operand EvaluateMath(const Inputs& inputs);

}

#endif
