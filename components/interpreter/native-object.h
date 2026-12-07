/**
 * @file native-object.h
 * @brief Carries native class results from C++ callbacks to the JavaScript runtime.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_OBJECT_H
#define COMPONENTS_INTERPRETER_NATIVE_OBJECT_H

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
 * @brief Transfer a uniquely owned native result and preserve its deleter.
 * @param object Instance returned by the callback.
 * @return Type and instance ownership for the JavaScript wrapper.
 */
template <class T, class D>
    requires(
        std::is_class_v<T> && !std::is_const_v<T> && !std::is_volatile_v<T> &&
        std::is_constructible_v<std::shared_ptr<T>, std::unique_ptr<T, D>>)
[[nodiscard]] NativeObject OwnNativeObject(std::unique_ptr<T, D>&& object) {
    return OwnNativeObject(std::shared_ptr<T>(std::move(object)));
}

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_NATIVE_OBJECT_H
