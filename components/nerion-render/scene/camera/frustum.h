/**
 * @file frustum.h
 * @brief Tests local geometry bounds against the shared zero-to-one clip volume.
 */

#ifndef NXR_RENDER_SCENE_CAMERA_FRUSTUM_H
#define NXR_RENDER_SCENE_CAMERA_FRUSTUM_H

#include "../../core/matrix.h"
#include "../../core/pixel-size.h"
#include "../geometry-bounds.h"

#include <array>
#include <cmath>
#include <limits>

namespace XOS::Nerion::Detail {

/**
 * @brief Camera half-spaces with guard pixels for jittered or multisampled rendering.
 */
class CameraFrustum final {
public:

    /**
     * @brief Relationship of an enclosing world-space box to the padded frustum.
     */
    enum class Coverage {
        /**
         * @brief A plane separates the entire box from the viewport.
         */
        OUTSIDE,
        /**
         * @brief The box crosses a plane or lies within its numerical guard band.
         */
        INTERSECTING,
        /**
         * @brief The box is wholly within all six guarded half-spaces.
         */
        INSIDE
    };

    /**
     * @brief Cache the parts of a local box test invariant across translated models.
     * @details Use with the same frustum, local box and bit-identical model basis.
     */
    struct BoxBasis {
        /**
         * @brief First two center products added together, and the third product before adding
         * the translation. Their grouping matches the packed GLM matrix-vector product.
         */
        glm::vec4 center_xy_;
        glm::vec4 center_z_;

        /**
         * @brief XYZ support terms for each clip plane. The W lane is filled from each origin.
         */
        std::array<glm::vec4, 6> support_;
    };

    /**
     * @brief Extract world-space clip planes from the centered camera matrix.
     * @param clipFromWorld Shared Vulkan/Metal-style clip transform with depth in [0, W].
     * @param raster Physical View size used to pad the lateral planes by one pixel.
     */
    CameraFrustum(const Matrix& clipFromWorld, PixelSize raster) noexcept {
        const auto axes       = glm::transpose(clipFromWorld);
        const auto horizontal = axes[3] * (1 + 2.0f / raster.width_);
        const auto vertical   = axes[3] * (1 + 2.0f / raster.height_);
        // Preserve the magnitude of the W row before plane extraction can cancel coefficients.
        clip_w_magnitude_ = glm::max(glm::abs(horizontal), glm::abs(vertical));
        // Test the lateral planes first. They reject wide scenes before examining depth.
        planes_ = {
            horizontal + axes[0],
            horizontal - axes[0],
            vertical + axes[1],
            vertical - axes[1],
            axes[2],
            axes[3] - axes[2]};
    }

    /**
     * @brief Reject a local box only when all its corners lie outside a single clip plane.
     * @param local Cached finite triangle bounds.
     * @param world Local-to-world transform, including inherited scale or shear.
     * @return True when the box cannot touch the padded physical viewport.
     */
    [[nodiscard]] bool Excludes(const GeometryBounds& local, const Matrix& world) const noexcept {
        const auto center =
            world * glm::vec4{local.center_.x_, local.center_.y_, local.center_.z_, 1};
        for (const auto& plane : planes_) {
            // If this interior point passes the plane, the whole box cannot lie outside it.
            if (glm::dot(center, plane) >= 0) {
                continue;
            }
            const auto q = glm::transpose(world) * plane;
            // The support corner maximizes the half-space expression over the box.
            if (Separated(SupportTerms(local, q))) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Prepare center and support products for any origin paired with this model basis.
     * @param local Finite geometry bound before placement.
     * @param model Any model with the shared basis. Its origin does not enter the cache.
     * @return Immutable box state reusable by independent readers for this camera.
     * @pre The packed GLM matrix layout is in use.
     */
    [[nodiscard]] BoxBasis PrepareBoxBasis(const GeometryBounds& local, const Matrix& model)
        const noexcept {
        const auto first  = model[0] * glm::vec4{local.center_.x_};
        const auto second = model[1] * glm::vec4{local.center_.y_};
        BoxBasis   result{first + second, model[2] * glm::vec4{local.center_.z_}, {}};
        const auto transposed = glm::transpose(model);
        for (std::size_t index = 0; index < planes_.size(); ++index) {
            result.support_[index] = SupportTerms(local, transposed * planes_[index]);
        }
        return result;
    }

    /**
     * @brief Test a translated placement with the same plane terms as the full model query.
     * @param box Cached products prepared for this frustum and the unchanged model basis.
     * @param origin Fourth column of the placed model, including its homogeneous component.
     * @return True when the box cannot touch the padded viewport.
     */
    [[nodiscard]] bool Excludes(const BoxBasis& box, const glm::vec4& origin) const noexcept {
        const auto center = box.center_xy_ + (box.center_z_ + origin);
        for (std::size_t index = 0; index < planes_.size(); ++index) {
            const auto& plane = planes_[index];
            if (glm::dot(center, plane) >= 0) {
                continue;
            }
            auto       terms       = box.support_[index];
            const auto translation = origin * plane;
            // The dot overload can add the lanes in a different order from transpose(model)*plane.
            terms.w = (translation.x + translation.y) + (translation.z + translation.w);
            if (Separated(terms)) {
                return true;
            }
        }
        return false;
    }

    /**
     * @brief Classify an already expanded world-space envelope for an instance range.
     * @param bounds Conservative world-space box including affine transform roundoff.
     * @param sourceMagnitude Magnitudes before cancellation in individual transform products.
     * @return Coverage with a guard for clip multiplication and plane extraction.
     */
    [[nodiscard]] Coverage ClassifyWorld(
        const GeometryBounds& bounds,
        const glm::dvec3&     sourceMagnitude) const noexcept {
        const glm::dvec4 low{bounds.minimum_.x_, bounds.minimum_.y_, bounds.minimum_.z_, 1};
        const glm::dvec4 high{bounds.maximum_.x_, bounds.maximum_.y_, bounds.maximum_.z_, 1};
        const auto       magnitude =
            glm::max(glm::dvec4{sourceMagnitude, 1}, glm::max(glm::abs(low), glm::abs(high)));
        bool inside = true;
        for (const auto& plane : planes_) {
            const glm::dvec4 q{plane};
            const auto       first   = q * low;
            const auto       last    = q * high;
            const double     maximum = glm::dot(glm::max(first, last), glm::dvec4{1});
            const double     minimum = glm::dot(glm::min(first, last), glm::dvec4{1});
            const double     scale =
                glm::dot(glm::abs(q) + 2.0 * glm::dvec4{clip_w_magnitude_}, magnitude);
            // Keep a leaf on the fine path if numerical error could change either side test.
            if (!(scale < std::numeric_limits<float>::max() / 16.0)) {
                return Coverage::INTERSECTING;
            }
            constexpr double kError = 16.0 * std::numeric_limits<float>::epsilon();
            constexpr double kFlush = 16.0 * std::numeric_limits<float>::min();
            const double error = kError * (1 + scale) + kFlush * glm::dot(magnitude, glm::dvec4{1});
            if (maximum < -error) {
                return Coverage::OUTSIDE;
            }
            inside &= minimum > error;
        }
        return inside ? Coverage::INSIDE : Coverage::INTERSECTING;
    }

private:

    /**
     * @brief Form the four terms for the corner farthest in the direction of a local clip plane.
     * @param local Geometry box before applying the placement transform.
     * @param plane Clip plane expressed in the local basis.
     * @return Multiplicative terms before summation and the numerical error test.
     */
    [[nodiscard]] static glm::vec4 SupportTerms(
        const GeometryBounds& local,
        const glm::vec4&      plane) noexcept {
        const glm::vec4 support{
            plane.x >= 0 ? local.maximum_.x_ : local.minimum_.x_,
            plane.y >= 0 ? local.maximum_.y_ : local.minimum_.y_,
            plane.z >= 0 ? local.maximum_.z_ : local.minimum_.z_,
            1};
        return support * plane;
    }

    /**
     * @brief Confirm that even the farthest corner lies outside a guarded half-space.
     * @param terms Components of the plane expression before summation.
     * @return True once numerical uncertainty cannot change the separation.
     */
    [[nodiscard]] static bool Separated(const glm::vec4& terms) noexcept {
        const auto  magnitude = glm::abs(terms);
        const float distance  = terms.x + terms.y + terms.z + terms.w;
        // Keep uncertain and near-coplanar boxes so finite arithmetic cannot open a seam.
        const float error = 8 * std::numeric_limits<float>::epsilon() *
                            (1 + magnitude.x + magnitude.y + magnitude.z + magnitude.w);
        return distance < -error;
    }

    /**
     * @brief Left, right, bottom, top, near and far half-spaces with inward-facing normals.
     */
    std::array<glm::vec4, 6> planes_;

    /**
     * @brief Componentwise magnitude of the padded W row used to extract clip planes.
     */
    glm::vec4 clip_w_magnitude_;
};

}  // namespace XOS::Nerion::Detail
#endif
