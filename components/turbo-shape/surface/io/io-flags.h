/**
 * @file io-flags.h
 * @brief Io flags for halfedge mesh.
 */

#ifndef TS_SURFACE_IO_IO_FLAGS_H
#define TS_SURFACE_IO_IO_FLAGS_H

#include "base/require.h"

namespace XOS::TS::Surface {

/**
 * @brief Selects the attributes exchanged by mesh readers and writers.
 */
struct IOFlags {
    /**
     * @brief Read / write binary format.
     */
    bool use_binary_ = false;

    /**
     * @brief Read / write vertex normals.
     */
    bool use_vertex_normals_ = false;

    /**
     * @brief Read / write vertex colors.
     */
    bool use_vertex_colors_ = false;

    /**
     * @brief Read / write vertex texcoords.
     */
    bool use_vertex_texcoords_ = false;

    /**
     * @brief Read / write face normals.
     */
    bool use_face_normals_ = false;

    /**
     * @brief Read / write face colors.
     */
    bool use_face_colors_ = false;

    /**
     * @brief Read / write halfedge texcoords.
     */
    bool use_halfedge_texcoords_ = false;
};

}

#endif
