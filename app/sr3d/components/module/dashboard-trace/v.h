/**
 * @file v.h
 * @brief Present progressive GPU frames over the interactive dashboard.
 */
#ifndef APP_SR3D_COMPONENTS_MODULE_DASHBOARD_TRACE_V_H
#define APP_SR3D_COMPONENTS_MODULE_DASHBOARD_TRACE_V_H

#include "app/sr3d/event/trace-viewport.h"
#include "app/sr3d/event/trace-output.h"
#include "app/sr3d/event/window.h"
#include "components/nerion/tracer/trace-cancellation.h"
#include "components/ui/view/controller/basic/label.h"
#include "components/ui/view/controller/basic/image.h"
#include <optional>

namespace XOS::Nerion {
struct TraceResult;
}

namespace XOS::Sr3d::Detail {

/** @brief One cancellable preview per document. All display state belongs to the UI thread. */
class TraceView final : public UI::Label {
public:

    /**
     * @brief Listen for dirty scene snapshots and tab activation.
     * @param events Owning document channel.
     */
    explicit TraceView(const std::shared_ptr<WindowEvents>& events);
    ~TraceView() override;

    /** @brief Place only the traced image below the interactive guide layer. */
    [[nodiscard]] std::shared_ptr<UI::ImageView> ImageLayer() const {
        return image_;
    }

private:

    /** @brief Change the pinned output button without remounting the inspector. */
    void Stage(TraceStage stage);

    /** @brief Resolve the sampling budget of the current submission. */
    [[nodiscard]] int Samples() const noexcept;

    /** @brief Discard the displayed frame immediately and debounce further edits. */
    void Restart();

    /** @brief Capture only a settled scene, after the previous worker retires. */
    void Start();

    /**
     * @brief Release the worker slot and present only the newest revision.
     * @param revision Scene generation at submission.
     * @param result Display image or a device diagnostic.
     */
    void Complete(std::uint64_t revision, Nerion::TraceResult& result);

    /**
     * @brief Update the compact viewport status without rebuilding the inspector.
     * @param text Localized progress or failure description. Empty hides the status.
     */
    void Status(std::string text);

    /** @brief Show measured samples and the filter stage independently of preview delivery. */
    void Progress(unsigned samples, bool filtering);

    /** @brief Fade in the first GPU image once, without animating each subsequent batch. */
    void Present(const std::shared_ptr<const Nerion::Image>& frame, unsigned completed);

    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override;

    std::weak_ptr<WindowEvents>            events_;
    TraceViewport                          settings_;
    TraceStage                             stage_ = TraceStage::PREVIEW;
    std::shared_ptr<const Nerion::Image>   still_;
    float                                  progress_  = 0.f;
    bool                                   denoised_  = false;
    bool                                   filtering_ = false;
    Subscriber::Subscription               output_;
    Common::TaskTicket                     delay_;
    std::optional<Nerion::TraceStopSource> job_;
    std::shared_ptr<UI::ImageView>         image_;
    bool                                   has_frame_ = false;
    std::uint64_t                          revision_  = 0;
    bool                                   hidden_    = false;
    bool                                   waiting_   = false;
    bool                                   queued_    = false;
    Subscriber::Subscription               dirty_;
    Subscriber::Subscription               hide_;
    Subscriber::Subscription               show_;
};

}
#endif
