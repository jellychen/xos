/**
 * @file property.h
 * @brief Non-owning access to a property until its removal or mesh reassignment.
 */

#ifndef TS_SURFACE_PROPERTY_H
#define TS_SURFACE_PROPERTY_H

#include "property-array.h"

namespace XOS::TS::Surface {

/**
 * @brief References one typed column until the owning mesh replaces or removes it.
 */
template <class T>
class Property {
public:

    friend class PropertyContainer;
    friend class Mesh;
    using reference       = typename PropertyArray<T>::reference;
    using const_reference = typename PropertyArray<T>::const_reference;

    /**
     * @brief Initializes the property from the supplied parameters.
     * @param p Sample or position in model space or null when omitted.
     */
    explicit Property(PropertyArray<T>* p = nullptr) : parray_(p) {
    }

    /**
     * @brief Resets the property state.
     */
    void reset() {
        parray_ = nullptr;
    }

    /**
     * @brief Checks whether the handle refers to a valid value.
     * @return True for a valid handle.
     */
    explicit operator bool() const {
        return parray_ != nullptr;
    }

    /**
     * @brief Stores the supplied property value.
     * @param idx Zero-based index.
     * @param value Value to store or compare.
     */
    void Set(size_t idx, const_reference value) {
        assert(parray_);
        return parray_->Set(idx, value);
    }

    /**
     * @brief Copies a property value between element slots.
     * @param from Source element.
     * @param to Destination element.
     */
    void Copy(size_t from, size_t to) {
        assert(parray_);
        return parray_->Copy(from, to);
    }

    /**
     * @brief Accesses a property slot and detaches shared storage before a requested write.
     * @param idx Zero-based index.
     * @param valueWillChanged Flag controlling value will changed.
     * @return Reference to the requested property slot.
     */
    inline reference operator()(size_t idx, bool valueWillChanged = false) {
        assert(parray_);
        return (*parray_)(idx, valueWillChanged);
    }

    /**
     * @brief Replaces an existing entry without changing its slot.
     * @param idx Zero-based index.
     * @param value Value to store or compare.
     */
    void Overwrite(size_t idx, const_reference value) {
        assert(parray_);
        return parray_->Overwrite(idx, value);
    }

    /**
     * @brief Reads the property at the given mesh element without detaching shared storage.
     * @param i Zero-based element index.
     * @return Value at the specified index.
     */
    const_reference operator[](size_t i) const {
        assert(parray_ != nullptr);
        return (*parray_)[i];
    }

private:

    /**
     * @brief Retrieves the array of the property.
     * @return Borrowed array reference, valid while the underlying storage is unchanged.
     */
    PropertyArray<T>& Array() {
        assert(parray_ != nullptr);
        return *parray_;
    }

    /**
     * @brief Retrieves the array of the property.
     * @return Borrowed array reference, valid while the underlying storage is unchanged.
     */
    const PropertyArray<T>& Array() const {
        assert(parray_ != nullptr);
        return *parray_;
    }

    /**
     * @brief Pointer to the parray.
     */
    PropertyArray<T>* parray_ = nullptr;

public:

    /**
     * @brief Caches read pointers to the current property pages.
     */
    void BuildAccessAccelerator() {
        parray_->BuildAccessAccelerator();
    }

    /**
     * @brief Drops cached page pointers without disturbing any property values.
     */
    void ReleaseAccessAccelerator() {
        parray_->ReleaseAccessAccelerator();
    }
};

}

#endif
