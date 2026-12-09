/**
 * @file markdown-preview-job.h
 * @brief Transfers live Markdown source and parser output across the worker boundary.
 */

#ifndef NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PREVIEW_JOB_H
#define NXR_UI_VIEW_CONTROLLER_ADVANCED_MARKDOWN_PREVIEW_JOB_H

#include "markdown-parser.h"
#include "view/controller/advanced/rich-text-layout.h"
#include "view/controller/advanced/rich-text-layout-request.h"

#include <atomic>
#include <cstdint>

namespace XOS::UI::Detail {

/**
 * @brief Immutable input and one worker-owned result acquired by the UI thread.
 */
struct MarkdownPreviewJob {
    /**
     * @brief Editor generation sampled when the job began.
     */
    std::uint64_t generation_;

    /**
     * @brief Owned UTF-8 document to parse.
     */
    std::string source_;

    /**
     * @brief Snapshot of the preview's palette and styles.
     */
    MarkdownStyle style_;

    /**
     * @brief Preview wrap width and typography at submission time.
     */
    std::optional<RichTextLayoutRequest> request_;

    /**
     * @brief Result written only by the worker, acquired after ready_ becomes true.
     */
    std::optional<std::vector<RichTextRun>> runs_;

    /**
     * @brief Shaping built on the worker for the request, when it had a visible width.
     */
    std::unique_ptr<RichTextLayout> layout_;

    /**
     * @brief Published after the worker stores the complete result or reports failure.
     */
    std::atomic_bool ready_ = false;
};

}

#endif
