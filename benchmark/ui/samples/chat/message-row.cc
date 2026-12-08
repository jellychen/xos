/**
 * @file message-row.cc
 * @brief Binds one message to viewport-recycled Skia controls.
 */

#include "message-row.h"

#include "include/core/SkImage.h"

#include <utility>

namespace XOS::UI::Sample {

/**
 * @brief Allocate a reusable row for both sender sides and optional images.
 * @param theme Active chat theme.
 */
MessageRow::MessageRow(const Theme& theme)
    : monogram_(MakeLabel(
          "",
          {
              {        "width",     "36"},
              {       "height",     "36"},
              {   "text-align", "center"},
              {"corner-radius",     "11"},
              {    "font-size",     "14"},
              {  "font-weight",    "700"}
})),
      portrait_(std::make_shared<ImageView>()),
      content_(MakeGroup(
          {{"gap", "5"}, {"max-width", "82%"}, {"min-width", "0"}, {"flex-shrink", "1"}})),
      caption_(MakeLabel("", {{"font-size", "11"}, {"height", "15"}})),
      attachment_(std::make_shared<ImageView>()),
      bubble_(MakeGroup(
          {{"max-width", "100%"},
           {"padding-horizontal", "13"},
           {"padding-vertical", "8"},
           {"corner-radius", "12"}})),
      text_(MakeLabel("", {{"font-size", "14"}, {"wrap", "true"}, {"max-width", "430"}})),
      received_ink_(GetColor(theme, "@color/ink")),
      sent_ink_(GetColor(theme, "@color/sent-ink")),
      received_(GetColor(theme, "@color/received")),
      sent_(GetColor(theme, "@color/sent")) {
    content_->SetTileCaching(true);
    SetProperties(
        *this,
        {
            {       "align-items", "start"},
            {"padding-horizontal",    "20"},
            {       "padding-top",     "5"},
            {               "gap",    "11"}
    });
    SetProperties(
        *portrait_,
        {
            {          "width",   "36"},
            {         "height",   "36"},
            {  "corner-radius",   "11"},
            {"clip-to-outline", "true"}
    });
    SetProperties(
        *attachment_,
        {
            {          "width",  "290"},
            {      "max-width", "100%"},
            {         "height",  "108"},
            {  "corner-radius",    "9"},
            {"clip-to-outline", "true"}
    });
    monogram_->SetTextColor(GetColor(theme, "@color/avatar-ink"));
    caption_->SetTextColor(GetColor(theme, "@color/muted"));
    bubble_->AddChild(text_);
    content_->AddChild(caption_);
    content_->AddChild(attachment_);
    content_->AddChild(bubble_);
    AddChild(monogram_);
    AddChild(portrait_);
    AddChild(content_);
}

/**
 * @brief Update an acquired row's geometry, text and shared images.
 * @param message Current model item.
 * @param portrait Shared sender portrait, or null for a monogram.
 * @param attachment Shared inline raster, or null for a text-only message.
 */
void MessageRow::Bind(
    const ChatMessage& message,
    sk_sp<SkImage>     portrait,
    sk_sp<SkImage>     attachment) {
    SetProperties(
        *this,
        {
            {"flex-direction", message.outgoing_ ? "row-reverse" : "row"}
    });
    SetProperties(
        *content_,
        {
            {"align-items", message.outgoing_ ? "end" : "start"}
    });
    monogram_->SetVisible(!portrait);
    monogram_->SetText(message.avatar_);
    SetProperties(
        *monogram_,
        {
            {"background", message.color_}
    });
    portrait_->SetVisible(static_cast<bool>(portrait));
    portrait_->SetImage(std::move(portrait));
    attachment_->SetVisible(static_cast<bool>(attachment));
    attachment_->SetImage(std::move(attachment));
    caption_->SetText(
        message.outgoing_ ? message.time_ : message.sender_ + "  ·  " + message.time_);
    bubble_->SetBackground(message.outgoing_ ? sent_ : received_);
    text_->SetTextColor(message.outgoing_ ? sent_ink_ : received_ink_);
    text_->SetText(message.text_);
}

/**
 * @brief Read the body text from the recycled row's current binding.
 * @return Borrowed UTF-8 text.
 */
std::string_view MessageRow::GetMessageText() const noexcept {
    return text_->GetText();
}

}
