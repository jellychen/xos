/**
 * @file sun-shadow.cc
 * @brief Camera-relative, texel-stable orthographic fits for directional shadows.
 */

#include "sun-shadow.h"
#include "../adapter/shadow-plan.h"
#include "camera/projection.h"
#include "light/light-shadow.h"

#include <glm/gtc/matrix_transform.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <numeric>
#include <stdexcept>

namespace XOS::Nerion::Detail {

/**
 * @brief Fit one pair of cascades while retaining a shared light-facing caster ceiling.
 * @param plan Atlas with room for the two shadow projections.
 * @param first Face of the near cascade.
 * @param camera Receiver camera providing its near-plane bounds and projection mode.
 * @param aspect Uncropped View aspect supplied to the camera's bounds function.
 * @param worldToView Receiver camera transform including any mount or reflection.
 * @param direction Unit world vector toward the sun.
 * @param shadow Shadow camera near plane and PCF radius.
 * @param farDepth Far receiver depth in world units along the view axis.
 */
void FitSunShadow(
    ShadowPlan&        plan,
    unsigned           first,
    const Camera&      camera,
    float              aspect,
    const Matrix&      worldToView,
    const glm::vec3&   direction,
    const LightShadow& shadow,
    double             farDepth) {
    // Compute in double precision so the stabilized grid survives large scene coordinates.
    const auto   lightAxis = glm::normalize(glm::dvec3{direction});
    const auto   up = std::abs(lightAxis.y) > 0.99 ? glm::dvec3{0, 0, 1} : glm::dvec3{0, 1, 0};
    const auto   rotation                 = glm::lookAtRH(glm::dvec3{0}, -lightAxis, up);
    const auto   eyeToLight               = rotation * glm::inverse(glm::dmat4{worldToView});
    const double nearDepth                = camera.NearPlane();
    const auto [left, right, bottom, top] = camera.Bounds(aspect);
    const glm::dvec2 corners[]{
        { left, bottom},
        { left,    top},
        {right, bottom},
        {right,    top}
    };
    const double farScale = camera.IsOrthographic() ? 1 : farDepth / nearDepth;

    // A shared ceiling admits casters upstream from both receiver slices.
    std::array<glm::dvec3, 4> nearCorners;
    std::array<glm::dvec3, 4> farCorners;
    double                    ceiling = -std::numeric_limits<double>::infinity();
    for (std::size_t index = 0; index < nearCorners.size(); ++index) {
        const auto corner  = corners[index];
        nearCorners[index] = glm::dvec3{
            eyeToLight * glm::dvec4{corner, -nearDepth, 1}
        };
        farCorners[index] = glm::dvec3{
            eyeToLight * glm::dvec4{corner * farScale, -farDepth, 1}
        };
        ceiling = std::max({ceiling, nearCorners[index].z, farCorners[index].z});
    }
    ceiling += farDepth;

    // Combine uniform and logarithmic splits. A signed orthographic near plane uses uniform.
    const double middle     = std::midpoint(nearDepth, farDepth);
    const double logMiddle  = nearDepth > 0 ? std::sqrt(nearDepth * farDepth) : middle;
    const double split      = std::midpoint(middle, logMiddle);
    const double inset      = std::min(0.25 * plan.tile_size_, std::ceil(shadow.radius_) + 1.0);
    const double resolution = plan.tile_size_ - 2 * inset;
    const double shadowNear = shadow.near_plane_;
    const double endpoints[]{nearDepth, split, farDepth};
    double       start = nearDepth;
    for (unsigned cascade = 0; cascade < 2; ++cascade) {
        const auto   face       = first + cascade;
        const double end        = endpoints[cascade + 1];
        const double fade       = std::lerp(end, endpoints[cascade], 0.1);
        const double startRatio = (start - nearDepth) / (farDepth - nearDepth);
        const double endRatio   = (end - nearDepth) / (farDepth - nearDepth);

        // Fit a rotation-independent sphere to the corners, including the previous fade band.
        std::array<glm::dvec3, 8> slice;
        glm::dvec3                center{0};
        for (std::size_t index = 0; index < nearCorners.size(); ++index) {
            const auto ray       = farCorners[index] - nearCorners[index];
            slice[2 * index]     = nearCorners[index] + startRatio * ray;
            slice[2 * index + 1] = nearCorners[index] + endRatio * ray;
            center += slice[2 * index] + slice[2 * index + 1];
        }
        center /= slice.size();
        double radiusSquared = 0;
        double bottomZ       = ceiling;
        for (const auto& corner : slice) {
            const auto offset = corner - center;
            radiusSquared     = std::max(radiusSquared, glm::dot(offset, offset));
            bottomZ           = std::min(bottomZ, corner.z);
        }

        // Pad by a half texel before snapping so edge receivers stay within the cascade.
        const double radius = std::sqrt(radiusSquared) / (1 - 1 / resolution);
        const double texel  = 2 * radius / resolution;
        const double x      = std::floor(center.x / texel + 0.5) * texel;
        const double y      = std::floor(center.y / texel + 0.5) * texel;
        auto         view   = rotation;
        view[3]             = {-x, -y, -ceiling - shadowNear, 1};
        const Matrix transform{
            glm::orthoRH_ZO(
                -radius, radius, -radius, radius, shadowNear, ceiling - bottomZ + 2 * shadowNear) *
            view};
        for (int column = 0; column < 4; ++column) {
            for (int row = 0; row < 4; ++row) {
                if (!std::isfinite(transform[column][row])) {
                    throw std::invalid_argument("Sun shadow cascade exceeds the finite clip range");
                }
            }
        }
        plan.uniforms_.transforms_[face] = transform;
        // Narrowing a very thin slice can collapse its fade interval at float precision.
        const auto packedEnd  = static_cast<float>(end);
        const auto packedFade = std::min(
            static_cast<float>(fade),
            std::nextafter(packedEnd, -std::numeric_limits<float>::infinity()));
        plan.uniforms_.cascades_[face] = {
            cascade == 0 ? std::numeric_limits<float>::lowest() : static_cast<float>(start),
            packedEnd,
            packedFade,
            static_cast<float>(inset)};
        plan.cascade_faces_ |= ShadowPlan::FaceMask{1} << face;
        start = fade;
    }

    // Shader depth is evaluated from the unbiased world position along the eye's forward axis.
    plan.uniforms_.view_depth_ = {
        -worldToView[0].z, -worldToView[1].z, -worldToView[2].z, -worldToView[3].z};
}

}  // namespace XOS::Nerion::Detail
