/**
 * @file normal-cone.h
 * @brief Normal cone used by decimation.
 */

#ifndef TS_SURFACE_ALGORITHMS_NORMAL_CONE_H
#define TS_SURFACE_ALGORITHMS_NORMAL_CONE_H

#include "decimation.h"
#include "misc.h"
#include "normals.h"

namespace XOS::TS::Surface::Detail {

/**
 * @brief Normal cone for halfedge connectivity.
 */
class NormalCone {
public:

    /**
     * @brief Initializes the normal cone with its default state.
     */
    NormalCone() = default;

    /**
     * @brief Initializes the normal cone from the supplied parameters.
     * @param normal Normal direction in model space.
     * @param angle Rotation or opening angle in radians.
     */
    NormalCone(const Normal& normal, Scalar angle = 0.0) : center_normal_(normal), angle_(angle) {
    }

    /**
     * @brief Returns center normal.
     * @return Borrowed center normal reference, valid while the underlying storage is unchanged.
     */
    const Normal& CenterNormal() const {
        return center_normal_;
    }

    /**
     * @brief Returns size of cone (radius in radians).
     * @return Opening angle in radians.
     */
    Scalar Angle() const {
        return angle_;
    }

    /**
     * @brief Merge *this with n.
     * @param n Unit normal direction.
     * @return Borrowed merge reference, valid while the underlying storage is unchanged.
     */
    NormalCone& Merge(const Normal& n) {
        return Merge(NormalCone(n));
    }

    /**
     * @brief Merge *this with nc. *this will then enclose both cones.
     * @param nc Normal cone used for this operation.
     * @return Borrowed merge reference, valid while the underlying storage is unchanged.
     */
    NormalCone& Merge(const NormalCone& nc) {
        const Scalar dp = Dot(center_normal_, nc.center_normal_);

        /*
         * Axes point in same direction.
         */
        if (dp > 0.99999) {
            angle_ = std::max(angle_, nc.angle_);
        }

        /*
         * Axes point in opposite directions.
         */
        else if (dp < -0.99999) {
            angle_ = Scalar(2 * M_PI);
        } else {
            /*
             * New angle.
             */
            Scalar centerAngle = std::acos(dp);
            Scalar minAngle    = std::min(-angle_, centerAngle - nc.angle_);
            Scalar maxAngle    = std::max(angle_, centerAngle + nc.angle_);
            angle_             = Scalar(0.5) * (maxAngle - minAngle);

            /*
             * Axis by SLERP.
             */
            Scalar axisAngle = Scalar(0.5) * (minAngle + maxAngle);
            center_normal_ =
                ((center_normal_ * std::sin(centerAngle - axisAngle) +
                  nc.center_normal_ * std::sin(axisAngle)) /
                 std::sin(centerAngle));
        }

        return *this;
    }

    /**
     * @brief Tests the two values for equality.
     * @param q Second normal cone.
     * @return True if the compared values are equal.
     */
    bool operator==(const NormalCone& q) const {
        return center_normal_ == q.center_normal_ && angle_ == q.angle_;
    }

    /**
     * @brief Tests whether the two values differ.
     * @param q Second normal cone.
     * @return True if the compared values differ.
     */
    bool operator!=(const NormalCone& q) const {
        return !operator==(q);
    }

private:

    /**
     * @brief Center normal.
     */
    Normal center_normal_{};

    /**
     * @brief Angular extent in radians.
     */
    Scalar angle_ = 0;
};
}

#endif
