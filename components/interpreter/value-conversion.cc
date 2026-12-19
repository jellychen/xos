/**
 * @file value-conversion.cc
 * @brief Copies plain data between V8 and the project's transfer values.
 */

#include "value-conversion.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <limits>
#include <utility>
#include <vector>

namespace XOS::Interpreter::Detail {
namespace {

/**
 * @brief Maximum array size to batch while retaining all element handles at once.
 */
constexpr std::size_t kMaxBatchArraySize = 256;

/**
 * @brief Largest integer with exact, unambiguous JavaScript Number representation.
 */
constexpr std::int64_t kMaxSafeInteger = 9007199254740991;

/**
 * @brief Materialize a string, binary payload or container inside the current V8 context.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Non-scalar input borrowed during conversion.
 * @param depth Number of enclosing containers.
 * @return Converted handle.
 */
v8::Local<v8::Value> CopyPayload(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    const Value&           value,
    std::size_t            depth);

/**
 * @brief Copy a native value into V8, bounding traversal depth.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed value to convert.
 * @param depth Number of enclosing containers.
 * @return Converted handle.
 */
inline v8::Local<v8::Value> CopyToJavaScript(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    const Value&           value,
    std::size_t            depth) {
    switch (value.GetType()) {
    case Val::Type::NULL_VALUE: return v8::Null(isolate);
    case Val::Type::BOOL:       return v8::Boolean::New(isolate, *value.As<bool>());
    case Val::Type::INT64:      {
        /**
         * @brief Use the integer API for small values and preserve exact large results as BigInt.
         */
        const auto number = *value.As<std::int64_t>();
        if (std::in_range<std::int32_t>(number)) {
            return v8::Integer::New(isolate, static_cast<std::int32_t>(number));
        }
        if (number < -kMaxSafeInteger || number > kMaxSafeInteger) {
            return v8::BigInt::New(isolate, number);
        }
        return v8::Number::New(isolate, static_cast<double>(number));
    }
    case Val::Type::UINT64: {
        /**
         * @brief Preserve unsigned values through the full 32-bit and BigInt ranges.
         */
        const auto number = *value.As<std::uint64_t>();
        if (std::in_range<std::uint32_t>(number)) {
            return v8::Integer::NewFromUnsigned(isolate, static_cast<std::uint32_t>(number));
        }
        if (number > static_cast<std::uint64_t>(kMaxSafeInteger)) {
            return v8::BigInt::NewFromUnsigned(isolate, number);
        }
        return v8::Number::New(isolate, static_cast<double>(number));
    }
    case Val::Type::DOUBLE: return v8::Number::New(isolate, *value.As<double>());
    default:                return CopyPayload(isolate, context, value, depth);
    }
}

/**
 * @brief Materialize a string, binary payload or container inside the current V8 context.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Non-scalar input borrowed during conversion.
 * @param depth Number of enclosing containers.
 * @return Converted handle.
 */
v8::Local<v8::Value> CopyPayload(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    const Value&           value,
    std::size_t            depth) {
    switch (value.GetType()) {
    case Val::Type::STRING: return MakeString(isolate, *value.GetString());
    case Val::Type::BUFFER: return MakeArrayBuffer(isolate, std::as_bytes(*value.GetBuffer()));
    case Val::Type::ARRAY:  {
        /** @brief Source items, borrowed from the transfer value. */
        const auto items = value.GetArray();
        if (depth == kMaxTransferDepth || items.size() > std::numeric_limits<int>::max()) {
            throw std::runtime_error("array exceeds JavaScript conversion limits");
        }
        if (items.empty()) {
            return v8::Array::New(isolate);
        }
        if (items.size() <= kMaxBatchArraySize) {
            /**
             * @brief Keeps element handles local while returning the finished array.
             */
            v8::EscapableHandleScope handles(isolate);

            /**
             * @brief Contiguous elements for V8 to install at once, with inline storage for small
             * arrays.
             */
            std::array<v8::Local<v8::Value>, 8> inlineElements;
            std::vector<v8::Local<v8::Value>>   largeElements;
            std::span<v8::Local<v8::Value>>     elements(inlineElements);
            if (items.size() > elements.size()) {
                largeElements.resize(items.size());
                elements = largeElements;
            }
            for (std::size_t index = 0; index < items.size(); ++index) {
                elements[index] = CopyToJavaScript(isolate, context, items[index], depth + 1);
            }
            return handles.Escape(v8::Array::New(isolate, elements.data(), items.size()));
        }

        /** @brief New JavaScript array populated with own data properties. */
        const auto array = v8::Array::New(isolate, static_cast<int>(items.size()));
        for (std::uint32_t index = 0; index < items.size(); ++index) {
            /** @brief Releases the element's temporary handles after storing it in the array. */
            v8::HandleScope handles(isolate);

            // Creating an own data property bypasses any inherited setter.
            if (!array
                     ->CreateDataProperty(
                         context,
                         index,
                         CopyToJavaScript(isolate, context, items[index], depth + 1))
                     .FromMaybe(false)) {
                throw std::runtime_error("could not write JavaScript array element");
            }
        }
        return array;
    }
    case Val::Type::OBJECT: {
        if (depth == kMaxTransferDepth) {
            throw std::runtime_error("object exceeds JavaScript conversion depth");
        }

        /** @brief JavaScript object populated with the supplied data properties. */
        const auto object = v8::Object::New(isolate);
        for (const auto& member : value.GetMembers()) {
            /** @brief Releases the key and value handles once the property has been stored. */
            v8::HandleScope handles(isolate);

            // A key such as __proto__ is treated as ordinary data.
            if (!object
                     ->CreateDataProperty(
                         context,
                         MakeString(isolate, member.key_),
                         CopyToJavaScript(isolate, context, member.value_, depth + 1))
                     .FromMaybe(false)) {
                throw std::runtime_error("could not write JavaScript object property");
            }
        }
        return object;
    }
    default: throw std::runtime_error("unsupported native value");
    }
}

/**
 * @brief Copy a JavaScript value while rejecting cycles and excessive nesting.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed JavaScript value.
 * @param ancestors Objects on the current traversal path.
 * @param remaining Maximum number of nodes still available for this transfer.
 * @return Owned transferred value.
 */
Value CopyFromJavaScript(
    v8::Isolate*                        isolate,
    v8::Local<v8::Context>              context,
    v8::Local<v8::Value>                value,
    std::vector<v8::Local<v8::Object>>& ancestors,
    std::size_t&                        remaining) {
    if (remaining == 0) {
        throw std::runtime_error("JavaScript value exceeds the transfer size limit");
    }
    --remaining;
    if (value->IsNullOrUndefined()) {
        return {};
    }
    if (value->IsBoolean()) {
        return value.As<v8::Boolean>()->Value();
    }
    if (value->IsNumber()) {
        /** @brief JavaScript Number, which Val represents only when finite. */
        const auto number = value.As<v8::Number>()->Value();
        if (!std::isfinite(number)) {
            throw std::runtime_error("non-finite JavaScript number cannot be transferred");
        }
        return number;
    }
    if (value->IsBigInt()) {
        /** @brief Flag set by V8 when the BigInt fits the requested integer representation. */
        bool lossless = false;

        /** @brief Signed and unsigned interpretations checked in order. */
        const auto integer      = value.As<v8::BigInt>();
        const auto signedNumber = integer->Int64Value(&lossless);
        if (lossless) {
            return signedNumber;
        }
        const auto unsignedNumber = integer->Uint64Value(&lossless);
        if (lossless) {
            return unsignedNumber;
        }
        throw std::runtime_error("JavaScript BigInt exceeds 64-bit transfer range");
    }
    if (value->IsString()) {
        return ReadString(isolate, value.As<v8::String>());
    }
    if (value->IsArrayBuffer()) {
        /** @brief Holds the allocation while its bytes are copied into the value. */
        const auto storage = value.As<v8::ArrayBuffer>()->GetBackingStore();
        return Value::Buffer(
            std::span(static_cast<const std::byte*>(storage->Data()), storage->ByteLength()));
    }
    if (value->IsUint8Array() || value->IsUint8ClampedArray() || value->IsDataView()) {
        /** @brief Byte view and destination buffer transferred to Val. */
        const auto                view = value.As<v8::ArrayBufferView>();
        std::vector<std::uint8_t> bytes(view->ByteLength());
        if (!bytes.empty()) {
            bytes.resize(view->CopyContents(bytes.data(), bytes.size()));
        }
        return Value::TakeBuffer(std::move(bytes));
    }
    if (!value->IsObject() || value->IsFunction()) {
        throw std::runtime_error("unsupported JavaScript value");
    }

    /** @brief Object identity is used to detect cycles on the current path. */
    const auto object = value.As<v8::Object>();
    if (ancestors.size() == kMaxTransferDepth ||
        std::ranges::find(ancestors, object) != ancestors.end()) {
        throw std::runtime_error("cyclic or deeply nested JavaScript value cannot be transferred");
    }
    ancestors.push_back(object);

    /** @brief Owned data assembled from the object's elements or enumerable fields. */
    Value result;
    if (value->IsArray() || value->IsTypedArray() || value->IsSet()) {
        /** @brief Indexed source and length. Only ordinary arrays can have sparse slots. */
        auto        indexed = object;
        std::size_t length  = 0;
        const bool  sparse  = value->IsArray();
        if (sparse) {
            length = value.As<v8::Array>()->Length();
        } else if (value->IsTypedArray()) {
            length = value.As<v8::TypedArray>()->Length();
        } else {
            const auto set = value.As<v8::Set>();
            length         = set->Size();
            if (length > remaining) {
                throw std::runtime_error("JavaScript Set exceeds the transfer size limit");
            }
            indexed = set->AsArray();
        }
        if (length > remaining) {
            throw std::runtime_error("JavaScript array exceeds the transfer size limit");
        }

        /** @brief Converted items assembled in index or insertion order. */
        std::vector<Value> items;
        items.reserve(length);
        for (std::uint32_t index = 0; index < length; ++index) {
            /** @brief Releases the temporary handles used to copy this element. */
            v8::HandleScope handles(isolate);

            // Sparse slots transfer as null and do not consult inherited properties.
            if (sparse) {
                const auto present = indexed->HasOwnProperty(context, index);
                if (present.IsNothing()) {
                    throw std::runtime_error("could not inspect JavaScript array element");
                }
                if (!present.FromJust()) {
                    if (remaining == 0) {
                        throw std::runtime_error(
                            "JavaScript array exceeds the transfer size limit");
                    }
                    --remaining;
                    items.emplace_back();
                    continue;
                }
            }
            items.push_back(CopyFromJavaScript(
                isolate,
                context,
                RequireLocal(indexed->Get(context, index)),
                ancestors,
                remaining));
        }
        result = Value::TakeArray(std::move(items));
    } else if (value->IsMap()) {
        /** @brief Source map and entries transferred as object properties. */
        const auto map = value.As<v8::Map>();
        if (map->Size() > remaining) {
            throw std::runtime_error("JavaScript Map exceeds the transfer size limit");
        }
        const auto entries = map->AsArray();

        /** @brief Key storage retained until its corresponding members are copied into Val. */
        std::vector<std::string> names;
        std::vector<Val::Member> members;
        names.reserve(map->Size());
        members.reserve(map->Size());
        for (std::uint32_t index = 0; index < entries->Length(); index += 2) {
            /** @brief Releases the temporary handles used to copy this entry. */
            v8::HandleScope handles(isolate);

            /** @brief Alternating key and value from V8's map entry array. */
            const auto key = RequireLocal(entries->Get(context, index));
            if (!key->IsString()) {
                throw std::runtime_error("JavaScript Map keys must be strings for transfer");
            }
            names.push_back(ReadString(isolate, key.As<v8::String>()));
            members.push_back(
                {names.back(),
                 CopyFromJavaScript(
                     isolate,
                     context,
                     RequireLocal(entries->Get(context, index + 1)),
                     ancestors,
                     remaining)});
        }
        result = Value::TakeObject(std::move(members));
    } else {
        /** @brief Own enumerable property names, including numeric keys converted to strings. */
        const auto keys   = RequireLocal(object->GetOwnPropertyNames(
            context,
            static_cast<v8::PropertyFilter>(v8::ONLY_ENUMERABLE | v8::SKIP_SYMBOLS),
            v8::KeyConversionMode::kConvertToString));
        const auto length = keys->Length();
        if (length > remaining) {
            throw std::runtime_error("JavaScript object exceeds the transfer size limit");
        }

        /** @brief Owned key storage and corresponding members borrowing from it. */
        std::vector<std::string> names;
        std::vector<Val::Member> members;
        names.reserve(length);
        members.reserve(length);
        for (std::uint32_t index = 0; index < length; ++index) {
            /** @brief Releases the temporary handles used to copy this property. */
            v8::HandleScope handles(isolate);

            /** @brief The enumerated key and its converted property value. */
            const auto key = RequireLocal(keys->Get(context, index)).As<v8::String>();
            names.push_back(ReadString(isolate, key));
            members.push_back(
                {names.back(),
                 CopyFromJavaScript(
                     isolate,
                     context,
                     RequireLocal(object->Get(context, key)),
                     ancestors,
                     remaining)});
        }
        result = Value::TakeObject(std::move(members));
    }
    ancestors.pop_back();
    return result;
}

}  // namespace

/**
 * @brief Allocate a V8 string from explicit UTF-8 bytes.
 * @param isolate Entered isolate.
 * @param text Borrowed bytes, which may contain embedded zeroes.
 * @return Local V8 string.
 */
v8::Local<v8::String> MakeString(v8::Isolate* isolate, std::string_view text) {
    if (text.size() > v8::String::kMaxLength) {
        throw std::runtime_error("text exceeds the V8 string length limit");
    }
    return RequireLocal(
        v8::String::NewFromUtf8(
            isolate,
            text.empty() ? "" : text.data(),
            v8::NewStringType::kNormal,
            static_cast<int>(text.size())));
}

/**
 * @brief Convert UTF-16 contents to owned UTF-8 bytes.
 * @param isolate Entered isolate.
 * @param text Source V8 string.
 * @return Owned UTF-8 bytes.
 */
std::string ReadString(v8::Isolate* isolate, v8::Local<v8::String> text) {
    /** @brief V8-owned UTF-8 buffer valid until this scope exits. */
    const v8::String::Utf8Value utf8(isolate, text);
    if (*utf8 == nullptr) {
        throw std::runtime_error("could not read JavaScript string");
    }
    return std::string(*utf8, utf8.length());
}

/**
 * @brief Copy the source bytes once into a JavaScript ArrayBuffer.
 * @param isolate Entered isolate.
 * @param bytes Native data borrowed until the return.
 * @return Local handle owning its binary storage.
 */
v8::Local<v8::ArrayBuffer> MakeArrayBuffer(v8::Isolate* isolate, std::span<const std::byte> bytes) {
    /**
     * @brief Fresh backing store initialized by copying the complete source.
     */
    const auto buffer = v8::ArrayBuffer::New(
        isolate, bytes.size(), v8::BackingStoreInitializationMode::kUninitialized);
    if (!bytes.empty()) {
        std::memcpy(buffer->Data(), bytes.data(), bytes.size());
    }
    return buffer;
}

/**
 * @brief Convert an entire native transfer value.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed native data.
 * @return Local handle to the converted value.
 */
v8::Local<v8::Value>
ToJavaScript(v8::Isolate* isolate, v8::Local<v8::Context> context, const Value& value) {
    return CopyToJavaScript(isolate, context, value, 0);
}

/**
 * @brief Convert a JavaScript value or select the named top-level fields of a record.
 * @param isolate Entered isolate.
 * @param context Entered context.
 * @param value Borrowed JavaScript value.
 * @param fields Top-level property names to read, or null for a full snapshot.
 * @return Owned native data.
 */
Value FromJavaScript(
    v8::Isolate*           isolate,
    v8::Local<v8::Context> context,
    v8::Local<v8::Value>   value,
    FieldSelection         fields) {
    /** @brief Visited containers on the active recursion path. */
    std::vector<v8::Local<v8::Object>> ancestors;

    /** @brief Remaining allowance for values copied from this input. */
    std::size_t remaining = kMaxTransferNodes;
    if (!fields || !value->IsObject() || value->IsFunction() || value->IsArray() ||
        value->IsSet() || value->IsMap() || value->IsArrayBuffer() || value->IsArrayBufferView()) {
        return CopyFromJavaScript(isolate, context, value, ancestors, remaining);
    }

    /**
     * @brief Retain the root on the traversal path while copying only the declared properties.
     */
    const auto object = value.As<v8::Object>();
    ancestors.push_back(object);
    --remaining;
    std::vector<Val::Member> members;
    members.reserve(fields->size());
    for (const auto name : *fields) {
        /**
         * @brief Release the temporary property handles after copying this member.
         */
        v8::HandleScope handles(isolate);
        const auto      key    = MakeString(isolate, name);
        const auto      exists = object->Has(context, key);
        if (exists.IsNothing()) {
            throw std::runtime_error("could not check a JavaScript record property");
        }
        if (exists.FromJust()) {
            members.push_back(
                {name,
                 CopyFromJavaScript(
                     isolate,
                     context,
                     RequireLocal(object->Get(context, key)),
                     ancestors,
                     remaining)});
        }
    }
    return Value::TakeObject(std::move(members));
}

}  // namespace XOS::Interpreter::Detail
