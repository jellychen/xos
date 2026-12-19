/**
 * @file native-instance.h
 * @brief Describes the type-checked storage boundary for bound C++ classes.
 */

#ifndef COMPONENTS_INTERPRETER_PY_NATIVE_INSTANCE_H
#define COMPONENTS_INTERPRETER_PY_NATIVE_INSTANCE_H

#include "handle.h"

#include <typeinfo>

namespace XOS::Python::Detail {

/**
 * @brief Borrow one Python edge during a synchronous GC traversal.
 */
using Visitor = int (*)(Handle, void*);

/**
 * @brief Enumerate the Python references owned by a native instance without allocating.
 */
using Trace = int (*)(void*, Visitor, void*) noexcept;

/**
 * @brief Build a Python type whose constructor is a typed native function.
 * @param name Name copied into the new type.
 * @param constructor Native allocator receiving the class first, or null for host-only types.
 * @return Owned Python class.
 * @throws Error If type creation fails.
 */
[[nodiscard]] Owned NewClass(std::string_view name, Handle constructor);

/**
 * @brief Place an existing shared owner into a Python instance.
 * @param type Class derived from the native base.
 * @param tag Exact C++ type of the managed instance.
 * @param owner Non-null shared ownership moved into the wrapper.
 * @param trace Optional enumeration of strong C++ to Python references, null for leaf types.
 * @return Owned Python instance.
 * @throws std::exception For invalid types or allocation failure.
 */
[[nodiscard]] Owned
Wrap(Handle type, const std::type_info& tag, std::shared_ptr<void> owner, Trace trace);

/**
 * @brief Validate the wrapper layout and the original C++ type before accessing storage.
 * @param value Borrowed Python receiver.
 * @param tag Required C++ type.
 * @return Shared owner borrowed for the lifetime of the receiver.
 * @throws std::invalid_argument For a mismatched receiver.
 */
[[nodiscard]] const std::shared_ptr<void>& Instance(Handle value, const std::type_info& tag);

/**
 * @brief Bind a native function as an instance method.
 * @param function Borrowed native callable.
 * @return Owned descriptor.
 * @throws Error On allocation failure.
 */
[[nodiscard]] Owned Method(Handle function);

/**
 * @brief Keep a Python receiver in a GC-visible method reference.
 * @param function Native function taking the receiver as its first input.
 * @param receiver Python object retained by the method.
 * @return New bound method.
 * @throws Error On allocation failure.
 */
[[nodiscard]] Owned WithReceiver(Handle function, Handle receiver);

/**
 * @brief Bind a getter and an optional setter into a Python property.
 * @param getter Borrowed native reader.
 * @param setter Borrowed native writer, null for a read-only property.
 * @return Owned property.
 * @throws Error On descriptor creation failure.
 */
[[nodiscard]] Owned Property(Handle getter, Handle setter);

}

#endif
