/**
 * @file property-array.h
 * @brief Values of one attribute with independent pages and exact coordinate writes.
 */

#ifndef TS_SURFACE_PROPERTY_ARRAY_H
#define TS_SURFACE_PROPERTY_ARRAY_H

#include "base-property-array.h"
#include "bean/cow-segments-container.h"
#include "constants.h"
#include "types.h"

#include <algorithm>

namespace XOS::TS::Surface {

/**
 * @brief Backs a typed property with separately shared pages.
 */
template <class T>
class PropertyArray : public BasePropertyArray {
public:

    using ValueType       = T;
    using VectorType      = CowSegmentsContainer<ValueType, kSegmentCellSize>;
    using reference       = typename VectorType::reference;
    using const_reference = typename VectorType::const_reference;

    /**
     * @brief Initializes the property array from the supplied parameters.
     * @param name Property or resource name.
     * @param t Value used to initialize a new element.
     */
    PropertyArray(std::string name, T t = T())
        : BasePropertyArray(std::move(name)), value_(std::move(t)) {
    }

    /**
     * @brief Initializes the property array with its default state.
     */
    PropertyArray(const PropertyArray&) = default;

    /**
     * @brief Assigns the supplied state to this instance.
     * @return Reference to the updated instance.
     */
    PropertyArray& operator=(const PropertyArray&) = default;

    /**
     * @brief Reserves capacity for subsequent insertions.
     * @param n Number of elements.
     */
    void reserve(size_t n) override {
        data_.reserve(n);
    }

    /**
     * @brief Changes the number of stored elements.
     * @param n Number of elements.
     */
    void resize(size_t n) override {
        data_.resize(n, value_);
    }

    /**
     * @brief Appends a new element at the end of the sequence.
     */
    void push_back() override {
        data_.push_back(value_);
    }

    /**
     * @brief Releases unused storage held by the current instance.
     */
    void FreeMemory() override {
        data_.shrink_to_fit();
    }

    /**
     * @brief Exchanges the requested elements or storage.
     * @param i0 Size t used for this operation.
     * @param i1 Size t used for this operation.
     */
    void swap(size_t i0, size_t i1) override {
        if constexpr (std::is_same_v<T, Point> || std::is_same_v<T, TexCoord>) {
            const T first = data_.Ref(i0);
            Set(i0, data_.Ref(i1));
            Set(i1, first);
        } else {
            data_.swap(i0, i1);
        }
    }

    /**
     * @brief Copies a property value between element slots.
     * @param from Source element.
     * @param to Destination element.
     */
    void Copy(size_t from, size_t to) override {
        Set(to, data_.Ref(from));
    }

    /**
     * @brief Copies the current contents to independent storage.
     * @return Independent copy of the stored value.
     */
    std::unique_ptr<BasePropertyArray> Clone() const override {
        return std::make_unique<PropertyArray<T>>(*this);
    }

    /**
     * @brief Detects a changed attribute without a linear comparison of its values.
     * @param other Column from another version of the owning mesh.
     * @return True for a shared named column of the same element type.
     */
    [[nodiscard]] bool SharesStorageWith(const BasePropertyArray& other) const noexcept override {
        const auto* column = dynamic_cast<const PropertyArray*>(&other);
        return column && name_ == column->name_ && data_.SharesStorageWith(column->data_);
    }

    /**
     * @brief Stores the supplied property array value.
     * @param idx Zero-based index.
     * @param value Value to store or compare.
     */
    void Set(size_t idx, const_reference value) {
        if constexpr (std::is_same_v<T, Point> || std::is_same_v<T, TexCoord>) {
            /*
             * Storage must retain every representable component, unlike geometric comparisons.
             */
            const T  replacement(value);
            const T& current = data_.Ref(idx);
            for (int component = 0; component < T::size(); ++component) {
                if (current[component] != replacement[component]) {
                    Overwrite(idx, replacement);
                    return;
                }
            }
        } else {
            data_.Set(idx, value);
        }
    }

    /**
     * @brief Accesses a property slot and detaches shared storage before a requested write.
     * @param idx Zero-based index.
     * @param valueWillChanged Flag controlling value will changed.
     * @return Reference to the requested property slot.
     */
    inline reference operator()(size_t idx, bool valueWillChanged = false) {
        return data_(idx, valueWillChanged);
    }

    /**
     * @brief Replaces an existing entry without changing its slot.
     * @param idx Zero-based index.
     * @param value Value to store or compare.
     */
    void Overwrite(size_t idx, const_reference value) {
        data_(idx, true) = value;
    }

    /**
     * @brief Reads the property at the given mesh element without detaching shared storage.
     * @param idx Zero-based index.
     * @return Value at the specified index.
     */
    const_reference operator[](size_t idx) const {
        return data_.Ref(idx);
    }

    /**
     * @brief Detaches the writable state from any existing snapshots.
     */
    void MakeIndependent() override {
        data_.MakeIndependent();
    }

    /**
     * @brief Prepares the access.
     */
    void PrepareAccess() override {
        BuildAccessAccelerator();
    }

    /**
     * @brief Performs the finish access step for halfedge connectivity.
     */
    void FinishAccess() override {
        ReleaseAccessAccelerator();
    }

    /**
     * @brief Gathers values from immutable property pages, preserving exact stored bits.
     * @param source Column in the original mesh.
     * @param slots Original entry for each destination, or SIZE_MAX for no write.
     * @return False if the source type, column identity or mapping is invalid.
     */
    [[nodiscard]] bool CopyMapped(const BasePropertyArray& source, std::span<const size_t> slots)
        override {
        const auto* column = dynamic_cast<const PropertyArray*>(&source);
        if (!column || column == this || slots.size() != data_.size()) {
            return false;
        }
        /*
         * Detach each touched destination page only once. Source pages may
         * initially share its directory, so gather from the immutable column.
         */
        for (size_t first = 0; first < slots.size(); first += kSegmentCellSize) {
            const auto count = std::min(kSegmentCellSize, slots.size() - first);
            T*         page  = nullptr;
            for (size_t i = 0; i < count; ++i) {
                const auto slot = slots[first + i];
                if (slot == SIZE_MAX) {
                    continue;
                }
                if (slot >= column->data_.size()) {
                    return false;
                }
                if (!page) {
                    page = &data_(first);
                }
                page[i] = column->data_.Ref(slot);
            }
        }
        return true;
    }

    /**
     * @brief Caches read pointers to the current property pages.
     * @return Borrowed pointer to the access accelerator, valid while its owner retains the
     *     storage.
     */
    const T** BuildAccessAccelerator() {
        return data_.BuildAccessAccelerator();
    }

    /**
     * @brief Drops cached page pointers without disturbing any property values.
     */
    void ReleaseAccessAccelerator() {
        data_.ReleaseAccessAccelerator();
    }

private:

    friend class Mesh;

    /**
     * @brief Backing storage for the current instance.
     */
    VectorType data_;

    /**
     * @brief Stored value shared until writable access is requested.
     */
    ValueType value_;
};

}

#endif
