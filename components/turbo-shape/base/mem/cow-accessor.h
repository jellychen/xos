/**
 * @file cow-accessor.h
 * @brief Cow accessor for halfedge mesh.
 */

#ifndef TS_BASE_MEM_COW_ACCESSOR_H
#define TS_BASE_MEM_COW_ACCESSOR_H

#include "cow-indexed-accessor.h"

namespace XOS::TS::Base::Storage {

/**
 * @brief COW accessor for geometry.
 */
template <class HOST, class T>
class CowAccessor final {
public:

    /**
     * @brief Initializes the COW accessor from the supplied parameters.
     * @param host Host or null when omitted.
     */
    CowAccessor(HOST* host = nullptr) : host_(host) {
    }

    /**
     * @brief Checks whether the COW accessor contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const {
        return nullptr == host_;
    }

    /**
     * @brief Retrieves the value of the COW accessor.
     * @return Borrowed value reference, valid while the underlying storage is unchanged.
     * @throws std::runtime_error Host is nullptr.
     */
    const T& Value() const {
        if (!host_) {
            throw std::runtime_error("host is nullptr");
        }

        return host_->Ref();
    }

    /**
     * @brief Retrieves the requested COW accessor value.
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
        host_->Set(value);
    }

    /**
     * @brief Assigns the supplied state to this instance.
     * @param value Value to store or compare.
     * @return Reference to the updated instance.
     */
    CowAccessor& operator=(const T& value) {
        Set(value);
        return *this;
    }

private:

    /**
     * @brief Pointer to the host.
     */
    HOST* host_ = nullptr;
};

}

#endif
