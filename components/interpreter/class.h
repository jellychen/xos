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

namespace Detail {

/**
 * @brief Infer the native receiver from a value, shared pointer or unique pointer factory.
 * @tparam F Callable with a concrete signature.
 * @return Type tag for the instance exposed by the constructor.
 */
template <NativeCallable F>
consteval auto FactoryReceiver() {
    using Signature = decltype(std::function(std::declval<F>()));
    using Result    = std::remove_cvref_t<typename Signature::result_type>;
    if constexpr (requires { OwnNativeObject(std::declval<Result>()); }) {
        return std::type_identity<typename Result::element_type>{};
    } else {
        return std::type_identity<Result>{};
    }
}

/**
 * @brief Use the host's explicit receiver type or deduce it from the factory result.
 */
template <class T, class F>
using FactoryClass =
    std::conditional_t<std::is_void_v<T>, typename decltype(FactoryReceiver<F>())::type, T>;

}  // namespace Detail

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
     * @brief Create a descriptor with the selected fields and member functions.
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

    /**
     * @brief Register a data member as a live JavaScript property.
     * @param name Property name copied into the descriptor.
     * @param member Data member to expose. Const members are read-only.
     * @return This descriptor for chaining.
     * @throws std::invalid_argument If the name is empty, duplicated or the member is null.
     */
    template <class M>
        requires std::is_member_object_pointer_v<M T::*>
    Class& Property(std::string_view name, M T::* member) {
        return AddMethod(MethodBinding<T>(name, member).method_);
    }

private:

    /**
     * @brief Allow the interpreter to copy the selected constructor and methods.
     */
    friend class Interpreter;

    /**
     * @brief Store the concrete factory inside the constructor adapter.
     * @param factory Callable returning an instance or transferring ownership.
     * @param signature Deduced function type used only to select argument conversions.
     * @return This descriptor for chaining.
     * @throws std::invalid_argument If the factory is empty.
     */
    template <class F, class R, class... Args>
        requires(std::same_as<R, T> || std::is_convertible_v<R, std::shared_ptr<T>>)
    Class& UseFactory(F&& factory, std::type_identity<std::function<R(Args...)>> signature) {
        static_cast<void>(signature);
        using Callable = std::decay_t<F>;
        if constexpr (
            std::is_pointer_v<Callable> || std::same_as<Callable, std::function<R(Args...)>>) {
            if (!factory) {
                throw std::invalid_argument("native class factory is empty");
            }
        }

        /*
         * Use the original callable directly. Value results initialize the shared storage
         * in place and pointer results retain their original ownership and deleter.
         */
        constructor_ =
            [factory = std::forward<F>(factory)](const Detail::NativeArguments& arguments) mutable {
                return Detail::Invoke<Args...>(
                    [&factory](auto&&... values) {
                        /**
                         * @brief Forward the already converted arguments exactly once.
                         */
                        const auto create = [&]() -> R {
                            return std::invoke(factory, std::forward<decltype(values)>(values)...);
                        };
                        if constexpr (std::same_as<R, T>) {
                            return Detail::OwnNativeValue<T>(create);
                        } else {
                            return Detail::OwnNativeObject(std::shared_ptr<T>(create()));
                        }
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
