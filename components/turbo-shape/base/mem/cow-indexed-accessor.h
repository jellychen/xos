/**
 * @file cow-indexed-accessor.h
 * @brief Checked indexed access to the current version of a paged property.
 */

#ifndef TS_BASE_MEM_COW_INDEXED_ACCESSOR_H
#define TS_BASE_MEM_COW_INDEXED_ACCESSOR_H

#include "base/require.h"

namespace XOS::TS::Base::Storage {

/**
 * @brief COW indexed accessor for geometry.
 */
template <class HOST, class T>
class CowIndexedAccessor final {
public:

    /**
     * @brief Initializes the COW indexed accessor from the supplied parameters.
     * @param host Host or null when omitted.
     * @param index Zero-based element index.
     * @throws std::invalid_argument Index out of host range.
     */
    CowIndexedAccessor(HOST* host = nullptr, size_t index = 0) : host_(host), index_(index) {
        if (host_ && index >= host_->size()) {
            throw std::invalid_argument("index out of host range");
        }
    }

    /**
     * @brief Checks whether the COW indexed accessor contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return nullptr == host_;
    }

    /**
     * @brief Retrieves the value of the COW indexed accessor.
     * @return Borrowed value reference, valid while the underlying storage is unchanged.
     * @throws std::runtime_error Host is nullptr.
     */
    const T& Value() const {
        if (!host_) {
            throw std::runtime_error("host is nullptr");
        }

        return host_->Ref(index_);
    }

    /**
     * @brief Retrieves the requested COW indexed accessor value.
     * @return Borrowed get reference, valid while the underlying storage is unchanged.
     */
    const T& Get() const {
        return Value();
    }

    /**
     * @brief Skips unchanged assignments and detaches shared storage only when the value changes.
     * @param value Value to store or compare.
     * @throws std::runtime_error Host is nullptr.
     */
    void Set(const T& value) {
        if (!host_) {
            throw std::runtime_error("host is nullptr");
        }
        host_->Set(index_, value);
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param value Value to store or compare.
     * @return Reference to the updated instance.
     * @throws std::runtime_error Host is nullptr.
     */
    CowIndexedAccessor& operator=(const T& value) {
        if (!host_) {
            throw std::runtime_error("host is nullptr");
        }

        host_->Set(index_, value);

        return *this;
    }

private:

    /**
     * @brief Pointer to the host.
     */
    HOST* host_ = nullptr;

    /**
     * @brief Zero-based element index.
     */
    size_t index_ = 0;
};

}

#endif
