/**
 * @file class.h
 * @brief Exposes constructors, member functions and live fields of a C++ class to Python.
 */

#ifndef COMPONENTS_INTERPRETER_PY_CLASS_H
#define COMPONENTS_INTERPRETER_PY_CLASS_H

#include "object.h"

#include <ranges>

namespace XOS::Python {

/**
 * @brief Retains the Python type created by Interpreter::BindClass.
 * @tparam T Concrete C++ receiver managed by shared ownership.
 * @details Register members before sharing the class with other callers. The class and its
 *          instances can outlive the original name in the interpreter's globals.
 */
template <class T>
class Class final {
public:

    /**
     * @brief Bind a const or mutable member function with its exact signature.
     * @tparam Member Member function pointer known at compile time.
     * @param name Python method name.
     * @return This class for chaining.
     * @throws std::exception If the name is invalid or registration fails.
     */
    template <auto Member>
        requires std::is_member_function_pointer_v<decltype(Member)>
    Class& Method(std::string_view name) {
        const Lock lock;
        type_.Assign(name, Detail::Method(BindMember<Member>(name).Get()));
        return *this;
    }

    /**
     * @brief Expose a computed value, optionally routing assignments through a native setter.
     * @tparam Getter Non-void method taking no arguments.
     * @tparam Setter Single-argument method, omitted for read-only access.
     * @param name Python property name.
     * @return This class for chaining.
     * @throws std::exception If registration fails.
     */
    template <auto Getter, auto Setter = nullptr>
        requires std::is_member_function_pointer_v<decltype(Getter)> &&
                 std::invocable<decltype(Getter), T&>
    Class& Property(std::string_view name) {
        static_assert(!std::is_void_v<std::invoke_result_t<decltype(Getter), T&>>);
        const Lock    lock;
        auto          getter = BindMember<Getter>(name);
        Detail::Owned setter;
        if constexpr (Setter != nullptr) {
            static_assert(std::is_member_function_pointer_v<decltype(Setter)>);
            static_assert(
                []<class R, class... Args>(std::type_identity<R(Args...)>) {
                    return sizeof...(Args) == 1;
                }(decltype(Detail::Signature(Setter)){}),
                "a property setter takes one argument");
            setter = BindMember<Setter>(name);
        }
        type_.Assign(name, Detail::Property(getter.Get(), setter.Get()));
        return *this;
    }

    /**
     * @brief Bind a data member as a live property. Const fields and borrowed views are read-only.
     * @tparam Member Member object pointer known at compile time.
     * @param name Python attribute name.
     * @return This class for chaining.
     * @throws std::exception If registration fails.
     */
    template <auto Member>
        requires std::is_member_object_pointer_v<decltype(Member)>
    Class& Property(std::string_view name) {
        using Field = std::remove_reference_t<decltype(std::declval<T&>().*Member)>;
        static_assert(Member != nullptr);
        const Lock lock;

        /*
         * View fields cannot retain a temporary Python argument. Expose those fields
         * only for reading, just like const C++ members.
         */
        constexpr auto kRead = [](std::reference_wrapper<T> self) -> const Field& {
            return self.get().*Member;
        };
        auto          getter = Detail::Bind<kRead>(name);
        Detail::Owned setter;
        if constexpr (
            !std::is_const_v<Field> && !std::is_pointer_v<Field> &&
            !std::same_as<Field, std::string_view> && !std::ranges::view<Field>) {
            constexpr auto kWrite = [](std::reference_wrapper<T> self, Field value) {
                self.get().*Member = std::move(value);
            };
            setter = Detail::Bind<kWrite>(name);
        }
        type_.Assign(name, Detail::Property(getter.Get(), setter.Get()));
        return *this;
    }

    /**
     * @brief Publish a free or static member function without an implicit receiver.
     * @tparam Function Function pointer or captureless lambda.
     * @param name Python function name.
     * @return This class for chaining.
     * @throws std::exception If registration fails.
     */
    template <auto Function>
    Class& StaticMethod(std::string_view name) {
        type_.Bind<Function>(name);
        return *this;
    }

    /**
     * @brief Wrap an existing native instance without copying the C++ object.
     * @param instance Shared ownership, or null to produce None.
     * @return Python handle. Reuse this handle to preserve Python identity.
     * @throws Error If allocation fails.
     */
    [[nodiscard]] Object Wrap(std::shared_ptr<T> instance) const {
        const Lock lock;
        return WrapInstance(type_, std::move(instance));
    }

private:

    friend class Interpreter;
    friend class Object;

    /**
     * @brief Bind a checked receiver without incrementing the native shared count per call.
     * @param name Python attribute name used for diagnostics.
     * @return Callable expecting the instance before the explicit method arguments.
     * @throws std::exception For an invalid name or registration failure.
     */
    template <auto Member>
    [[nodiscard]] static Detail::Owned BindMember(std::string_view name) {
        static_assert(Member != nullptr);
        return [name]<class R, class... Args>(std::type_identity<R(Args...)>) {
            /*
             * The Python descriptor pins the receiver until the return value is encoded.
             */
            constexpr auto kInvoke = [](std::reference_wrapper<T> self, Args... args) -> R {
                return std::invoke(Member, self.get(), std::forward<Args>(args)...);
            };
            return Detail::Bind<kInvoke>(name);
        }(decltype(Detail::Signature(Member)){});
    }

    /**
     * @brief Select the constructor argument types when creating a class.
     * @param name Python class name.
     * @param signature Constructor arguments in Python order.
     * @throws std::exception If type creation fails.
     */
    template <class... Args>
    Class(std::string_view name, std::type_identity<void(Args...)> signature)
        : type_(Create<Args...>(name)) {
        static_cast<void>(signature);
    }

    /**
     * @brief Publish a typed constructor only when the host selected a valid signature.
     * @param name Python type name.
     * @return Owned type, usable through Wrap even for host-only types.
     * @throws std::exception If class creation fails.
     */
    template <class... Args>
    [[nodiscard]] static Detail::Owned Create(std::string_view name) {
        if constexpr (std::constructible_from<T, Args...>) {
            /*
             * A Python subclass can request its own type as the first argument.
             */
            constexpr auto kNew = [](const Object& type, Args... args) {
                return WrapInstance(type, std::make_shared<T>(std::forward<Args>(args)...));
            };
            return Detail::NewClass(name, Detail::Bind<kNew>("__new__").Get());
        } else {
            return Detail::NewClass(name, nullptr);
        }
    }

    /**
     * @brief Create a checked wrapper under the existing lock.
     * @param type Python class requested by the host or __new__.
     * @param instance Owner transferred to the wrapper, or null for None.
     * @return Retained Python reference.
     * @throws std::exception On a foreign type or allocation failure.
     */
    [[nodiscard]] static Object WrapInstance(const Object& type, std::shared_ptr<T> instance) {
        if (!instance) {
            return Object(Detail::None());
        }

        /*
         * A host can expose its owned Object fields by returning std::tie(...) from
         * TraceReferences(). Ordinary native values need no identity lookup or visitor.
         */
        Detail::Trace trace = nullptr;
        if constexpr (requires(T& receiver) { receiver.TraceReferences(); }) {
            static_assert(
                noexcept(instance->TraceReferences()),
                "TraceReferences must not throw during garbage collection");
            trace = Trace;
        }
        return Object(Detail::Wrap(Detail::Borrow(type), typeid(T), std::move(instance), trace));
    }

    /**
     * @brief Enumerate native-to-Python edges using a tuple of references, without copies.
     * @param instance Native receiver pinned by its Python wrapper.
     * @param visit Visitor called once per nonempty strong reference.
     * @param context Opaque collector context.
     * @return First nonzero visitor result, or zero after visiting all references.
     */
    static int Trace(void* instance, Detail::Visitor visit, void* context) noexcept {
        return [visit, context]<class... Fields>(std::tuple<Fields...> fields) {
            static_assert(
                (std::is_lvalue_reference_v<Fields> && ...),
                "return std::tie(...) from TraceReferences");

            /*
             * Stop immediately if the collector asks to abort the traversal.
             */
            int result = 0;
            std::apply(
                [&](const auto&... values) {
                    ((result = result ? result : Visit(values, visit, context)), ...);
                },
                fields);
            return result;
        }(static_cast<T*>(instance)->TraceReferences());
    }

    /**
     * @brief Report a strong Python reference without entering the runtime again.
     * @param value Field of the native receiver.
     * @param visit Collector visitor.
     * @param context Opaque collector context.
     * @return Visitor result, or zero for a moved-from handle.
     */
    static int Visit(const Object& value, Detail::Visitor visit, void* context) noexcept {
        return value.handle_ ? visit(value.handle_, context) : 0;
    }

    /**
     * @brief Report an optional reference only while it contains a handle.
     * @param value Optional native field.
     * @param visit Collector visitor.
     * @param context Opaque collector context.
     * @return Visitor result, or zero for an empty field.
     */
    static int
    Visit(const std::optional<Object>& value, Detail::Visitor visit, void* context) noexcept {
        return value ? Visit(*value, visit, context) : 0;
    }

    /**
     * @brief Retained type independent of subsequent assignments to the global name.
     */
    Object type_;
};

}

#endif
