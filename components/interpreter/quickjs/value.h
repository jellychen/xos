/**
 * @file value.h
 * @brief Owns one C API reference in the QuickJS backend.
 */

#ifndef COMPONENTS_INTERPRETER_QUICKJS_VALUE_H
#define COMPONENTS_INTERPRETER_QUICKJS_VALUE_H

#include <quickjs.h>

#include <utility>

namespace XOS::Interpreter::Detail {

/**
 * @brief Releases one owned QuickJS value on all exits.
 */
class JsValue final {
public:

    /**
     * @brief Adopt one engine reference without incrementing its count.
     * @param context Non-null context that outlives the value.
     * @param value Owned value to release on scope exit.
     */
    JsValue(JSContext* context, JSValue value) noexcept : context_(context), value_(value) {
    }

    /**
     * @brief Transfer a reference and leave the source undefined.
     * @param other Wrapper relinquishing ownership.
     */
    JsValue(JsValue&& other) noexcept : JsValue(other.context_, other.Release()) {
    }

    /**
     * @brief Replace the current reference with another owned value.
     * @param other Wrapper relinquishing ownership.
     * @return This wrapper after the transfer.
     */
    JsValue& operator=(JsValue&& other) noexcept {
        if (this != &other) {
            JS_FreeValue(context_, value_);
            context_ = other.context_;
            value_   = other.Release();
        }
        return *this;
    }

    /**
     * @brief Release the remaining reference on the context thread.
     */
    ~JsValue() {
        JS_FreeValue(context_, value_);
    }

    /**
     * @brief Borrow the current reference.
     * @return Value valid until transfer or destruction.
     */
    [[nodiscard]] JSValueConst Get() const noexcept {
        return value_;
    }

    /**
     * @brief Transfer ownership to an engine operation.
     * @return Owned reference to consume or free.
     */
    [[nodiscard]] JSValue Release() noexcept {
        return std::exchange(value_, JS_UNDEFINED);
    }

private:

    /**
     * @brief Borrowed context paired with the owned reference below.
     */
    JSContext* context_;
    JSValue    value_;
};

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_QUICKJS_VALUE_H
