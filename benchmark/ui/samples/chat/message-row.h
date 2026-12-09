/**
 * @file message-row.h
 * @brief Declares a reusable visual row for a message in the desktop chat sample.
 */

#ifndef NXR_UI_SAMPLES_CHAT_MESSAGE_ROW_H
#define NXR_UI_SAMPLES_CHAT_MESSAGE_ROW_H

#include "chat-message.h"
#include "chat-views.h"
#include "ui/view/controller/basic/image.h"

namespace XOS::UI::Sample {

/**
 * @brief Reuses a single Yoga subtree for incoming, outgoing and image messages.
 */
class MessageRow final : public ElementGroup {
public:

    /**
     * @brief Construct the reusable message bubble, metadata and image slots.
     * @param theme Active chat theme.
     */
    explicit MessageRow(const Theme& theme);

    /**
     * @brief Bind a model item and its shared raster assets.
     * @param message Message to display.
     * @param portrait Shared sender portrait, or null to use a monogram.
     * @param attachment Shared optional inline photo.
     */
    void Bind(const ChatMessage& message, sk_sp<SkImage> portrait, sk_sp<SkImage> attachment);

    /**
     * @brief Read the text currently shown by this recycled message row.
     * @return Borrowed body text until the row is rebound.
     */
    [[nodiscard]] std::string_view GetMessageText() const noexcept;

private:

    /**
     * @brief Sender monogram or backdrop behind the portrait.
     */
    std::shared_ptr<Label> monogram_;

    /**
     * @brief Optional sender portrait.
     */
    std::shared_ptr<ImageView> portrait_;

    /**
     * @brief Column that aligns bubble content to the sender's side.
     */
    std::shared_ptr<ElementGroup> content_;

    /**
     * @brief Sender and timestamp caption.
     */
    std::shared_ptr<Label> caption_;

    /**
     * @brief Optional inline photo displayed before the message body.
     */
    std::shared_ptr<ImageView> attachment_;

    /**
     * @brief Rounded background containing the body label.
     */
    std::shared_ptr<ElementGroup> bubble_;

    /**
     * @brief Main message text with wrapping.
     */
    std::shared_ptr<Label> text_;

    /**
     * @brief Main text color for an incoming message.
     */
    SkColor received_ink_;

    /**
     * @brief Text color on the brighter outgoing bubble.
     */
    SkColor sent_ink_;

    /**
     * @brief Incoming message bubble color.
     */
    SkColor received_;

    /**
     * @brief Outgoing message bubble color.
     */
    SkColor sent_;
};

}

#endif
