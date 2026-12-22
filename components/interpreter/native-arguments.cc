/**
 * @file native-arguments.cc
 * @brief Materializes callback arguments as native data or retained JavaScript objects.
 */

#include "native-arguments.h"

#include "runtime.h"
#if !XOS_INTERPRETER_HAS_QUICKJS
#include "value-conversion.h"
#endif

#include <cmath>

namespace XOS::Interpreter::Detail {

/**
 * @brief Check the primitive tag before choosing a typed argument reader.
 * @param index Zero-based argument position.
 * @return True only for a present string.
 */
bool NativeArguments::IsString(std::size_t index) const noexcept {
    if (index >= Size()) {
        return false;
    }
#if XOS_INTERPRETER_HAS_QUICKJS
    return JS_IsString(static_cast<const JSValue*>(info_)[index]);
#else
    /*
     * The callback record is borrowed from the active V8 scope.
     */
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return info[static_cast<int>(index)]->IsString();
#endif
}

/**
 * @brief Inspect an optional argument before choosing its value or handle converter.
 * @param index Validated callback argument position.
 * @return True when the argument is null or undefined.
 */
bool NativeArguments::IsNullish(std::size_t index) const noexcept {
#if XOS_INTERPRETER_HAS_QUICKJS
    const auto value = static_cast<const JSValue*>(info_)[index];
    return JS_IsNull(value) || JS_IsUndefined(value);
#else
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return info[static_cast<int>(index)]->IsNullOrUndefined();
#endif
}

/**
 * @brief Read an exact signed 32-bit Number without materializing a transfer value.
 * @param index Zero-based argument position.
 * @return Integer if available without coercion.
 */
std::optional<std::int32_t> NativeArguments::ReadInt32(std::size_t index) const {
#if XOS_INTERPRETER_HAS_QUICKJS
    /**
     * @brief Borrow the tagged argument for a conversion-free integer check.
     */
    const auto value = static_cast<const JSValue*>(info_)[index];
    return JS_VALUE_GET_TAG(value) == JS_TAG_INT
               ? std::optional<std::int32_t>(JS_VALUE_GET_INT(value))
               : std::nullopt;
#else
    /**
     * @brief Borrowed callback and its argument, checked without JavaScript coercion.
     */
    const auto& info  = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    const auto  value = info[static_cast<int>(index)];
    if (value->IsInt32()) {
        return value.As<v8::Int32>()->Value();
    }
    return std::nullopt;
#endif
}

/**
 * @brief Decode a Number directly and defer BigInt and error handling to the full converter.
 * @param index Validated argument index.
 * @return Finite double, or nullopt when a normal conversion is required.
 */
std::optional<double> NativeArguments::ReadDouble(std::size_t index) const {
#if XOS_INTERPRETER_HAS_QUICKJS
    /**
     * @brief QuickJS can store integral Number values in a separate tagged representation.
     */
    const auto value = static_cast<const JSValue*>(info_)[index];
    const auto tag   = JS_VALUE_GET_TAG(value);
    if (tag == JS_TAG_INT) {
        return JS_VALUE_GET_INT(value);
    }
    if (!JS_TAG_IS_FLOAT64(tag)) {
        return std::nullopt;
    }

    /**
     * @brief Floating-point payload after checking its tag.
     */
    const double number = JS_VALUE_GET_FLOAT64(value);
#else
    /**
     * @brief Borrowed V8 value checked before accessing its numeric payload.
     */
    const auto& info  = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    const auto  value = info[static_cast<int>(index)];
    if (!value->IsNumber()) {
        return std::nullopt;
    }

    /**
     * @brief Unboxed Number, including negative zero.
     */
    const double number = value.As<v8::Number>()->Value();
#endif
    return std::isfinite(number) ? std::optional<double>(number) : std::nullopt;
}

/**
 * @brief Read only primitive booleans so objects and numbers retain strict conversion rules.
 * @param index Validated argument index.
 * @return Boolean, or nullopt for another JavaScript type.
 */
std::optional<bool> NativeArguments::ReadBool(std::size_t index) const {
#if XOS_INTERPRETER_HAS_QUICKJS
    /**
     * @brief Tagged value borrowed until the callback returns.
     */
    const auto value = static_cast<const JSValue*>(info_)[index];
    if (JS_IsBool(value)) {
        return JS_VALUE_GET_BOOL(value) != 0;
    }
#else
    /**
     * @brief V8 callback and argument in the current handle scope.
     */
    const auto& info  = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    const auto  value = info[static_cast<int>(index)];
    if (value->IsBoolean()) {
        return value.As<v8::Boolean>()->Value();
    }
#endif
    return std::nullopt;
}

/**
 * @brief Pin an argument while the engine still roots the original ArrayBuffer.
 * @param index Validated callback argument position.
 * @return Shared access to the original allocation.
 * @throws std::exception If the argument cannot be pinned safely.
 */
ArrayBuffer NativeArguments::ReadBuffer(std::size_t index) const {
#if XOS_INTERPRETER_HAS_QUICKJS
    return runtime_.PinBuffer(static_cast<const JSValue*>(info_)[index]);
#else
    /**
     * @brief Local handle from the current V8 call frame.
     */
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return runtime_.PinBuffer(info[static_cast<int>(index)]);
#endif
}

/**
 * @brief Copy one argument into an owned transfer value.
 * @param index Zero-based argument position.
 * @param fields Optional selection of top-level record properties.
 * @return Transferred value.
 */
Value NativeArguments::ReadValue(std::size_t index, FieldSelection fields) const {
    /**
     * @brief Active V8 callback and isolate used to copy the argument on demand.
     */
#if XOS_INTERPRETER_HAS_QUICKJS
    return runtime_.FromJs(static_cast<const JSValue*>(info_)[index], fields);
#else
    const auto& info    = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    auto*       isolate = info.GetIsolate();
    return FromJavaScript(
        isolate, isolate->GetCurrentContext(), info[static_cast<int>(index)], fields);
#endif
}

/**
 * @brief Copy one argument into scratch storage, retaining it for the whole native call.
 * @param index Zero-based argument position.
 * @param fields Optional selection of top-level record properties.
 * @return Borrowed value until the call ends.
 */
const Value& NativeArguments::BorrowValue(std::size_t index, FieldSelection fields) const {
    /**
     * @brief Stable slot holding the native view's backing data through return conversion.
     */
    auto& value = GetScratch()[index];
    value       = ReadValue(index, fields);
    return value;
}

/**
 * @brief Create a persistent handle for a JavaScript object argument.
 * @param index Zero-based argument position.
 * @return Shared native handle to the original JavaScript object.
 */
std::shared_ptr<ObjectHandle> NativeArguments::ReadHandle(std::size_t index) const {
    /**
     * @brief V8 call information borrowed until the native callback returns.
     */
#if XOS_INTERPRETER_HAS_QUICKJS
    return runtime_.RetainHandle(static_cast<const JSValue*>(info_)[index]);
#else
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return runtime_.RetainHandle(info[static_cast<int>(index)]);
#endif
}

/**
 * @brief Read native ownership from a JS wrapper without retaining its JS handle.
 * @param index Zero-based argument position.
 * @param nativeType Exact registered C++ type expected by the callback.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> NativeArguments::ReadNativeObject(std::size_t index, const void* nativeType)
    const {
#if XOS_INTERPRETER_HAS_QUICKJS
    return runtime_.Unwrap(static_cast<const JSValue*>(info_)[index], nativeType);
#else
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return runtime_.UnwrapNativeObject(info[static_cast<int>(index)], nativeType);
#endif
}

/**
 * @brief Copy all arguments in script order for a dynamic native callback.
 * @return Transferred values borrowed for the call.
 */
std::span<const Value> NativeArguments::ReadValues() const {
    /**
     * @brief Value slots in JavaScript argument order, owned by the adapter.
     */
    const auto values = GetScratch();
    for (std::size_t index = 0; index < values.size(); ++index) {
        values[index] = ReadValue(index);
    }
    return values;
}

/**
 * @brief Materialize scratch storage only for callbacks that need it.
 * @return Slots that remain valid until the native call returns.
 */
std::span<Value> NativeArguments::GetScratch() const {
    if (count_ == 0) {
        return {};
    }
    if (count_ <= std::tuple_size_v<InlineValues>) {
        if (std::holds_alternative<std::monostate>(scratch_)) {
            scratch_.emplace<InlineValues>();
        }
        return std::span(std::get<InlineValues>(scratch_)).first(count_);
    }
    if (std::holds_alternative<std::monostate>(scratch_)) {
        scratch_.emplace<std::vector<Value>>(count_);
    }
    return std::get<std::vector<Value>>(scratch_);
}

}  // namespace XOS::Interpreter::Detail
