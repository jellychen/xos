/**
 * @file object-handle.cc
 * @brief Manages the lifetime of a JavaScript object retained by C++.
 */

#include "object-handle.h"

#include "runtime.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Retain one object in an active isolate.
 * @param runtime Weak owner of the isolate.
 * @param isolate Entered isolate.
 * @param object Object retained by the resulting handle.
 */
ObjectHandle::ObjectHandle(
    std::weak_ptr<Runtime> runtime,
    v8::Isolate*           isolate,
    v8::Local<v8::Object>  object)
    : runtime_(std::move(runtime)), object_(isolate, object) {
}

/**
 * @brief Clear this handle before leaving the live-handle registry.
 */
ObjectHandle::~ObjectHandle() {
    if (const auto runtime = LockRuntime()) {
        runtime->ReleaseHandle(*this);
    }
}

/**
 * @brief Borrow the runtime as a shared reference during an operation.
 * @return Shared runtime or an empty pointer after shutdown.
 */
std::shared_ptr<Runtime> ObjectHandle::LockRuntime() const noexcept {
    return runtime_.lock();
}

}  // namespace XOS::Interpreter::Detail
