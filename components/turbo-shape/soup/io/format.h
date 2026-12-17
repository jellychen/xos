/**
 * @file format.h
 * @brief Geometry interchange families handled by the soup module.
 */

#ifndef TS_SOUP_IO_FORMAT_H
#define TS_SOUP_IO_FORMAT_H

namespace XOS::TS {

/**
 * @brief Selects an explicit memory codec or overrides the filename suffix.
 */
enum class SoupFormat {
    /**
     * @brief Resolve a file suffix or sniff a recognizable memory signature.
     */
    AUTO,

    /**
     * @brief Wavefront polygons, explicit lines, normals and corner texture coordinates.
     */
    OBJ,

    /**
     * @brief Binary triangle records on output. Also accepts text STL on input.
     */
    STL,

    /**
     * @brief Text STL output for human-readable interchange.
     */
    STL_ASCII,

    /**
     * @brief Stanford polygon geometry with named properties.
     */
    PLY,

    /**
     * @brief Object File Format polygon records.
     */
    OFF,

    /**
     * @brief Binary glTF 2.0 scene.
     */
    GLB,

    /**
     * @brief glTF 2.0 with an embedded buffer.
     */
    GLTF,

    /**
     * @brief 3D Manufacturing Format package.
     */
    THREE_MF,

    /**
     * @brief Additive Manufacturing File XML.
     */
    AMF,

    /**
     * @brief Read-only STEP geometry, tessellated before publication.
     */
    STEP,

    /**
     * @brief Classic Web3D indexed polygon sets.
     */
    VRML,

    /**
     * @brief XML X3D indexed polygon sets.
     */
    X3D,

    /**
     * @brief Legacy ASCII VTK PolyData polygons.
     */
    VTK
};

}

#endif
