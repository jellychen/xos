/**
 * @file canvas-layer-batch.h
 * @brief Track outstanding layer writes within a nested paint scope.
 */

#ifndef XOS_UI_RENDERER_CANVAS_LAYER_BATCH_H
#define XOS_UI_RENDERER_CANVAS_LAYER_BATCH_H

#include "include/gpu/ganesh/GrDirectContext.h"

namespace XOS::UI::Detail {

/**
 * @brief Limit pending GPU layer writes within a single scene paint.
 * @details A nested window paint owns its own counter, even on the same thread.
 */
class CanvasLayerBatch final {
public:

    /**
     * @brief Initialize the canvas layer batch with the supplied context.
     * @param context Context for the current operation.
     */
    explicit CanvasLayerBatch(GrRecordingContext* context) noexcept
        : context_(GrAsDirectContext(context)), previous_(current_) {
        current_ = this;
    }

    /**
     * @brief Release the resources retained by the canvas layer batch instance.
     */
    ~CanvasLayerBatch() {
        current_ = previous_;
    }

    /**
     * @brief Prevent copying of the canvas layer batch instance.
     */
    CanvasLayerBatch(const CanvasLayerBatch&) = delete;

    /**
     * @brief Disallow assignment to preserve instance identity.
     */
    CanvasLayerBatch& operator=(const CanvasLayerBatch&) = delete;

    /**
     * @brief Finish a bounded set of dependent draws without waiting for the GPU.
     * @param context Context for the current operation.
     */
    static void DidUpdate(GrRecordingContext* context) {
        /*
         * Ganesh sorts live resource intervals when it flushes. Recording tens of
         * thousands of independently retained layers at once makes that sort quadratic.
         */
        constexpr unsigned kMaxUpdates = 1024;
        auto*              batch       = current_;
        if (context && batch && batch->context_ == context && ++batch->updates_ == kMaxUpdates) {
            batch->updates_ = 0;
            batch->context_->flush();
        }
    }

private:

    /**
     * @brief Context used by the canvas layer batch.
     */
    GrDirectContext* context_;

    /**
     * @brief State retained to restore or compare the preceding update.
     */
    CanvasLayerBatch* previous_;

    /**
     * @brief Updates used by the canvas layer batch.
     */
    unsigned updates_ = 0;

    /**
     * @brief Active entry used for subsequent navigation.
     */
    inline static thread_local CanvasLayerBatch* current_ = nullptr;
};

}  // namespace XOS::UI::Detail

#endif  // XOS_UI_RENDERER_CANVAS_LAYER_BATCH_H
