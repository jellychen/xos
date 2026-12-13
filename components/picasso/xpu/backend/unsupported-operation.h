/**
 * @file unsupported-operation.h
 * @brief Explicit rejection of operations with no active hardware implementation.
 */

#ifndef XOS_PICASSO_XPU_BACKEND_UNSUPPORTED_OPERATION_H
#define XOS_PICASSO_XPU_BACKEND_UNSUPPORTED_OPERATION_H

#include <stdexcept>

namespace XOS::Picasso::Xpu {

/**
 * @brief Report an unsupported GPU operation before modifying its destination.
 * @details The canvas stays bound to its original device. No implicit transfer to a
 * software renderer occurs. Previously submitted operations keep their original order.
 */
class UnsupportedOperation final : public std::runtime_error {
public:

    /**
     * @brief Record the unsupported operation in the diagnostic.
     * @param reason Null-terminated description copied by the exception.
     */
    explicit UnsupportedOperation(const char* reason) : std::runtime_error(reason) {
    }
};

}

#endif
