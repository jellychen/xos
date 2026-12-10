/**
 * @file nerion-host.h
 * @brief Shares a desktop window's GPU command stream with embedded Nerion views.
 */

#ifndef XOS_UI_RENDERER_NERION_HOST_H
#define XOS_UI_RENDERER_NERION_HOST_H

#if defined(XOS_UI_HAS_NERION)
#include "../../nerion/isolated-options.h"

#include "include/core/SkSurface.h"

#include <memory>

class GrDirectContext;

namespace XOS::Nerion {
class Isolated;
class View;
}

namespace XOS::UI::Detail {

/**
 * @brief Owns one lazy Nerion renderer for a native UI device on its submission thread.
 * @details Destroy before abandoning Ganesh, with the window EGL context current for GLES.
 */
class NerionHost final {
public:

    /**
     * @brief Register the Ganesh context and its matching native queue or current EGL provider.
     */
    NerionHost(GrDirectContext& context, Nerion::IsolatedOptions options);

    /**
     * @brief Remove the registration and retire outstanding producer resources.
     */
    ~NerionHost();

    NerionHost(const NerionHost&)            = delete;
    NerionHost& operator=(const NerionHost&) = delete;

    /**
     * @brief Resolve the host for this canvas, including windows nested on the same thread.
     */
    [[nodiscard]] static NerionHost* Find(const GrDirectContext* context) noexcept;

    /**
     * @brief Allocate a single-sample surface whose format and origin match the producer.
     */
    [[nodiscard]] sk_sp<SkSurface> MakeSurface(SkISize size) const;

    /**
     * @brief Publish the composed tree into this surface and borrow its color texture for UI
     * sampling.
     */
    [[nodiscard]] sk_sp<SkImage> Draw(const Nerion::View& root, SkSurface& surface, float ratio);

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
     * @brief Prevent nested callbacks from reentering the same submission stream.
     */
    bool drawing_ = false;
};

}

#endif
#endif
