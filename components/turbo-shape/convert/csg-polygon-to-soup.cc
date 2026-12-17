/**
 * @file csg-polygon-to-soup.cc
 * @brief Csg polygon to soup for model conversion.
 */

#include "csg-polygon.h"

#include "soup/soup-creator.h"
#include "boolean/csg-polygon-mesh-adapter.h"

using namespace XOS::TS;

#include "boolean/csg-polygon.h"
#include "soup/soup.h"

namespace XOS::TS::Convert {

inline namespace {
/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public CsgPolygonMeshAdapter {
public:

    /**
     * @brief Releases the resources held by this adapter.
     */
    virtual ~Adapter() = default;

    /**
     * @brief Reserves the vertices.
     * @param count Number of entries to process.
     */
    virtual void ReserveVertices(size_t count) override {
        creator_.ReserveVerticesColorCount(count);
    }

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        creator_.AddVertex(x, y, z);
    }

    /**
     * @brief Receives a generated polygon in boundary order.
     * @param indices Ordered index buffer.
     * @param count Number of entries to process.
     */
    virtual void NewFace(const int* indices, unsigned int count) override {
        if (count < 3) {
            return;
        }
        creator_.AddFace(indices, count);
        has_content_ = true;
    }

    /**
     * @brief Whether the current instance has content.
     */
    bool has_content_ = false;

    /**
     * @brief Creator.
     */
    SoupCreator creator_;
};

}

/**
 * @brief Exports positions and indexed polygon loops into a soup.
 * @param polygon Polygon boundary.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> PolygonConversion::ToSoup(const CsgPolygon* polygon) {
    if (!polygon || polygon->Empty()) {
        return {};
    }

    Adapter adapter;
    polygon->LoopAsMeshSoup(&adapter);
    if (!adapter.has_content_) {
        return {};
    }

    return adapter.creator_.Build();
}

}
