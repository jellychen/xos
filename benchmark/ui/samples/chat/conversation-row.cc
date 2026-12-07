/**
 * @file conversation-row.cc
 * @brief Implements the chat sidebar's recycled conversation rows.
 */

#include "conversation-row.h"

#include "ui/platform/unicode.h"

#include "include/core/SkImage.h"

#include <utility>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Bound the teaser to the left panel without cutting a UTF-16 surrogate pair.
 * @param text Full UTF-8 message body.
 * @return Short teaser with an ellipsis when content was cut.
 */
std::string PreviewText(std::string_view text) {
    const auto            value     = Detail::ToUtf16(text);
    constexpr std::size_t kMaxUnits = 13;
    if (value.size() <= kMaxUnits) {
        return std::string(text);
    }
    auto cut = kMaxUnits;
    if (value[cut - 1] >= 0xd800 && value[cut - 1] <= 0xdbff) {
        --cut;
    }
    return Detail::ToUtf8(std::u16string_view(value).substr(0, cut)) + "…";
}

}

/**
 * @brief Construct the row's Yoga hierarchy once and retain cells for reuse.
 * @param theme Active sample palette.
 */
ConversationRow::ConversationRow(const Theme& theme)
    : avatar_(MakeLabel(
          "",
          {
              {        "width",     "39"},
              {       "height",     "39"},
              {   "text-align", "center"},
              {"corner-radius",      "9"},
              {    "font-size",     "16"},
              {  "font-weight",    "700"}
})),
      portrait_(std::make_shared<ImageView>()),
      title_(MakeLabel("", {{"font-size", "14"}, {"font-weight", "650"}, {"height", "20"}})),
      snippet_(MakeLabel("", {{"font-size", "12"}, {"height", "18"}})),
      time_(MakeLabel("", {{"font-size", "11"}, {"text-align", "right"}, {"height", "17"}})),
      unread_(MakeLabel(
          "",
          {{"font-size", "11"},
           {"font-weight", "650"},
           {"text-align", "center"},
           {"width", "19"},
           {"height", "19"},
           {"corner-radius", "10"}})),
      selected_color_(GetColor(theme, "@color/selected")),
      accent_(GetColor(theme, "@color/accent")) {
    SetCursor(Cursor{.shape_ = CursorKind::POINTER});
    const auto ink   = GetColor(theme, "@color/ink");
    const auto muted = GetColor(theme, "@color/muted");
    avatar_->SetTextColor(GetColor(theme, "@color/avatar-ink"));
    title_->SetTextColor(ink);
    snippet_->SetTextColor(muted);
    time_->SetTextColor(muted);
    unread_->SetTextColor(GetColor(theme, "@color/sent-ink"));
    unread_->SetBackground(accent_);
    SetProperties(
        *this,
        {
            {    "flex-direction",    "row"},
            {               "gap",     "10"},
            {       "align-items", "center"},
            {"padding-horizontal",     "12"},
            {     "corner-radius",     "10"}
    });
    auto copy = MakeGroup({
        {"flex-grow", "1"},
        {"min-width", "0"},
        {      "gap", "2"}
    });
    copy->AddChild(title_);
    copy->AddChild(snippet_);
    auto metadata = MakeGroup({
        {          "width",            "42"},
        {         "height",            "40"},
        {    "align-items",           "end"},
        {"justify-content", "space-between"}
    });
    metadata->AddChild(time_);
    metadata->AddChild(unread_);
    SetProperties(
        *portrait_,
        {
            {          "width",   "39"},
            {         "height",   "39"},
            {  "corner-radius",    "9"},
            {"clip-to-outline", "true"}
    });
    AddChild(avatar_);
    AddChild(portrait_);
    AddChild(std::move(copy));
    AddChild(std::move(metadata));
}

/**
 * @brief Update the avatar, title, metadata and action for the current list item.
 * @param conversation Borrowed model used during binding.
 * @param portrait Optional shared contact image.
 * @param selected Whether this conversation is open.
 * @param activate Action for opening the bound conversation.
 */
void ConversationRow::Bind(
    const Conversation&   conversation,
    sk_sp<SkImage>        portrait,
    bool                  selected,
    std::function<void()> activate) {
    selected_ = selected;
    pressed_  = false;
    activate_ = std::move(activate);
    portrait_->SetVisible(static_cast<bool>(portrait));
    avatar_->SetVisible(!portrait);
    portrait_->SetImage(std::move(portrait));
    avatar_->SetText(conversation.avatar_);
    SetProperties(
        *avatar_,
        {
            {"background", conversation.color_}
    });
    title_->SetText(conversation.title_);
    if (!conversation.messages_.empty()) {
        const auto& latest = conversation.messages_.back();
        time_->SetText(latest.time_);
        snippet_->SetText(PreviewText(latest.text_));
    } else {
        time_->SetText({});
        snippet_->SetText("还没有消息");
    }
    unread_->SetVisible(conversation.unread_ > 0);
    unread_->SetText(std::to_string(conversation.unread_));
    UpdateFill();
}

/**
 * @brief Press, cancel or activate the currently bound conversation.
 * @param event Pointer event in row coordinates.
 * @return True while handling a primary gesture.
 */
bool ConversationRow::OnPointer(const PointerEvent& event) {
    if (event.type_ == PointerEvent::Type::DOWN) {
        pressed_ = true;
        UpdateFill();
        return true;
    }
    if (event.type_ == PointerEvent::Type::UP || event.type_ == PointerEvent::Type::CANCEL) {
        const bool wasPressed = std::exchange(pressed_, false);
        UpdateFill();
        if (wasPressed && event.type_ == PointerEvent::Type::UP &&
            ContainsLocalPoint(SkPoint::Make(event.x_, event.y_))) {
            Activate();
        }
        return wasPressed;
    }
    return event.type_ == PointerEvent::Type::MOVE && pressed_;
}

/**
 * @brief Participate in keyboard navigation when an activation action exists.
 * @return True for a bound row.
 */
bool ConversationRow::AcceptsFocus() const noexcept {
    return static_cast<bool>(activate_);
}

/**
 * @brief Draw an inset focus outline using the shared Element appearance API.
 * @param focused True while keyboard focus belongs to the row.
 */
void ConversationRow::OnFocusChanged(bool focused) {
    static_cast<void>(SetBorder(1, focused ? accent_ : SK_ColorTRANSPARENT));
}

/**
 * @brief Activate the current row from the keyboard as well as the pointer.
 * @param event Portable key command.
 * @return True for the activation command.
 */
bool ConversationRow::OnTextInput(const TextInputEvent& event) {
    if (event.type_ == TextInputEvent::Type::COMMAND &&
        (event.command_ == TextCommand::ENTER || event.command_ == TextCommand::ACTIVATE)) {
        Activate();
        return true;
    }
    return false;
}

/**
 * @brief Retain the action across updates that may remove or recycle this row.
 */
void ConversationRow::Activate() {
    if (auto action = activate_) {
        action();
    }
}

/**
 * @brief Repaint the row after its press or selected state changes.
 */
void ConversationRow::UpdateFill() {
    SetBackground(
        pressed_    ? SkColorSetA(accent_, 42)
        : selected_ ? selected_color_
                    : SK_ColorTRANSPARENT);
}

}
