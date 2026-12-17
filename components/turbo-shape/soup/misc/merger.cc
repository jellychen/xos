/**
 * @file merger.cc
 * @brief Merger for polygon soup.
 */

#include "merger.h"

#include "base/parameters-scoped.h"
#include "soup/soup-face-iterator.h"

namespace XOS::TS {

/**
 * @brief Builds the soup merger from the current inputs.
 * @return Shared result, or null when the input cannot be converted.
 */
std::shared_ptr<Soup> SoupMerger::Build() {
    return creator_.Build();
}

/**
 * @brief Inserts the supplied entry into the current collection.
 * @param soup Polygon soup borrowed for the operation.
 * @param matrix Transformation matrix.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupMerger::Add(Soup* soup, const glm::mat4& matrix) {
    if (nullptr == soup || soup->Empty()) {
        return false;
    }

    const auto& vertices = soup->Vertices();
    const auto  size     = vertices.Count();
    for (size_t i = 0; i < size; ++i) {
        auto position = vertices.At(i);
        position      = XOS::TS::Math::Transform(matrix, position, true);
        creator_.AddVertex(position);
    }

    SoupFaceIterator faceIterator(soup);
    if (!faceIterator.Empty()) {
        while (true) {
            auto indices      = faceIterator.GetVerticesIndicesBuffer();
            auto indicesCount = faceIterator.GetVerticesCount();
            creator_.AddFaceManualBegin(indicesCount);
            for (size_t i = 0; i < indicesCount; ++i) {
                creator_.AddFaceManualVertexIndex(indices[i] + vertices_count_);
            }
            creator_.AddFaceManualEnd();

            if (!faceIterator.Next()) {
                break;
            }
        }
    }

    vertices_count_ += size;

    return true;
}

/**
 * @brief Adds the with parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupMerger::AddWithParameters(Soup* soup) {
    auto parameters = ParametersScoped::Default();
    assert(parameters);
    return Add(soup, parameters->arr_mat4_[0]);
}

}
