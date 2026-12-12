/**
 * @file host-failure.h
 * @brief Retains a failed host translation until its diagnostic is published.
 */

#ifndef GLSL_CODEGEN_HOST_FAILURE_H
#define GLSL_CODEGEN_HOST_FAILURE_H

#include <string>

namespace GLSL {

class IrNode;

namespace HostDetail {

/**
 * @brief Carries an unsupported construct to the output transaction boundary.
 */
struct Failure {
    /**
     * @brief Offending node, or null when no source location is available.
     */
    const IrNode* node_;

    /**
     * @brief Explanation of the unsupported construct.
     */
    std::string message_;
};

}

}

#endif
