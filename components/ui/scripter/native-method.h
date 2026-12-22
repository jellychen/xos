/**
 * @file native-method.h
 * @brief Adapts explicitly selected native member signatures to session-owned receivers.
 */

#ifndef COMPONENTS_UI_SCRIPTER_NATIVE_METHOD_H
#define COMPONENTS_UI_SCRIPTER_NATIVE_METHOD_H

namespace XOS::UI::Scripter::Detail {

/**
 * @brief Preserve argument types for the interpreter's ordinary conversion checks.
 * @param method Native method used to deduce the receiver and its argument pack.
 * @return A method pointer on the checked script wrapper.
 */
template <class Proxy, auto Method, class T, class R, class... Args>
constexpr auto Adapt(R (T::*method)(Args...)) {
    static_cast<void>(method);
    return &Proxy::template Invoke<T, Method, Args...>;
}

/**
 * @brief Preserve the exact signature of a native query.
 * @param method Const method used for type deduction only.
 * @return A method pointer on the checked script wrapper.
 */
template <class Proxy, auto Method, class T, class R, class... Args>
constexpr auto Adapt(R (T::*method)(Args...) const) {
    static_cast<void>(method);
    return &Proxy::template Invoke<T, Method, Args...>;
}

/**
 * @brief Explicit allowlist entry for methods with interpreter-compatible arguments.
 */
template <class Proxy, auto Method>
inline constexpr auto kNative = Adapt<Proxy, Method>(Method);

}

#endif
