/**
 * @file chat-demo.h
 * @brief Coordinates the themed desktop chat sample and its local conversation state.
 */

#ifndef NXR_UI_SAMPLES_CHAT_CHAT_DEMO_H
#define NXR_UI_SAMPLES_CHAT_CHAT_DEMO_H

#include "conversation.h"
#include "ui/i18n/localization-manager.h"
#include "ui/attr/theme.h"
#include "ui/view/views.h"

#include "include/core/SkImage.h"

#include <filesystem>
#include <iosfwd>
#include <map>
#include <optional>

namespace XOS::UI::Sample {

/**
 * @brief Binds the XML surface to searchable, editable local conversations.
 */
class ChatDemo final : public std::enable_shared_from_this<ChatDemo> {
public:

    /**
     * @brief Build the XML surface, bind its controls, and open the first conversation.
     * @param assets Directory containing the sample's XML and media.
     * @param error Diagnostic from the XML builder or sample bindings.
     * @param locale Preferred startup language for UI labels.
     * @return Owned controller, or null on a build error.
     */
    [[nodiscard]] static std::shared_ptr<ChatDemo> Create(
        const std::filesystem::path& assets,
        std::string&                 error,
        std::string_view             locale = "zh-CN");

    /**
     * @brief Return the owned XML view tree for deployment into a window or raster preview.
     * @return Retained root group.
     */
    [[nodiscard]] std::shared_ptr<ElementGroup> GetRoot() const noexcept;

    /**
     * @brief Return the localized title for the native window.
     * @return UTF-8 title string.
     */
    [[nodiscard]] std::string GetTitle() const;

    /**
     * @brief Exercise live search, conversation selection and message sending with sample data.
     * @return True when the expected view and model state agree.
     */
    [[nodiscard]] bool CheckInteractions();

    /**
     * @brief Populate both virtual lists with a reproducible large local data set.
     * @param count Logical number of conversations and active history entries.
     * @param historyHead Optional first logical record in a ring-backed benchmark history.
     */
    void PopulateStressData(
        std::size_t                               count,
        const std::shared_ptr<const std::size_t>& historyHead = {});

    /**
     * @brief Measure scrolling, resizing and input with the large model already installed.
     * @param output Stream for reproducible timing and realization statistics.
     * @return True when scroll limits, input and viewport-sized realization are correct.
     */
    [[nodiscard]] bool CheckPerformance(std::ostream& output);

    /**
     * @brief Exercise the large-list scenario through the normal native event loop.
     * @param app Application owning the native desktop loop.
     * @param window Native window receiving the frames.
     * @param host Attached host for the chat views and input events.
     * @param output Stream for timings, resource use and failed checks.
     * @param itemCount Number of logical entries in each list, at least 50,000.
     * @param nativeKeyboard Measure desktop keyboard dispatch at idle and during batch scrolling.
     * @param verifiedRenderer Required renderer when enforcing timing limits, or empty to report.
     * @param rolling True to append and expire records during the batch phases.
     * @return True after all scenarios submit frames and meet the enabled checks.
     */
    [[nodiscard]] bool CheckNativePerformance(
        Application&              app,
        Window&                   window,
        ElementHost&              host,
        std::ostream&             output,
        std::size_t               itemCount,
        bool                      nativeKeyboard,
        std::optional<RenderMode> verifiedRenderer,
        bool                      rolling);

private:

    /**
     * @brief Keep the resolved palette and initialize fictional conversation data.
     * @param assets Sample resource directory.
     * @param theme Loaded chat theme.
     */
    ChatDemo(std::filesystem::path assets, Theme theme);

    /**
     * @brief Expand a string ID for a dynamic chat label.
     * @param id Catalog key.
     * @param arguments Optional named template values.
     * @return Localized and expanded label text.
     */
    [[nodiscard]] std::string Translate(
        std::string_view                      id,
        const LocalizationManager::Arguments& arguments = {}) const;

    /**
     * @brief Dispatch semantic actions received from runtime rows and XML controls.
     * @param action Action name from the layout.
     */
    void OnAction(std::string_view action);

    /**
     * @brief Apply both the search query and unread filter to the virtualized sidebar.
     */
    void UpdateList();

    /**
     * @brief Select a local conversation, recording and restoring draft and scroll position.
     * @param index Index in the local conversation model.
     */
    void SelectConversation(std::size_t index);

    /**
     * @brief Refresh the open conversation title, avatar and information panel.
     */
    void UpdateHeader();

    /**
     * @brief Install the selected conversation as a variable-height virtual list.
     * @param historyHead Optional first logical record if the backing vector is a ring.
     */
    void UpdateHistory(const std::shared_ptr<const std::size_t>& historyHead = {});

    /**
     * @brief Load each image file at most once for reuse across virtual rows.
     * @param name Borrowed asset filename.
     * @return Shared image or null if the asset is missing.
     */
    [[nodiscard]] sk_sp<SkImage> GetRaster(std::string_view name) const;

    /**
     * @brief Choose a fictional portrait for a sample name.
     * @param name Sender or conversation title.
     * @return Shared asset, or null for a fallback monogram.
     */
    [[nodiscard]] sk_sp<SkImage> GetPortrait(std::string_view name) const;

    /**
     * @brief Append a nonempty local message and reset the composer.
     */
    void SendMessage();

    /**
     * @brief Assets used by the XML surface and inline message photos.
     */
    std::filesystem::path assets_;

    /**
     * @brief Theme shared by XML controls and programmatically generated rows.
     */
    Theme theme_;

    /**
     * @brief Owned conversation model for the duration of the demo.
     */
    std::vector<Conversation> conversations_;

    /**
     * @brief Sidebar mapping from current filtered row positions to the model.
     */
    std::vector<std::size_t> filtered_;

    /**
     * @brief Conversation currently shown in the main pane.
     */
    std::size_t selected_ = 0;

    /**
     * @brief Shows only conversations with unread messages while enabled.
     */
    bool unread_only_ = false;

    /**
     * @brief Whether the conversation information pane is expanded.
     */
    bool details_visible_ = false;

    /**
     * @brief Root of the XML surface.
     */
    std::shared_ptr<ElementGroup> root_;

    /**
     * @brief Virtualized conversation sidebar.
     */
    std::shared_ptr<ListView> list_;

    /**
     * @brief Live sidebar search field.
     */
    std::shared_ptr<TextField> search_;

    /**
     * @brief Message composer for the current conversation.
     */
    std::shared_ptr<TextField> composer_;

    /**
     * @brief Variable-height virtual list for the open conversation history.
     */
    std::shared_ptr<ListView> history_;

    /**
     * @brief Small shared image cache for assets referenced by recycled views.
     */
    mutable std::map<std::string, sk_sp<SkImage>, std::less<>> images_;
};

}

#endif
