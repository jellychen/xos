/**
 * @file v.h
 * @brief Retain a single native assistant for the lifetime of each document.
 */

#ifndef APP_SR3D_COMPONENTS_MODULE_ASSISTANT_V_H
#define APP_SR3D_COMPONENTS_MODULE_ASSISTANT_V_H

#include "m.h"
#include "../base/base.h"
#include "app/sr3d/ai/session.h"
#include "components/ui/view/base/element-group.h"

#include <string>

namespace XOS::Sr3d::Detail {

struct State;

/**
 * @brief Present a shared transcript and composer in all three placements.
 */
class AssistantView final : public UI::ElementGroup {
public:

    /**
     * @brief Create a document-scoped panel and subscribe to its own event bus.
     * @param events Document event bus, borrowed weakly for asynchronous delivery.
     */
    explicit AssistantView(const std::shared_ptr<WindowEvents>& events);

    /**
     * @brief Refresh scene counts and reconcile layout, language and appearance.
     * @param size Native client dimensions in logical points.
     * @param canvas Visible viewport in client coordinates.
     * @param state Current scene statistics and navigation availability.
     */
    void Arrange(SkSize size, SkRect canvas, const State& state);

    /**
     * @brief Check visibility including the compact launcher.
     * @return True for any visible placement.
     */
    [[nodiscard]] bool Open() const noexcept {
        return model_.Open();
    }

    /**
     * @brief Compute additional space required after the inspector.
     * @param width Available client width in logical points.
     * @return Width including the gutter, zero outside the dock.
     */
    [[nodiscard]] float Reserved(float width) const noexcept {
        return model_.Reserved(width);
    }

private:

    using Mode = AssistantModel::Mode;

    /**
     * @brief Capture the text selection and scroll offset before replacing controls.
     */
    void Remember();

    /**
     * @brief Switch between the provider form and the conversation.
     * @param visible True to edit settings, false to return to the composer.
     */
    void ShowSettings(bool visible);

    /**
     * @brief Collect form values locally without serializing or logging credentials.
     */
    void ReadSettings();

    /**
     * @brief Validate edited fields and focus the first invalid control.
     */
    void ApplySettings();

    /**
     * @brief Reflect composing and in-flight states without replacing the text editor.
     */
    void UpdateButton();

    /**
     * @brief Attach a local image only if the initiating document and conversation still match.
     */
    void PickImage();

    /**
     * @brief Show the pending thumbnail or localized validation feedback.
     * @return Owned preview declaration with a remove action.
     */
    [[nodiscard]] Node Reference();

    /**
     * @brief Build connection fields and the optional permission for scene tools.
     * @return Owned settings form using a masked credential field.
     */
    [[nodiscard]] Node Settings();

    /**
     * @brief Expose the three supported local actions before the first message.
     * @return Owned list of local actions.
     */
    [[nodiscard]] Node Suggestions();

    /**
     * @brief Render one entry according to its trusted semantic role.
     * @param item Transcript entry borrowed during composition.
     * @return Owned layout description for one transcript item.
     */
    [[nodiscard]] Node Message(const Ai::Item& item);

    /**
     * @brief Refresh the visible conversation without revealing another thread.
     * @param id Stable identifier within this document.
     */
    void PresentThread(Ai::Id id);

    /**
     * @brief Send the active draft only after IME composition and configuration are complete.
     * @param local Explicit operation for a suggestion, or NONE for normal input.
     */
    void Submit(Ai::Tool local = Ai::Tool::NONE);

    /**
     * @brief Apply a presentation request while retaining the last expanded placement.
     * @param action Requested change of placement or visibility.
     */
    void Change(AssistantAction action);

    /**
     * @brief Update the absolute panel bounds only when the rectangle changes.
     */
    void Position();

    /**
     * @brief Rebuild the visible shell while retaining conversation state.
     */
    void Mount();

    /**
     * @brief Replace just the scrollable lane, keeping the draft and focus intact.
     * @param reveal Whether to scroll to the newly appended item.
     */
    void Feed(bool reveal);

    /**
     * @brief Save the current draft before opening a new conversation.
     */
    void StartChat();

    /**
     * @brief Restore a saved conversation and return focus to its composer.
     * @param id Stable identifier within this document.
     */
    void Recall(Ai::Id id);

    /**
     * @brief Move the floating panel without rebuilding its input field.
     * @param event Pointer sample in panel coordinates.
     * @return True if the gesture is consumed by the title bar.
     */
    bool Drag(const UI::PointerEvent& event);

    /**
     * @brief Build the title, drag surface and conversation controls.
     * @return Owned header declaration.
     */
    [[nodiscard]] Node Header();

    /**
     * @brief Build the draft field, attachment command and send or stop controls.
     * @return Owned composer declaration.
     */
    [[nodiscard]] Node Composer();

    /**
     * @brief Build the compact launcher with direct placement shortcuts.
     * @return Owned minimized panel declaration.
     */
    [[nodiscard]] Node Capsule();

    /**
     * @brief Present either the conversation picker or the active transcript.
     * @return Owned scroll contents.
     */
    [[nodiscard]] Node Messages();

    /**
     * @brief Post a presentation request after the current control callback.
     * @param action Requested change of placement or visibility.
     * @return Deferred callback with a weak document reference.
     */
    [[nodiscard]] Click Switch(AssistantAction action) const;

    /**
     * @brief Borrow the current view for control callbacks.
     * @return Weak reference that cannot keep a closed document alive.
     */
    [[nodiscard]] std::weak_ptr<AssistantView> Weak();

    /**
     * @brief Weak route to the owning document. Delivery ends when the document closes.
     */
    std::weak_ptr<WindowEvents> events_;

    /**
     * @brief Lifetime token for presentation requests from this tab.
     */
    Subscriber::Subscription actions_;

    /**
     * @brief Placement and last drag position independent of the conversation.
     */
    AssistantModel model_;

    /**
     * @brief Last native client size in logical points.
     */
    SkSize size_{};

    /**
     * @brief Usable viewport bounds in client coordinates.
     */
    SkRect canvas_{};

    /**
     * @brief Most recently applied panel rectangle, used to avoid redundant layout.
     */
    SkRect rect_{};

    /**
     * @brief Pointer offset from the floating header origin while dragging.
     */
    std::optional<SkPoint> grip_;

    /**
     * @brief Currently mounted panel or launcher, absent when closed.
     */
    std::shared_ptr<UI::Element> panel_;

    /**
     * @brief Message or settings scroll view replaced independently of the text editor.
     */
    std::shared_ptr<UI::Element> feed_;

    /**
     * @brief Conversation state retained across all presentation changes.
     */
    Ai::Session session_;

    /**
     * @brief Scoped transcript updates released before destroying the session.
     */
    Subscriber::Subscription changes_;

    /**
     * @brief Resource language used to compose the mounted controls.
     */
    std::string locale_;

    /**
     * @brief Whether the connection editor owns the message lane.
     */
    bool settings_{};

    /**
     * @brief Whether the conversation picker owns the message lane.
     */
    bool history_{};

    /**
     * @brief Palette variant used by the current layout tree.
     */
    bool light_{};

    /**
     * @brief Whether transitions are permitted by the app and operating system.
     */
    bool motion_{};

    /**
     * @brief Request recomposition after a change of presentation.
     */
    bool refresh_ = true;
};

}

#endif
