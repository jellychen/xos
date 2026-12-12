/**
 * @file xcom-ptr.h
 * @brief Owns XCOM interface references and pins their defining native image.
 */

#ifndef XOS_XCOM_XCOM_PTR_H
#define XOS_XCOM_XCOM_PTR_H

#include "interface-view.h"
#include "supports.h"

#include <cstddef>
#include <memory>
#include <type_traits>
#include <utility>

namespace XOS::Xcom {

class Registry;

namespace Detail {

/**
 * @brief Validate the ownership contract of an interface-producing callback.
 * @param status Status returned by the callback.
 * @param value Handle returned by the callback.
 * @return The callback status, or XCOM_INVALID_COMPONENT for an invalid successful result.
 */
[[nodiscard]] inline XcomStatus ValidateInterface(
    XcomStatus           status,
    const XcomInterface& value) noexcept {
    if (status != XCOM_OK) {
        return status;
    }
    if (!value.object_ || !value.ops_ || !value.ops_->query_interface_ || !value.ops_->add_ref_ ||
        !value.ops_->release_) {
        return XCOM_INVALID_COMPONENT;
    }
    return XCOM_OK;
}

}  // namespace Detail

/**
 * @brief Owns one reference to the specified XCOM interface.
 * @tparam Interface Tag declaring id_ and VTable.
 * @details Distinct pointers can be used concurrently. Synchronize mutation and destruction
 *          of the same pointer, or publish it through AtomicXComPtr. Calls follow the thread
 *          contract of the component.
 */
template <class Interface = Supports>
class XComPtr final {
public:

    /**
     * @brief Construct an empty pointer.
     */
    XComPtr() noexcept = default;

    /**
     * @brief Accept nullptr wherever an empty owning pointer is expected.
     */
    XComPtr(std::nullptr_t) noexcept {
    }

    /**
     * @brief Retain the interface and its native image, if any.
     * @param other Pointer to copy.
     */
    XComPtr(const XComPtr& other) noexcept : value_(other.value_), image_(other.image_) {
        if (value_.ops_) {
            value_.ops_->add_ref_(value_.object_);
        }
    }

    /**
     * @brief Transfer ownership and empty the source.
     * @param other Pointer to move from.
     */
    XComPtr(XComPtr&& other) noexcept
        : value_(std::exchange(other.value_, {})), image_(std::move(other.image_)) {
    }

    /**
     * @brief Replace this pointer using a copy or move prepared by the caller.
     * @param other Incoming ownership.
     * @return This pointer.
     */
    XComPtr& operator=(XComPtr other) noexcept {
        std::swap(value_, other.value_);
        image_.swap(other.image_);
        return *this;
    }

    /**
     * @brief Release the object while its native image still has a live owner.
     */
    ~XComPtr() {
        if (value_.ops_) {
            value_.ops_->release_(value_.object_);
        }
    }

    /**
     * @brief Check whether this pointer owns an interface.
     * @return True for a nonempty pointer.
     */
    [[nodiscard]] explicit operator bool() const noexcept {
        return value_.ops_ != nullptr;
    }

    /**
     * @brief Compare this pointer with nullptr in either operand order.
     * @return True if the pointer is empty.
     */
    [[nodiscard]] bool operator==(std::nullptr_t) const noexcept {
        return !value_.ops_;
    }

    /**
     * @brief Release this reference and empty the pointer.
     */
    void Reset() noexcept {
        *this = XComPtr{};
    }

    /**
     * @brief Borrow the C ABI handle for the life of this reference.
     * @return A borrowed interface handle, or an empty handle.
     */
    [[nodiscard]] const XcomInterface& Borrow() const noexcept {
        return value_;
    }

    /**
     * @brief Borrow a named C++ view for direct access to interface methods.
     * @return Non-owning view for the current expression.
     * @pre This pointer is nonempty and Interface derives from InterfaceView.
     */
    [[nodiscard]] Interface operator->() const noexcept
        requires std::is_base_of_v<InterfaceView<Interface>, Interface>
    {
        static_assert(
            std::is_trivially_copyable_v<Interface> &&
            std::is_nothrow_default_constructible_v<Interface>);
        Interface view{};
        view.handle_ = value_;
        return view;
    }

    /**
     * @brief Invoke a typed operation directly through its ABI table.
     * @tparam Method Pointer to a function-pointer field in the interface's table.
     * @tparam Args Types of the arguments forwarded after the object context.
     * @param args Arguments specified by the interface.
     * @return The interface method's result.
     * @pre This pointer is nonempty.
     */
    template <auto Method, class... Args>
    decltype(auto) Call(Args&&... args) const
        noexcept(noexcept(Detail::InvokeInterface<typename Interface::VTable, Method>(
            std::declval<const XcomInterface&>(),
            std::forward<Args>(args)...))) {
        return Detail::InvokeInterface<typename Interface::VTable, Method>(
            value_, std::forward<Args>(args)...);
    }

    /**
     * @brief Acquire a different interface on the same component.
     * @tparam Other Target interface tag.
     * @param result Receives ownership on success and is cleared on failure.
     * @return XCOM_OK, XCOM_NO_INTERFACE, or another XCOM error.
     */
    template <class Other>
    [[nodiscard]] XcomStatus QueryInterface(XComPtr<Other>& result) const noexcept {
        // The callback must finish before replacing result, which may alias this pointer.
        XcomInterface value{};
        const auto    status =
            value_.ops_
                   ? Detail::ValidateInterface(
                      value_.ops_->query_interface_(value_.object_, &Other::id_, &value), value)
                   : XCOM_INVALID_ARGUMENT;
        result = status == XCOM_OK ? XComPtr<Other>(value, image_) : XComPtr<Other>{};
        return status;
    }

    /**
     * @brief Get another interface when the caller only needs to know whether it exists.
     * @tparam Other Target interface tag.
     * @return An owning pointer, or an empty pointer when the query fails.
     */
    template <class Other>
    [[nodiscard]] XComPtr<Other> As() const noexcept {
        XComPtr<Other> result;
        static_cast<void>(QueryInterface(result));
        return result;
    }

    /**
     * @brief Take an owned ABI handle returned by one of this object's methods.
     * @tparam Other Interface tag matching the returned handle.
     * @param value Owned handle returned by the method.
     * @return Pointer that shares the caller's native image ownership.
     * @pre A nonempty handle belongs to the same image or is valid for the process lifetime.
     */
    template <class Other>
    [[nodiscard]] XComPtr<Other> AdoptRelated(XcomInterface value) const noexcept {
        return XComPtr<Other>(value, image_);
    }

private:

    template <class>
    friend class XComPtr;
    friend class Registry;
    template <class Object, class Requested, class... Args>
    friend XComPtr<Requested> Make(Args&&... args);

    /**
     * @brief Take an already-owned interface and retain its image.
     * @param value Owned interface from a factory or query, or an empty handle.
     * @param image Shared loader lifetime, empty for static components.
     */
    XComPtr(XcomInterface value, std::shared_ptr<const void> image) noexcept
        : value_(value), image_(value.ops_ ? std::move(image) : nullptr) {
    }

    /**
     * @brief Interface and object address covered by this reference.
     */
    XcomInterface value_{};

    /**
     * @brief Shared loader reference held until the interface's Release call returns.
     */
    std::shared_ptr<const void> image_;
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_XCOM_PTR_H
