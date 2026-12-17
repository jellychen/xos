/**
 * @file segment-data.h
 * @brief Segment data used by patch builder.
 */

#ifndef TS_SURFACE_OPERATOR_CHAMFER_E_SEGMENT_DATA_H
#define TS_SURFACE_OPERATOR_CHAMFER_E_SEGMENT_DATA_H

#include "patch-builder.h"
#include "vertex-inset.h"
#include "topology-snapshot.h"

namespace XOS::TS::Surface::Chamfer::E::Detail {

/**
 * @brief Segment data for chamfer editing.
 */
struct SegmentData {
    /**
     * @brief Vertex associated with this record.
     */
    Vertex vertex_;

    /**
     * @brief End a.
     */
    Vertex end_a_;

    /**
     * @brief End b.
     */
    Vertex end_b_;

    /**
     * @brief Index of the segment.
     */
    size_t segment_index_ = 0;

    /**
     * @brief Edge direction.
     */
    glm::vec3 edge_direction_{0, 0, 0};
};
}

#endif
