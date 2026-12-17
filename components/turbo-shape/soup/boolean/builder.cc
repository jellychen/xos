/**
 * @file builder.cc
 * @brief Builder for polygon soup.
 */

#include "builder.h"

#include "boolean/csg-polygon-builder.h"
#include "boolean/csg-polygon.h"
#include "boolean/csg-polygon-mesh-adapter.h"
#include "soup/soup.h"
#include "soup/soup-creator.h"

namespace XOS::TS {

inline namespace {
/**
 * @brief Soup creator adapter for polygon soup.
 */
struct SoupCreatorAdapter final : public CsgPolygonMeshAdapter {
public:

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
        if (count >= 3) {
            creator_.AddFace(indices, count);
        }
    }

    /**
     * @brief Creator.
     */
    SoupCreator creator_;
};

}

/**
 * @brief Builds the polygon representation used by the boolean evaluator.
 * @param soup Polygon soup borrowed for the operation.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<CsgPolygon> SoupBooleanBuilder::ToCsgPolygon(const Soup* soup) {
    if (!soup || soup->Empty()) {
        return {};
    }

    const auto& vertices              = soup->Vertices();
    const auto& facesVerticesStart    = soup->FacesVerticesStart();
    const auto& facesVerticesCount    = soup->FacesVerticesCount();
    const auto& facesIndices          = soup->FacesIndices();
    bool        hasFacesVerticesStart = !facesVerticesStart.Empty();
    const auto  verticesCount         = vertices.Count();
    assert(verticesCount > 0);
    const auto facesCount = facesVerticesCount.Count();
    assert(facesCount > 0);

    CsgPolygonBuilder builder;

    for (size_t i = 0; i < verticesCount; ++i) {
        builder.AddVertex(vertices[i]);
    }

    std::vector<int> currentFaceIndices;
    currentFaceIndices.reserve(32);

    size_t offset = 0;
    for (size_t i = 0; i < facesCount; ++i) {
        auto count = facesVerticesCount[i];
        if (count >= 3) {
            if (hasFacesVerticesStart) {
                offset = facesVerticesStart[i];
            }

            currentFaceIndices.clear();
            for (size_t j = 0; j < count; ++j) {
                currentFaceIndices.emplace_back(facesIndices[offset + j]);
            }

            if (currentFaceIndices.size() >= 3) {
                builder.AddFace(currentFaceIndices);
            }
        } else {
        }

        if (!hasFacesVerticesStart) {
            offset += count;
        }
    }

    return builder.Build();
}

/**
 * @brief Builds the soup.
 * @param polygon Polygon boundary.
 * @param soup Polygon soup borrowed for the operation.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupBooleanBuilder::BuildSoup(const CsgPolygon* polygon, Soup* soup) {
    if (!polygon || !soup) {
        return false;
    }

    soup->Clear();

    if (polygon->Empty()) {
        return true;
    }

    SoupCreatorAdapter adpater;
    const_cast<CsgPolygon*>(polygon)->LoopAsMeshSoup(&adpater);

    return adpater.creator_.Build(soup);
}

}
