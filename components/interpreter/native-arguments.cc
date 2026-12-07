/**
 * @file native-arguments.cc
 * @brief Materializes callback arguments as native data or retained JavaScript objects.
 */

#include "native-arguments.h"

#include "runtime.h"
#include "value-conversion.h"

namespace XOS::Interpreter::Detail {

/**
 * @brief Read an exact signed 32-bit Number without materializing a transfer value.
 * @param index Zero-based argument position.
 * @return Integer if available without coercion.
 */
std::optional<std::int32_t> NativeArguments::ReadInt32(std::size_t index) const {
    /**
     * @brief Borrowed callback and its argument, checked without JavaScript coercion.
     */
    const auto& info  = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    const auto  value = info[static_cast<int>(index)];
    if (value->IsInt32()) {
        return value.As<v8::Int32>()->Value();
    }
    return std::nullopt;
}

/**
 * @brief Copy one argument into an owned transfer value.
 * @param index Zero-based argument position.
 * @param fields Optional selection of top-level record properties.
 * @return Transferred value.
 */
Value NativeArguments::ReadValue(std::size_t index, FieldSelection fields) const {
    /** @brief Active V8 callback and isolate used to copy the argument on demand. */
    const auto& info    = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    auto*       isolate = info.GetIsolate();
    return FromJavaScript(
        isolate, isolate->GetCurrentContext(), info[static_cast<int>(index)], fields);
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
    /** @brief V8 call information borrowed until the native callback returns. */
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return runtime_.RetainHandle(info[static_cast<int>(index)]);
}

/**
 * @brief Read native ownership from a JS wrapper without retaining its JS handle.
 * @param index Zero-based argument position.
 * @param nativeType Exact registered C++ type expected by the callback.
 * @return Shared native ownership, empty for null or undefined.
 */
std::shared_ptr<void> NativeArguments::ReadNativeObject(std::size_t index, const void* nativeType)
    const {
    const auto& info = *static_cast<const v8::FunctionCallbackInfo<v8::Value>*>(info_);
    return runtime_.UnwrapNativeObject(info[static_cast<int>(index)], nativeType);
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
