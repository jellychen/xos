/** @file profile.h
 * @brief Dimensions on an oriented face, in model units and degrees.
 */
#ifndef APP_SR3D_MODEL_SURFACE_PROFILE_H
#define APP_SR3D_MODEL_SURFACE_PROFILE_H
#include <cstdint>

namespace XOS::Sr3d::Detail {
enum class ProfileMode : uint8_t {
    JOIN_CUT,
    THROUGH,
    SEPARATE,
    OUTLINE
};

struct SurfaceProfile {
    double      u_{}, v_{}, width_{}, height_{}, angle_{};
    ProfileMode mode_{};
    bool        operator==(const SurfaceProfile&) const = default;
};
}
#endif
