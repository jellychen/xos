/**
 * @file source.h
 * @brief Shares logical vertex coefficients with optional geometry editors.
 */

#ifndef TS_RIG_TRANSFER_SOURCE_H
#define TS_RIG_TRANSFER_SOURCE_H

#include "base/math/vertex-source.h"

namespace XOS::TS::Rig {

/**
 * @brief Original vertex and convex weight, independent of the deforming bone.
 */
using Source = Base::VertexSource;

}

#endif
