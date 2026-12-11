/**
 * @file android-window-surface.h
 * @brief Android CPU presentation for an ANativeWindow.
 */

#ifndef XOS_PICASSO_PLATFORM_ANDROID_ANDROID_WINDOW_SURFACE_H
#define XOS_PICASSO_PLATFORM_ANDROID_ANDROID_WINDOW_SURFACE_H

#include "../../core/window-surface.h"

namespace XOS::Picasso {

/**
 * @brief Retains an Android native window for software frame submission.
 */
class AndroidWindowSurface final : public WindowSurface {
public:

    /**
     * @brief Acquires a reference to an existing native window.
     * @param window ANativeWindow pointer passed as void*.
     */
    explicit AndroidWindowSurface(void* window);

    /**
     * @brief Releases the retained native window.
     */
    ~AndroidWindowSurface() override;

    /**
     * @brief Disallows copying the retained window reference.
     * @param other Existing native adapter.
     */
    AndroidWindowSurface(const AndroidWindowSurface& other) = delete;

    /**
     * @brief Disallows copying the retained window reference.
     * @param other Existing native adapter.
     * @return Current native adapter.
     */
    AndroidWindowSurface& operator=(const AndroidWindowSurface& other) = delete;

    /**
     * @brief Reads the native window buffer dimensions.
     * @return Width and height in device pixels.
     */
    [[nodiscard]] std::pair<int, int> PixelSize() const override;

    /**
     * @brief Locks a writable native buffer, converts the frame and posts it.
     * @param image Source CPU image.
     */
    void Present(const Image& image) override;

private:

    /**
     * @brief Retained ANativeWindow pointer.
     */
    void* window_;
};

}

#endif
