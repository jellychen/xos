/**
 * @file weld-face.h
 * @brief Weld face used by op weld.
 */

#ifndef TS_SURFACE_OPERATOR_VERTEX_WELD_FACE_H
#define TS_SURFACE_OPERATOR_VERTEX_WELD_FACE_H

#include "op.h"

namespace XOS::TS::Surface::VertexOps::Detail {

/**
 * @brief Weld face for vertex editing.
 */
struct WeldFace {
    /**
     * @brief Source.
     */
    Face source_;

    /**
     * @brief Vertex data in storage order.
     */
    std::vector<Vertex> vertices_;

    /**
     * @brief Corner indices in polygon order.
     */
    std::vector<Halfedge> corners_;

    /**
     * @brief Flag controlling touched.
     */
    bool touched_ = false;
};
}

#endif
