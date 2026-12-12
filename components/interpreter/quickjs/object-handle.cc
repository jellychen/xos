/**
 * @file object-handle.cc
 * @brief Releases a persistent QuickJS handle while its context still exists.
 */

#include "object-handle.h"

#include "runtime.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Unregister the handle unless context shutdown already cleared the value.
 */
ObjectHandle::~ObjectHandle() {
    if (const auto runtime = LockRuntime()) {
        runtime->ReleaseHandle(*this);
    }
}

}  // namespace XOS::Interpreter::Detail
