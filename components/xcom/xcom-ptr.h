/**
 * @file xcom-ptr.h
 * @brief Owns XCOM interface references and pins their defining native image.
 */

#ifndef XOS_XCOM_XCOM_PTR_H
#define XOS_XCOM_XCOM_PTR_H

#include "interface-view.h"
#include "module-image.h"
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
[[nodiscard]] inline XComStatus ValidateInterface(
    XComStatus           status,
    const XComInterface& value) noexcept {
    if (status != XCOM_OK) {
        return status;
    }
    if (!value.object_ || !value.ops_ || !value.ops_->query_interface_ || !value.ops_->add_ref_ ||
        !value.ops_->release_) {
        return XCOM_INVALID_COMPONENT;
    }
    return XCOM_OK;
}

/**
 * @brief Adapt a mismatched table once, keeping the code and table in the same owner.
 * @tparam Interface Expected generated view.
 * @param value Owned interface with a validated prefix.
 * @param image Native module lifetime, created on demand for a linked adapter.
 * @return XCOM_OK with a bound local table, or a compatibility or allocation error.
 */
template <class Interface>
[[nodiscard]] XComStatus AdaptInterface(
    XComInterface&                value,
    std::shared_ptr<ModuleImage>& image) noexcept {
    if constexpr (requires {
                      Interface::layout_;
                      typename Interface::Methods;
                  }) {
        if (!value.ops_->layout_->find_) {
            return XCOM_ABI_MISMATCH;
        }
#if XCOM_HAS_CXX_EXCEPTIONS
        try {
#endif
            if (!image) {
                image = std::make_shared<ModuleImage>();
            }
            if (const auto* adapted = image->Adapt<Interface>(value.ops_)) {
                value.ops_ = adapted;
                return XCOM_OK;
            }
#if XCOM_HAS_CXX_EXCEPTIONS
        } catch (const std::bad_alloc&) {
            return XCOM_OUT_OF_MEMORY;
        } catch (...) {
            return XCOM_INVALID_COMPONENT;
        }
#endif
    }
    return XCOM_ABI_MISMATCH;
}

/**
 * @brief Validate or adapt an acquired handle before the first business method is called.
 * @tparam Interface Expected view.
 * @param value Validated owned handle, released and cleared on failure.
 * @param image Owner pinning the provider and optional consumer table.
 * @return XCOM_OK if the requested methods are callable, otherwise a binding error.
 */
template <class Interface>
[[nodiscard]] XComStatus BindInterface(
    XComInterface&                value,
    std::shared_ptr<ModuleImage>& image) noexcept {
    if constexpr (requires { Interface::signature_; }) {
        /*
         * Matching signatures include the IID. Keep this path free of callbacks, allocations
         * and locks. Only a mismatch requires per-method binding.
         */
        const auto* layout        = value.ops_->layout_;
        const bool  sameInterface = layout && layout->id_ == Interface::id_;
        if (sameInterface && layout->signature_ == Interface::signature_) {
            return XCOM_OK;
        }
        const auto status =
            sameInterface ? AdaptInterface<Interface>(value, image) : XCOM_ABI_MISMATCH;
        if (status != XCOM_OK) {
            value.ops_->release_(value.object_);
            value = {};
        }
        return status;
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
     * @brief Retain the incoming object and image before releasing the previous ones.
     * @param other Owner that remains valid after the assignment.
     * @return This pointer.
     */
    XComPtr& operator=(const XComPtr& other) noexcept {
        if (this != &other) {
            XComPtr(other).Swap(*this);
        }
        return *this;
    }

    /**
     * @brief Transfer an existing reference without retaining the incoming object.
     * @param other Source emptied on transfer. Self-move preserves the current reference.
     * @return This pointer.
     */
    XComPtr& operator=(XComPtr&& other) noexcept {
        if (this != &other) {
            XComPtr(std::move(other)).Swap(*this);
        }
        return *this;
    }

    /**
     * @brief Exchange complete ownership without invoking either object's callbacks.
     * @param other Owner to exchange with this pointer.
     */
    void Swap(XComPtr& other) noexcept {
        std::swap(value_, other.value_);
        image_.swap(other.image_);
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
    [[nodiscard]] const XComInterface& Borrow() const noexcept {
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
            std::declval<const XComInterface&>(),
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
    [[nodiscard]] XComStatus QueryInterface(XComPtr<Other>& result) const noexcept {
        /*
         * Complete both calls before replacing result, which may alias this pointer.
         */
        XComInterface value{};
        auto          status = XComStatus{XCOM_INVALID_ARGUMENT};
        if (value_.ops_) {
            status = Detail::ValidateInterface(
                value_.ops_->query_interface_(value_.object_, &Other::id_, &value), value);
        }
        if (status == XCOM_OK) {
            auto image = image_;
            status     = Detail::BindInterface<Other>(value, image);
            result     = XComPtr<Other>(value, std::move(image));
        } else {
            result.Reset();
        }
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
    [[nodiscard]] XComPtr<Other> AdoptRelated(XComInterface value) const noexcept {
        auto image = image_;
        if (Detail::ValidateInterface(XCOM_OK, value) != XCOM_OK ||
            Detail::BindInterface<Other>(value, image) != XCOM_OK) {
            return {};
        }
        return XComPtr<Other>(value, std::move(image));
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
    XComPtr(XComInterface value, std::shared_ptr<Detail::ModuleImage> image) noexcept
        : value_(value), image_(value.ops_ ? std::move(image) : nullptr) {
    }

    /**
     * @brief Interface and object address covered by this reference.
     */
    XComInterface value_{};

    /**
     * @brief Shared loader reference held until the interface's Release call returns.
     */
    std::shared_ptr<Detail::ModuleImage> image_;
};

/**
 * @brief Compare component identity across interface types and adapted method tables.
 * @tparam Left First interface tag.
 * @tparam Right Second interface tag.
 * @param left First owning view.
 * @param right Second owning view.
 * @return True when both queries yield the same live Supports identity. An empty
 *         pointer or a failed query always gives false.
 */
template <class Left, class Right>
[[nodiscard]] bool SameObject(const XComPtr<Left>& left, const XComPtr<Right>& right) noexcept {
    if (!left || !right) {
        return false;
    }
    const auto leftBase  = left.template As<Supports>();
    const auto rightBase = right.template As<Supports>();
    return leftBase && rightBase && leftBase.Borrow().object_ == rightBase.Borrow().object_ &&
           leftBase.Borrow().ops_ == rightBase.Borrow().ops_;
}

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_XCOM_PTR_H
