/**
 * @file subdivision-arena.cc
 * @brief Subdivision arena for polygon soup.
 */

#include "subdivision-arena.h"

namespace XOS::TS {

/**
 * @brief Selects the polygon soup used by subsequent operations.
 * @param soup Shared soup handle.
 * @return True on success, false if the input or operation is invalid.
 */
bool SoupSubdivisionArena::SetSoup(std::shared_ptr<Soup> soup) {
    input_soup_ = std::move(soup);
    subdivided_.Clear();
    indices_container_.Clear();
    return true;
}

/**
 * @brief Restores the initial state.
 */
void SoupSubdivisionArena::Reset() {
    input_soup_ = nullptr;
    subdivided_.Clear();
    indices_container_.Clear();
}

/**
 * @brief Refines the control polygons through the requested number of levels.
 * @param level Refinement or hierarchy level.
 * @return True if the requested operation succeeds.
 */
bool SoupSubdivisionArena::Subdivide(int level) {
    return input_soup_ &&
           Subdivide(
               level, {input_soup_->VerticesUv().View(), input_soup_->FacesVerticesUv().View()});
}

/**
 * @brief Invalidates the render buffers only after their replacement surface is ready.
 * @param level Positive number of subdivision levels.
 * @param uv Explicit control coordinates.
 * @return True after accepting the new quads.
 */
bool SoupSubdivisionArena::Subdivide(int level, const SubdivisionUV& uv) {
    if (!SoupSubdivision::Perform(input_soup_.get(), &subdivided_, level, uv)) {
        return false;
    }
    indices_container_.Clear();
    return true;
}

/**
 * @brief Retrieves the tess of the soup subdivision arena.
 * @return True if the requested operation succeeds.
 */
bool SoupSubdivisionArena::Tess() {
    if (subdivided_.Empty()) {
        return false;
    }
    if (!TriangleIndices().empty()) {
        return true;
    }
    return SoupTriangulator::PerformReadOnly(&subdivided_, &indices_container_, true);
}

/**
 * @brief Calculates the vertices normal.
 * @return True if the requested operation succeeds.
 */
bool SoupSubdivisionArena::CalcVerticesNormal() {
    if (subdivided_.Empty()) {
        return false;
    }
    subdivided_.CalcVerticesNormalIfNeed();
    return true;
}

/**
 * @brief Checks for content.
 * @return True if geometry is available.
 */
bool SoupSubdivisionArena::HasContent() const {
    return !subdivided_.Empty();
}

/**
 * @brief Checks for vertices normal.
 * @return True if vertices normal is available.
 */
bool SoupSubdivisionArena::HasVerticesNormal() const {
    return subdivided_.HasVerticesNormal();
}

}
