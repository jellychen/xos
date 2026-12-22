/**
 * @file native-call.h
 * @brief Adapts typed C++ callables to interpreter values.
 */

#ifndef COMPONENTS_INTERPRETER_NATIVE_CALL_H
#define COMPONENTS_INTERPRETER_NATIVE_CALL_H

#include "native-arguments.h"

#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Interpreter {

class Object;

namespace Detail {

/**
 * @brief Identifies C++ data or an existing JS object that can be assigned to a property.
 */
template <class T>
concept PropertyValue =
    std::same_as<std::remove_cvref_t<T>, Object> ||
    std::same_as<std::remove_cvref_t<T>, Undefined> ||
    std::same_as<std::remove_cvref_t<T>, ArrayBuffer> || StructuredValue<std::remove_cvref_t<T>> ||
    std::constructible_from<Value, const std::remove_reference_t<T>&>;

/**
 * @brief Identifies owned or borrowed pointers passed by identity through a registered class.
 */
template <class T>
concept NativePointer =
    !PropertyValue<T> && requires(T&& value) { OwnNativeObject(std::forward<T>(value)); };

/**
 * @brief Selects native instance extraction while preserving explicit data converters.
 */
template <class T>
concept NativeInstanceResult = SharedNativePointer<T> && !requires(const Value& value) {
    ValueConverter<T>::FromValue(value);
};

/**
 * @brief Tests whether a callable has a concrete signature that std::function can own.
 */
template <class F>
concept NativeCallable = requires(F&& function) { std::function(std::forward<F>(function)); } &&
                         std::is_copy_constructible_v<std::decay_t<F>>;

/**
 * @brief Deduce the concrete call signature without constructing a function wrapper.
 */
template <NativeCallable F>
using NativeSignature = decltype(std::function(std::declval<F>()));

/**
 * @brief Native callback result before it is converted in the entered JavaScript isolate.
 */
using NativeResult =
    std::variant<Value, std::shared_ptr<ObjectHandle>, NativeObject, ArrayBuffer, Undefined>;

/**
 * @brief Invokes an exposed function with arguments borrowed for the call.
 */
using NativeFunction = std::function<NativeResult(const NativeArguments&)>;

/**
 * @brief Constructs a shared native instance using transferred arguments.
 */
using NativeConstructor = std::function<NativeObject(const NativeArguments&)>;

/**
 * @brief Describes a method or a pair of accessors installed once during registration.
 */
struct NativeMethod {
    /**
     * @brief JavaScript property name.
     */
    std::string name_;

    /**
     * @brief Invoker with a native receiver borrowed for the call.
     */
    using Invoker = std::function<NativeResult(void*, const NativeArguments&)>;

    /**
     * @brief Method body or property getter.
     */
    Invoker invoke_;

    /**
     * @brief Absent for methods, empty for read-only fields, otherwise a property setter.
     */
    std::optional<Invoker> setter_;
};

/**
 * @brief Convert an argument into data or retain it as a JavaScript object.
 * @tparam T Declared C++ parameter type.
 * @param arguments Borrowed argument adapter for the current call.
 * @param index Position of the argument.
 * @return Typed argument. String views borrow scratch data for this call.
 */
template <class T>
auto ReadArgument(const NativeArguments& arguments, std::size_t index) {
    using Argument = std::remove_cvref_t<T>;

    /**
     * @brief Custom converters receive the original transfer representation.
     */
    constexpr bool hasCustomConverter =
        requires(const Value& value) { ValueConverter<Argument>::FromValue(value); };
    if constexpr (OptionalValue<Argument>) {
        // Missing trailing arguments have no engine slot or scratch storage.
        if (index >= arguments.Size()) {
            return Argument{};
        }
        if constexpr (hasCustomConverter) {
            return FromValue<Argument>(arguments.BorrowValue(index));
        } else {
            if (arguments.IsNullish(index)) {
                return Argument{};
            }
            return Argument(
                std::in_place, ReadArgument<typename Argument::value_type>(arguments, index));
        }
    } else if constexpr (std::same_as<Argument, Object>) {
        return Argument(arguments.ReadHandle(index));
    } else if constexpr (std::same_as<Argument, ArrayBuffer>) {
        return arguments.ReadBuffer(index);
    } else if constexpr (NativeInstanceResult<Argument>) {
        using Native = typename Argument::element_type;
        return std::static_pointer_cast<Native>(
            arguments.ReadNativeObject(index, &kNativeType<Native>));
    } else if constexpr (ByteSpan<Argument>) {
        static_assert(
            std::is_const_v<typename Argument::element_type>,
            "native byte views must be read-only");

        /**
         * @brief Buffer borrowed from scratch storage until the callback ends.
         */
        const auto bytes = arguments.BorrowValue(index).GetBuffer();
        if (!bytes ||
            (Argument::extent != std::dynamic_extent && Argument::extent != bytes->size())) {
            throw std::invalid_argument("native byte buffer has an incompatible type or length");
        }
        if constexpr (std::same_as<typename Argument::element_type, const std::byte>) {
            return Argument(std::as_bytes(*bytes));
        } else {
            return Argument(*bytes);
        }
    } else if constexpr (std::same_as<Argument, std::string_view>) {
        if (const auto text = arguments.BorrowValue(index).GetString()) {
            return *text;
        }
        throw std::invalid_argument("native argument has an incompatible type");
    } else if constexpr (std::same_as<Argument, Value> && !hasCustomConverter) {
        return arguments.ReadValue(index);
    } else if constexpr (std::is_arithmetic_v<Argument> && !hasCustomConverter) {
        if constexpr (std::same_as<Argument, std::int32_t>) {
            if (const auto number = arguments.ReadInt32(index)) {
                return *number;
            }
        } else if constexpr (std::same_as<Argument, bool>) {
            if (const auto flag = arguments.ReadBool(index)) {
                return *flag;
            }
        } else if constexpr (std::same_as<Argument, double> || std::same_as<Argument, float>) {
            if (const auto number = arguments.ReadDouble(index)) {
                if constexpr (std::same_as<Argument, double>) {
                    return *number;
                } else if (
                    *number >= std::numeric_limits<float>::lowest() &&
                    *number <= std::numeric_limits<float>::max()) {
                    return static_cast<float>(*number);
                }
            }
        }

        /*
         * Preserve range checks, BigInt support and conversion errors. Scalar results own
         * their storage, so the temporary value can be released immediately.
         */
        return FromValue<Argument>(arguments.ReadValue(index));
    } else {
        return FromValue<Argument>(arguments.BorrowValue(index, SelectFields<Argument>()));
    }
}

}  // namespace Detail

/**
 * @brief Borrow heterogeneous arguments during a synchronous native callback.
 * @details Declare a single const Arguments& parameter. Never retain the reader or its views.
 */
class Arguments final {
public:

    /**
     * @brief Wrap the current engine call without materializing its arguments.
     * @param source Borrowed adapter valid until the callback returns.
     */
    explicit Arguments(const Detail::NativeArguments& source) : source_(source) {
    }

    /**
     * @brief Prevent a borrowed reader from escaping by value.
     * @param other Reader belonging to the active invocation.
     */
    Arguments(const Arguments& other) = delete;

    /**
     * @brief Count supplied arguments.
     * @return Actual argument count, including explicit undefined values.
     */
    [[nodiscard]] std::size_t Size() const noexcept {
        return source_.Size();
    }

    /**
     * @brief Check whether the supplied value is a primitive string.
     * @param index Zero-based argument position.
     * @return False for missing or non-string values.
     */
    [[nodiscard]] bool IsString(std::size_t index) const noexcept {
        return source_.IsString(index);
    }

    /**
     * @brief Read an argument using the same conversions as a typed callback.
     * @tparam T Parameter type, including Object and shared native instances.
     * @param index Zero-based argument position.
     * @return Converted value or an empty optional for an omitted optional parameter.
     * @throws std::exception If a required argument is absent or conversion fails.
     */
    template <class T>
    [[nodiscard]] auto Get(std::size_t index) const {
        if (index >= Size() && !Detail::OptionalValue<std::remove_cvref_t<T>>) {
            throw std::out_of_range("missing native argument");
        }
        return Detail::ReadArgument<T>(source_, index);
    }

private:

    /**
     * @brief Call-local storage owned by the engine.
     */
    const Detail::NativeArguments& source_;
};

namespace Detail {

/**
 * @brief Package C++ data or a retained JavaScript object for crossing the call boundary.
 * @tparam Transfer Argument or result representation.
 * @param value Data or object handle borrowed for conversion.
 * @return Owned data or shared reference to the same JavaScript object.
 */
template <class Transfer = NativeValue, class T>
Transfer MakeNativeValue(T&& value) {
    if constexpr (std::same_as<std::remove_cvref_t<T>, Object>) {
        return std::forward<T>(value).handle_;
    } else if constexpr (
        std::same_as<std::remove_cvref_t<T>, ArrayBuffer> ||
        std::same_as<std::remove_cvref_t<T>, Undefined>) {
        return std::forward<T>(value);
    } else if constexpr (NativePointer<T>) {
        return OwnNativeObject(std::forward<T>(value));
    } else {
        return ToValue(std::forward<T>(value));
    }
}

/**
 * @brief Prepare a value consumed synchronously by a binding, assignment or call.
 * @param value Native data or object handle that stays valid until the operation returns.
 * @return A borrowed text or byte view, or an owned value or object handle.
 */
template <class T>
NativeValue MakeBindingValue(T&& value) {
    using Data = std::remove_cvref_t<T>;
    if constexpr (DirectBuffer<Data>) {
        return std::as_bytes(std::span(value));
    } else if constexpr (
        (std::same_as<Data, std::string> || std::same_as<Data, std::string_view>) &&
        !requires(const Data& text) { ValueConverter<Data>::ToValue(text); }) {
        return std::string_view(value);
    } else {
        return MakeNativeValue(std::forward<T>(value));
    }
}

/**
 * @brief Select whether a script call keeps its object, copies its data, or discards the result.
 * @tparam R Type requested by the C++ caller.
 * @param read Callable that executes the script with a flag controlling result conversion.
 * @param retain Callable that executes the script and retains its result by identity.
 * @param unwrap Callable that reads native ownership from the result for a given type.
 * @param pin Callable pinning ArrayBuffer storage before leaving the engine scope.
 * @return Result in the requested representation.
 */
template <class R, class Read, class Retain, class Unwrap, class Pin>
R ReadScriptResult(Read read, Retain retain, Unwrap unwrap, Pin pin) {
    if constexpr (std::same_as<R, Object>) {
        return retain();
    } else if constexpr (std::same_as<R, ArrayBuffer>) {
        return pin();
    } else if constexpr (NativeInstanceResult<R>) {
        using T = typename R::element_type;
        return std::static_pointer_cast<T>(unwrap(&kNativeType<T>));
    } else if constexpr (std::is_void_v<R>) {
        static_cast<void>(read(false));
    } else {
        return FromValue<R>(read(true));
    }
}

/**
 * @brief Count positional arguments through the last required parameter.
 * @tparam Args Native parameter types in declaration order.
 * @return Minimum arity when only trailing optionals may be omitted.
 */
template <class... Args>
consteval std::size_t RequiredArguments() {
    constexpr std::array<bool, sizeof...(Args)> optional{
        OptionalValue<std::remove_cvref_t<Args>>...};
    auto count = optional.size();
    while (count && optional[count - 1]) {
        --count;
    }
    return count;
}

/**
 * @brief Invoke a callable with arguments in their declared C++ types.
 * @tparam Args Native parameter types in order.
 * @param function Callable borrowed for the invocation.
 * @param arguments Borrowed adapter for the current call.
 * @param indices Argument offsets generated from the parameter pack.
 * @return Original native result, including void.
 */
template <class... Args, class F, std::size_t... Indices>
decltype(auto)
Invoke(F&& function, const NativeArguments& arguments, std::index_sequence<Indices...> indices) {
    static_cast<void>(indices);
    if constexpr (sizeof...(Args) == 1 && (std::same_as<Args, const Arguments&> && ...)) {
        return std::invoke(std::forward<F>(function), Arguments(arguments));
    } else if constexpr (
        sizeof...(Args) == 1 &&
        (std::same_as<std::remove_cvref_t<Args>, std::span<const Value>> && ...)) {
        return std::invoke(std::forward<F>(function), arguments.ReadValues());
    } else {
        if (arguments.Size() < RequiredArguments<Args...>() || arguments.Size() > sizeof...(Args)) {
            throw std::invalid_argument("wrong number of arguments for native binding");
        }

        // List initialization copies arguments in JavaScript order, even when getters run.
        std::tuple<std::remove_cvref_t<Args>...> converted{
            ReadArgument<Args>(arguments, Indices)...};
        return std::apply(std::forward<F>(function), std::move(converted));
    }
}

/**
 * @brief Invoke a native callback and preserve its registered class result when applicable.
 * @tparam R Declared callback return type.
 * @param invoke Callable that invokes the native callback once with prepared arguments.
 * @return Transfer value or original native instance ownership.
 */
template <class R, class F>
NativeResult InvokeResult(F&& invoke) {
    using Result = std::remove_cvref_t<R>;
    if constexpr (PropertyValue<Result>) {
        return MakeNativeValue<NativeResult>(std::forward<F>(invoke)());
    } else if constexpr (requires { OwnNativeObject(std::declval<R>()); }) {
        return OwnNativeObject(std::forward<F>(invoke)());
    } else if constexpr (std::is_class_v<Result> && !std::is_reference_v<R>) {
        return OwnNativeValue<Result>(std::forward<F>(invoke));
    } else {
        return MakeNativeValue<NativeResult>(std::forward<F>(invoke)());
    }
}

/**
 * @brief Invoke a native function and package its result for JavaScript.
 * @tparam R Native return type.
 * @tparam Args Native parameter types in order.
 * @param function Callable borrowed for the invocation.
 * @param arguments Borrowed adapter for the current call.
 * @return Data or an object handle, with null representing a void result.
 */
template <class R, class... Args, class F>
NativeResult InvokeFunction(F&& function, const NativeArguments& arguments) {
    // A callback may return a reference or view into the converted argument tuple.
    return Invoke<Args...>(
        [&function](auto&&... values) -> NativeResult {
            if constexpr (std::is_void_v<R>) {
                std::invoke(std::forward<F>(function), std::forward<decltype(values)>(values)...);
                return Value{};
            } else {
                return InvokeResult<R>([&]() -> decltype(auto) {
                    return std::invoke(
                        std::forward<F>(function), std::forward<decltype(values)>(values)...);
                });
            }
        },
        arguments,
        std::index_sequence_for<Args...>{});
}

/**
 * @brief Store the original callable in the interpreter's argument adapter.
 * @param function Callback forwarded into the adapter.
 * @param signature Deduced callback signature used for argument and result conversion.
 * @return Callback accepting transferred values.
 * @throws std::invalid_argument If the callable is empty.
 */
template <class R, class... Args, class F>
NativeFunction AdaptFunction(
    F&&                                           function,
    std::type_identity<std::function<R(Args...)>> signature) {
    static_cast<void>(signature);
    using Callable = std::decay_t<F>;
    if constexpr (
        std::is_pointer_v<Callable> || std::same_as<Callable, std::function<R(Args...)>>) {
        const Callable& target = function;
        if (!target) {
            throw std::invalid_argument("native function is empty");
        }
    }
    return [function = std::forward<F>(function)](const NativeArguments& arguments) mutable {
        return InvokeFunction<R, Args...>(function, arguments);
    };
}

/**
 * @brief Deduce a callback signature without creating an intermediate std::function.
 * @param function Callback forwarded into the owning argument adapter.
 * @return Callback accepting transferred values.
 */
template <NativeCallable F>
NativeFunction AdaptFunction(F&& function) {
    return AdaptFunction(std::forward<F>(function), std::type_identity<NativeSignature<F>>{});
}

}  // namespace Detail
}  // namespace XOS::Interpreter

#endif  // COMPONENTS_INTERPRETER_NATIVE_CALL_H
