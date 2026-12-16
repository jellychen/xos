/**
 * @file test-window.h
 * @brief Supplies a display-independent raster target for native input tests.
 */

#ifndef BENCHMARK_POCKET_FOLDER_TEST_WINDOW_H
#define BENCHMARK_POCKET_FOLDER_TEST_WINDOW_H

#include <components/ui/platform/window.h>
#include <components/ui/platform/pointer-event.h>
#include <components/ui/view/base/element-host.h>
#include <components/ui/platform/window-options.h>

namespace XOS::PocketFolder {

/**
 * @brief Uses the production event dispatcher without opening another desktop session.
 */
class TestWindow final : public UI::Window {
public:

    /**
     * @brief Use the reduced-motion preference so assertions measure exact target colors.
     * @param height Total height including any client decoration.
     */
    explicit TestWindow(int height = 670)
        : Window(
              UI::WindowOptions{
                  .width_       = 1060,
                  .height_      = height,
                  .render_mode_ = UI::RenderMode::CPU}),
          height_(height) {
        SetNativeAppearance({.dark_ = true, .reduced_motion_ = true});
    }

    /**
     * @brief Send pointer input through the window routing code.
     * @param event Local pointer event.
     */
    void Send(UI::PointerEvent event) {
        DispatchPointer(event);
    }

    /**
     * @brief Number of primary presses admitted to the native window mover.
     */
    unsigned moves_ = 0;

    /** @brief Allow test-driven frame sampling between the two endpoints of an animation. */
    bool paced_ = false;

    /**
     * @brief Last action reaching the native window boundary.
     */
    UI::WindowFrameAction action_ = UI::WindowFrameAction::CLOSE;

private:

    int height_;

    /** @brief Use the test loop as a display clock only while sampling motion. */
    [[nodiscard]] bool HasNativeVSync() const noexcept override {
        return paced_;
    }

    /**
     * @brief Record drag requests after the full UI pointer dispatch.
     * @return True to consume the active press.
     */
    bool BeginNativeMove() override {
        ++moves_;
        return true;
    }

    /**
     * @brief Record the requested platform action.
     * @param action Operation forwarded by the real window dispatcher.
     * @return True after recording.
     */
    bool PerformNativeFrameAction(UI::WindowFrameAction action) override {
        action_ = action;
        return true;
    }

    /**
     * @brief Ignore title updates on a memory target.
     * @param title UTF-8 title.
     */
    void SetNativeTitle(std::string_view title) override {
        (void)title;
    }

    /**
     * @brief Match the compact home canvas.
     * @return Fixed monitor metrics.
     */
    [[nodiscard]] UI::WindowMetrics GetNativeMetrics() const noexcept override {
        return {1060, height_, 1, 60};
    }

    /**
     * @brief Accept the rendered pixels.
     * @param pixels Completed raster.
     * @return True after presentation.
     */
    bool Present(const SkPixmap& pixels) override {
        (void)pixels;
        return true;
    }

    /**
     * @brief No native surface requires teardown.
     */
    void DestroyNative() noexcept override {
    }
};

}  // namespace XOS::PocketFolder

#endif  // BENCHMARK_POCKET_FOLDER_TEST_WINDOW_H
