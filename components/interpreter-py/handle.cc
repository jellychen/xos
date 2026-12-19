/**
 * @file handle.cc
 * @brief Keeps reference counting and opaque object access in the compiled backend.
 */

#include "handle.h"

#include "object.h"

#include <Python.h>

#include <stdexcept>

namespace XOS::Python::Detail {

/**
 * @brief Return a temporary reference to the interpreter under the caller's lock.
 * @param value Non-null owned reference.
 */
void Owned::Drop(Handle value) noexcept {
    Py_DECREF(value);
}

/**
 * @brief Acquire another reference under the caller's lock.
 * @param value Borrowed non-null object.
 * @return Strong reference to the same object.
 */
Owned Retain(Handle value) noexcept {
    Py_INCREF(value);
    return Owned(value);
}

/**
 * @brief Reject empty handles before passing their contents to the backend.
 * @param object Handle retained by the caller.
 * @return Borrowed pointer to the live object.
 * @throws std::logic_error If the owner has been moved from.
 */
Handle Borrow(const Object& object) {
    if (!object.handle_) {
        throw std::logic_error("Python object has been moved from");
    }
    return object.handle_;
}

}
