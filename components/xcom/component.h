/**
 * @file component.h
 * @brief Adapts ordinary C++ implementation classes to XCOM interfaces.
 */

#ifndef XOS_XCOM_COMPONENT_H
#define XOS_XCOM_COMPONENT_H

#include "synchronized-implements.h"

#include <functional>
#include <type_traits>
#include <utility>

namespace XOS::Xcom {

/**
 * @brief Owns a C++ implementation and exposes its methods through generated interfaces.
 * @tparam Implementation Plain C++ class providing the interface methods.
 * @tparam Interfaces Generated interface tags.
 * @details Interface calls on one component are serialized, with same-thread reentry allowed.
 *          The wrapped implementation retains its normal constructors and destructor.
 */
template <class Implementation, class... Interfaces>
class Component final
    : public SynchronizedImplements<Component<Implementation, Interfaces...>, Interfaces...> {
public:

    /**
     * @brief Source of member functions in the interface table.
     */
    using XComImplementation = Implementation;

    /**
     * @brief Initialize the implementation directly with ordinary C++ arguments.
     * @tparam Args Constructor argument types.
     * @param args Arguments forwarded to the implementation's constructor.
     * @details Exceptions from the implementation's constructor propagate.
     */
    template <class... Args>
        requires std::is_constructible_v<Implementation, Args...>
    explicit Component(Args&&... args) noexcept(
        std::is_nothrow_constructible_v<Implementation, Args...>)
        : implementation_(std::forward<Args>(args)...) {
    }

    /**
     * @brief Invoke the implementation's member function at the native ABI boundary.
     * @tparam Method Nonthrowing member function of the implementation.
     * @tparam Args Native ABI argument types.
     * @param object Live component context.
     * @param args Arguments received from the ABI caller.
     * @return Result of the implementation method.
     */
    template <auto Method, class... Args>
    static auto XCOM_CALL Bind(void* object, Args... args) noexcept
        -> std::invoke_result_t<decltype(Method), Implementation&, Args...> {
        static_assert(std::is_nothrow_invocable_v<decltype(Method), Implementation&, Args...>);
        auto& self = *static_cast<Component*>(object);
        return Component::WithInterfaceLock(self, [&]() noexcept {
            return std::invoke(Method, self.implementation_, std::forward<Args>(args)...);
        });
    }

private:

    /**
     * @brief Owned C++ implementation, used under the component's interface lock.
     */
    Implementation implementation_;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_COMPONENT_H
