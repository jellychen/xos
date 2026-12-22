/**
 * @file method-binding.h
 * @brief Binds C++ fields and member functions to JavaScript properties and methods.
 */

#ifndef COMPONENTS_INTERPRETER_METHOD_BINDING_H
#define COMPONENTS_INTERPRETER_METHOD_BINDING_H

#include "native-call.h"

namespace XOS::Interpreter {

template <class T>
class Class;

/**
 * @brief Describes one named field or method in a list passed to Bind or BindClass.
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

    /**
     * @brief Expose a computed read-only property.
     * @param name JavaScript property name.
     * @param getter Native getter invoked for every property read.
     * @param readOnly Null marker distinguishing a getter from an ordinary method.
     */
    template <class R>
    MethodBinding(std::string_view name, R (T::*getter)() const, std::nullptr_t readOnly)
        : MethodBinding(name, getter) {
        static_cast<void>(readOnly);
        method_.setter_.emplace();
    }

    /**
     * @brief Bind a computed property with normal argument validation on writes.
     * @param name JavaScript property name.
     * @param getter Native getter invoked on each read.
     * @param setter Native setter receiving the converted value.
     */
    template <class R, class A>
    MethodBinding(std::string_view name, R (T::*getter)() const, void (T::*setter)(A))
        : MethodBinding(name, getter) {
        method_.setter_ = MakeMethod<void, A>(name, setter).invoke_;
    }

    /**
     * @brief Expose a data member as a live property, read-only for const and borrowed fields.
     * @param name Nonempty JavaScript property name.
     * @param member Data member of the native receiver.
     * @throws std::invalid_argument If the name is empty or the member pointer is null.
     */
    template <class M>
        requires std::is_member_object_pointer_v<M T::*>
    MethodBinding(std::string_view name, M T::* member) : method_(MakeProperty(name, member)) {
    }

private:

    /**
     * @brief Allows the class descriptor to collect the native methods.
     */
    friend class Class<T>;

    /**
     * @brief Exclude borrowed callback views and output-only values from writable fields.
     * @tparam M Data member type, possibly wrapped in one or more optionals.
     * @return True if a setter can retain the converted argument after the call.
     */
    template <class M>
    static consteval bool CanStoreArgument() {
        if constexpr (Detail::OptionalValue<M>) {
            return CanStoreArgument<typename M::value_type>();
        } else {
            return !std::is_pointer_v<M> && !std::same_as<M, std::string_view> &&
                   !Detail::ByteSpan<M> && !std::same_as<M, Undefined>;
        }
    }

    /**
     * @brief Build accessors that read and write the original instance on every access.
     * @param name JavaScript field name.
     * @param member Data member accessed while the runtime pins the receiver.
     * @return Owned getter and optional setter.
     * @throws std::invalid_argument If the name is empty or the member pointer is null.
     */
    template <class M>
    static Detail::NativeMethod MakeProperty(std::string_view name, M T::* member) {
        if (name.empty() || !member) {
            throw std::invalid_argument("native property needs a name and a member");
        }

        /**
         * @brief Read the field by reference and convert it while the instance is live.
         */
        Detail::NativeMethod property{
            std::string(name),
            [member](void* object, const Detail::NativeArguments&) {
                return Detail::MakeNativeValue<Detail::NativeResult>(
                    static_cast<T*>(object)->*member);
            },
            Detail::NativeMethod::Invoker{}};

        /*
         * A view into callback scratch memory cannot be stored on a long-lived receiver.
         * Finish strict conversion before changing the field.
         */
        if constexpr (std::is_assignable_v<M&, M> && CanStoreArgument<M>()) {
            property.setter_ = [member](void* object, const Detail::NativeArguments& arguments) {
                if (arguments.Size() != 1) {
                    throw std::invalid_argument("native property requires one value");
                }
                static_cast<T*>(object)->*member = Detail::ReadArgument<M>(arguments, 0);
                return Detail::NativeResult(Value{});
            };
        }
        return property;
    }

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
            std::string(name),
            [method](void* object, const Detail::NativeArguments& arguments) {
                return Detail::InvokeFunction<R, Args...>(
                    [object, method](auto&&... values) -> R {
                        return std::invoke(
                            method,
                            *static_cast<T*>(object),
                            std::forward<decltype(values)>(values)...);
                    },
                    arguments);
            },
            std::nullopt};
    }

    /**
     * @brief Invoker receiving a borrowed native instance and transferred arguments.
     */
    Detail::NativeMethod method_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_METHOD_BINDING_H
