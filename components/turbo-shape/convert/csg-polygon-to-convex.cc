/**
 * @file csg-polygon-to-convex.cc
 * @brief Csg polygon to convex for model conversion.
 */

#include "csg-polygon.h"

#include "boolean/csg-polygon-mesh-adapter.h"
#include "boolean/csg-polygon.h"
#include "bvh/convex-hull.h"

namespace XOS::TS::Convert {

namespace {

/**
 * @brief Adapter for representation conversion.
 */
class Adapter : public CsgPolygonMeshAdapter {
public:

    /**
     * @brief Initializes the adapter with its default state.
     */
    Adapter() = default;

    /**
     * @brief Receives a generated vertex in model coordinates.
     * @param x X component.
     * @param y Y component.
     * @param z Z component.
     */
    virtual void NewVertex(float x, float y, float z) override {
        if (!hull_) {
            hull_ = std::make_shared<ConvexHull>();
        }
        hull_->AddPoint(x, y, z);
    }

    /**
     * @brief Shared ownership of the hull.
     */
    std::shared_ptr<ConvexHull> hull_;
};

}

/**
 * @brief Constructs the convex hull of the input positions.
 * @param polygon Polygon boundary.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<ConvexHull> PolygonConversion::ToConvex(const CsgPolygon* polygon) {
    if (!polygon || 0 == polygon->VerticesCount()) {
        return {};
    }

    /*
     * Convert the polygon to a soup of triangles.
     */
    Adapter adapter;
    const_cast<CsgPolygon*>(polygon)->LoopAsMeshSoup(&adapter);

    if (!adapter.hull_) {
        return {};
    }

    adapter.hull_->Calc();

    return adapter.hull_;
}

}
