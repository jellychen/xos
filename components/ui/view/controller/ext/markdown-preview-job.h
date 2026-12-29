/**
 * @file markdown-preview-job.h
 * @brief Transfers live Markdown source and parser output across the worker boundary.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PREVIEW_JOB_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PREVIEW_JOB_H

#include "markdown-parser.h"
#include "rich-text-layout.h"
#include "rich-text-layout-request.h"

#include "common/thread/stop-source.h"

#include <atomic>

namespace XOS::UI::Detail {

/**
 * @brief Snapshot and result handed exclusively between the UI thread and the worker.
 */
struct MarkdownPreviewJob {
    /**
     * @brief Owned UTF-8 document to parse.
     */
    std::string source_;

    /**
     * @brief Resource base captured with the source for worker-side image decoding.
     */
    std::filesystem::path asset_directory_;

    /**
     * @brief Snapshot of the preview's palette and styles.
     */
    MarkdownStyle style_;

    /**
     * @brief Captured typography and the wrap width actually used by the worker.
     */
    std::optional<RichTextLayoutRequest> request_;

    /**
     * @brief Latest positive viewport width offered by the UI while shaping is in flight.
     */
    std::atomic<float> wrap_width_ = 0;

    /**
     * @brief Result written by the worker and read on the UI thread after task delivery.
     */
    std::optional<std::vector<RichTextRun>> runs_;

    /**
     * @brief Shaping built on the worker for the request, when it had a visible width.
     */
    std::unique_ptr<RichTextLayout> layout_;

    /**
     * @brief Requests that obsolete work stop at its next safe checkpoint.
     */
    Common::StopSource stop_;
};

}

#endif
