/**
 * @file mem-position-v3-f32.h
 * @brief Mem position v3 f32 for subdivision.
 */

#ifndef TS_SUBDIVISION_MEM_POSITION_V3_F32_H
#define TS_SUBDIVISION_MEM_POSITION_V3_F32_H

#include "base/math/vector.h"
#include "mem-number.h"

namespace XOS::TS::Parallel {

using PositionV3F32 = glm::vec<3, float, glm::packed_highp>;
static_assert(sizeof(PositionV3F32) == 3 * sizeof(float));
static_assert(alignof(PositionV3F32) == sizeof(float));

using MemPositionV3F32 = MemNumber<PositionV3F32>;
}

#endif
