/**
 * @file object-handle.h
 * @brief Tracks a persistent V8 object across C++ calls.
 */

#ifndef COMPONENTS_INTERPRETER_OBJECT_HANDLE_H
#define COMPONENTS_INTERPRETER_OBJECT_HANDLE_H

#if defined(XOS_INTERPRETER_HAS_QUICKJS) && XOS_INTERPRETER_HAS_QUICKJS
#include "quickjs/object-handle.h"
#else

#include <v8.h>

#include <memory>

namespace XOS::Interpreter::Detail {

class Runtime;

/**
 * @brief Keeps a V8 object reachable without extending the lifetime of its interpreter.
 */
class ObjectHandle final {
public:

    /**
     * @brief Pin an object in an entered isolate.
     * @param runtime Weak owner that resets this handle before disposing the isolate.
     * @param isolate Entered isolate that owns the object.
     * @param object V8 object retained by the persistent handle.
     */
    ObjectHandle(
        std::weak_ptr<Runtime> runtime,
        v8::Isolate*           isolate,
        v8::Local<v8::Object>  object);

    /**
     * @brief Remove the persistent handle while its isolate is alive.
     */
    ~ObjectHandle();

    /**
     * @brief Obtain the runtime for one synchronous call.
     * @return Shared runtime if the interpreter still exists.
     */
    [[nodiscard]] std::shared_ptr<Runtime> LockRuntime() const noexcept;

private:

    /**
     * @brief Allows the runtime to open and clear the persistent handle.
     */
    friend class Runtime;

    /**
     * @brief Interpreter runtime borrowed by handle operations.
     */
    std::weak_ptr<Runtime> runtime_;

    /**
     * @brief Persistent object reset before its isolate is disposed.
     */
    v8::Global<v8::Object> object_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // Engine backend

#endif  // COMPONENTS_INTERPRETER_OBJECT_HANDLE_H
