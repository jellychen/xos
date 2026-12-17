/**
 * @file statistics.cc
 * @brief Statistics for polygon soup.
 */

#include "statistics.h"

#include "soup.h"
#include "soup-face-iterator.h"
#include "edge.h"
#include "edge-container.h"

namespace XOS::TS {

/**
 * @brief Initializes the statistics from the supplied parameters.
 * @param soup Polygon soup borrowed for the operation.
 * @throws std::invalid_argument Soup is invalid.
 */
Statistics::Statistics(const Soup* soup) : soup_(soup) {
    if (!soup_) {
        throw std::invalid_argument("soup is invalid");
    }
}

/**
 * @brief Calculates the edges.
 */
void Statistics::CalcEdges() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    edge_len_min_  = std::numeric_limits<float>::max();
    edge_len_max_  = std::numeric_limits<float>::lowest();
    edge_len_mean_ = 0;

    SoupEdgeContainer edgesContainer(soup_);
    const auto&       edges = edgesContainer.Edges();
    size_t            count = 0;
    for (const auto& e : edges) {
        const auto& pa  = soup_->GetPosition(e.a_);
        const auto& pb  = soup_->GetPosition(e.b_);
        auto        len = glm::distance(pa, pb);
        if (len < edge_len_min_) {
            edge_len_min_ = len;
        }

        if (len > edge_len_max_) {
            edge_len_max_ = len;
        }

        if (0 == count) {
            edge_len_mean_ = len;
        } else {
            edge_len_mean_ = (edge_len_mean_ * count + len) / (count + 1);
        }

        count++;
    }
}

/**
 * @brief Calculates the faces.
 */
void Statistics::CalcFaces() {
    if (!soup_ || soup_->Empty()) {
        return;
    }

    face_area_min_  = std::numeric_limits<float>::max();
    face_area_max_  = std::numeric_limits<float>::lowest();
    face_area_mean_ = 0;

    SoupFaceIterator faceIter(soup_);
    size_t           count = 0;
    while (true) {
        float area = faceIter.Area();
        if (area < face_area_min_) {
            face_area_min_ = area;
        }

        if (area > face_area_max_) {
            face_area_max_ = area;
        }

        if (0 == count) {
            face_area_mean_ = area;
        } else {
            face_area_mean_ = (face_area_mean_ * count + area) / (count + 1);
        }

        if (!faceIter.Next()) {
            break;
        }

        count++;
    }
}

/**
 * @brief Calculates the AABB.
 * @return Computed box.
 */
XOS::TS::Math3D::AABB::Box Statistics::CalcAABB() const {
    if (!soup_ || soup_->Empty()) {
        return {};
    }

    XOS::TS::Math3D::AABB::Box box;

    SoupFaceIterator faceIter(soup_);
    while (true) {
        box.Merge(faceIter.CalcAABB());

        if (!faceIter.Next()) {
            break;
        }
    }

    return box;
}

}
