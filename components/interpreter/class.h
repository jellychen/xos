/**
 * @file class.h
 * @brief Describes the constructor and methods exposed for a native C++ type.
 */

#ifndef COMPONENTS_INTERPRETER_CLASS_H
#define COMPONENTS_INTERPRETER_CLASS_H

#include "method-binding.h"

#include <algorithm>
#include <initializer_list>
#include <vector>

namespace XOS::Interpreter {

/**
 * @brief Selects the C++ constructor and methods made available to JavaScript.
 * @tparam T C++ type held by shared ownership in the interpreter.
 * @details Build a descriptor with Constructor and Method, then pass it to an Interpreter.
 *          Existing objects can use the same descriptor without selecting a constructor.
 */
template <class T>
class Class final {
public:

    /**
     * @brief Start with an empty constructor and method list.
     */
    Class() = default;

    /**
     * @brief Create a descriptor with the selected member functions.
     * @param methods Descriptors copied into this class.
     */
    explicit Class(std::initializer_list<MethodBinding<T>> methods) {
        methods_.reserve(methods.size());
        for (const auto& method : methods) {
            AddMethod(method.method_);
        }
    }

    /**
     * @brief Select the C++ constructor exposed through JavaScript new.
     * @tparam Args Constructor parameter types in JavaScript argument order.
     * @return This descriptor for chaining.
     */
    template <class... Args>
    Class& Constructor() {
        constructor_ = [](const Detail::NativeArguments& arguments) {
            return Detail::Invoke<Args...>(
                [](auto&&... values) {
                    return Detail::OwnNewNativeObject(
                        std::make_shared<T>(std::forward<decltype(values)>(values)...));
                },
                arguments,
                std::index_sequence_for<Args...>{});
        };
        return *this;
    }

    /**
     * @brief Register a non-const member function.
     * @param name Borrowed JavaScript method name, copied into the descriptor.
     * @param method Member function to invoke on the native receiver.
     * @return This descriptor for chaining.
     */
    template <class R, class... Args>
    Class& Method(std::string_view name, R (T::*method)(Args...)) {
        return AddMethod(MethodBinding<T>(name, method).method_);
    }

    /**
     * @brief Register a const member function.
     * @param name Borrowed JavaScript method name, copied into the descriptor.
     * @param method Member function to invoke on the native receiver.
     * @return This descriptor for chaining.
     */
    template <class R, class... Args>
    Class& Method(std::string_view name, R (T::*method)(Args...) const) {
        return AddMethod(MethodBinding<T>(name, method).method_);
    }

private:

    /**
     * @brief Allow the interpreter to copy the selected constructor and methods.
     */
    friend class Interpreter;

    /**
     * @brief Select a typed host factory for JavaScript construction.
     * @param factory Callable transferring shared or unique ownership of a compatible instance.
     * @return This descriptor for chaining.
     * @throws std::invalid_argument If the factory is empty.
     */
    template <class R, class... Args>
        requires std::is_convertible_v<R, std::shared_ptr<T>>
    Class& UseFactory(std::function<R(Args...)>&& factory) {
        if (!factory) {
            throw std::invalid_argument("native class factory is empty");
        }
        constructor_ = [factory = std::move(factory)](const Detail::NativeArguments& arguments) {
            return Detail::Invoke<Args...>(
                [&factory](auto&&... values) {
                    return Detail::OwnNativeObject(
                        std::shared_ptr<T>(factory(std::forward<decltype(values)>(values)...)));
                },
                arguments,
                std::index_sequence_for<Args...>{});
        };
        return *this;
    }

    /**
     * @brief Add a prepared method to the descriptor.
     * @param method Method whose JavaScript name must be unique.
     * @return This descriptor for chaining.
     * @throws std::invalid_argument If the JavaScript name is already used.
     */
    Class& AddMethod(Detail::NativeMethod method) {
        if (std::ranges::any_of(
                methods_, [&](const auto& entry) { return entry.name_ == method.name_; })) {
            throw std::invalid_argument("duplicate native method: " + method.name_);
        }
        methods_.push_back(std::move(method));
        return *this;
    }

    /**
     * @brief Constructor selected for JavaScript new, or empty for object-only descriptors.
     */
    Detail::NativeConstructor constructor_;

    /**
     * @brief Methods to publish on a prototype or an existing object's wrapper.
     */
    std::vector<Detail::NativeMethod> methods_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_CLASS_H
