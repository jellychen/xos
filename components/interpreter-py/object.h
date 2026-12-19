/**
 * @file object.h
 * @brief Owns a Python object and supports typed attribute, item and callable access.
 */

#ifndef COMPONENTS_INTERPRETER_PY_OBJECT_H
#define COMPONENTS_INTERPRETER_PY_OBJECT_H

#include "lock.h"
#include "native-call.h"

namespace XOS::Python {

template <class T>
class Class;

class Interpreter;
class Error;

/**
 * @brief A pointer-sized strong reference obtained from an Interpreter or another Object.
 * @details Copies retain identity and can outlive the originating globals. Each operation
 *          acquires the Python lock. Do not move or assign a handle while another thread uses it.
 */
class Object final {
public:

    /**
     * @brief Retain a second reference to the same object.
     * @param other Live object to retain.
     * @throws std::logic_error If the input was moved from.
     */
    Object(const Object& other);

    /**
     * @brief Transfer the reference without entering Python.
     * @param other Handle left empty on return.
     */
    Object(Object&& other) noexcept : handle_(std::exchange(other.handle_, nullptr)) {
    }

    /**
     * @brief Replace the reference after safely retaining the new one.
     * @param other Live source object.
     * @return This handle.
     */
    Object& operator=(const Object& other);

    /**
     * @brief Transfer ownership and release the previous reference.
     * @param other Source handle.
     * @return This handle.
     */
    Object& operator=(Object&& other) noexcept;

    /**
     * @brief Return the reference to Python on the destroying thread.
     */
    ~Object();

    /**
     * @brief Create a Python value without executing source code.
     * @param value Native scalar, container or existing Python handle.
     * @return Owned object suitable for reuse in subsequent calls.
     * @throws std::exception If conversion fails.
     */
    template <class T>
    [[nodiscard]] static Object From(const T& value) {
        const Lock lock;
        return Object(Detail::Write(value));
    }

    /**
     * @brief Create a dictionary for mixed values or keyword arguments.
     * @return Owned empty dictionary.
     * @throws Error On allocation failure.
     */
    [[nodiscard]] static Object Dict() {
        const Lock lock;
        return Object(Detail::Dictionary());
    }

    /**
     * @brief Compare identity without invoking Python equality operators.
     * @param other Object whose identity is compared.
     * @return True if both handles reference the same live object.
     */
    [[nodiscard]] bool Is(const Object& other) const noexcept {
        return handle_ && handle_ == other.handle_;
    }

    /**
     * @brief Test for the Python null singleton.
     * @return True for None.
     */
    [[nodiscard]] bool IsNone() const noexcept {
        return Detail::IsNone(handle_);
    }

    /**
     * @brief Test whether this object supports the Python call protocol.
     * @return True for functions, classes and callable instances.
     */
    [[nodiscard]] bool IsCallable() const;

    /**
     * @brief Create a non-owning Python reference for captured back-references.
     * @return Callable reference whose zero-argument Call returns the target or None.
     * @throws Error If the target does not support weak references.
     */
    [[nodiscard]] Object Weak() const;

    /**
     * @brief Convert the retained object to an owned C++ value.
     * @return Checked host result.
     * @throws std::exception If the requested type is incompatible.
     */
    template <class T>
    [[nodiscard]] T As() const {
        const Lock lock;
        return Detail::Read<T>(Detail::Borrow(*this));
    }

    /**
     * @brief Read an attribute, including properties and bound methods.
     * @param name Borrowed UTF-8 attribute name.
     * @return Retained attribute or converted value.
     * @throws std::exception If lookup or conversion fails.
     */
    template <class T = Object>
    [[nodiscard]] T Get(std::string_view name) const {
        const Lock lock;
        return Result<T>(Attribute(name));
    }

    /**
     * @brief Set an attribute to converted host data.
     * @param name Borrowed UTF-8 attribute name.
     * @param value Input data or another object.
     * @return This receiver for chaining.
     * @throws std::exception If conversion or assignment fails.
     */
    template <class T>
    const Object& Set(std::string_view name, T&& value) const {
        const Lock lock;
        Assign(name, Detail::Write(std::forward<T>(value)));
        return *this;
    }

    /**
     * @brief Publish a callable or value as an attribute, typically on a native module.
     * @param name UTF-8 attribute name copied by Python.
     * @param value Host data or a callable with a concrete signature.
     * @return This receiver for chaining.
     * @throws std::exception If binding or assignment fails.
     */
    template <class T>
    const Object& Bind(std::string_view name, T&& value) const {
        const Lock lock;
        Assign(name, Detail::Bind(name, std::forward<T>(value)));
        return *this;
    }

    /**
     * @brief Bind a callback whose strong Python receiver is visible to cycle collection.
     * @param name Attribute name copied into the module.
     * @param receiver Object supplied as the callback's first argument.
     * @param function Native callback with a concrete signature.
     * @return This receiver for chaining.
     * @throws std::exception On conversion, registration or assignment failure.
     */
    template <Detail::Callable F>
    const Object& Bind(std::string_view name, const Object& receiver, F&& function) const {
        const Lock lock;
        auto       target = Detail::Bind(name, std::forward<F>(function));
        Assign(name, Detail::WithReceiver(target.Get(), Detail::Borrow(receiver)));
        return *this;
    }

    /**
     * @brief Publish a compile-time native target with a direct call adapter.
     * @param name UTF-8 attribute name copied by Python.
     * @return This receiver for chaining.
     * @throws std::exception If binding or assignment fails.
     */
    template <auto Function>
    const Object& Bind(std::string_view name) const {
        const Lock lock;
        Assign(name, Detail::Bind<Function>(name));
        return *this;
    }

    /**
     * @brief Publish a C++ class inside this module or package.
     * @tparam T Native class constructed in shared storage.
     * @tparam Args Positional constructor arguments.
     * @param name Class name within the module.
     * @return Class handle for registering methods, properties and existing objects.
     * @throws std::exception If the receiver has no module name or registration fails.
     */
    template <class T, class... Args>
        requires(sizeof...(Args) == 0 || std::constructible_from<T, Args...>)
    Class<T> BindClass(std::string_view name) const {
        const Lock lock;

        /*
         * Preserve the qualified Python name used in diagnostics and introspection.
         */
        Class<T> type(name, std::type_identity<void(Args...)>{});
        type.type_.Set("__module__", Get("__name__"));
        Set(name, type.type_);
        return type;
    }

    /**
     * @brief Read a subscript through the Python item protocol.
     * @param key Index or mapping key.
     * @return Retained element or converted value.
     * @throws std::exception If lookup or conversion fails.
     */
    template <class T = Object, class K>
    [[nodiscard]] T Item(const K& key) const {
        const Lock lock;
        return Result<T>(Lookup(Detail::Write(key).Get()));
    }

    /**
     * @brief Assign through the item protocol.
     * @param key Index or mapping key.
     * @param value Replacement value.
     * @return This receiver for chaining.
     * @throws std::exception If conversion or assignment fails.
     */
    template <class K, class V>
    const Object& SetItem(const K& key, const V& value) const {
        const Lock lock;
        Detail::SetItem(
            Detail::Borrow(*this), Detail::Write(key).Get(), Detail::Write(value).Get());
        return *this;
    }

    /**
     * @brief Call this function, class or callable instance.
     * @param args Positional inputs borrowed for the synchronous call.
     * @return Converted result, retained Object by default, or nothing for void.
     * @throws std::exception On conversion or Python failure.
     */
    template <class T = Object, class... Args>
    T Call(Args&&... args) const {
        if constexpr (Detail::NumericCall<T, Args...>) {
            return CallNumbers<T>(nullptr, args...);
        } else {
            const Lock lock;
            return CallValues<T>(std::forward<Args>(args)...);
        }
    }

    /**
     * @brief Call with positional parameters and Python keyword arguments.
     * @param positional Tuple of values or an existing Python tuple.
     * @param keywords Map of string keys or a Python dictionary.
     * @return Converted result, retained object or nothing for void.
     * @throws std::exception For invalid arguments or a failed call.
     */
    template <class T = Object, class P, class K>
    T CallWith(const P& positional, const K& keywords) const {
        const Lock lock;
        return Result<T>(
            InvokeWith(Detail::Write(positional).Get(), Detail::Write(keywords).Get()));
    }

    /**
     * @brief Call a cached target inside a batch without an additional lock operation.
     * @param lock Active lock on this thread, kept alive until the call returns.
     * @param args Positional inputs borrowed for the synchronous call.
     * @return Converted result or nothing for void.
     * @throws std::exception On conversion or Python failure.
     */
    template <class T = Object, class... Args>
#if __has_cpp_attribute(gnu::always_inline)
    [[gnu::always_inline]]
#endif
    T CallLocked(const Lock& lock, Args&&... args) const {
        if constexpr (Detail::NumericCall<T, Args...>) {
            return CallNumbers<T>(&lock, args...);
        } else {
            return CallValues<T>(std::forward<Args>(args)...);
        }
    }

    /**
     * @brief Resolve and call a method while keeping the converted arguments pinned.
     * @param name UTF-8 method name.
     * @param args Positional arguments excluding the implicit receiver.
     * @return Converted method result or nothing for void.
     * @throws std::exception On lookup, invocation or conversion failure.
     */
    template <class T = Object, class... Args>
    T CallMethod(std::string_view name, Args&&... args) const {
        using Stack = std::array<Detail::Handle, sizeof...(Args) + 1>;
        const Lock lock;
        return Result<T>(InvokeMethod(
            name,
            Stack{Detail::Borrow(*this), Detail::Write(std::forward<Args>(args)).Get()...}.data(),
            sizeof...(Args) + 1));
    }

private:

    friend class Interpreter;
    friend class Error;
    template <class T>
    friend class Class;
    template <class T>
    friend T              Detail::Read(Detail::Handle value);
    friend Detail::Handle Detail::Borrow(const Object& object);

    /**
     * @brief Adopt exactly one checked reference.
     * @param value Non-null reference transferred by the backend.
     */
    explicit Object(Detail::Owned value) noexcept : handle_(value.Take()) {
    }

    /**
     * @brief Keep scalar conversion, invocation and reference release in the same library.
     * @param lock Existing lock, or null to attach for this call.
     * @param args Scalar arguments passed by value.
     * @return Converted numeric result.
     * @throws std::exception On conversion or Python failure.
     */
    template <class T, class... Args>
    T CallNumbers(const Lock* lock, Args... args) const;

    /**
     * @brief Invoke the target while the calling thread holds a lock.
     * @param args Positional inputs borrowed until the result has been converted.
     * @return Converted result or nothing for void.
     * @throws std::exception On conversion or Python failure.
     */
    template <class T, class... Args>
#if __has_cpp_attribute(gnu::always_inline)
    [[gnu::always_inline]]
#endif
    T CallValues(Args&&... args) const {
        /*
         * Temporaries own each converted argument through the call. Reserve one scratch
         * slot for bound-method dispatch so the VM can prepend a receiver in place.
         */
        using Stack = std::array<Detail::Handle, sizeof...(Args) + 1>;
        return Result<T>(Invoke(
            Stack{nullptr, Detail::Write(std::forward<Args>(args)).Get()...}.data(),
            sizeof...(Args)));
    }

    /**
     * @brief Transfer a Python result or convert it under the existing lock.
     * @param value Owned result released after conversion.
     * @return Host result, retained object or nothing for void.
     * @throws std::exception On result conversion failure.
     */
    template <class T>
    static T Result(Detail::Owned value) {
        if constexpr (std::same_as<T, Object>) {
            return Object(std::move(value));
        } else if constexpr (!std::is_void_v<T>) {
            return Detail::Read<T>(value.Get());
        }
    }

    /**
     * @brief Resolve an attribute with the lock held.
     * @param name UTF-8 name.
     * @return New reference to the attribute.
     * @throws Error On lookup failure.
     */
    [[nodiscard]] Detail::Owned Attribute(std::string_view name) const;

    /**
     * @brief Assign an attribute with the lock held.
     * @param name UTF-8 name.
     * @param value Temporary value retained until assignment returns.
     * @throws Error On assignment failure.
     */
    void Assign(std::string_view name, Detail::Owned value) const;

    /**
     * @brief Resolve a subscript with the lock held.
     * @param key Borrowed Python key.
     * @return Owned item.
     * @throws Error On lookup failure.
     */
    [[nodiscard]] Detail::Owned Lookup(Detail::Handle key) const;

    /**
     * @brief Call the retained target with a stack argument array.
     * @param args Stack beginning with a scratch slot followed by borrowed arguments.
     * @param count Number of positional arguments.
     * @return Owned call result.
     * @throws Error On invocation failure.
     */
    [[nodiscard]] Detail::Owned Invoke(Detail::Handle* args, std::size_t count) const;

    /**
     * @brief Call with a validated argument tuple and keyword dictionary.
     * @param positional Borrowed tuple.
     * @param keywords Borrowed dictionary.
     * @return Owned call result.
     * @throws std::exception On invalid inputs or Python failure.
     */
    [[nodiscard]] Detail::Owned InvokeWith(Detail::Handle positional, Detail::Handle keywords)
        const;

    /**
     * @brief Call an attribute directly when supported by the backend.
     * @param name UTF-8 method name.
     * @param args Borrowed array starting with the receiver.
     * @param count Number of entries including the receiver.
     * @return Owned method result.
     * @throws Error On lookup or invocation failure.
     */
    [[nodiscard]] Detail::Owned
    InvokeMethod(std::string_view name, Detail::Handle* args, std::size_t count) const;

    /**
     * @brief Single owned reference, null only after a move.
     */
    Detail::Handle handle_;
};

}

#endif
