/**
 * @file object.h
 * @brief Provides access to an existing JavaScript object from C++.
 */

#ifndef COMPONENTS_INTERPRETER_OBJECT_H
#define COMPONENTS_INTERPRETER_OBJECT_H

#include "binding.h"

#include <array>
#include <initializer_list>

namespace XOS::Interpreter {

namespace Detail {

class ObjectHandle;
class Runtime;

}  // namespace Detail

/**
 * @brief References one JavaScript object by identity until its interpreter is destroyed.
 * @details Obtain an object from Interpreter::GetObject or Object::GetObject. Copies refer to the
 *          same object. Use and release handles on the interpreter's thread.
 */
class Object final {
public:

    /**
     * @brief Read a JavaScript property as owned data.
     * @param name Property name, including inherited properties.
     * @return Owned value, with undefined represented by null.
     */
    [[nodiscard]] Value Get(std::string_view name) const;

    /**
     * @brief Read a JavaScript property into a specified C++ type.
     * @tparam T Data type, Object, ArrayBuffer or a shared pointer to a registered class.
     * @param name Property name.
     * @return Converted result.
     */
    template <class T>
    [[nodiscard]] T Get(std::string_view name) const {
        if constexpr (std::same_as<T, Object>) {
            return GetPropertyObject(name);
        } else if constexpr (std::same_as<T, ArrayBuffer>) {
            return GetBuffer(name);
        } else if constexpr (Detail::NativeInstanceResult<T>) {
            using Native = typename T::element_type;
            return std::static_pointer_cast<Native>(ReadNative(name, &Detail::kNativeType<Native>));
        } else {
            return FromValue<T>(ReadProperty(name, Detail::SelectFields<T>()));
        }
    }

    /**
     * @brief Pin the bytes of a writable fixed-length ArrayBuffer without copying them.
     * @param name Property name, or omit it to use this object itself.
     * @return Shared memory that remains valid after collection or context shutdown.
     * @throws std::runtime_error If the buffer is detached, resizable or unsupported.
     */
    [[nodiscard]] ArrayBuffer GetBuffer(std::optional<std::string_view> name = std::nullopt) const;

    /**
     * @brief Read this object's data or the shared native instance it wraps.
     * @tparam T Data type, ArrayBuffer or a shared pointer to a registered class.
     * @return Copied data or shared ownership of the original native instance.
     */
    template <class T = Value>
    [[nodiscard]] T GetValue() const {
        if constexpr (std::same_as<T, ArrayBuffer>) {
            return GetBuffer();
        } else if constexpr (Detail::NativeInstanceResult<T>) {
            using Native = typename T::element_type;
            return std::static_pointer_cast<Native>(
                ReadNative(std::nullopt, &Detail::kNativeType<Native>));
        } else {
            return FromValue<T>(ReadValue(Detail::SelectFields<T>()));
        }
    }

    /**
     * @brief Serialize this object with JavaScript JSON.stringify semantics.
     * @param indentation Spaces per level, clamped to ten. Zero produces compact JSON.
     * @return UTF-8 JSON document.
     * @throws std::runtime_error If serialization fails or there is no JSON result.
     */
    [[nodiscard]] std::string ToJson(unsigned indentation = 0) const;

    /**
     * @brief Check whether JavaScript can invoke this object as a function.
     * @return True for callable objects.
     */
    [[nodiscard]] bool IsCallable() const;

    /**
     * @brief Invoke this object as a JavaScript function.
     * @tparam R Result type, Object to retain the result, or void to discard it.
     * @param arguments Arguments passed in their given order. Object handles keep their identity.
     * @return Converted result or retained object, depending on R.
     */
    template <class R = Value, class... Args>
    R Call(const Args&... arguments) const {
        return Invoke<R>(std::nullopt, arguments...);
    }

    /**
     * @brief Instantiate this object as a JavaScript constructor.
     * @param arguments Data and retained JavaScript objects passed to the constructor.
     * @return The constructed JavaScript object.
     * @throws std::runtime_error If the target is not a constructor or it throws.
     */
    template <class... Args>
    [[nodiscard]] Object New(const Args&... arguments) const {
        const std::array<Detail::NativeValue, sizeof...(Args)> values{
            Detail::MakeBindingValue(arguments)...};
        return InvokeObject(std::nullopt, values, true);
    }

    /**
     * @brief Invoke a property as a method with this object as its JavaScript receiver.
     * @tparam R Result type, Object to retain the result, or void to discard it.
     * @param name Property name of the callable method.
     * @param arguments Arguments passed in their given order. Object handles keep their identity.
     * @return Converted result or retained object, depending on R.
     */
    template <class R = Value, class... Args>
    R CallMethod(std::string_view name, const Args&... arguments) const {
        return Invoke<R>(name, arguments...);
    }

    /**
     * @brief Obtain the object currently stored at a property.
     * @param name Property name, including inherited properties.
     * @return Handle to the resolved object.
     * @throws std::runtime_error If the property is missing, cannot be read or is not an object.
     */
    [[nodiscard]] Object GetPropertyObject(std::string_view name) const;

#ifdef GetObject
#pragma push_macro("GetObject")
#undef GetObject
#define XOS_INTERPRETER_RESTORE_GET_OBJECT
#endif

    /**
     * @brief Look up a JavaScript object by property name.
     * @param name Property containing the JavaScript object.
     * @return Persistent object handle.
     */
    [[nodiscard]] Object GetObject(std::string_view name) const {
        return GetPropertyObject(name);
    }

#ifdef XOS_INTERPRETER_RESTORE_GET_OBJECT
#pragma pop_macro("GetObject")
#undef XOS_INTERPRETER_RESTORE_GET_OBJECT
#endif

    /**
     * @brief Add a read-only own property containing transferable C++ data.
     * @param name Nonempty unused property name.
     * @param value C++ data, shared buffer or retained object for the new property.
     * @return This object for chaining.
     */
    template <class T>
        requires(!Detail::NativeCallable<T> && Detail::PropertyValue<T>)
    Object& Bind(std::string_view name, const T& value) {
        return BindValue(name, Detail::MakeBindingValue(value));
    }

    /**
     * @brief Publish owned data or an instance of a registered class.
     * @param name Nonempty unused property name.
     * @param value Movable data or a smart pointer. Move unique pointers to transfer ownership.
     * @return This object for chaining.
     */
    template <class T>
        requires(Detail::MovableValue<T> || Detail::NativePointer<T>)
    Object& Bind(std::string_view name, T&& value) {
        return BindValue(name, Detail::MakeNativeValue(std::forward<T>(value)));
    }

    /**
     * @brief Add a function backed by a free function or a typed lambda.
     * @param name Nonempty unused property name.
     * @param function Native callable copied or moved into the runtime.
     * @return This object for chaining.
     */
    template <Detail::NativeCallable F>
    Object& Bind(std::string_view name, F&& function) {
        return BindFunction(name, Detail::AdaptFunction(std::forward<F>(function)));
    }

    /**
     * @brief Create a nested object containing named data and functions.
     * @param name Nonempty unused property name.
     * @param fields Properties installed together before publication.
     * @return This object for chaining.
     */
    Object& Bind(std::string_view name, std::initializer_list<Binding> fields);

    /**
     * @brief Assign a property using JavaScript assignment semantics.
     * @param name Property name.
     * @param value C++ data, an object from this interpreter or a registered native instance.
     * @return This object for chaining.
     * @throws std::runtime_error If JavaScript rejects the assignment.
     */
    template <class T>
        requires(Detail::PropertyValue<T> || Detail::NativePointer<T>)
    Object& Set(std::string_view name, T&& value) {
        return SetValue(name, Detail::MakeBindingValue(std::forward<T>(value)));
    }

private:

    /**
     * @brief Allows the runtime to wrap a persistent object handle.
     */
    friend class Detail::Runtime;

    /**
     * @brief Allow class publication into a validated object in this same context.
     */
    friend class Interpreter;

    /**
     * @brief Allow typed callbacks to retain JavaScript object arguments.
     */
    template <class T>
    friend auto Detail::ReadArgument(const Detail::NativeArguments& arguments, std::size_t index);

    /**
     * @brief Allow the call bridge to pass objects by their persistent handles.
     */
    template <class Transfer, class T>
    friend Transfer Detail::MakeNativeValue(T&& value);

    /**
     * @brief Wrap an object already resolved by the engine.
     * @param handle Persistent object handle shared by copies.
     */
    explicit Object(std::shared_ptr<Detail::ObjectHandle>&& handle);

    /**
     * @brief Extend the runtime's lifetime for one synchronous operation.
     * @return Runtime while it is still owned by the interpreter.
     * @throws std::runtime_error If the interpreter has already been destroyed.
     */
    [[nodiscard]] std::shared_ptr<Detail::Runtime> GetRuntime() const;

    /**
     * @brief Pack typed arguments and select the requested result representation.
     * @param method Named method or no name if calling the object directly.
     * @param arguments Borrowed native data or JavaScript object handles.
     * @return Call result in the requested type.
     */
    template <class R, class... Args>
    R Invoke(std::optional<std::string_view> method, const Args&... arguments) const {
        /**
         * @brief Call arguments owned until the synchronous invocation returns.
         */
        const std::array<Detail::NativeValue, sizeof...(Args)> values{
            Detail::MakeBindingValue(arguments)...};
        return Detail::ReadScriptResult<R>(
            [&](bool copyResult) {
                return InvokeValue(method, values, copyResult, Detail::SelectFields<R>());
            },
            [&] { return InvokeObject(method, values); },
            [&](const void* nativeType) { return InvokeNative(method, values, nativeType); },
            [&] { return InvokeBuffer(method, values); });
    }

    /**
     * @brief Copy data from a property of the retained JavaScript object.
     * @param name Property name.
     * @param fields Optional selection of top-level result properties.
     * @return Owned property data.
     */
    [[nodiscard]] Value ReadProperty(std::string_view name, Detail::FieldSelection fields) const;

    /**
     * @brief Copy this object into a transfer value.
     * @param fields Optional selection of top-level properties.
     * @return Owned data snapshot.
     */
    [[nodiscard]] Value ReadValue(Detail::FieldSelection fields) const;

    /**
     * @brief Read native ownership from this object or one of its properties.
     * @param property Property name, or no name to read this object.
     * @param nativeType Registered C++ type of the expected instance.
     * @return Shared native ownership, empty for a null or undefined property.
     */
    [[nodiscard]] std::shared_ptr<void> ReadNative(
        std::optional<std::string_view> property,
        const void*                     nativeType) const;

    /**
     * @brief Call this function or method and read native ownership from the result.
     * @param method Property to invoke, or no name for a direct call.
     * @param arguments Prepared call arguments.
     * @param nativeType Registered C++ type of the expected instance.
     * @return Shared native ownership, empty for null or undefined.
     */
    [[nodiscard]] std::shared_ptr<void> InvokeNative(
        std::optional<std::string_view>      method,
        std::span<const Detail::NativeValue> arguments,
        const void*                          nativeType) const;

    /**
     * @brief Execute a JavaScript call and optionally copy the result.
     * @param method Named method or no name if calling the object directly.
     * @param arguments Borrowed argument list.
     * @param copyResult Whether to copy the return value.
     * @param fields Optional selection of top-level result properties.
     * @return Owned script result, or null if discarded.
     */
    [[nodiscard]] Value InvokeValue(
        std::optional<std::string_view>      method,
        std::span<const Detail::NativeValue> arguments,
        bool                                 copyResult,
        Detail::FieldSelection               fields) const;

    /**
     * @brief Invoke a function and acquire its buffer without a temporary persistent handle.
     * @param method Optional method name on this receiver.
     * @param arguments Prepared arguments for the synchronous call.
     * @return Original fixed ArrayBuffer storage.
     */
    [[nodiscard]] ArrayBuffer InvokeBuffer(
        std::optional<std::string_view>      method,
        std::span<const Detail::NativeValue> arguments) const;

    /**
     * @brief Execute a JavaScript call and retain the result by identity.
     * @param method Named method or no name if calling the object directly.
     * @param arguments Borrowed argument list.
     * @param construct Whether to invoke the target as a constructor.
     * @return Persistent object returned by the script.
     */
    [[nodiscard]] Object InvokeObject(
        std::optional<std::string_view>      method,
        std::span<const Detail::NativeValue> arguments,
        bool                                 construct = false) const;

    /**
     * @brief Assign prepared data or a persistent object to a property.
     * @param name Property name.
     * @param value Data or a persistent object handle used during assignment.
     * @return This object for chaining.
     */
    Object& SetValue(std::string_view name, const Detail::NativeValue& value);

    /**
     * @brief Publish data or an existing object as this object's property.
     * @param name Nonempty unused property name.
     * @param value Data or a persistent object handle used during publication.
     * @return This object for chaining.
     */
    Object& BindValue(std::string_view name, const Detail::NativeValue& value);

    /**
     * @brief Publish an erased native callback as this object's property.
     * @param name Nonempty unused property name.
     * @param function Callback transferred to the runtime.
     * @return This object for chaining.
     */
    Object& BindFunction(std::string_view name, Detail::NativeFunction&& function);

    /**
     * @brief Pins the object while the interpreter exists without keeping the runtime alive.
     */
    std::shared_ptr<Detail::ObjectHandle> handle_;
};

}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_OBJECT_H
