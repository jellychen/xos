/**
 * @file sculpt-matcap.h
 * @brief Shared immutable asset order for viewport shading and swatches.
 */
#ifndef APP_SR3D_MODEL_SCULPT_MATCAP_H
#define APP_SR3D_MODEL_SCULPT_MATCAP_H
#include <array>
#include <string_view>

namespace XOS::Sr3d::Detail {
inline constexpr std::array<std::string_view, 6>
    kMatcaps{"slate", "terracotta", "ivory", "celadon", "graphite", "titanium"};
}
#endif
