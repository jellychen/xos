/**
 * @file file-picker-window.h
 * @brief Opens an owner-modal browser and returns selected paths after closing.
 */

#ifndef NXR_UI_VIEW_X_FILE_PICKER_WINDOW_H
#define NXR_UI_VIEW_X_FILE_PICKER_WINDOW_H

#include "file-picker-options.h"
#include "../../backend/window-appearance.h"

#include <functional>
#include <optional>

namespace XOS::UI {

class Application;
class ElementGroup;

/**
 * @brief Reusable file-selection dialog for desktop applications.
 */
class FilePickerWindow final {
public:

    /**
     * @brief Selected absolute paths, or no value for cancellation or window dismissal.
     */
    using Result = std::optional<std::vector<std::filesystem::path>>;

    /**
     * @brief Receives the result once after the owner becomes interactive again.
     */
    using Completion = std::function<void(Result)>;

    /**
     * @brief Open the browser in a resizable native modal window.
     * @param app Application owning the parent window.
     * @param options Picker settings and live owner.
     * @param completed Optional receiver. An unsuccessful open does not invoke it.
     * @return Open dialog, or null when the owner or window is unavailable.
     */
    [[nodiscard]] static std::shared_ptr<Window>
    Open(Application& app, FilePickerOptions options, Completion completed = {});

    /**
     * @brief Open a modal picker that accepts one or more files of the specified types.
     * @param app Application owning the parent window.
     * @param owner Parent window whose input is blocked while the picker is open.
     * @param extensions Accepted suffixes. An empty list accepts any file type.
     * @param completed Called once on confirmation, cancel, Escape or window close.
     * @param directory Optional starting directory. Empty uses the working directory.
     * @return Open dialog, or null when the modal could not be opened.
     */
    [[nodiscard]] static std::shared_ptr<Window> OpenFiles(
        Application&             app,
        std::shared_ptr<Window>  owner,
        std::vector<std::string> extensions,
        Completion               completed,
        std::filesystem::path    directory = {});

    /**
     * @brief Construct the same browser content for embedding and previewing.
     * @param options Picker settings.
     * @param completed Receiver of a confirmed result or cancel action.
     * @param appearance Initial palette when content has no native owner.
     * @return Detached browser content, or null when construction fails.
     */
    [[nodiscard]] static std::shared_ptr<ElementGroup> CreateContent(
        FilePickerOptions options,
        Completion        completed  = {},
        WindowAppearance  appearance = {});
};

}

#endif
