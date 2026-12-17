/**
 * @file x-item.h
 * @brief Packed vertex and index formats shared with GLM arithmetic.
 */

#ifndef TS_SOUP_SPAN_X_ITEM_H
#define TS_SOUP_SPAN_X_ITEM_H

#include "base/math/vector.h"

namespace XOS::TS::Span {
using Vec2F32 = glm::vec<2, float, glm::packed_highp>;
using Vec2U32 = glm::vec<2, std::uint32_t, glm::packed_highp>;
using Vec2I32 = glm::vec<2, std::int32_t, glm::packed_highp>;
using Vec2I16 = glm::vec<2, std::int16_t, glm::packed_highp>;
using Vec2U16 = glm::vec<2, std::uint16_t, glm::packed_highp>;
using Vec3F32 = glm::vec<3, float, glm::packed_highp>;
using Vec3U32 = glm::vec<3, std::uint32_t, glm::packed_highp>;
using Vec3I32 = glm::vec<3, std::int32_t, glm::packed_highp>;
using Vec3I16 = glm::vec<3, std::int16_t, glm::packed_highp>;
using Vec3U16 = glm::vec<3, std::uint16_t, glm::packed_highp>;
using Vec4F32 = glm::vec<4, float, glm::packed_highp>;
using Vec4U32 = glm::vec<4, std::uint32_t, glm::packed_highp>;
using Vec4I32 = glm::vec<4, std::int32_t, glm::packed_highp>;
using Vec4I16 = glm::vec<4, std::int16_t, glm::packed_highp>;
using Vec4U16 = glm::vec<4, std::uint16_t, glm::packed_highp>;
static_assert(sizeof(Vec2F32) == sizeof(float) * 2);
static_assert(sizeof(Vec3F32) == sizeof(float) * 3);
static_assert(sizeof(Vec4F32) == sizeof(float) * 4);
}

#endif
