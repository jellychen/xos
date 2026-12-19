/**
 * @file native-call.h
 * @brief Compiles a typed Python entry point for each bound callable.
 */

#ifndef COMPONENTS_INTERPRETER_PY_NATIVE_CALL_H
#define COMPONENTS_INTERPRETER_PY_NATIVE_CALL_H

#include "arguments.h"

#include <functional>

namespace XOS::Python::Detail {

/**
 * @brief Signature of a positional entry point with borrowed VM arguments.
 */
using Entry = Handle (*)(Handle, Handle const*, std::ptrdiff_t);

/**
 * @brief Signature of an opt-in entry point taking a tuple and a keyword dictionary.
 */
using DynamicEntry = Handle (*)(Handle, Handle, Handle);

/**
 * @brief Short, homogeneous signatures that can cross a shared library in one call.
 */
template <class T, class... Args>
concept NumericCall =
    (std::same_as<T, int> || std::same_as<T, unsigned> || std::same_as<T, std::int64_t> ||
     std::same_as<T, std::uint64_t> || std::same_as<T, float> || std::same_as<T, double>) &&
    sizeof...(Args) <= 4 && (std::same_as<T, std::remove_cvref_t<Args>> && ...);

/**
 * @brief Multiple arguments that can be checked together without type promotion.
 */
template <class... Args>
concept NumericArguments =
    sizeof...(Args) >= 2 && NumericCall<std::common_type_t<Args...>, Args...>;

/**
 * @brief Convert a fixed group of numeric operands in one library call.
 * @param args Borrowed VM arguments with exactly N entries.
 * @return Checked native arguments in their original order.
 * @throws std::exception On the first invalid operand.
 */
template <class T, std::size_t N>
[[nodiscard]] std::array<T, N> ReadNumbers(Handle const* args);

/**
 * @brief Register a direct entry point and retain any captured state with the callable.
 * @param name UTF-8 function name copied at registration.
 * @param entry Direct positional adapter or null for dynamic calls.
 * @param dynamic Tuple and keyword adapter or null for fixed signatures.
 * @param target Callable storage moved into the function, empty for static bindings.
 * @return Owned native function.
 * @throws std::exception For invalid names or allocation failure.
 */
[[nodiscard]] Owned
Function(std::string_view name, Entry entry, DynamicEntry dynamic, std::shared_ptr<void> target);

/**
 * @brief Borrow a stateful callable from its private function owner.
 * @param self Owner supplied by the VM.
 * @return Target pointer valid throughout the enclosing dispatch.
 */
[[nodiscard]] void* Target(Handle self) noexcept;

/**
 * @brief Report a positional argument count mismatch.
 * @param expected Number required by the concrete signature.
 * @param actual Number supplied by Python.
 * @return Null with a pending TypeError.
 */
[[nodiscard]] Handle WrongArity(std::size_t expected, std::ptrdiff_t actual) noexcept;

/**
 * @brief Translate the currently handled C++ exception at the VM boundary.
 * @return Null with the corresponding Python exception set.
 */
[[nodiscard]] Handle TranslateException() noexcept;

/**
 * @brief Deduce the argument list of a free function without storing it.
 * @param function Function pointer used in an unevaluated expression.
 * @return Function type tag.
 */
template <class R, class... Args>
auto Signature(R (*function)(Args...)) -> std::type_identity<R(Args...)>;

/**
 * @brief Deduce the explicit argument list of a mutable member function.
 * @param method Member pointer used only for type deduction.
 * @return Function type tag without the receiver.
 */
template <class C, class R, class... Args>
auto Signature(R (C::*method)(Args...)) -> std::type_identity<R(Args...)>;

/**
 * @brief Deduce the explicit argument list of a const member function.
 * @param method Member pointer used only for type deduction.
 * @return Function type tag without the receiver.
 */
template <class C, class R, class... Args>
auto Signature(R (C::*method)(Args...) const) -> std::type_identity<R(Args...)>;

/**
 * @brief Extract a unique call operator from a lambda or callable object.
 * @param function Callable used only for type deduction.
 * @return Function type tag for its concrete signature.
 */
template <class F>
auto Signature(const F& function) -> decltype(Signature(&F::operator()));

/**
 * @brief A callable with one concrete signature and no unbound receiver.
 */
template <class F>
concept Callable =
    !std::is_member_pointer_v<std::decay_t<F>> && requires(F& function) { Signature(function); };

/**
 * @brief Borrow views and native receivers only while their Python arguments are pinned.
 * @param value Argument supplied by the VM.
 * @return Native value, pinned view or checked receiver reference.
 * @throws std::exception On a conversion failure.
 */
template <class T>
decltype(auto) Argument(Handle value) {
    using U = std::remove_cvref_t<T>;
    if constexpr (std::same_as<U, std::string_view>) {
        return ReadText(value);
    } else if constexpr (std::same_as<U, std::span<const std::byte>>) {
        return ReadBytes(value);
    } else if constexpr (kMemberOf<U, std::reference_wrapper>) {
        using Receiver = typename U::type;
        return std::ref(*static_cast<Receiver*>(Instance(value, typeid(Receiver)).get()));
    } else {
        return Read<U>(value);
    }
}

/**
 * @brief Expand the VM argument array directly into a native call.
 * @param function Concrete callable, borrowed without a type-erased dispatch.
 * @param args Converted arguments pinned until the result is encoded.
 * @return New reference transferred to the VM.
 * @throws std::exception On conversion or invocation failure.
 */
template <class F, class... Args>
Handle Invoke(F&& function, Args&&... args) {
    using Result = std::remove_cvref_t<std::invoke_result_t<F&, Args...>>;
    if constexpr (std::is_void_v<Result>) {
        std::invoke(function, std::forward<Args>(args)...);
        return None().Take();
    } else if constexpr (Number<Result>) {
        /*
         * The numeric constructor already returns exactly what the VM expects,
         * including null on error. This permits a direct tail call.
         */
        return MakeNumber(std::invoke(function, std::forward<Args>(args)...));
    } else {
        /*
         * Encode the result in the same full expression so a returned view can still
         * refer to a temporary argument, including legacy UTF-8 storage.
         */
        return Write(std::invoke(function, std::forward<Args>(args)...)).Take();
    }
}

/**
 * @brief Generate the actual C entry point with the target and conversions known statically.
 * @param self Private owner of a stateful callable.
 * @param args Positional inputs borrowed for this call.
 * @param count Number of supplied inputs.
 * @return New result reference or null with a pending Python exception.
 */
template <auto Resolve, class... Args>
Handle Dispatch(Handle self, Handle const* args, std::ptrdiff_t count) noexcept {
    if (count != static_cast<std::ptrdiff_t>(sizeof...(Args))) [[unlikely]] {
        return WrongArity(sizeof...(Args), count);
    }
    try {
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            if constexpr (NumericArguments<Args...>) {
                auto values = ReadNumbers<std::common_type_t<Args...>, sizeof...(Args)>(args);
                return Invoke(Resolve(self), std::move(values[I])...);
            } else {
                return Invoke(Resolve(self), Argument<Args>(args[I])...);
            }
        }(std::index_sequence_for<Args...>{});
    } catch (...) {
        return TranslateException();
    }
}

/**
 * @brief Convert only the positional prefix and expose the remaining inputs as a view.
 * @param self Function state owned by the VM.
 * @param args Positional tuple including an optional receiver.
 * @param keywords Keyword dictionary or null for positional-only calls.
 * @return New result or null with an exception pending.
 */
template <auto Resolve, class... Args>
Handle DispatchDynamic(Handle self, Handle args, Handle keywords) noexcept {
    using Params = std::tuple<Args...>;
    /*
     * A single trailing argument view makes dynamic arity explicit in the signature.
     */
    constexpr auto kFixed = sizeof...(Args) - 1;
    static_assert(
        std::same_as<std::tuple_element_t<kFixed, Params>, const Arguments&>,
        "use const Arguments& as the last callback parameter");
    try {
        const auto count = Count(args);
        if (count < kFixed) {
            throw std::invalid_argument("missing fixed positional arguments");
        }
        const Arguments remaining(args, keywords, kFixed, count - kFixed);
        return [&]<std::size_t... I>(std::index_sequence<I...>) {
            return Invoke(
                Resolve(self),
                Argument<std::tuple_element_t<I, Params>>(Element(args, I))...,
                remaining);
        }(std::make_index_sequence<kFixed>{});
    } catch (...) {
        return TranslateException();
    }
}

/**
 * @brief Select a calling convention at registration without a branch on the call path.
 * @param name Name copied into the built-in function.
 * @param target Captured state, empty for static targets.
 * @return Owned function.
 * @throws std::exception If registration fails.
 */
template <auto Resolve, class... Args>
Owned Register(std::string_view name, std::shared_ptr<void> target) {
    if constexpr ((std::same_as<std::remove_cvref_t<Args>, Arguments> || ...)) {
        return Function(name, nullptr, &DispatchDynamic<Resolve, Args...>, std::move(target));
    } else {
        return Function(name, &Dispatch<Resolve, Args...>, nullptr, std::move(target));
    }
}

/**
 * @brief Bind a compile-time function directly to its specialized entry point.
 * @param name Python function name copied during registration.
 * @return Owned function object.
 * @throws std::exception If registration fails.
 */
template <auto Function>
    requires Callable<decltype(Function)>
Owned Bind(std::string_view name) {
    if constexpr (std::is_pointer_v<decltype(Function)>) {
        static_assert(Function != nullptr, "null native function");
    }
    return [name]<class R, class... Args>(std::type_identity<R(Args...)>) {
        /*
         * No private state access is needed when the target is known at compile time.
         */
        constexpr auto kResolve = [](Handle) { return Function; };
        return Register<kResolve, Args...>(name, {});
    }(decltype(Signature(Function)){});
}

/**
 * @brief Retain a concrete free function or move-only closure without wrapping its call.
 * @param name Python key copied during registration.
 * @param value Function, closure or ordinary data.
 * @return Owned Python function or value.
 * @throws std::exception If the callable is null or conversion fails.
 */
template <class T>
Owned Bind(std::string_view name, T&& value) {
    if constexpr (Callable<T>) {
        using F = std::decay_t<T>;
        if constexpr (std::is_pointer_v<F> || kMemberOf<F, std::function>) {
            if (!value) {
                throw std::invalid_argument("empty native callable");
            }
        }
        if constexpr (std::is_empty_v<F> && requires { std::integral_constant<F, F{}>{}; }) {
            return Bind<F{}>(name);
        }
        return [&]<class R, class... Args>(std::type_identity<R(Args...)>) {
            /*
             * Look up a captured closure by address without copying its owner.
             */
            constexpr auto kResolve = [](Handle self) -> F& {
                return *static_cast<F*>(Target(self));
            };
            return Register<kResolve, Args...>(name, std::make_shared<F>(std::forward<T>(value)));
        }(decltype(Signature(value)){});
    } else {
        return Write(std::forward<T>(value));
    }
}

}

#endif
