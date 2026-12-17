/**
 * @file uv.cc
 * @brief Uv for polygon soup.
 */

#include "uv.h"

#include "soup/soup.h"

namespace XOS::TS {

/**
 * @brief Initializes the soup UV from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 */
SoupUV::SoupUV(Soup* soup) : soup_(soup) {
}

/**
 * @brief Selects the polygon soup used by subsequent operations.
 * @param soup Polygon soup borrowed for the operation.
 */
void SoupUV::SetSoup(Soup* soup) {
    soup_ = soup;
}

/**
 * @brief Discards the current contents.
 * @return True if the requested operation succeeds.
 */
bool SoupUV::Clear() {
    if (!soup_) {
        return false;
    }

    if (soup_->vertices_uv_.Empty() && soup_->faces_vertices_uv_.Empty()) {
        return false;
    }
    soup_->vertices_uv_.Clear();
    soup_->faces_vertices_uv_.Clear();
    return true;
}

}
