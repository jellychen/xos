/**
 * @file method-binding.h
 * @brief Converts named C++ member function pointers into JavaScript methods.
 */

#ifndef COMPONENTS_INTERPRETER_METHOD_BINDING_H
#define COMPONENTS_INTERPRETER_METHOD_BINDING_H

#include "native-call.h"

namespace XOS::Interpreter {

template <class T>
class Class;

/**
 * @brief Describes one named method in a list passed to Bind or BindClass.
 * @tparam T Native receiver type.
 */
template <class T>
class MethodBinding final {
public:

    /**
     * @brief Bind a non-const member function.
     * @param name JavaScript name copied into the binding.
     * @param method Pointer to a member function on the receiver.
     */
    template <class R, class... Args>
    MethodBinding(std::string_view name, R (T::*method)(Args...))
        : method_(MakeMethod<R, Args...>(name, method)) {
    }

    /**
     * @brief Bind a const member function.
     * @param name JavaScript name copied into the binding.
     * @param method Pointer to a const member function on the receiver.
     */
    template <class R, class... Args>
    MethodBinding(std::string_view name, R (T::*method)(Args...) const)
        : method_(MakeMethod<R, Args...>(name, method)) {
    }

private:

    /**
     * @brief Allows the class descriptor to collect the native methods.
     */
    friend class Class<T>;

    /**
     * @brief Create the invoker shared by native class and object bindings.
     * @param name Nonempty JavaScript property name.
     * @param method Non-null member function pointer.
     * @return Owned method descriptor.
     * @throws std::invalid_argument If the name is empty or the method is null.
     */
    template <class R, class... Args, class M>
    static Detail::NativeMethod MakeMethod(std::string_view name, M method) {
        if (name.empty() || !method) {
            throw std::invalid_argument("native method needs a name and a function");
        }
        return {
            std::string(name), [method](void* object, const Detail::NativeArguments& arguments) {
                return Detail::InvokeFunction<R, Args...>(
                    [object, method](auto&&... values) -> R {
                        return std::invoke(
                            method,
                            *static_cast<T*>(object),
                            std::forward<decltype(values)>(values)...);
                    },
                    arguments);
            }};
    }

    /**
     * @brief Invoker receiving a borrowed native instance and transferred arguments.
     */
    Detail::NativeMethod method_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_METHOD_BINDING_H
