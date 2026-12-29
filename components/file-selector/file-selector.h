/**
 * @file file-selector.h
 * @brief Selects existing files and directories in the platform's own picker.
 */

#ifndef XOS_FILE_SELECTOR_FILE_SELECTOR_H
#define XOS_FILE_SELECTOR_FILE_SELECTOR_H

#include "options.h"
#include "system-support.h"
#include "../../common/types/result.h"

#include <functional>
#include <system_error>

namespace XOS::FileSelector {

/**
 * @brief Owned absolute path or a portable or native error. Cancellation is operation_canceled.
 */
using PathResult = Common::Result<std::filesystem::path, std::error_code>;

/**
 * @brief Owned paths in picker order. A successful selection is never empty.
 */
using Selection = Common::Result<std::vector<std::filesystem::path>, std::error_code>;

/**
 * @brief Receives the final selection on the UI thread. The callback must not throw.
 */
using Completion = std::function<void(Selection)>;

/**
 * @brief Application picker for systems where the host owns the activity or document provider.
 * @details Borrow options only during invocation. Invoke the transferred completion exactly once
 *          on the UI thread, passing usable absolute paths or an error. Keep access grants alive
 *          through completion. A host may complete inline.
 */
using Host = std::function<void(Mode, const Options&, Completion)>;

/**
 * @brief Open a single-file modal picker on the desktop UI thread.
 * @param options Settings borrowed until the dialog closes.
 * @return An owned path, cancellation, invalid_argument, operation_not_supported or a dialog error.
 * @throws std::bad_alloc If request or path storage cannot be allocated.
 */
[[nodiscard]] PathResult SelectFile(const Options& options = {});

/**
 * @brief Open a multi-file modal picker on the desktop UI thread.
 * @param options Settings borrowed until the dialog closes.
 * @return All selected paths or one error for the whole request, including cancellation.
 * @throws std::bad_alloc If request or path storage cannot be allocated.
 */
[[nodiscard]] Selection SelectFiles(const Options& options = {});

/**
 * @brief Open a single-directory modal picker on the desktop UI thread.
 * @param options Settings borrowed until the dialog closes. File filters are invalid here.
 * @return An owned directory path or an error, including cancellation.
 * @throws std::bad_alloc If request or path storage cannot be allocated.
 */
[[nodiscard]] PathResult SelectFolder(const Options& options = {});

/**
 * @brief Present a picker on the UI thread and deliver the result there.
 * @param mode Requested item type and count.
 * @param options Settings borrowed only during this call.
 * @param complete Required receiver transferred to the picker. An empty receiver skips the dialog.
 * @param host Optional per-call adapter borrowed during submission. Empty selects the native
 * picker.
 * @details Desktop dialogs complete inline. UIKit completes after dismissal. Access to scoped
 *          documents is guaranteed only during the callback. Copy or bookmark them for later use.
 *          Unsupported backends and validation failures complete inline with an error.
 *          Only the first result submitted on the UI thread is delivered, even through copies.
 * @throws std::bad_alloc If submission storage cannot be allocated.
 * @throws Any exception raised by the supplied host during submission.
 */
void Present(Mode mode, const Options& options, Completion complete, const Host& host = {});

}

#endif
