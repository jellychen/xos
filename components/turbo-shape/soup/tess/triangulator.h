/**
 * @file triangulator.h
 * @brief Triangulator for polygon soup.
 */

#ifndef TS_SOUP_TESS_TRIANGULATOR_H
#define TS_SOUP_TESS_TRIANGULATOR_H

#include "base/math/mesh-3d.h"
#include "base/require.h"
#include "soup/span/x-item.h"
#include "soup/span/x-item-container.h"
#include "indices.h"
#include "tessellation/triangulation-mode.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Soup triangulator for polygon soup.
 */
class SoupTriangulator final {
public:

    /**
     * @brief Converts the input to mesh3D.
     * @param soup Polygon soup borrowed for the operation.
     * @param multithreading Whether to schedule independent partitions concurrently.
     * @param mode Direct emits all corners. Checked retains the modeling validation.
     * @return Shared result, or null when the input cannot be converted.
     */
    static std::shared_ptr<XOS::TS::Math::Mesh3D> ToMesh3D(
        Soup*             soup,
        bool              multithreading = false,
        TriangulationMode mode           = TriangulationMode::DIRECT);

    /**
     * @brief Computes the perform result for polygon soup.
     * @param soup Polygon soup borrowed for the operation.
     * @param container Backing storage.
     * @param multithreading Whether to schedule independent partitions concurrently.
     * @param mode Direct preserves n-2 triangles per accessible polygon.
     * @return True on success, false if the input or operation is invalid.
     */
    static bool Perform(
        Soup*                          soup,
        SoupTrianglesIndicesContainer* container,
        bool                           multithreading = false,
        TriangulationMode              mode           = TriangulationMode::DIRECT);

    /**
     * @brief Triangulates a const mesh without constructing a working copy.
     * @param soup Input borrowed until all workers have joined.
     * @param container Complete triangle indices and face offsets.
     * @param multithreading Allow worker partitions when enabled at compile time.
     * @param mode Direct skips self-intersection and degeneracy tests.
     * @return False if any input polygon cannot be tessellated.
     */
    static bool PerformReadOnly(
        const Soup*                    soup,
        SoupTrianglesIndicesContainer* container,
        bool                           multithreading = false,
        TriangulationMode              mode           = TriangulationMode::DIRECT);

private:

    /**
     * @brief Emits all triangles and optional corner UVs into disjoint preallocated ranges.
     * @param soup Source retained until all workers have joined.
     * @param container Cleared destination receiving complete buffers.
     * @param multithreading Allow independent worker batches.
     * @return False for inaccessible data, invalid layout or output overflow.
     */
    static bool
    Direct(const Soup& soup, SoupTrianglesIndicesContainer& container, bool multithreading);
};

}

#endif
