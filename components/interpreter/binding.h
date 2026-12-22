/**
 * @file binding.h
 * @brief Describes one data field or native function in a JavaScript object binding.
 */

#ifndef COMPONENTS_INTERPRETER_BINDING_H
#define COMPONENTS_INTERPRETER_BINDING_H

#include "native-call.h"

#include <variant>

namespace XOS::Interpreter {

namespace Detail {

class Runtime;

}  // namespace Detail

/**
 * @brief Owns a named value or function for an initializer-list call to Interpreter::Bind.
 */
class Binding final {
public:

    /**
     * @brief Prepare a JavaScript property that contains copied data.
     * @param name Property name copied into the binding.
     * @param value Host data copied into the binding.
     */
    Binding(std::string_view name, Value value)
        : name_(name), item_(std::in_place_type<Detail::NativeValue>, std::move(value)) {
    }

    /**
     * @brief Define an own property whose JavaScript value is undefined.
     * @param name Property name copied into the binding.
     * @param value Explicit undefined marker.
     */
    Binding(std::string_view name, Undefined value)
        : name_(name), item_(std::in_place_type<Detail::NativeValue>, value) {
    }

    /**
     * @brief Prepare a property referencing an existing JavaScript object in the same interpreter.
     * @param name Property name copied into the binding.
     * @param object Object whose identity the property will retain.
     */
    Binding(std::string_view name, const Object& object);

    /**
     * @brief Prepare a JS ArrayBuffer sharing the supplied storage.
     * @param name Property name copied into the binding.
     * @param buffer Shared storage retained until publication.
     */
    Binding(std::string_view name, ArrayBuffer buffer)
        : name_(name), item_(Detail::MakeNativeValue(std::move(buffer))) {
    }

    /**
     * @brief Prepare a property referencing an instance of a registered C++ class.
     * @param name Property name copied into the binding.
     * @param object Smart pointer supplying the instance. Move unique pointers.
     */
    template <Detail::NativePointer T>
    Binding(std::string_view name, T&& object)
        : name_(name), item_(Detail::MakeNativeValue(std::forward<T>(object))) {
    }

    /**
     * @brief Prepare a JavaScript property from typed C++ data.
     * @param name Property name copied into the binding.
     * @param value Optional, array, map or enum converted into owned data.
     */
    template <Detail::StructuredValue T>
    Binding(std::string_view name, const T& value) : Binding(name, ToValue(value)) {
    }

    /**
     * @brief Keep an owned array using the supplied storage until it is published.
     * @param name Property name copied into the binding.
     * @param value Prepared array whose elements can be moved.
     */
    template <std::same_as<std::vector<Value>> T>
    Binding(std::string_view name, T&& value) : Binding(name, ToValue(std::move(value))) {
    }

    /**
     * @brief Prepare a JavaScript property backed by a typed native function.
     * @param name Property name copied into the binding.
     * @param function Free function or callable with a concrete signature.
     */
    template <Detail::NativeCallable F>
    Binding(std::string_view name, F&& function)
        : name_(name), item_(Detail::AdaptFunction(std::forward<F>(function))) {
    }

private:

    /**
     * @brief Allows the runtime to publish the prepared item as a property.
     */
    friend class Detail::Runtime;

    /**
     * @brief Property name owned until publication.
     */
    std::string name_;

    /**
     * @brief Value copied into V8 or callable retained by the runtime.
     */
    std::variant<Detail::NativeValue, Detail::NativeFunction> item_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_BINDING_H
