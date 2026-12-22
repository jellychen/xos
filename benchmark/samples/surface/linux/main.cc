/**
 * @file main.cc
 * @brief Runs the native Vulkan surface lifecycle in an X11 or Wayland window.
 */

#include "../desktop-lifecycle.h"

#define GLFW_INCLUDE_NONE
#define GLFW_EXPOSE_NATIVE_X11
#define GLFW_EXPOSE_NATIVE_WAYLAND
#include <GLFW/glfw3.h>
#include <GLFW/glfw3native.h>

#include <cstdlib>

namespace {

using namespace XOS::Nerion;

/**
 * @brief Provides an event loop and native window without a GLFW graphics context.
 */
class LinuxWindow final {
public:

    /**
     * @brief Create a native-only test window.
     * @param width Initial width in logical points.
     * @param height Initial height in logical points.
     */
    LinuxWindow(int width, int height) {
        // The renderer is the sole Vulkan presenter for this window.
        glfwWindowHint(GLFW_CLIENT_API, GLFW_NO_API);
        glfwWindowHint(GLFW_DECORATED, GLFW_FALSE);
        glfwWindowHint(GLFW_TRANSPARENT_FRAMEBUFFER, GLFW_TRUE);
        window_ = glfwCreateWindow(width, height, "Nerion Surface Smoke", nullptr, nullptr);
        if (!window_) {
            throw std::runtime_error("Could not create Linux native test window");
        }
        Pump();
    }

    /**
     * @brief Release the native window after the renderer has detached its surface.
     */
    ~LinuxWindow() {
        glfwDestroyWindow(window_);
    }

    /**
     * @brief Dispatch native configure and input events on the platform thread.
     */
    void Pump() const {
        glfwPollEvents();
    }

    /**
     * @brief Query framebuffer dimensions and platform backing scale for the next render.
     * @return Physical size and logical pixel ratio.
     */
    [[nodiscard]] std::pair<PixelSize, float> Layout() const {
        PixelSize extent{};
        float     scaleX{}, scaleY{};
        glfwGetFramebufferSize(window_, &extent.width_, &extent.height_);
        glfwGetWindowContentScale(window_, &scaleX, &scaleY);
        return {extent, scaleX};
    }

    /**
     * @brief Request a different client size via the active Linux window system.
     * @param width Updated width in logical points.
     * @param height Updated height in logical points.
     */
    void SetSize(int width, int height) const {
        glfwSetWindowSize(window_, width, height);
    }

    /**
     * @brief Wrap the active session's native handles for Nerion's Vulkan swapchain.
     * @return Borrowed X11 or Wayland surface.
     */
    [[nodiscard]] Surface PresentationSurface() const {
        if (glfwGetPlatform() == GLFW_PLATFORM_WAYLAND) {
            return Surface::BorrowWayland(glfwGetWaylandDisplay(), glfwGetWaylandWindow(window_))
                .WithCompositorAlpha();
        }
        return Surface::BorrowX11(glfwGetX11Display(), glfwGetX11Window(window_))
            .WithCompositorAlpha();
    }

    /**
     * @brief Confirm the presented size still matches the native window's configured size.
     * @param size Physical dimensions used for presentation.
     * @param scale Backing scale used for presentation.
     */
    void VerifyLayout(PixelSize size, float scale) const {
        if (glfwGetWindowAttrib(window_, GLFW_DECORATED)) {
            throw std::runtime_error("Linux host unexpectedly created window decorations");
        }
        if (Layout() != std::pair{size, scale}) {
            throw std::runtime_error("Linux native framebuffer changed before presentation");
        }
    }

    [[nodiscard]] bool ShouldClose() const {
        return glfwWindowShouldClose(window_) || glfwGetKey(window_, GLFW_KEY_ESCAPE) == GLFW_PRESS;
    }

private:

    /**
     * @brief Window and native handles managed by GLFW.
     */
    GLFWwindow* window_{};
};

}  // namespace

/**
 * @brief Run the shared native lifecycle under a selectable Linux window protocol.
 * @param argc Number of command-line arguments.
 * @param argv Common surface-smoke options.
 * @return Zero after both window generations present successfully.
 */
int main(int argc, char** argv) {
    // Selecting a protocol explicitly catches failures otherwise hidden by GLFW's auto selection.
    const auto* protocol = std::getenv("NXR_SURFACE_PLATFORM");
    if (protocol && std::string_view{protocol} == "wayland") {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_WAYLAND);
    } else if (protocol && std::string_view{protocol} == "x11") {
        glfwInitHint(GLFW_PLATFORM, GLFW_PLATFORM_X11);
    }
    if (!glfwInit()) {
        std::cerr << "NXR_SURFACE_SMOKE_FAILED GLFW could not open the requested Linux session\n";
        return 1;
    }

    int result = 1;
    try {
        result = Benchmark::RunDesktopLifecycle<LinuxWindow>(argc, argv, Backend::VULKAN);
    } catch (const std::exception& error) {
        std::cerr << "NXR_SURFACE_SMOKE_FAILED " << error.what() << '\n';
    }
    glfwTerminate();
    return result;
}
