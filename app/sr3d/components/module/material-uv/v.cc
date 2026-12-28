/**
 * @file v.cc
 * @brief Keep UV controls independent of material preset and surface parameters.
 */
#include "v.h"
#include "../material-value/v.h"
#include "../section/v.h"

namespace XOS::Sr3d::Detail {

Node MaterialUV(const Finish& finish, const Dispatch& send) {
    return Section(
               "@pbrUV",
               "grid3x3",
               Build::Column().Children(
                   MaterialValue(finish, Channel::SCALE_U, send),
                   MaterialValue(finish, Channel::SCALE_V, send),
                   MaterialValue(finish, Channel::ROTATION, send)))
        .Attr("flex-shrink", 0)
        .Id("material-uv");
}

}
