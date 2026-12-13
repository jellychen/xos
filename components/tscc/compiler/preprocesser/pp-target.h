/**
 * @file pp-target.h
 * @brief Defines the shared client environments for GLSL and ESSL compilation.
 */

#ifndef TSCC_TARGET_H
#define TSCC_TARGET_H

/**
 * @brief Target environment shared by the preprocessor, lexer and parser.
 *
 * Source mode is the default. OpenGL SPIR-V and Vulkan enable their client-specific language
 * rules throughout the frontend.
 */
typedef enum TSCCTarget {
    TSCC_TARGET_SOURCE = 0,
    TSCC_TARGET_OPENGL_SPIRV,
    TSCC_TARGET_VULKAN_1_0,
    TSCC_TARGET_VULKAN_1_1,
    TSCC_TARGET_VULKAN_1_2,
    TSCC_TARGET_VULKAN_1_3,
    TSCC_TARGET_VULKAN_1_4
} TSCCTarget;

#endif
