/**
 * @file object.cc
 * @brief Reads and binds properties on JavaScript objects from native code.
 */

#include "object.h"

#include "object-handle.h"
#include "runtime.h"

namespace XOS::Interpreter {

/**
 * @brief Hold an existing object while its binding descriptor is alive.
 * @param name Property name copied into the binding.
 * @param object JavaScript object to publish by identity.
 */
Binding::Binding(std::string_view name, const Object& object)
    : name_(name), item_(Detail::MakeNativeValue(object)) {
}

/**
 * @brief Wrap a persistent object handle.
 * @param handle Handle shared by copies of this object.
 */
Object::Object(std::shared_ptr<Detail::ObjectHandle>&& handle) : handle_(std::move(handle)) {
}

/**
 * @brief Resolve the runtime without refreshing this object's identity.
 * @return Runtime kept alive for the duration of the operation.
 */
std::shared_ptr<Detail::Runtime> Object::GetRuntime() const {
    if (handle_) {
        if (auto runtime = handle_->LockRuntime()) {
            return runtime;
        }
    }
    throw std::runtime_error("JavaScript object no longer has an interpreter");
}

/**
 * @brief Read and copy a property from the referenced object.
 * @param name JavaScript property name.
 * @return Owned transfer value.
 */
Value Object::Get(std::string_view name) const {
    return ReadProperty(name, nullptr);
}

/**
 * @brief Acquire shared access to the original buffer storage.
 * @param name Property name, or no name for this object itself.
 * @return Shared native access independent of the JS handle lifetime.
 * @throws std::runtime_error If the value cannot be pinned safely.
 */
ArrayBuffer Object::GetBuffer(std::optional<std::string_view> name) const {
    return GetRuntime()->ReadBuffer(handle_.get(), name);
}

/**
 * @brief Read data from a property, optionally selecting its declared record fields.
 * @param name JavaScript property name.
 * @param fields Top-level properties read from the result when specified.
 * @return Owned transfer value.
 */
Value Object::ReadProperty(std::string_view name, Detail::FieldSelection fields) const {
    return GetRuntime()->ReadProperty(name, handle_.get(), fields);
}

/**
 * @brief Copy the referenced JavaScript object as transferable data.
 * @param fields Optional selection of top-level properties.
 * @return Owned copy of the object.
 */
Value Object::ReadValue(Detail::FieldSelection fields) const {
    return GetRuntime()->ReadObject(*handle_, fields);
}

/**
 * @brief Extract native ownership from this object or one of its properties.
 * @param property Property name, or no name to read this object.
 * @param nativeType Exact registered type expected by the caller.
 * @return Shared native ownership, empty for a null or undefined property.
 */
std::shared_ptr<void> Object::ReadNative(
    std::optional<std::string_view> property,
    const void*                     nativeType) const {
    return GetRuntime()->ReadNative(handle_.get(), property, nativeType);
}

/**
 * @brief Invoke a JavaScript function or method and extract native ownership from its result.
 * @param method Property to invoke, or no name when calling the object directly.
 * @param arguments Prepared native arguments.
 * @param nativeType Exact registered type expected by the caller.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> Object::InvokeNative(
    std::optional<std::string_view>      method,
    std::span<const Detail::NativeValue> arguments,
    const void*                          nativeType) const {
    return GetRuntime()->CallNative(handle_.get(), method, arguments, nativeType);
}

/**
 * @brief Serialize the retained object in its interpreter.
 * @param indentation Spaces per level, clamped to ten.
 * @return UTF-8 JSON text.
 */
std::string Object::ToJson(unsigned indentation) const {
    return GetRuntime()->StringifyObject(*handle_, indentation);
}

/**
 * @brief Check V8 callability without invoking the object.
 * @return True for functions and other callable objects.
 */
bool Object::IsCallable() const {
    return GetRuntime()->IsCallable(*handle_);
}

/**
 * @brief Invoke a function or method and copy its completion value if requested.
 * @param method Name of the method or no name for a direct function call.
 * @param arguments Borrowed native values and persistent handles.
 * @param copyResult Whether to translate the completion value.
 * @param fields Optional selection of top-level result properties.
 * @return Copied completion value or null.
 */
Value Object::InvokeValue(
    std::optional<std::string_view>      method,
    std::span<const Detail::NativeValue> arguments,
    bool                                 copyResult,
    Detail::FieldSelection               fields) const {
    return GetRuntime()->CallValue(handle_.get(), method, arguments, copyResult, fields);
}

/**
 * @brief Invoke a function and acquire its buffer without a temporary persistent handle.
 * @param method Optional method name on this receiver.
 * @param arguments Prepared arguments for the synchronous call.
 * @return Original fixed ArrayBuffer storage.
 */
ArrayBuffer Object::InvokeBuffer(
    std::optional<std::string_view>      method,
    std::span<const Detail::NativeValue> arguments) const {
    return GetRuntime()->CallBuffer(handle_.get(), method, arguments);
}

/**
 * @brief Invoke a function, method or constructor and preserve the returned object's identity.
 * @param method Name of the method or no name for a direct function call.
 * @param arguments Borrowed native values and persistent handles.
 * @param construct Whether to invoke the target as a constructor.
 * @return Persistent handle to the returned object.
 */
Object Object::InvokeObject(
    std::optional<std::string_view>      method,
    std::span<const Detail::NativeValue> arguments,
    bool                                 construct) const {
    return GetRuntime()->CallObject(handle_.get(), method, arguments, construct);
}

/**
 * @brief Assign prepared data or a retained object to a property.
 * @param name JavaScript property name.
 * @param value Prepared data or a persistent object from the same interpreter.
 * @return This object for chaining.
 */
Object& Object::SetValue(std::string_view name, const Detail::NativeValue& value) {
    GetRuntime()->AssignValue(name, value, handle_.get());
    return *this;
}

/**
 * @brief Resolve a property into a new object handle.
 * @param name Name of the JavaScript property to look up.
 * @return Handle that retains the referenced object.
 */
Object Object::GetPropertyObject(std::string_view name) const {
    return GetRuntime()->ResolveObject(name, handle_.get());
}

/**
 * @brief Add a constant or an existing JavaScript object to the referenced object.
 * @param name Nonempty unused property name.
 * @param value Data or a persistent object handle used during publication.
 * @return This object for chaining.
 */
Object& Object::BindValue(std::string_view name, const Detail::NativeValue& value) {
    GetRuntime()->PublishValue(name, value, handle_.get());
    return *this;
}

/**
 * @brief Publish a mixed set of bindings as a nested object.
 * @param name Nonempty unused property name.
 * @param fields Data and functions borrowed while registering the nested object.
 * @return This object for chaining.
 */
Object& Object::Bind(std::string_view name, std::initializer_list<Binding> fields) {
    GetRuntime()->PublishBindings(name, fields, handle_.get());
    return *this;
}

/**
 * @brief Add a native function to the referenced object.
 * @param name Nonempty unused property name.
 * @param function Native callback moved into the runtime.
 * @return This object for chaining.
 */
Object& Object::BindFunction(std::string_view name, Detail::NativeFunction&& function) {
    GetRuntime()->PublishFunction(name, std::move(function), handle_.get());
    return *this;
}

}  // namespace XOS::Interpreter
