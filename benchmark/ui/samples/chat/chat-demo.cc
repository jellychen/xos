/**
 * @file chat-demo.cc
 * @brief Implements the portable desktop chat user interface.
 */

#include "chat-demo.h"

#include "chat-views.h"
#include "conversation-row.h"
#include "message-row.h"
#include "ui/builder/layout-builder.h"

#include "include/core/SkData.h"
#include "include/core/SkImage.h"

#include <algorithm>
#include <array>
#include <ctime>
#include <limits>
#include <stdexcept>
#include <utility>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Maximum requested scroll offset, clamped after the list receives its viewport.
 */
constexpr double kLatest = std::numeric_limits<double>::max();

/**
 * @brief Choose the premeasured or sample height of one history row.
 * @param message Local history item.
 * @return Row extent including caption and spacing, in logical pixels.
 */
float GetMessageHeight(const ChatMessage& message) {
    return message.height_ > 0         ? message.height_
           : !message.photo_.empty()   ? 195.f
           : message.text_.size() > 85 ? 105.f
           : message.text_.size() > 42 ? 82.f
                                       : 65.f;
}

/**
 * @brief Retrieve a typed view required by the XML sample.
 * @tparam T Expected view type.
 * @param root Root group of the sample.
 * @param id Required layout identifier.
 * @return Owned named view.
 * @throws std::logic_error When the view is missing or invalid.
 */
template <class T>
std::shared_ptr<T> Find(const ElementGroup& root, std::string_view id) {
    if (auto view = std::dynamic_pointer_cast<T>(root.FindViewById(id))) {
        return view;
    }
    throw std::logic_error("Missing chat view: " + std::string(id));
}

/**
 * @brief Detach the existing runtime rows while preserving the content container.
 * @param group Group of dynamically created children.
 */
void ClearChildren(ElementGroup& group) {
    while (!group.GetChildren().empty()) {
        if (!group.RemoveChild(*group.GetChildren().back())) {
            break;
        }
    }
}

/**
 * @brief Return the current local time for a newly sent message.
 * @return UTF-8 time label.
 */
std::string MessageTime() {
    const auto          now   = std::time(nullptr);
    const auto*         local = std::localtime(&now);
    std::array<char, 6> output{};
    if (local && std::strftime(output.data(), output.size(), "%H:%M", local)) {
        return output.data();
    }
    return "刚刚";
}

}

/**
 * @brief Build a themed XML tree and connect view listeners to a weak controller.
 * @param assets Path to the assets used by the sample.
 * @param error Output diagnostic if creation fails.
 * @param locale Preferred startup UI language.
 * @return Owned initialized sample controller, or null.
 */
std::shared_ptr<ChatDemo>
ChatDemo::Create(const std::filesystem::path& assets, std::string& error, std::string_view locale) {
    auto theme = LoadThemeFile(assets / "theme.xml", error);
    if (!theme) {
        return {};
    }
    const std::array files{
        assets / "strings/zh.xml", assets / "strings/en.xml", assets / "strings/ar.xml"};
    if (!LocalizationManager::GetInstance().LoadFiles(files, locale, "zh-CN", error)) {
        return {};
    }
    auto demo = std::shared_ptr<ChatDemo>(new ChatDemo(assets, std::move(*theme)));
    const std::weak_ptr<ChatDemo> weak = demo;
    LayoutOptions                 options;
    options.theme_    = &demo->theme_;
    options.on_event_ = [weak](std::string_view action, ViewEvent&) {
        if (const auto chat = weak.lock()) {
            chat->OnAction(action);
        }
    };
    demo->root_ = std::dynamic_pointer_cast<ElementGroup>(
        BuildLayoutFile(assets / "layout.xml", options, error));
    if (!demo->root_) {
        return {};
    }
    const auto& root = *demo->root_;
    demo->list_      = Find<ListView>(root, "conversations");
    demo->search_    = Find<TextField>(root, "search");
    demo->composer_  = Find<TextField>(root, "composer");
    demo->history_   = Find<ListView>(root, "history");
    demo->list_->SetAttribute("accessibility-label", demo->Translate("conversations"));
    demo->list_->SetAccessibleRows(
        [weak](std::size_t row) -> std::string {
            if (const auto chat = weak.lock(); chat && row < chat->filtered_.size()) {
                return chat->conversations_[chat->filtered_[row]].title_;
            }
            return {};
        },
        [weak](std::size_t row) {
            if (const auto chat = weak.lock(); chat && row < chat->filtered_.size()) {
                chat->SelectConversation(chat->filtered_[row]);
            }
        });
    demo->history_->SetAttribute("accessibility-label", demo->Translate("messages"));
    demo->history_->SetAccessibleRows([weak](std::size_t row) -> std::string {
        if (const auto chat = weak.lock(); chat && chat->selected_ < chat->conversations_.size()) {
            const auto& messages = chat->conversations_[chat->selected_].messages_;
            if (row < messages.size()) {
                return messages[row].sender_ + " · " + messages[row].text_;
            }
        }
        return {};
    });
    Find<ImageView>(root, "account-photo")->SetImage(demo->GetPortrait("林舟"));
    demo->search_->SetOnTextChanged([weak](TextField&) {
        if (const auto chat = weak.lock()) {
            chat->UpdateList();
        }
    });
    demo->UpdateHeader();
    demo->UpdateHistory();
    demo->history_->ScrollTo(kLatest);
    demo->UpdateList();
    return demo;
}

/**
 * @brief Initialize the retained application data and palette.
 * @param assets Local XML and art directory.
 * @param theme Loaded chat palette.
 */
ChatDemo::ChatDemo(std::filesystem::path assets, Theme theme)
    : assets_(std::move(assets)),
      theme_(std::move(theme)),
      conversations_(CreateConversations()) {
}

/**
 * @brief Format the application title for the native window.
 * @return Localized application name.
 */
std::string ChatDemo::GetTitle() const {
    return Translate("app");
}

/**
 * @brief Resolve a localizable sample caption and substitute its values.
 * @param id Catalog key.
 * @param arguments Named replacement values.
 * @return Owned text for the widget.
 */
std::string ChatDemo::Translate(
    std::string_view id, const LocalizationManager::Arguments& arguments) const {
    auto text = LocalizationManager::GetInstance().Format(id, arguments);
    if (!text) {
        throw std::logic_error("Missing text or template argument: " + std::string(id));
    }
    return std::move(*text);
}

/**
 * @brief Return the sample's fully bound XML root.
 * @return Retained view group.
 */
std::shared_ptr<ElementGroup> ChatDemo::GetRoot() const noexcept {
    return root_;
}

/**
 * @brief Route the small set of controls exposed by the sample.
 * @param action Action emitted by an XML event binding.
 */
void ChatDemo::OnAction(std::string_view action) {
    if (action == "send") {
        SendMessage();
    } else if (action == "details") {
        details_visible_ = !details_visible_;
        Find<ElementGroup>(*root_, "details")->SetVisible(details_visible_);
        Find<Button>(*root_, "details-button")
            ->SetText(Translate(details_visible_ ? "hide_details" : "details"));
    } else if (action == "all" || action == "unread") {
        unread_only_ = action == "unread";
        UpdateList();
    }
}

/**
 * @brief Filter by label or last message and bind only the visible positions.
 */
void ChatDemo::UpdateList() {
    filtered_.clear();
    const auto query = search_->GetText();
    for (std::size_t index = 0; index < conversations_.size(); ++index) {
        const auto& conversation = conversations_[index];
        const bool  match = query.empty() || conversation.title_.find(query) != std::string::npos ||
                           (!conversation.messages_.empty() &&
                            conversation.messages_.back().text_.find(query) != std::string::npos);
        if (match && (!unread_only_ || conversation.unread_ != 0)) {
            filtered_.push_back(index);
        }
    }
    auto       all       = Find<Button>(*root_, "all-filter");
    auto       unread    = Find<Button>(*root_, "unread-filter");
    const auto highlight = theme_.Resolve("@color/selected").value();
    const auto quiet     = theme_.Resolve("@color/rail").value();
    SetProperties(
        *all,
        {
            {"button-color", unread_only_ ? quiet : highlight}
    });
    SetProperties(
        *unread,
        {
            {"button-color", unread_only_ ? highlight : quiet}
    });
    Find<Label>(*root_, "empty")->SetVisible(filtered_.empty());
    list_->SetVisible(!filtered_.empty());
    Find<Label>(*root_, "thread-count")
        ->SetText(Translate(
            "thread_count",
            {
                {"count", static_cast<std::int64_t>(filtered_.size())}
    }));
    const auto weak  = weak_from_this();
    const bool bound = list_->SetItems(
        filtered_.size(),
        [weak]() -> std::shared_ptr<Element> {
            const auto chat = weak.lock();
            return chat ? std::make_shared<ConversationRow>(chat->theme_) : nullptr;
        },
        [weak](Element& view, std::size_t index) {
            if (const auto chat = weak.lock(); chat && index < chat->filtered_.size()) {
                const auto position = chat->filtered_[index];
                static_cast<ConversationRow&>(view).Bind(
                    chat->conversations_[position],
                    chat->GetPortrait(chat->conversations_[position].title_),
                    chat->selected_ == position,
                    [weak, position] {
                        if (const auto controller = weak.lock()) {
                            controller->SelectConversation(position);
                        }
                    });
            }
        });
    if (!bound) {
        throw std::logic_error("Could not bind the conversation list");
    }
}

/**
 * @brief Restore a different conversation without reconstructing the XML window.
 * @param index Conversation index in the unfiltered model.
 */
void ChatDemo::SelectConversation(std::size_t index) {
    if (index == selected_ || index >= conversations_.size()) {
        return;
    }
    auto& previous   = conversations_[selected_];
    previous.draft_  = composer_->GetText();
    previous.scroll_ = history_->GetScrollOffset();
    selected_        = index;
    auto& current    = conversations_[selected_];
    current.unread_  = 0;
    static_cast<void>(composer_->SetText(current.draft_));
    UpdateHeader();
    UpdateHistory();
    history_->ScrollTo(current.scroll_.value_or(kLatest));
    UpdateList();
}

/**
 * @brief Update conversation identity and build the optional member list.
 */
void ChatDemo::UpdateHeader() {
    const auto& conversation = conversations_[selected_];
    Find<Label>(*root_, "thread-title")->SetText(conversation.title_);
    const auto summary =
        conversation.members_.size() > 2
            ? Translate(
                  "group",
                  {
                      {"count", static_cast<std::int64_t>(conversation.members_.size())}
    })
            : Translate("direct");
    Find<Label>(*root_, "thread-subtitle")->SetText(summary);
    Find<Label>(*root_, "details-summary")->SetText(summary);
    auto avatar = Find<Label>(*root_, "thread-avatar");
    avatar->SetText(conversation.avatar_);
    SetProperties(
        *avatar,
        {
            {"background", conversation.color_}
    });
    auto members = Find<ElementGroup>(*root_, "members");
    ClearChildren(*members);
    for (const auto& name : conversation.members_) {
        auto row = MakeLabel(
            name,
            {
                {"font-size", "14"},
                {   "height", "25"}
        });
        row->SetTextColor(GetColor(theme_, "@color/ink"));
        members->AddChild(std::move(row));
    }
}

/**
 * @brief Publish a variable-height message model without instantiating offscreen rows.
 */
void ChatDemo::UpdateHistory() {
    const auto         index    = selected_;
    const auto&        messages = conversations_[index].messages_;
    std::vector<float> heights;
    heights.reserve(messages.size());
    for (const auto& message : messages) {
        heights.push_back(GetMessageHeight(message));
    }
    const auto weak = weak_from_this();
    if (!history_->SetSizedItems(
            heights,
            [weak]() -> std::shared_ptr<Element> {
                if (const auto chat = weak.lock()) {
                    return std::make_shared<MessageRow>(chat->theme_);
                }
                return {};
            },
            [weak, index](Element& view, std::size_t row) {
                if (const auto chat = weak.lock()) {
                    const auto& message = chat->conversations_[index].messages_[row];
                    static_cast<MessageRow&>(view).Bind(
                        message,
                        chat->GetPortrait(message.sender_),
                        message.photo_.empty() ? nullptr : chat->GetRaster(message.photo_));
                }
            })) {
        throw std::logic_error("Could not bind the message history");
    }
}

/**
 * @brief Reuse small immutable assets across all realizations of a virtual row.
 * @param name Resource filename relative to the sample.
 * @return Shared image, or null when the file could not be read.
 */
sk_sp<SkImage> ChatDemo::GetRaster(std::string_view name) const {
    if (const auto image = images_.find(name); image != images_.end()) {
        return image->second;
    }
    const auto path  = (assets_ / name).u8string();
    auto       data  = SkData::MakeFromFileName(reinterpret_cast<const char*>(path.c_str()));
    auto       image = data ? SkImages::DeferredFromEncodedData(std::move(data)) : nullptr;
    images_.emplace(name, image);
    return image;
}

/**
 * @brief Resolve a fictional participant to the sample's portrait set.
 * @param name Display name of the participant.
 * @return Shared portrait, or null for the fallback monogram.
 */
sk_sp<SkImage> ChatDemo::GetPortrait(std::string_view name) const {
    if (name == "林舟") {
        return GetRaster("avatar-zhou.jpg");
    }
    if (name == "夏禾") {
        return GetRaster("avatar-xia.jpg");
    }
    if (name == "陈一诺") {
        return GetRaster("avatar-nuo.jpg");
    }
    if (name == "顾川" || name == "许知远") {
        return GetRaster("avatar-gu.jpg");
    }
    return {};
}

/**
 * @brief Commit the current draft to the local transcript and reveal the latest message.
 */
void ChatDemo::SendMessage() {
    auto       text  = composer_->GetText();
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string::npos) {
        static_cast<void>(composer_->RequestFocus());
        return;
    }
    auto& conversation = conversations_[selected_];
    conversation.messages_.push_back(
        {"林舟", "舟", "#CBDDD5", MessageTime(), std::move(text), {}, true});
    auto& message = conversation.messages_.back();
    if (message.text_.size() > 42) {
        auto probe = MakeLabel(
            message.text_,
            {
                {     "wrap", "true"},
                {"font-size",   "14"}
        });
        probe->Layout(SkSize::Make(178, YGUndefined));
        message.height_ = std::max(65.f, probe->GetBounds().height() + 44);
    }
    if (!history_->AppendSizedItem(GetMessageHeight(message))) {
        UpdateHistory();
    }
    static_cast<void>(composer_->SetText({}));
    static_cast<void>(composer_->RequestFocus());
    history_->ScrollTo(kLatest);
    const auto position = std::lower_bound(filtered_.begin(), filtered_.end(), selected_);
    if (!search_->GetText().empty() ||
        (position != filtered_.end() && *position == selected_ &&
         !list_->RefreshItem(static_cast<std::size_t>(position - filtered_.begin())))) {
        UpdateList();
    }
}

/**
 * @brief Verify that demo actions update the visible views and retain drafts across selection.
 * @return True when the expected interaction state was observed.
 */
bool ChatDemo::CheckInteractions() {
    if (!search_->SetText("徒步")) {
        return false;
    }
    UpdateList();
    if (filtered_.size() != 1 || filtered_.front() != 0 || !search_->SetText({}) ||
        !composer_->SetText("未发送草稿")) {
        return false;
    }
    SelectConversation(1);
    if (conversations_[1].unread_ != 0 || !composer_->GetText().empty()) {
        return false;
    }
    SelectConversation(0);
    if (composer_->GetText() != "未发送草稿" || !composer_->SetText("测试消息")) {
        return false;
    }
    const auto before = conversations_[0].messages_.size();
    SendMessage();
    OnAction("details");
    return conversations_[0].messages_.size() == before + 1 &&
           conversations_[0].messages_.back().text_ == "测试消息" && composer_->GetText().empty() &&
           Find<ElementGroup>(*root_, "details")->IsVisible();
}

}
