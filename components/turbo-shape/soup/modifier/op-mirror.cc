/**
 * @file op-mirror.cc
 * @brief Op mirror for polygon soup.
 */

#include "op.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Applies the mirror x operation to the current selection.
 */
void SoupOP::MirrorX() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (size_t i = 0; i < verticesCount; ++i) {
        vertices[i].x *= -1.0;
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();

    FlipFace();
}

/**
 * @brief Applies the mirror y operation to the current selection.
 */
void SoupOP::MirrorY() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (size_t i = 0; i < verticesCount; ++i) {
        vertices[i].y *= -1.0;
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();

    FlipFace();
}

/**
 * @brief Applies the mirror z operation to the current selection.
 */
void SoupOP::MirrorZ() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    auto&      vertices      = soup_->vertices_;
    const auto verticesCount = vertices.Count();
    assert(verticesCount > 0);

    for (size_t i = 0; i < verticesCount; ++i) {
        vertices[i].z *= -1.0;
    }

    soup_->vertices_normal_.Clear();
    soup_->faces_normal_.Clear();

    FlipFace();
}

}
