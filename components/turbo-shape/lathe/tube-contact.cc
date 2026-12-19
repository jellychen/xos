/**
 * @file tube-contact.cc
 * @brief Detects foldovers and self contact using the modeling triangulation.
 */

#include "tube-frame.h"

#include "soup/packed-contact.h"

namespace XOS::TS::Lathe::Detail {

/**
 * @brief Tests the ordered wall and cap stream for unintended contact.
 * @param soup Validated packed tube with all quads preceding its triangular caps.
 * @return True if the tube is embedded.
 */
bool EmbeddedTube(const Soup& soup) {
    const auto   indices = soup.FacesIndices().View();
    const size_t quads   = indices.size() - 3 * soup.FacesCount();
    return XOS::TS::Detail::EmbeddedPolygons(soup.Vertices().View(), indices, quads);
}

}
