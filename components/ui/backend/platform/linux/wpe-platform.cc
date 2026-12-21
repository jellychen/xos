/**
 * @file wpe-platform.cc
 * @brief Describes a scene-backed WPE platform with no separate desktop window.
 */

#include "wpe-platform.h"

#if defined(NXR_UI_WPE)

#include <EGL/eglext.h>

#include <array>
#include <vector>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief WPE view whose buffers are consumed by the owning Skia scene.
 */
struct SceneWpeView {
    /**
     * @brief Native base instance managed by GObject.
     */
    WPEView parent;

    /**
     * @brief Browser-side frame receiver.
     */
    WpeFrameCallback receive;

    /**
     * @brief Context valid while the WebView is attached.
     */
    void* data;
};

using SceneWpeViewClass = WPEViewClass;
G_DEFINE_TYPE(SceneWpeView, scene_wpe_view, WPE_TYPE_VIEW)

/**
 * @brief Deliver a page buffer to the host's frame scheduler.
 * @param view Platform view producing the buffer.
 * @param buffer Borrowed native buffer.
 * @param damage Borrowed damage rectangles.
 * @param count Number of rectangles.
 * @param error Optional error output for a detached view.
 * @return True when the host accepted the frame.
 */
gboolean RenderBuffer(
    WPEView*            view,
    WPEBuffer*          buffer,
    const WPERectangle* damage,
    guint               count,
    GError**            error) {
    static_cast<void>(damage);
    static_cast<void>(count);
    auto& instance = *reinterpret_cast<SceneWpeView*>(view);
    if (!instance.receive) {
        g_set_error_literal(
            error, WPE_VIEW_ERROR, WPE_VIEW_ERROR_RENDER_FAILED, "WPE view has no attached scene");
        return FALSE;
    }
    instance.receive(instance.data, buffer);
    return TRUE;
}

/**
 * @brief Register delivery of WPE buffers.
 * @param klass View class under initialization.
 */
void scene_wpe_view_class_init(SceneWpeViewClass* klass) {
    klass->render_buffer = RenderBuffer;
}

/**
 * @brief Use the frame receiver fields zeroed by GObject.
 * @param instance New view instance.
 */
void scene_wpe_view_init(SceneWpeView* instance) {
    static_cast<void>(instance);
}

/**
 * @brief Logical toplevel holding one WPE viewport.
 */
struct SceneWpeToplevel {
    /**
     * @brief Native base instance managed by GObject.
     */
    WPEToplevel parent;
};

using SceneWpeToplevelClass = WPEToplevelClass;
G_DEFINE_TYPE(SceneWpeToplevel, scene_wpe_toplevel, WPE_TYPE_TOPLEVEL)

/**
 * @brief Use the base implementation for logical size and scale.
 * @param klass Toplevel class under initialization.
 */
void scene_wpe_toplevel_class_init(SceneWpeToplevelClass* klass) {
    static_cast<void>(klass);
}

/**
 * @brief Initialize a toplevel without a separate native surface.
 * @param instance New toplevel instance.
 */
void scene_wpe_toplevel_init(SceneWpeToplevel* instance) {
    static_cast<void>(instance);
}

/**
 * @brief Browser display with format negotiation for the Skia GPU.
 */
struct SceneWpeDisplay {
    /**
     * @brief Native base instance managed by GObject.
     */
    WPEDisplay parent;

    /**
     * @brief Borrowed EGL display used only to query import capabilities.
     */
    EGLDisplay graphics;

    /**
     * @brief Owned WPE description of the EGL renderer's DRM device.
     */
    WPEDRMDevice* device;
};

using SceneWpeDisplayClass = WPEDisplayClass;
G_DEFINE_TYPE(SceneWpeDisplay, scene_wpe_display, WPE_TYPE_DISPLAY)

/**
 * @brief Mark the platform connected because the desktop window is already open.
 * @param display Borrowed WPE display.
 * @param error Unused failure output.
 * @return True.
 */
gboolean Connect(WPEDisplay* display, GError** error) {
    static_cast<void>(display);
    static_cast<void>(error);
    return TRUE;
}

/**
 * @brief Create a view that delivers content to the host renderer.
 * @param display Owning WPE display.
 * @return Owned instance.
 */
WPEView* CreateView(WPEDisplay* display) {
    return WPE_VIEW(g_object_new(scene_wpe_view_get_type(), "display", display, nullptr));
}

/**
 * @brief Allocate the geometry backing one browser widget.
 * @param display Owning WPE display.
 * @param capacity Maximum number of views accepted by WPE.
 * @return Owned logical toplevel.
 */
WPEToplevel* CreateToplevel(WPEDisplay* display, guint capacity) {
    return WPE_TOPLEVEL(g_object_new(
        scene_wpe_toplevel_get_type(), "display", display, "max-views", capacity, nullptr));
}

/**
 * @brief Return the DRM adapter that can share buffers with the host renderer.
 * @param display Borrowed WPE display.
 * @return Borrowed device, or null when GPU sharing is unavailable.
 */
WPEDRMDevice* GetDevice(WPEDisplay* display) {
    return reinterpret_cast<SceneWpeDisplay*>(display)->device;
}

/**
 * @brief Advertise the 32-bit formats Skia can sample as ordinary 2D textures.
 * @param display Borrowed WPE display.
 * @return Owned formats or null when no shareable format is available.
 */
WPEBufferFormats* GetFormats(WPEDisplay* display) {
    const auto& instance = *reinterpret_cast<SceneWpeDisplay*>(display);
    if (!instance.device) {
        return nullptr;
    }
    const auto query = reinterpret_cast<PFNEGLQUERYDMABUFMODIFIERSEXTPROC>(
        eglGetProcAddress("eglQueryDmaBufModifiersEXT"));
    if (!query) {
        return nullptr;
    }

    // DRM fourcc values for little-endian ARGB8888 and XRGB8888.
    constexpr std::array formats{0x34325241u, 0x34325258u};
    auto*                builder = wpe_buffer_formats_builder_new(instance.device);
    wpe_buffer_formats_builder_append_group(
        builder, instance.device, WPE_BUFFER_FORMAT_USAGE_RENDERING);
    bool usable = false;
    for (const auto format : formats) {
        EGLint count = 0;
        if (!query(instance.graphics, format, 0, nullptr, nullptr, &count) || count <= 0) {
            continue;
        }
        std::vector<EGLuint64KHR> modifiers(count);
        std::vector<EGLBoolean>   externalOnly(count);
        if (query(
                instance.graphics, format, count, modifiers.data(), externalOnly.data(), &count)) {
            for (int i = 0; i < count; ++i) {
                if (!externalOnly[i]) {
                    wpe_buffer_formats_builder_append_format(builder, format, modifiers[i]);
                    usable = true;
                }
            }
        }
    }
    if (usable) {
        return wpe_buffer_formats_builder_end(builder);
    }
    wpe_buffer_formats_builder_unref(builder);
    return nullptr;
}

/**
 * @brief Dispose of the device without terminating the window's EGL display.
 * @param object Native GObject being disposed.
 */
void Dispose(GObject* object) {
    auto& instance = *reinterpret_cast<SceneWpeDisplay*>(object);
    g_clear_pointer(&instance.device, wpe_drm_device_unref);
    G_OBJECT_CLASS(scene_wpe_display_parent_class)->dispose(object);
}

/**
 * @brief Register the scene display's view factory and DMA-BUF negotiation.
 * @param klass Display class under initialization.
 */
void scene_wpe_display_class_init(SceneWpeDisplayClass* klass) {
    G_OBJECT_CLASS(klass)->dispose      = Dispose;
    klass->connect                      = Connect;
    klass->create_view                  = CreateView;
    klass->create_toplevel              = CreateToplevel;
    klass->get_drm_device               = GetDevice;
    klass->get_preferred_buffer_formats = GetFormats;
}

/**
 * @brief Initialize a display with no attached GPU adapter.
 * @param instance New display instance.
 */
void scene_wpe_display_init(SceneWpeDisplay* instance) {
    instance->graphics = EGL_NO_DISPLAY;
}

}

/**
 * @brief Set up an independently owned WPE display for a desktop scene.
 * @param graphics Borrowed desktop EGL display for format negotiation.
 * @return Owned WPE display, or null on connection failure.
 */
WPEDisplay* CreateWpeDisplay(EGLDisplay graphics) {
    auto*      display   = WPE_DISPLAY(g_object_new(scene_wpe_display_get_type(), nullptr));
    auto&      instance  = *reinterpret_cast<SceneWpeDisplay*>(display);
    const auto getDevice = reinterpret_cast<PFNEGLQUERYDISPLAYATTRIBEXTPROC>(
        eglGetProcAddress("eglQueryDisplayAttribEXT"));
    const auto getDeviceString = reinterpret_cast<PFNEGLQUERYDEVICESTRINGEXTPROC>(
        eglGetProcAddress("eglQueryDeviceStringEXT"));
    EGLAttrib device = 0;
    if (graphics != EGL_NO_DISPLAY && getDevice && getDeviceString &&
        getDevice(graphics, EGL_DEVICE_EXT, &device) && device) {
        const auto native = reinterpret_cast<EGLDeviceEXT>(device);
        if (const auto* render = getDeviceString(native, EGL_DRM_RENDER_NODE_FILE_EXT)) {
            instance.graphics = graphics;
            instance.device =
                wpe_drm_device_new(getDeviceString(native, EGL_DRM_DEVICE_FILE_EXT), render);
        }
    }
    if (wpe_display_connect(display, nullptr)) {
        return display;
    }
    g_object_unref(display);
    return nullptr;
}

/**
 * @brief Route browser frames to the attached scene owner.
 * @param view Platform view created by CreateWpeDisplay.
 * @param callback New receiver, or null when detaching.
 * @param data Receiver context.
 */
void BindWpeFrames(WPEView* view, WpeFrameCallback callback, void* data) {
    auto& instance   = *reinterpret_cast<SceneWpeView*>(view);
    instance.receive = callback;
    instance.data    = data;
}

}

#endif
