/**
 * @file base-property-array.h
 * @brief Type-erased storage operations common to all mesh property domains.
 */

#ifndef TS_SURFACE_BASE_PROPERTY_ARRAY_H
#define TS_SURFACE_BASE_PROPERTY_ARRAY_H

#include "base/require.h"

#include <span>

namespace XOS::TS::Surface {

/**
 * @brief Base property array for halfedge connectivity.
 */
class BasePropertyArray {
public:

    /**
     * @brief Initializes the base property array from the supplied parameters.
     * @param name Property or resource name.
     */
    explicit BasePropertyArray(std::string name) : name_(std::move(name)) {
    }

    /**
     * @brief Releases the resources held by this base property array.
     */
    virtual ~BasePropertyArray() = default;

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param n Number of elements.
     */
    virtual void reserve(size_t n) = 0;

    /**
     * @brief Changes the number of stored elements.
     * @param n Number of elements.
     */
    virtual void resize(size_t n) = 0;

    /**
     * @brief Releases unused storage held by the current instance.
     */
    virtual void FreeMemory() = 0;

    /**
     * @brief Appends a new element at the end of the sequence.
     */
    virtual void push_back() = 0;

    /**
     * @brief Exchanges the requested elements or storage.
     * @param i0 Size t used for this operation.
     * @param i1 Size t used for this operation.
     */
    virtual void swap(size_t i0, size_t i1) = 0;

    /**
     * @brief Copies a property value between element slots.
     * @param from Source element.
     * @param to Destination element.
     */
    virtual void Copy(size_t from, size_t to) = 0;

    /**
     * @brief Copies the current contents to independent storage.
     * @return Independent copy of the stored value.
     */
    virtual std::unique_ptr<BasePropertyArray> Clone() const = 0;

    /**
     * @brief Compares the backing store of two retained column versions.
     * @param other Column at the same index of a snapshot.
     * @return True only for a matching type, name and shared COW directory.
     */
    [[nodiscard]] virtual bool SharesStorageWith(const BasePropertyArray& other) const noexcept = 0;

    /**
     * @brief Returns the property name.
     * @return Borrowed name reference, valid while the underlying storage is unchanged.
     */
    const std::string& Name() const {
        return name_;
    }

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    virtual void MakeIndependent() = 0;

    /**
     * @brief Prepares the access.
     */
    virtual void PrepareAccess() = 0;

    /**
     * @brief Performs the finish access step for halfedge connectivity.
     */
    virtual void FinishAccess() = 0;

    /**
     * @brief Copies mapped entries from a separate column without changing unmapped entries.
     * @param source Read-only column with the same value type.
     * @param slots Source slot per destination. SIZE_MAX leaves the destination unchanged.
     * @return False for incompatible columns, aliasing or invalid indices. Custom storage
     *     without a mapping implementation rejects a rebuild without changing its inputs.
     */
    [[nodiscard]] virtual bool CopyMapped(
        [[maybe_unused]] const BasePropertyArray& source,
        [[maybe_unused]] std::span<const size_t>  slots) {
        return false;
    }

protected:

    /**
     * @brief Name used for lookups.
     */
    std::string name_;
};

}

#endif
