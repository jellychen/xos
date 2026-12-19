/**
 * @file native-object.h
 * @brief Carries native class results from C++ callbacks to the JavaScript runtime.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_OBJECT_H
#define COMPONENTS_INTERPRETER_NATIVE_OBJECT_H

#include <concepts>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Interpreter::Detail {

/**
 * @brief Identifies a native C++ type across bindings without requiring RTTI.
 */
template <class T>
inline constexpr unsigned char kNativeType = 0;

/**
 * @brief Identifies typed shared ownership returned from a registered JS instance.
 */
template <class T>
concept SharedNativePointer =
    requires { typename T::element_type; } &&
    std::same_as<T, std::shared_ptr<typename T::element_type>> &&
    std::is_class_v<typename T::element_type> && !std::is_const_v<typename T::element_type> &&
    !std::is_volatile_v<typename T::element_type>;

/**
 * @brief Native result paired with the type used to find its registered JavaScript class.
 */
struct NativeObject {
    /**
     * @brief Identity of the static return type's class registration.
     */
    const void* type_;

    /**
     * @brief Shared ownership of the original C++ instance.
     */
    std::shared_ptr<void> object_;

    /**
     * @brief Keep a weak native reference in the wrapper when the host owns the instance.
     */
    bool borrowed_ = false;

    /**
     * @brief A newly created owner cannot already have a registered wrapper.
     */
    bool fresh_ = false;
};

/**
 * @brief Directly constructs a by-value result inside its shared allocation.
 * @tparam T Returned C++ class.
 */
template <class T>
class NativeValueStorage final {
public:

    /**
     * @brief Initialize the result in place without requiring a copy or move constructor.
     * @param factory Invokes the native callback and returns T by value.
     */
    template <class F>
    explicit NativeValueStorage(F&& factory) : value_(std::forward<F>(factory)()) {
    }

    /**
     * @brief Result owned together with its shared reference count.
     */
    T value_;
};

/**
 * @brief Preserve shared ownership of a native result without copying the instance.
 * @param object Instance returned by the callback.
 * @return Type and instance ownership for the JavaScript wrapper.
 */
template <class T>
    requires(std::is_class_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>)
[[nodiscard]] NativeObject OwnNativeObject(std::shared_ptr<T> object) noexcept {
    return {&kNativeType<T>, std::move(object)};
}

/**
 * @brief Mark newly allocated ownership which cannot already have a JavaScript wrapper.
 * @param object Instance with a newly created control block.
 * @return Ownership and type for the new wrapper.
 */
template <class T>
[[nodiscard]] NativeObject OwnNewNativeObject(std::shared_ptr<T> object) noexcept {
    return {&kNativeType<T>, std::move(object), false, true};
}

/**
 * @brief Construct a returned class directly in its shared allocation, including immovable types.
 * @tparam T Native result type.
 * @param factory Invoked exactly once to initialize the native instance.
 * @return New instance and its class token.
 */
template <class T, class F>
[[nodiscard]] NativeObject OwnNativeValue(F&& factory) {
    /**
     * @brief Aliasing pointer exposes the member while the control block owns its storage.
     */
    auto  storage = std::make_shared<NativeValueStorage<T>>(std::forward<F>(factory));
    auto* object  = std::addressof(storage->value_);
    return OwnNewNativeObject(std::shared_ptr<T>(std::move(storage), object));
}

/**
 * @brief Transfer a uniquely owned native result and preserve its deleter.
 * @param object Instance returned by the callback.
 * @return Type and instance ownership for the JavaScript wrapper.
 */
template <class T, class D>
    requires(
        std::is_class_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T> &&
        std::is_constructible_v<std::shared_ptr<T>, std::unique_ptr<T, D>>)
[[nodiscard]] NativeObject OwnNativeObject(std::unique_ptr<T, D>&& object) {
    return OwnNewNativeObject(std::shared_ptr<T>(std::move(object)));
}

/**
 * @brief Prepare a host-owned instance without giving the JS wrapper ownership.
 * @param object Weak reference held by the host.
 * @return Temporarily pinned instance to use during wrapper lookup or creation.
 */
template <class T>
    requires(std::is_class_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T>)
[[nodiscard]] NativeObject OwnNativeObject(std::weak_ptr<T> object) noexcept {
    return {&kNativeType<T>, object.lock(), true};
}

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_NATIVE_OBJECT_H
