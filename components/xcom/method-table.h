/**
 * @file method-table.h
 * @brief Matches generated methods by signature without exporting C++ symbols.
 */

#ifndef XOS_XCOM_METHOD_TABLE_H
#define XOS_XCOM_METHOD_TABLE_H

#include "interface.h"

#include <cstring>
#include <type_traits>

namespace XOS::Xcom::Detail {

/**
 * @brief Associates one native function pointer field with its stable method identity.
 * @tparam Key UUID derived from the method name and full native signature.
 * @tparam Field Pointer to the corresponding field in the local C table.
 */
template <XComId Key, auto Field>
struct MethodSlot {
    /**
     * @brief Addressable key passed to the provider during binding.
     */
    static constexpr XComId key_ = Key;

    /**
     * @brief Local field selector that never crosses the library boundary.
     */
    static constexpr auto field_ = Field;
};

/**
 * @brief Binds two distinct layouts using only method signatures and the common prefix.
 * @tparam Table Local generated operation table.
 * @tparam Slots Method descriptors in local declaration order.
 */
template <class Table, class... Slots>
class MethodTable final {
public:

    /**
     * @brief Locate a field using the provider's own table type.
     * @param operations Borrowed original operations for this interface.
     * @param method Requested signature.
     * @return Borrowed function pointer storage or null if unsupported.
     */
    [[nodiscard]] static const void* XCOM_CALL
    Find(const XComInterfaceOps* operations, const XComId* method) noexcept {
        static_assert(std::is_standard_layout_v<Table> && offsetof(Table, base_) == 0);
        if (!operations || !method) {
            return nullptr;
        }

        /*
         * Only the provider interprets its concrete table. Take the address of the field,
         * so no function pointer is converted to a data pointer.
         */
        [[maybe_unused]] const auto* table = reinterpret_cast<const Table*>(operations);
        const void*                  field = nullptr;
        static_cast<void>(
            ((Slots::key_ == *method && (field = &(table->*Slots::field_), true)) || ...));
        return field;
    }

    /**
     * @brief Populate a local table without invoking any user-defined method.
     * @param source Validated provider prefix.
     * @param result Unpublished destination with the caller's field order.
     * @return True when every requested method is available with the required signature.
     */
    [[nodiscard]] static bool Bind(const XComInterfaceOps& source, Table& result) noexcept {
        return (BindSlot<Slots>(source, result) && ...);
    }

private:

    /**
     * @brief Copy a provider's exact function pointer representation into the local field.
     * @tparam Slot Requested method identity and typed destination.
     * @param source Provider table with a populated layout.
     * @param result Local table under construction.
     * @return False on a missing method or null function pointer.
     */
    template <class Slot>
    [[nodiscard]] static bool BindSlot(const XComInterfaceOps& source, Table& result) noexcept {
        /*
         * The digest includes return and argument types. Do not reinterpret or convert an
         * incompatible signature even when both declarations have identically sized arguments.
         */
        const void* storage = source.layout_->find_(&source, &Slot::key_);
        if (!storage) {
            return false;
        }
        auto& field = result.*Slot::field_;
        std::memcpy(&field, storage, sizeof(field));
        return field != nullptr;
    }
};

}  // namespace XOS::Xcom::Detail

#endif  // XOS_XCOM_METHOD_TABLE_H
