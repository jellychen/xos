/**
 * @file window-builder.h
 * @brief Configure declarative content and native window behavior before opening a host.
 */

#ifndef XOS_UI_BUILDER_WINDOW_BUILDER_H
#define XOS_UI_BUILDER_WINDOW_BUILDER_H

#include "layout-builder.h"
#include "../backend/application.h"
#include "../backend/window.h"
#include "../backend/window-options.h"
#include "../view/base/element-host.h"
#include "../view/model/bindings.h"

#include <concepts>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <variant>

namespace XOS::UI::Builder {

using XOS::UI::WindowAnchor;
using XOS::UI::WindowBackdrop;
using XOS::UI::WindowRole;

/**
 * @brief Request software rasterization for the window.
 */
inline constexpr auto CPU = RenderMode::CPU;

/**
 * @brief Request the platform graphics accelerator for the window.
 */
inline constexpr auto GPU = RenderMode::GPU;

/**
 * @brief Configure one window. Show owns a single event loop. Open joins an existing application.
 */
class Window {
public:

    /**
     * @brief Initialize the window.
     * @param title User-visible title.
     * @param width Horizontal extent in the target coordinate space.
     * @param height Vertical extent in the target coordinate space.
     */
    explicit Window(std::string_view title, int width = 800, int height = 600);

    /**
     * @brief Initialize the window with the supplied options.
     * @param options Configuration for this request.
     */
    explicit Window(WindowOptions options);

    /**
     * @brief Configure the root content declaration for this window.
     * @param root Root of the hierarchy.
     * @return This window for chained calls.
     */
    Window& Content(LayoutNode root);

    /**
     * @brief Parse once and retain the declaration or its diagnostic for subsequent builds.
     * @param xml XML text containing the declaration.
     * @return This window for chained calls.
     */
    Window& Xml(std::string_view xml);

    /**
     * @brief Configure the XML source path for this window.
     * @param path File.
     * @return This window for chained calls.
     */
    Window& File(std::filesystem::path path);

    /**
     * @brief Configure the rendering mode for this window.
     * @param mode CPU rasterization or hardware-accelerated rendering.
     * @return This window for chained calls.
     */
    Window& Renderer(RenderMode mode);

    /**
     * @brief Set the desktop listing policy before opening the window.
     * @param role Normal application window or tool window.
     * @return This window declaration.
     */
    Window& Role(WindowRole role);

    /**
     * @brief Choose the system material. Without an override the root declaration is used.
     * @param role Requested backdrop material for this window.
     * @return This window for chained calls.
     */
    Window& Glass(WindowBackdrop role = WindowBackdrop::WINDOW);

    /**
     * @brief Request a frosted desktop backdrop before opening the native window.
     * @param enabled Whether the feature is active.
     * @return This window for chained calls.
     */
    Window& FrostedGlass(bool enabled = true);

    /**
     * @brief Configure the client-drawn title bar policy for this window.
     * @param custom True to draw window controls inside the client area.
     * @return This window for chained calls.
     */
    Window& CustomTitleBar(bool custom = true);

    /**
     * @brief Request work-area placement. A compositor may deny absolute positioning.
     * @param anchor Alignment within the display work area.
     * @return This window for chained calls.
     */
    Window& Place(WindowAnchor anchor);

    /**
     * @brief Configure whether the native window can acquire focus.
     * @param enabled Whether the feature is active.
     * @return This window for chained calls.
     */
    Window& Focusable(bool enabled);

    /**
     * @brief Register the pointer callback installed on the native window when it opens.
     * @param handler Callback to register for the requested operation.
     * @return This window for chained calls.
     */
    Window& OnPointer(XOS::UI::Window::PointerHandler handler);

    /**
     * @brief Set the layout options used when building the element tree.
     * @param options Configuration for this request.
     * @return This window for chained calls.
     */
    Window& Options(LayoutOptions options);

    /**
     * @brief Configure the binding scope for this window.
     * @param bindings Shared registry kept available for the lifetime of the host.
     * @return This window for chained calls.
     */
    Window& Bind(std::shared_ptr<Bindings> bindings);

    /**
     * @brief Local reusable layout, available to Content, Xml and File on this window.
     * @param name Reusable component definition to apply.
     * @param layout Owned subtree copied into each instance of this component.
     * @return This window for chained calls.
     */
    Window& Component(std::string_view name, LayoutNode layout);

    /**
     * @brief Register an application control locally for both C++ and XML.
     * @param tag Case-sensitive control name registered with the view factory.
     * @return This window for chained calls.
     */
    template <class T>
        requires std::derived_from<T, Element> && std::default_initializable<T>
    Window& Component(std::string_view tag) {
        return Component(tag, [] { return std::make_shared<T>(); });
    }

    /**
     * @brief Configure the reusable component definition for this window.
     * @param tag Case-sensitive control name registered with the view factory.
     * @param make Factory invoked once for each instance of the tag.
     * @return This window for chained calls.
     */
    Window& Component(std::string_view tag, std::function<std::shared_ptr<Element>()> make);

    /**
     * @brief Configure the named action handler for this window.
     * @param name Named action handler to apply.
     * @param handler Callback to register for the requested operation.
     * @return This window for chained calls.
     */
    Window& Action(std::string_view name, LayoutAction handler);

    /**
     * @brief Configure the named action handler for this window.
     * @param name Named action handler to apply.
     * @param handler Callback to register for the requested operation.
     * @return This window for chained calls.
     */
    Window& Action(std::string_view name, std::function<void()> handler);

    /**
     * @brief Build without a desktop for inspection, embedding or tests.
     * @param error Receives diagnostic text on failure.
     * @return Shared element, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<Element> Build(std::string& error) const;

    /**
     * @brief Open a native window from its configured content and options.
     * @param app Application responsible for dispatching window events.
     * @param error Receives diagnostic text on failure.
     * @return Shared element host, or null if unavailable.
     */
    [[nodiscard]] std::shared_ptr<ElementHost> Open(Application& app, std::string& error) const;

    /**
     * @brief Print a diagnostic on failure and return a process exit code.
     * @return EXIT_SUCCESS after the loop exits, or EXIT_FAILURE if startup fails.
     */
    int Show() const;

private:

    /**
     * @brief Native creation options copied into each new host.
     */
    WindowOptions window_;

    /**
     * @brief Callback installed on the native window after a successful open.
     */
    XOS::UI::Window::PointerHandler pointer_handler_;

    /**
     * @brief Explicit material choice, including NONE, that takes precedence over the layout root.
     */
    bool override_backdrop_ = false;

    /**
     * @brief Base layout configuration copied for each build. Borrowed registries must outlive the
     * build.
     */
    LayoutOptions options_;

    /**
     * @brief Named event callbacks owned by this declaration and preferred over external action
     * entries.
     */
    LayoutActions actions_;

    /**
     * @brief Local layout templates cloned when their tags occur in the source tree.
     */
    LayoutComponents components_;

    /**
     * @brief Native element factories indexed by tag. A tag cannot also name a layout template.
     */
    std::map<std::string, std::function<std::shared_ptr<Element>()>, std::less<>> constructors_;

    /**
     * @brief Retains a failed parse so Build can return its diagnostic without parsing again.
     */
    struct InvalidXml {
        /**
         * @brief Parser diagnostic retained until a new content source replaces the invalid XML.
         */
        std::string error_;
    };

    /**
     * @brief Active content source. The empty alternative indicates that Content, Xml or File is
     * still required.
     */
    std::variant<std::monostate, LayoutNode, InvalidXml, std::filesystem::path> source_;
};

}  // namespace XOS::UI::Builder

#endif  // XOS_UI_BUILDER_WINDOW_BUILDER_H
