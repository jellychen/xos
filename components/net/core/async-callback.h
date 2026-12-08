/**
 * @file async-callback.h
 * @brief Public completion callbacks for asynchronous Net operations.
 */

#ifndef NXR_NET_CORE_ASYNC_CALLBACK_H
#define NXR_NET_CORE_ASYNC_CALLBACK_H

#include <exception>
#include <functional>
#include <optional>
#include <type_traits>

namespace Net {

/**
 * @brief Receive an owned result or the original exception on the shared Net callback thread.
 * @tparam T Operation result type. A void operation reports only its exception, if any.
 * @details A successful value callback receives an engaged optional and a null exception.
 */
template <typename T>
using AsyncCallback = std::conditional_t<
    std::is_void_v<T>,
    std::function<void(std::exception_ptr)>,
    std::function<void(std::optional<T>, std::exception_ptr)>>;

namespace Detail {

template <typename T>
class Completion;

}  // namespace Detail
}  // namespace Net

#endif  // NXR_NET_CORE_ASYNC_CALLBACK_H
