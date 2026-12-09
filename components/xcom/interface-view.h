/**
 * @file interface-view.h
 * @brief Provides optional named C++ methods over a native interface table.
 */

#ifndef XOS_XCOM_INTERFACE_VIEW_H
#define XOS_XCOM_INTERFACE_VIEW_H

#include "interface.h"

#include <utility>

namespace XOS::Xcom {

template <class Interface>
class XComPtr;

namespace Detail {

/**
 * @brief Invoke a method from a standard-layout ABI table.
 * @tparam Table Type of the complete interface table.
 * @tparam Method Pointer to the selected table field.
 * @tparam Args Types of arguments after the object context.
 * @param value Borrowed nonempty interface handle.
 * @param args Arguments forwarded to the interface method.
 * @return The method's result.
 */
template <class Table, auto Method, class... Args>
decltype(auto) InvokeInterface(const XcomInterface& value, Args&&... args) noexcept(
    noexcept((std::declval<const Table&>().*Method)(value.object_, std::forward<Args>(args)...))) {
    // The base operation pointer is pointer-interconvertible with its enclosing table.
    const auto* table = reinterpret_cast<const Table*>(value.ops_);
    return (table->*Method)(value.object_, std::forward<Args>(args)...);
}

}  // namespace Detail

/**
 * @brief Implements the borrowed C++ view returned by XComPtr's arrow operator.
 * @tparam Interface Tag defining the concrete view and the ABI table.
 * @details Call named methods through an owning XComPtr. The view borrows its reference.
 */
template <class Interface>
class InterfaceView {
public:

    /**
     * @brief Continue arrow lookup on the concrete view for the current expression.
     * @return Borrowed concrete view.
     */
    [[nodiscard]] const Interface* operator->() const noexcept {
        return static_cast<const Interface*>(this);
    }

protected:

    /**
     * @brief Invoke a native table entry from a named C++ view method.
     * @tparam Method Pointer to the selected table field.
     * @tparam Args Types of arguments after the object context.
     * @param args Arguments forwarded to the interface method.
     * @return The method's result.
     */
    template <auto Method, class... Args>
    decltype(auto) Invoke(Args&&... args) const
        noexcept(noexcept(Detail::InvokeInterface<typename Interface::VTable, Method>(
            std::declval<const XcomInterface&>(),
            std::forward<Args>(args)...))) {
        return Detail::InvokeInterface<typename Interface::VTable, Method>(
            handle_, std::forward<Args>(args)...);
    }

private:

    friend class XComPtr<Interface>;

    /**
     * @brief Borrowed handle populated by the owning XComPtr.
     */
    XcomInterface handle_{};
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_INTERFACE_VIEW_H
