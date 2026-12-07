/**
 * @file value-conversion.h
 * @brief Declares internal conversions between V8 handles and owned values.
 */

#ifndef COMPONENTS_INTERPRETER_VALUE_CONVERSION_H
#define COMPONENTS_INTERPRETER_VALUE_CONVERSION_H

#include "native-call.h"

#include <v8.h>

namespace XOS::Interpreter::Detail {

/**
 * @brief Require a V8 operation to produce a local handle.
 * @param result Possibly empty V8 result.
 * @return Nonempty handle in the current handle scope.
 * @throws std::runtime_error If V8 returned no value. An active TryCatch keeps the JavaScript
 * error.
 */
template <class T>
v8::Local<T> RequireLocal(v8::MaybeLocal<T> result) {
    /** @brief Handle output from V8 when the operation succeeds. */
    v8::Local<T> value;
    if (!result.ToLocal(&value)) {
        throw std::runtime_error("V8 did not return a value");
    }
    return value;
}

/**
 * @brief Copy UTF-8 bytes into the current V8 isolate.
 * @param isolate Entered isolate.
 * @param text Borrowed bytes.
 * @return V8 string in the current handle scope.
 */
[[nodiscard]] v8::Local<v8::String> MakeString(v8::Isolate* isolate, std::string_view text);

/**
 * @brief Copy a V8 string into native UTF-8 storage.
 * @param isolate Entered isolate.
 * @param text Borrowed V8 string.
 * @return Owned UTF-8 bytes.
 */
[[nodiscard]] std::string ReadString(v8::Isolate* isolate, v8::Local<v8::String> text);

/**
 * @brief Copy binary data directly into a separate JavaScript backing store.
 * @param isolate Entered isolate.
 * @param bytes Source data borrowed until the copy completes.
 * @return ArrayBuffer in the current handle scope.
 */
[[nodiscard]] v8::Local<v8::ArrayBuffer> MakeArrayBuffer(
    v8::Isolate*               isolate,
    std::span<const std::byte> bytes);

/**
 * @brief Copy data to the entered JavaScript context.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed data tree.
 * @return Local V8 handle owning the converted data.
 */
[[nodiscard]] v8::Local<v8::Value>
ToJavaScript(v8::Isolate* isolate, v8::Local<v8::Context> context, const Value& value);

/**
 * @brief Copy a JavaScript value into C++ storage.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed JavaScript value.
 * @param fields Top-level property names to read, or null for a full snapshot.
 * @return Owned data, with null representing null and undefined.
 * @throws std::runtime_error For unsupported values, cycles, and excessive nesting.
 */
[[nodiscard]] Value FromJavaScript(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value>   value,
    FieldSelection         fields = nullptr);

}  // namespace XOS::Interpreter::Detail

#endif  // COMPONENTS_INTERPRETER_VALUE_CONVERSION_H
