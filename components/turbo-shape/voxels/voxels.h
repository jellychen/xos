/**
 * @file voxels.h
 * @brief Voxels for volume modeling.
 */

#ifndef TS_VOXELS_VOXELS_H
#define TS_VOXELS_VOXELS_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "require.h"

namespace XOS::TS {

/**
 * @brief Holds a sparse scalar grid and its world-space transform.
 */
class Voxels final : public XOS::TS::Base::Noncopyable {
    friend class VoxelsCSGBoolean;
    friend class VoxelsBuildMesh;

public:

    /**
     * @brief Initializes the voxels with its default state.
     */
    Voxels() = default;

    /**
     * @brief Initializes the voxels from the supplied parameters.
     * @param ptr Pointer to the referenced object.
     */
    Voxels(const Detail::DistanceGridPtr& ptr);

    /**
     * @brief Initializes the voxels from the supplied parameters.
     * @param ptr Pointer to the referenced object.
     */
    Voxels(Detail::DistanceGridPtr&& ptr);

    /**
     * @brief Constructs the voxels from an existing instance.
     * @param other Instance to copy or compare.
     */
    Voxels(const Voxels& other);

    /**
     * @brief Transfers the voxels state from another instance.
     * @param other Instance whose contents can be moved.
     */
    Voxels(Voxels&& other);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param ptr Pointer to the referenced object.
     * @return Reference to the updated instance.
     */
    Voxels& operator=(const Detail::DistanceGridPtr& ptr);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param ptr Pointer to the referenced object.
     * @return Reference to the updated instance.
     */
    Voxels& operator=(Detail::DistanceGridPtr&& ptr);

    /**
     * @brief Assigns the supplied state to this instance.
     * @param other Source instance to copy.
     * @return Reference to the updated instance.
     */
    Voxels& operator=(const Voxels& other);

    /**
     * @brief Replaces the current state by moving from the source instance.
     * @param other Source instance whose state is moved.
     * @return Reference to the updated instance.
     */
    Voxels& operator=(Voxels&& other);

    /**
     * @brief Borrows the current instance without extending its lifetime.
     * @return Non-owning pointer valid for the lifetime of this instance.
     */
    Voxels* GetPtr() {
        return this;
    }

    /**
     * @brief Checks whether the voxels contains no elements.
     * @return True when the active range is empty.
     */
    bool Empty() const;

    /**
     * @brief Discards the current contents.
     * @return True if the requested operation succeeds.
     */
    bool Clear();

    /**
     * @brief Returns the current displacement.
     * @param offset Displacement or starting offset.
     * @return True if the requested operation succeeds.
     */
    bool Offset(float offset);

    /**
     * @brief Applies a Laplacian smoothing step to the active distance field.
     * @return True if the requested operation succeeds.
     */
    bool Laplacian();

    /**
     * @brief Retrieves the signed flood fill of the voxels.
     * @return True if the requested operation succeeds.
     */
    bool SignedFloodFill();

    /**
     * @brief Separates diagonally touching zero-level regions on a private grid.
     * @return True when samples changed. The extracted surface still needs validation.
     */
    [[nodiscard]] bool ResolveAmbiguities();

    /**
     * @brief Retrieves the deep clone of the voxels.
     * @return Deep clone.
     */
    Voxels DeepClone() const;

private:

    /**
     * @brief Grid.
     */
    Detail::DistanceGridPtr grid_;
};

}

#endif
