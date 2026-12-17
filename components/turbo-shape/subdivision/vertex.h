/**
 * @file vertex.h
 * @brief Vertex for subdivision.
 */

#ifndef TS_SUBDIVISION_VERTEX_H
#define TS_SUBDIVISION_VERTEX_H

#include "base/require.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"

namespace XOS::TS::Parallel {

/**
 * @brief Identifies a vertex in a surface mesh.
 */
struct Vertex {
    /**
     * @brief Initializes the vertex with its default state.
     */
    Vertex() = default;

    /**
     * @brief Constructs the vertex from an existing instance.
     * @param src Source position or buffer.
     */
    Vertex(Vertex const& src) {
        position_[0] = src.position_[0];
        position_[1] = src.position_[1];
        position_[2] = src.position_[2];
    }

    /**
     * @brief Discards the current contents.
     */
    void Clear(void* = 0) {
        position_[0] = position_[1] = position_[2] = 0.0f;
    }

    /**
     * @brief Adds the with weight.
     * @param src Source position or buffer.
     * @param weight Weight.
     */
    void AddWithWeight(Vertex const& src, float weight) {
        position_[0] += weight * src.position_[0];
        position_[1] += weight * src.position_[1];
        position_[2] += weight * src.position_[2];
    }

    /**
     * @brief Updates a vertex position in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    void SetPosition(float x, float y, float z) {
        position_[0] = x;
        position_[1] = y;
        position_[2] = z;
    }

    /**
     * @brief Retrieves the position of a vertex in model coordinates.
     * @return Position in model coordinates.
     */
    const float* GetPosition() const {
        return position_;
    }

private:

    /**
     * @brief Position in model coordinates.
     */
    float position_[3];
};

}

#endif
