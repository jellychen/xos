/**
 * @file conversation-row.h
 * @brief Declares a reusable, keyboard-accessible conversation list row.
 */

#ifndef NXR_UI_SAMPLES_CHAT_CONVERSATION_ROW_H
#define NXR_UI_SAMPLES_CHAT_CONVERSATION_ROW_H

#include "chat-views.h"
#include "conversation.h"
#include "ui/view/controller/basic/image.h"

namespace XOS::UI::Sample {

/**
 * @brief Presents one recycled conversation row and supports pointer and keyboard activation.
 */
class ConversationRow final : public ElementGroup {
public:

    /**
     * @brief Create a row using the same palette as the static XML layout.
     * @param theme Loaded palette.
     */
    explicit ConversationRow(const Theme& theme);

    /**
     * @brief Replace row contents, selection and activation when the ListView reuses it.
     * @param conversation Model data to present.
     * @param portrait Shared contact photo, or null for the letter avatar.
     * @param selected True when this conversation is open.
     * @param activate Callback for pointer or keyboard activation.
     */
    void Bind(
        const Conversation&   conversation,
        sk_sp<SkImage>        portrait,
        bool                  selected,
        std::function<void()> activate);

private:

    /**
     * @brief Capture a press on the row and activate only when released inside it.
     * @param event Local pointer event.
     * @return True when handled.
     */
    bool OnPointer(const PointerEvent& event) override;

    /**
     * @brief Include conversation rows in keyboard focus traversal.
     * @return True for a bound conversation.
     */
    [[nodiscard]] bool AcceptsFocus() const noexcept override;

    /**
     * @brief Refresh the outline when keyboard focus changes.
     * @param focused New focus state.
     */
    void OnFocusChanged(bool focused) override;

    /**
     * @brief Open the conversation on Enter or Space.
     * @param event Keyboard or input-method event.
     * @return True when activated.
     */
    bool OnTextInput(const TextInputEvent& event) override;

    /**
     * @brief Invoke a copy of the action so rebuilding rows is safe during activation.
     */
    void Activate();

    /**
     * @brief Repaint the press or selection surface.
     */
    void UpdateFill();

    /**
     * @brief Conversation avatar label.
     */
    std::shared_ptr<Label> avatar_;

    /**
     * @brief Reused portrait view for contacts with a local photograph.
     */
    std::shared_ptr<ImageView> portrait_;

    /**
     * @brief Conversation title label.
     */
    std::shared_ptr<Label> title_;

    /**
     * @brief One-line snippet of the most recent message.
     */
    std::shared_ptr<Label> snippet_;

    /**
     * @brief Time stamp of the latest message.
     */
    std::shared_ptr<Label> time_;

    /**
     * @brief Unread count badge.
     */
    std::shared_ptr<Label> unread_;

    /**
     * @brief Action installed for the model currently bound to the row.
     */
    std::function<void()> activate_;

    /**
     * @brief Palette color for the current conversation.
     */
    SkColor selected_color_;

    /**
     * @brief Palette color for a pressed row or keyboard focus outline.
     */
    SkColor accent_;

    /**
     * @brief True if the row belongs to the open conversation.
     */
    bool selected_ = false;

    /**
     * @brief True while the row owns a primary pointer gesture.
     */
    bool pressed_ = false;
};

}

#endif
