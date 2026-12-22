/**
 * @file angle-display.h
 * @brief Runtime ANGLE platform attributes shared by linked and runtime-loaded drivers.
 */

#ifndef NXR_ADAPTER_GLES_ANGLE_DISPLAY_H
#define NXR_ADAPTER_GLES_ANGLE_DISPLAY_H

#include "extension-token.h"
#include "gles-binding.h"

#include <EGL/egl.h>

#include <array>
#include <string_view>

namespace XOS::Nerion::Detail {

/**
 * @brief Platform selector from EGL_ANGLE_platform_angle.
 */
inline constexpr EGLenum anglePlatform = 0x3202;

/**
 * @brief Ordered hardware target and the EGL client extension that permits requesting it.
 */
struct AngleDisplay {
    /**
     * @brief Name included in driver-selection diagnostics.
     */
    const char* name_;
    AngleBackend backend_;

    /**
     * @brief Client extension required for this target.
     */
    std::string_view extension_;

    /**
     * @brief Value of EGL_PLATFORM_ANGLE_TYPE_ANGLE.
     */
    EGLint type_;

    /**
     * @brief Optional Direct3D feature-level cap as major and minor values.
     */
    EGLint major_{EGL_DONT_CARE};
    EGLint minor_{EGL_DONT_CARE};

    /**
     * @brief Request D3D11 through the D3D12 interop layer.
     */
    bool on12_{};

    /**
     * @brief Build a terminated EGL attribute array, using registry values for NDK compatibility.
     */
    [[nodiscard]] std::array<EGLint, 11> Attributes() const noexcept {
        constexpr EGLint       platformType = 0x3203;
        constexpr EGLint       deviceType   = 0x3209;
        constexpr EGLint       hardware     = 0x320A;
        constexpr EGLint       maximumMajor = 0x3204;
        constexpr EGLint       maximumMinor = 0x3205;
        constexpr EGLint       interop      = 0x3488;
        std::array<EGLint, 11> result{platformType, type_, deviceType, hardware};
        std::size_t            cursor = 4;
        if (major_ != EGL_DONT_CARE) {
            result[cursor++] = maximumMajor;
            result[cursor++] = major_;
            result[cursor++] = maximumMinor;
            result[cursor++] = minor_;
        }
        if (on12_) {
            result[cursor++] = interop;
            result[cursor++] = EGL_TRUE;
        }
        result[cursor] = EGL_NONE;
        return result;
    }
};

/**
 * @brief ANGLE hardware candidate order, omitting targets belonging to other host platforms.
 */
inline constexpr AngleDisplay angleDisplays[]{
#if defined(_WIN32)
    {"D3D11", AngleBackend::D3D11, "EGL_ANGLE_platform_angle_d3d", 0x3208},
    {"D3D11on12", AngleBackend::D3D11_ON_12, "EGL_ANGLE_platform_angle_d3d11on12", 0x3208, EGL_DONT_CARE, EGL_DONT_CARE, true},
    {"D3D11 FL 11.0", AngleBackend::D3D11, "EGL_ANGLE_platform_angle_d3d", 0x3208, 11, 0},
    {"D3D11 FL 10.1", AngleBackend::D3D11, "EGL_ANGLE_platform_angle_d3d", 0x3208, 10, 1},
    {"D3D11 FL 10.0", AngleBackend::D3D11, "EGL_ANGLE_platform_angle_d3d", 0x3208, 10, 0},
    // D3D9 cannot create the ES 3 context required by Nerion.
#endif
    {"Vulkan", AngleBackend::VULKAN, "EGL_ANGLE_platform_angle_vulkan", 0x3450},
#if defined(__APPLE__)
    {"Metal", AngleBackend::METAL, "EGL_ANGLE_platform_angle_metal", 0x3489},
#endif
    {"Desktop OpenGL", AngleBackend::OPENGL, "EGL_ANGLE_platform_angle_opengl", 0x320D},
    {"OpenGL ES", AngleBackend::OPENGL_ES, "EGL_ANGLE_platform_angle_opengl", 0x320E},
};

}  // namespace XOS::Nerion::Detail
#endif
