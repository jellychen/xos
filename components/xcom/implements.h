/**
 * @file implements.h
 * @brief Generates native interface dispatch, reference counting and factories for C++ objects.
 */

#ifndef XOS_XCOM_IMPLEMENTS_H
#define XOS_XCOM_IMPLEMENTS_H

#include "supports.h"

#include <array>
#include <atomic>
#include <cstddef>
#include <exception>
#include <functional>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

namespace XOS::Xcom {

template <class Interface>
class XComPtr;

/**
 * @brief Implements the canonical identity and interface dispatch of a component.
 * @tparam Object Final class that is publicly derived from this helper.
 * @tparam Interfaces Tags with a UUID and a constexpr table_ initialized for Object.
 * @details Each table starts with an XComInterfaceOps member named base_, initialized by
 *          Operations(). The helper serializes lifetime changes across threads.
 */
template <class Object, class... Interfaces>
class Implements {
public:

    /**
     * @brief First declared interface for local construction, or Supports for an empty list.
     */
    using XComPrimaryInterface = std::tuple_element_t<0, std::tuple<Interfaces..., Supports>>;

    /**
     * @brief Build the common prefix of any interface table for Object.
     * @param layout Generated method metadata, null for a fixed handwritten table.
     * @return Compile-time lifetime and interface-discovery operations.
     */
    [[nodiscard]] static constexpr XComInterfaceOps Operations(
        const XComInterfaceLayout* layout = nullptr) noexcept {
        return {&Query, &Retain, &Release, layout};
    }

    /**
     * @brief Adapt a noexcept C++ member method to the native ABI calling convention.
     * @tparam Method Member function of Object to call.
     * @tparam Args Plain ABI parameter types after the context pointer.
     * @param object Opaque pointer supplied by QueryInterface or the factory.
     * @param args Interface method parameters.
     * @return The member method's result.
     */
    template <auto Method, class... Args>
    static auto XCOM_CALL Bind(void* object, Args... args) noexcept
        -> std::invoke_result_t<decltype(Method), Object&, Args...> {
        static_assert(std::is_nothrow_invocable_v<decltype(Method), Object&, Args...>);
        return std::invoke(Method, *static_cast<Object*>(object), std::forward<Args>(args)...);
    }

    /**
     * @brief Construct Object and return the requested interface with one owned reference.
     * @param id Requested interface ID, which must be non-null.
     * @param result Interface output, cleared on failure when provided.
     * @return XCOM_OK or an argument, allocation, construction or interface error.
     */
    [[nodiscard]] static XComStatus XCOM_CALL Create(const Id* id, XComInterface* result) noexcept {
        if (!result) {
            return XCOM_INVALID_ARGUMENT;
        }
        *result = {};
        if (!id) {
            return XCOM_INVALID_ARGUMENT;
        }

        // Unsupported requests never enter the constructor.
        const auto* table = FindInterface(*id);
        if (!table) {
            return XCOM_NO_INTERFACE;
        }
#if XCOM_HAS_CXX_EXCEPTIONS
        try {
            *result = Construct(table);
            return XCOM_OK;
        } catch (const std::bad_alloc&) {
            return XCOM_OUT_OF_MEMORY;
        } catch (...) {
            return XCOM_FACTORY_FAILED;
        }
#else
        *result = Construct(table);
        return result->object_ ? XCOM_OK : XCOM_OUT_OF_MEMORY;
#endif
    }

protected:

    /**
     * @brief Start an object with the factory's initial reference.
     */
    Implements() noexcept = default;

    /**
     * @brief Allow the final object's destructor to release the base.
     */
    ~Implements() = default;

private:

    template <class Concrete, class Interface, class... Args>
    friend XComPtr<Interface> Make(Args&&... args);

    /**
     * @brief Construct a local object for an interface known at compile time.
     * @tparam Interface Interface requested by the caller.
     * @tparam Args Constructor argument types.
     * @param args Constructor arguments to forward.
     * @return Owning handle or an empty handle if nothrow allocation fails.
     * @details Allocation and constructor exceptions propagate to the caller.
     */
    template <class Interface, class... Args>
    [[nodiscard]] static XComInterface ConstructLocal(Args&&... args) {
        static_assert(HasUniqueIds(), "XCOM interface IDs must be distinct and nonzero");
        if constexpr (std::is_same_v<Interface, Supports>) {
            return Construct(&base_operations_, std::forward<Args>(args)...);
        } else {
            static_assert(
                (std::is_same_v<Interface, Interfaces> || ...),
                "Make requires an interface implemented by the component");
            return Construct(GetOperations<Interface>(), std::forward<Args>(args)...);
        }
    }

    /**
     * @brief Allocate an object with the same lifetime contract as a registered factory.
     * @tparam Args Constructor argument types.
     * @param table ABI prefix for the interface returned to the caller.
     * @param args Constructor arguments to forward.
     * @return Interface with one owned reference, or empty if nothrow allocation fails.
     * @details Allocation and constructor exceptions propagate to the caller.
     */
    template <class... Args>
    [[nodiscard]] static XComInterface Construct(const XComInterfaceOps* table, Args&&... args) {
        static_assert(std::is_final_v<Object> && std::is_nothrow_destructible_v<Object>);
#if XCOM_HAS_CXX_EXCEPTIONS
        return {table, new Object(std::forward<Args>(args)...)};
#else
        static_assert(std::is_nothrow_constructible_v<Object, Args...>);
        auto* object = new (std::nothrow) Object(std::forward<Args>(args)...);
        return object ? XComInterface{table, object} : XComInterface{};
#endif
    }

    /**
     * @brief Check public interface identities at compile time.
     * @return True for unique nonzero IIDs distinct from the base interface.
     */
    [[nodiscard]] static consteval bool HasUniqueIds() {
        /*
         * Each class exposes exactly one table per public interface.
         */
        constexpr std::array ids{Supports::id_, Interfaces::id_...};
        for (std::size_t index = 1; index < ids.size(); ++index) {
            if (ids[index] == Id{}) {
                return false;
            }
            for (std::size_t prior = 0; prior < index; ++prior) {
                if (ids[prior] == ids[index]) {
                    return false;
                }
            }
        }
        return true;
    }

    /**
     * @brief Get the base operations from a generated interface table.
     * @tparam Interface Tag declaring the table.
     * @return Address of the table's standard-layout ABI prefix.
     */
    template <class Interface>
    [[nodiscard]] static constexpr const XComInterfaceOps* GetOperations() noexcept {
        using Table = typename Interface::VTable;
        static_assert(std::is_standard_layout_v<Table> && offsetof(Table, base_) == 0);
        if constexpr (requires { typename Object::XComImplementation; }) {
            using Implementation = typename Object::XComImplementation;
            static_assert(
                requires { Interface::template table_<Object, Implementation>; },
                "Component needs table_<Object, Implementation>. Regenerate the C++ interface "
                "header.");
            return &Interface::template table_<Object, Implementation>.base_;
        } else {
            return &Interface::template table_<Object>.base_;
        }
    }

    /**
     * @brief Find the table for one of this object's static interface IDs.
     * @param id Interface ID to resolve.
     * @return Its operation prefix, or null for an unsupported ID.
     */
    [[nodiscard]] static const XComInterfaceOps* FindInterface(const Id& id) noexcept {
        static_assert(HasUniqueIds(), "XCOM interface IDs must be distinct and nonzero");
        if (id == Supports::id_) {
            return &base_operations_;
        }
        // The fold is unrolled per concrete type and stops at the first match.
        const XComInterfaceOps* table = nullptr;
        static_cast<void>(
            ((id == Interfaces::id_ && (table = GetOperations<Interfaces>()) != nullptr) || ...));
        return table;
    }

    /**
     * @brief Return an owned handle with the same canonical identity as the source.
     * @param object Live Object address.
     * @param id Borrowed interface ID.
     * @param result Receives the queried interface or an empty handle.
     * @return XCOM_OK or an argument or interface error.
     */
    [[nodiscard]] static XComStatus XCOM_CALL
    Query(void* object, const Id* id, XComInterface* result) noexcept {
        if (!result) {
            return XCOM_INVALID_ARGUMENT;
        }
        *result = {};
        if (!id) {
            return XCOM_INVALID_ARGUMENT;
        }
        const auto* table = FindInterface(*id);
        if (!table) {
            return XCOM_NO_INTERFACE;
        }
        Retain(object);
        *result = {table, object};
        return XCOM_OK;
    }

    /**
     * @brief Add one reference while a current owner keeps the object alive.
     * @param object Live Object address.
     * @return New reference count.
     */
    static uint32_t XCOM_CALL Retain(void* object) noexcept {
        auto&      refs     = static_cast<Object*>(object)->references_;
        const auto previous = refs.fetch_add(1, std::memory_order_relaxed);
        if (previous == 0 || previous == UINT32_MAX) {
            std::terminate();
        }
        return previous + 1;
    }

    /**
     * @brief Drop one reference and destroy Object after its final owner releases it.
     * @param object Address of an Object retained by the caller.
     * @return Remaining reference count.
     */
    static uint32_t XCOM_CALL Release(void* object) noexcept {
        auto*      instance = static_cast<Object*>(object);
        const auto previous = instance->references_.fetch_sub(1, std::memory_order_acq_rel);
        if (previous == 0) {
            std::terminate();
        }
        if (previous == 1) {
            delete instance;
        }
        return previous - 1;
    }

    /**
     * @brief One canonical base operation table for all interfaces on this Object type.
     */
    static constexpr XComInterfaceOps base_operations_ = Operations(nullptr);

    /**
     * @brief Shared owning reference count for all interfaces on this object.
     */
    std::atomic<uint32_t> references_{1};
};

}  // namespace XOS::Xcom

#endif  // XOS_XCOM_IMPLEMENTS_H
