/**
 * @file glsl-target.h
 * @brief Defines the shared client environments for GLSL and ESSL compilation.
 */

#ifndef GLSL_TARGET_H
#define GLSL_TARGET_H

/**
 * @brief Target environment shared by the preprocessor, lexer and parser.
 *
 * Source mode is the default. OpenGL SPIR-V and Vulkan enable their client-specific language
 * rules throughout the frontend.
 */
typedef enum GLSLTarget {
    GLSL_TARGET_SOURCE = 0,
    GLSL_TARGET_OPENGL_SPIRV,
    GLSL_TARGET_VULKAN_1_0,
    GLSL_TARGET_VULKAN_1_1,
    GLSL_TARGET_VULKAN_1_2,
    GLSL_TARGET_VULKAN_1_3,
    GLSL_TARGET_VULKAN_1_4
} GLSLTarget;

#endif
