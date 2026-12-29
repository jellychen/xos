/**
 * @file nerion-host.h
 * @brief Shares a desktop window's GPU command stream with embedded Nerion views.
 */

#ifndef XOS_UI_RENDERER_NERION_HOST_H
#define XOS_UI_RENDERER_NERION_HOST_H

#if defined(XOS_UI_HAS_NERION)
#include "../../nerion/isolated-options.h"

#include "include/core/SkSurface.h"

#include "include/gpu/ganesh/GrDirectContext.h"

#include <functional>
#include <memory>
#include <unordered_map>

namespace XOS::UI {
class NerionView;
}

namespace XOS::Nerion {
class Isolated;
class View;
}

namespace XOS::UI::Detail {

/**
 * @brief Owns per-widget compositors on a single window GPU device and submission thread.
 * @details Destroy before abandoning Ganesh, with the window EGL context current for GLES.
 */
class NerionHost final {
public:

    /**
     * @brief Register the Ganesh context and its matching native queue or current EGL provider.
     * @param context Context for the current operation.
     * @param options Configuration for this request.
     */
    NerionHost(GrDirectContext& context, Nerion::IsolatedOptions options);

    /**
     * @brief Remove the registration and retire outstanding producer resources.
     */
    ~NerionHost();

    /**
     * @brief Prevent copying of the nerion host instance.
     */
    NerionHost(const NerionHost&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    NerionHost& operator=(const NerionHost&) = delete;

    /**
     * @brief Resolve the host for this canvas, including windows nested on the same thread.
     * @param device Native device for this operation.
     * @return Matching implementation, or null if unavailable.
     */
    [[nodiscard]] static NerionHost* Find(GrDirectContext::DirectContextID device) noexcept;

    /**
     * @brief Look up the window-owned logical renderer for a live widget.
     * @param view Widget whose configuration and compositor histories are isolated.
     * @return Weak access revoked when the widget or its host releases the renderer.
     */
    [[nodiscard]] std::weak_ptr<Nerion::Isolated> GetRenderer(
        const NerionView& view) const noexcept;

    /**
     * @brief Release a widget's CPU render state while preserving the host's shared GPU caches.
     * @param view Widget leaving this host.
     */
    void ReleaseRenderer(const NerionView& view) noexcept;

    /**
     * @brief Allocate a single-sample surface whose format and origin match the producer.
     * @param size Requested dimensions.
     * @return Shared render surface, or null on allocation failure.
     */
    [[nodiscard]] sk_sp<SkSurface> MakeSurface(SkISize size) const;

    /**
     * @brief Publish the composed tree into this surface and borrow its color texture for UI
     * sampling.
     * @param view Widget owning the logical renderer.
     * @param root Widget's explicit content, or null to render its own renderer tree.
     * @param surface Unleased destination texture on this host.
     * @param ratio Physical pixels per logical point.
     * @param setup Optional initializer for a fresh renderer.
     * @param replace Whether to replace previously configured state.
     * @return Image retaining the written texture for subsequent UI sampling.
     */
    [[nodiscard]] sk_sp<SkImage> Draw(
        const NerionView&                             view,
        const Nerion::View*                           root,
        SkSurface&                                    surface,
        float                                         ratio,
        const std::function<void(Nerion::Isolated&)>* setup,
        bool                                          replace);

private:

    /**
     * @brief Window-owned Ganesh context, valid through host destruction.
     */
    GrDirectContext& context_;

    /**
     * @brief Exact device and loader selected by the owning native window.
     */
    Nerion::IsolatedOptions options_;

    /**
     * @brief Created on the first embedded draw, shared by the window's views.
     */
    std::unique_ptr<Nerion::Isolated> renderer_;

    /**
     * @brief Per-widget state released on widget destruction, migration or host teardown.
     */
    std::unordered_map<const NerionView*, std::shared_ptr<Nerion::Isolated>> views_;

    /**
     * @brief Prevent nested callbacks from reentering the same submission stream.
     */
    bool drawing_ = false;
};

}

#endif
#endif
