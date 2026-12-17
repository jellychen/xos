/**
 * @file op.h
 * @brief Op for polygon soup.
 */

#ifndef TS_SOUP_MODIFIER_OP_H
#define TS_SOUP_MODIFIER_OP_H

#include "base/require.h"
#include "base/containers/nonheap.h"
#include "base/containers/noncopyable.h"
#include "base/math/vector.h"
#include "base/math/matrix.h"
#include "base/math/spatial/coordinate-dir.h"
#include "base/parameters-scoped.h"

namespace XOS::TS {

class Soup;
class SoupNormalOffsetContext;
class SoupPercentOffsetContext;
class SoupSphericizeContext;
class SoupTaperContext;
class SoupContortContext;

/**
 * @brief Soup operation for polygon soup.
 */
class SoupOP final : public XOS::TS::Base::Noncopyable {
public:

    /**
     * @brief Initializes the soup operation from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    SoupOP(Soup* soup = nullptr);

    /**
     * @brief Selects the polygon soup used by subsequent operations.
     * @param soup Polygon soup borrowed for the operation.
     */
    void SetSoup(Soup* soup);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param matrix Transformation matrix.
     */
    void Transform(const glm::mat4& matrix);

    /**
     * @brief Applies a transformation to the specified geometry.
     * @param callback Callback.
     */
    void Transform(std::function<glm::vec3(const glm::vec3&)> callback);

    /**
     * @brief Applies the mirror x operation to the current selection.
     */
    void MirrorX();

    /**
     * @brief Applies the mirror y operation to the current selection.
     */
    void MirrorY();

    /**
     * @brief Applies the mirror z operation to the current selection.
     */
    void MirrorZ();

    /**
     * @brief Flips the face.
     */
    void FlipFace();

    /**
     * @brief Applies the normal offset operation to the current selection.
     * @param offset Displacement or starting offset.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool NormalOffset(float offset, SoupNormalOffsetContext* context = nullptr);

    /**
     * @brief Applies the cubization operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool Cubization(float percent, SoupPercentOffsetContext* context = nullptr);

    /**
     * @brief Applies the sphericize operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool Sphericize(float percent, SoupPercentOffsetContext* context = nullptr);

    /**
     * @brief Applies the taper operation to the current selection.
     * @param percent Relative amount as a fraction of the reference value.
     * @param dir Direction vector.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool
    Taper(float percent, XOS::TS::Math3D::CoordinateDir dir, SoupTaperContext* context = nullptr);

    /**
     * @brief Applies the contort operation to the current selection.
     * @param angle Rotation or opening angle in radians.
     * @param dir Direction vector.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool
    Contort(float angle, XOS::TS::Math3D::CoordinateDir dir, SoupContortContext* context = nullptr);

    /**
     * @brief Applies the smoothing operation to the current selection.
     * @param blending Blending.
     * @param context Edit state retained between preview and application.
     * @return True if the requested operation succeeds.
     */
    bool Smoothing(float blending, SoupPercentOffsetContext* context);

    /**
     * @brief Builds the convex hull.
     * @param soup Polygon soup borrowed for the operation.
     * @return True on success, false if the input or operation is invalid.
     */
    bool BuildConvexHull(Soup* soup) const;

    /**
     * @brief Retrieves the convex hull of the soup operation.
     * @return Shared ownership of the resulting soup.
     */
    std::shared_ptr<Soup> ConvexHull() const;

    /**
     * @brief Applies the noise gaussian operation to the current selection.
     * @param sigma Standard deviation.
     * @param amplitude Noise amplitude.
     * @return True if the requested operation succeeds.
     */
    bool NoiseGaussian(float sigma, float amplitude);

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    Soup* soup_ = nullptr;
};

}

#endif
