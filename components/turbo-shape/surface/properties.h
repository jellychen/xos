/**
 * @file properties.h
 * @brief Owns typed property columns while sharing unmodified storage with snapshots.
 */

#ifndef TS_SURFACE_PROPERTIES_H
#define TS_SURFACE_PROPERTIES_H

#include "property.h"

namespace XOS::TS::Surface {

/**
 * @brief Manages the typed columns attached to one kind of mesh element.
 */
class PropertyContainer {
public:

    /**
     * @brief Initializes the property container with its default state.
     */
    PropertyContainer() = default;

    /**
     * @brief Constructs the property container from an existing instance.
     * @param other Instance to copy or compare.
     */
    PropertyContainer(const PropertyContainer& other) : size_(other.size_) {
        parrays_.reserve(other.parrays_.size());
        for (const auto& array : other.parrays_) {
            parrays_.push_back(array->Clone());
        }
    }

    /**
     * @brief Initializes the property container with its default state.
     */
    PropertyContainer(PropertyContainer&&) noexcept = default;

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    PropertyContainer& operator=(PropertyContainer other) noexcept {
        std::swap(size_, other.size_);
        parrays_.swap(other.parrays_);
        return *this;
    }

    /**
     * @brief Reports the size of the property container.
     * @return Current number of elements.
     */
    size_t size() const {
        return size_;
    }

    /**
     * @brief Reports the number of properties.
     * @return Number of properties in the active range.
     */
    size_t PropertiesCount() const {
        return parrays_.size();
    }

    /**
     * @brief Checks all retained columns in storage order, including user-defined attributes.
     * @param other Property domain of an immutable snapshot.
     * @return True when every column shares its version with the corresponding snapshot column.
     */
    [[nodiscard]] bool SharesStorageWith(const PropertyContainer& other) const noexcept {
        if (size_ != other.size_ || parrays_.size() != other.parrays_.size()) {
            return false;
        }
        for (size_t i = 0; i < parrays_.size(); ++i) {
            if (!parrays_[i]->SharesStorageWith(*other.parrays_[i])) {
                return false;
            }
        }
        return true;
    }

    /**
     * @brief Retrieves the properties.
     * @return Properties.
     */
    std::vector<std::string> GetProperties() const {
        std::vector<std::string> names;
        names.reserve(parrays_.size());
        for (const auto& parray : parrays_) {
            names.push_back(parray->Name());
        }

        return names;
    }

    /**
     * @brief Inserts the supplied entry into the current collection.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Computed value.
     * @throws std::runtime_error Property already exists.
     */
    template <class T>
    inline Property<T> Add(const std::string& name, const T& t = T()) {
        for (auto& parray : parrays_) {
            if (parray->Name() == name) {
                throw std::runtime_error("property already exists");
            }
        }

        auto array = std::make_unique<PropertyArray<T>>(name, t);
        array->resize(size_);
        Property<T> property(array.get());
        parrays_.push_back(std::move(array));
        return property;
    }

    /**
     * @brief Checks whether an entry with the supplied name is present.
     * @param name Property or resource name.
     * @return True if the requested operation succeeds.
     */
    bool Exists(const std::string& name) const {
        for (const auto& parray : parrays_) {
            if (parray->Name() == name) {
                return true;
            }
        }

        return false;
    }

    /**
     * @brief Looks up a typed property in this container.
     * @param name Property or resource name.
     * @return Value stored at the requested location.
     */
    template <class T>
    Property<T> Get(const std::string& name) const {
        for (const auto& parray : parrays_) {
            if (parray->Name() == name) {
                return Property<T>(dynamic_cast<PropertyArray<T>*>(parray.get()));
            }
        }

        return Property<T>();
    }

    /**
     * @brief Returns an existing typed property or creates a new column.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     * @return Or add.
     */
    template <class T>
    inline Property<T> GetOrAdd(const std::string& name, const T& t = T()) {
        Property<T> p = Get<T>(name);
        if (!p) {
            p = Add<T>(name, t);
        }

        return p;
    }

    /**
     * @brief Removes the specified entry from the active collection.
     * @param h Property<t> used for this operation.
     */
    template <class T>
    void Remove(Property<T>& h) {
        auto iter = parrays_.begin(), end = parrays_.end();
        for (; iter != end; ++iter) {
            if (iter->get() == h.parray_) {
                parrays_.erase(iter);
                h.reset();
                break;
            }
        }
    }

    /**
     * @brief Removes the stored contents of the property container.
     */
    void clear() noexcept {
        parrays_.clear();
        size_ = 0;
    }

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param n Number of elements.
     */
    void reserve(size_t n) const {
        for (auto& parray : parrays_) {
            assert(parray);
            parray->reserve(n);
        }
    }

    /**
     * @brief Changes the number of stored elements.
     * @param n Number of elements.
     */
    void resize(size_t n) {
        for (auto& parray : parrays_) {
            assert(parray);
            parray->resize(n);
        }
        size_ = n;
    }

    /**
     * @brief Releases unused storage held by the current instance.
     */
    void FreeMemory() const {
        for (const auto& parray : parrays_) {
            assert(parray);
            parray->FreeMemory();
        }
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     */
    void push_back() {
        for (auto& parray : parrays_) {
            assert(parray);
            parray->push_back();
        }
        ++size_;
    }

    /**
     * @brief Exchanges the requested elements or storage.
     * @param i0 Size t used for this operation.
     * @param i1 Size t used for this operation.
     */
    void swap(size_t i0, size_t i1) const {
        for (const auto& parray : parrays_) {
            assert(parray);
            parray->swap(i0, i1);
        }
    }

    /**
     * @brief Copies a property value between element slots.
     * @param from Source element.
     * @param to Destination element.
     */
    void Copy(size_t from, size_t to) {
        for (auto& parray : parrays_) {
            assert(parray);
            parray->Copy(from, to);
        }
    }

    /**
     * @brief Retrieves the arrays of the property container.
     * @return Borrowed arrays reference, valid while the underlying storage is unchanged.
     */
    std::vector<std::unique_ptr<BasePropertyArray>>& Arrays() {
        return parrays_;
    }

    /**
     * @brief Retrieves the arrays of the property container.
     * @return Borrowed arrays reference, valid while the underlying storage is unchanged.
     */
    const std::vector<std::unique_ptr<BasePropertyArray>>& Arrays() const {
        return parrays_;
    }

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    void MakeIndependent() {
        for (auto& arr : parrays_) {
            assert(arr);
            arr->MakeIndependent();
        }
    }

    /**
     * @brief Caches read pointers to the current property pages.
     */
    void BuildAccessAccelerator() {
        for (auto& p : parrays_) {
            p->PrepareAccess();
        }
    }

    /**
     * @brief Drops cached page pointers without disturbing any property values.
     */
    void ReleaseAccessAccelerator() {
        for (auto& p : parrays_) {
            p->FinishAccess();
        }
    }

private:

    /**
     * @brief Number of active elements.
     */
    size_t size_ = 0;

    /**
     * @brief Owned parrays storage.
     */
    std::vector<std::unique_ptr<BasePropertyArray>> parrays_;
};

}

#endif
