/**
 * @file synchronized-implements.h
 * @brief Serializes calls to a component's generated interface methods.
 */

#ifndef XOS_XCOM_SYNCHRONIZED_IMPLEMENTS_H
#define XOS_XCOM_SYNCHRONIZED_IMPLEMENTS_H

#include "implements.h"
#include "thread-model.h"

#if !XCOM_SINGLE_THREADED
#include <mutex>
#endif
#include <type_traits>
#include <utility>

namespace XOS::Xcom {

/**
 * @brief Serializes a component's generated interface calls on a per-object lock.
 * @tparam Object Final class that publicly derives from this helper.
 * @tparam Interfaces Interface tags implemented by the class.
 * @details Calls through any of the object's generated interfaces share the lock.
 *          The same thread may reenter that object. Direct C++ calls and background
 *          work follow the component's own synchronization contract.
 */
template <class Object, class... Interfaces>
class SynchronizedImplements : public Implements<Object, Interfaces...> {
public:

    /**
     * @brief Run a bound member under the object's interface lock.
     * @tparam Method Component member function.
     * @tparam Args ABI argument types after the object pointer.
     * @param object Live component context.
     * @param args Arguments forwarded to the bound member.
     * @return Result of the component method.
     */
    template <auto Method, class... Args>
    static auto XCOM_CALL Bind(void* object, Args... args) noexcept
        -> std::invoke_result_t<decltype(Method), Object&, Args...> {
        return WithInterfaceLock(*static_cast<Object*>(object), [&]() noexcept {
            return Implements<Object, Interfaces...>::template Bind<Method>(
                object, std::forward<Args>(args)...);
        });
    }

protected:

    /**
     * @brief Run a method thunk under this component's reentrant interface lock.
     * @tparam Operation Callback type returning the ABI result.
     * @param object Component whose methods share the lock.
     * @param operation Nonthrowing bound method invocation.
     * @return Result of the bound method.
     */
    template <class Operation>
    static decltype(auto) WithInterfaceLock(Object& object, Operation&& operation) noexcept {
#if !XCOM_SINGLE_THREADED
        auto&                 instance = static_cast<SynchronizedImplements&>(object);
        const std::lock_guard lock(instance.method_mutex_);
#else
        static_cast<void>(object);
#endif
        return std::forward<Operation>(operation)();
    }

private:

#if !XCOM_SINGLE_THREADED
    /**
     * @brief One reentrant call lock shared by all generated methods of this object.
     */
    std::recursive_mutex method_mutex_;
#endif
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_SYNCHRONIZED_IMPLEMENTS_H
