/**
 * @file sp-builtin-interface-kind.h
 * @brief Selects the declared direction and shape of an implicit stage interface.
 */

#ifndef GLSL_SP_BUILTIN_INTERFACE_KIND_H
#define GLSL_SP_BUILTIN_INTERFACE_KIND_H

namespace GLSL {

/**
 * @brief Identifies named and unnamed blocks supplied by the GLSL environment.
 */
enum class BuiltinInterfaceKind {
    /**
     * @brief Array of input vertices identified as gl_in.
     */
    VERTEX_INPUT,

    /**
     * @brief Array of output vertices identified as gl_out.
     */
    VERTEX_OUTPUT,

    /**
     * @brief Non-array output block whose members are visible directly.
     */
    UNNAMED_VERTEX_OUTPUT,

    /**
     * @brief Non-array fragment inputs from the desktop compatibility profile.
     */
    UNNAMED_FRAGMENT_INPUT,

    /**
     * @brief NV mesh vertex output block indexed by vertex.
     */
    MESH_VERTEX_OUTPUT,

    /**
     * @brief NV mesh primitive output block indexed by primitive.
     */
    MESH_PRIMITIVE_OUTPUT,

    /**
     * @brief EXT mesh vertex output block indexed by vertex.
     */
    MESH_VERTEX_OUTPUT_EXT,

    /**
     * @brief EXT mesh primitive output block indexed by primitive.
     */
    MESH_PRIMITIVE_OUTPUT_EXT,

    /**
     * @brief Number of builtin interfaces that can be cached.
     */
    COUNT,
};

}

#endif
