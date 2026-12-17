/**
 * @file statistics.h
 * @brief Statistics for polygon soup.
 */

#ifndef TS_SOUP_STATISTICS_H
#define TS_SOUP_STATISTICS_H

#include "base/require.h"
#include "base/containers/noncopyable-nonheap.h"
#include "base/math/spatial/aabb/box.h"
#include "base/math/scalar.h"

namespace XOS::TS {

class Soup;

/**
 * @brief Statistics for polygon soup.
 */
class Statistics final : public XOS::TS::Base::NoncopyableNonheap {
public:

    /**
     * @brief Initializes the statistics from the supplied parameters.
     * @param soup Polygon soup borrowed for the operation.
     */
    Statistics(const Soup* soup);

    /**
     * @brief Calculates the edges.
     */
    void CalcEdges();

    /**
     * @brief Calculates the faces.
     */
    void CalcFaces();

    /**
     * @brief Calculates the AABB.
     * @return Computed box.
     */
    XOS::TS::Math3D::AABB::Box CalcAABB() const;

    /**
     * @brief Retrieves the edge len min of the statistics.
     * @return Edge len min.
     */
    float EdgeLenMin() const {
        return edge_len_min_;
    }

    /**
     * @brief Retrieves the edge len max of the statistics.
     * @return Edge len max.
     */
    float EdgeLenMax() const {
        return edge_len_max_;
    }

    /**
     * @brief Retrieves the edge len mean of the statistics.
     * @return Edge len mean.
     */
    float EdgeLenMean() const {
        return edge_len_mean_;
    }

    /**
     * @brief Retrieves the face area min of the statistics.
     * @return Face area min.
     */
    float FaceAreaMin() const {
        return face_area_min_;
    }

    /**
     * @brief Retrieves the face area max of the statistics.
     * @return Face area max.
     */
    float FaceAreaMax() const {
        return face_area_max_;
    }

    /**
     * @brief Retrieves the face area mean of the statistics.
     * @return Face area mean.
     */
    float FaceAreaMean() const {
        return face_area_mean_;
    }

private:

    /**
     * @brief Polygon soup associated with the current operation.
     */
    const Soup* soup_;

    /**
     * @brief Edge len min.
     */
    float edge_len_min_ = std::numeric_limits<float>::max();

    /**
     * @brief Edge len max.
     */
    float edge_len_max_ = std::numeric_limits<float>::lowest();

    /**
     * @brief Edge len mean.
     */
    float edge_len_mean_ = 0;

    /**
     * @brief Face area min.
     */
    float face_area_min_ = std::numeric_limits<float>::max();

    /**
     * @brief Face area max.
     */
    float face_area_max_ = std::numeric_limits<float>::lowest();

    /**
     * @brief Face area mean.
     */
    float face_area_mean_ = 0;
};

}

#endif
