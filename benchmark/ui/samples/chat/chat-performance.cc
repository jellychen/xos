/**
 * @file chat-performance.cc
 * @brief Exercises the desktop chat view with large synthetic datasets.
 */

#include "chat-demo.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <iomanip>
#include <iterator>
#include <ostream>

namespace XOS::UI::Sample {

/**
 * @brief Populate both existing virtual list models without materializing additional views.
 * @param count Requested logical rows in each list.
 * @param historyHead Optional first logical record of a ring-backed benchmark history.
 */
void ChatDemo::PopulateStressData(
    std::size_t                               count,
    const std::shared_ptr<const std::size_t>& historyHead) {
    if (count < conversations_.size()) {
        return;
    }
    conversations_.reserve(count);
    for (auto index = conversations_.size(); index < count; ++index) {
        Conversation conversation;
        conversation.title_   = "本地会话 " + std::to_string(index + 1);
        conversation.avatar_  = "会";
        conversation.color_   = "#D9DEFA";
        conversation.members_ = {"林舟", "夏禾"};
        conversation.unread_  = index % 7 == 0 ? 1 : 0;
        conversation.messages_.push_back({"夏禾", "夏", "#F4DBCC", "09:25", "收到，晚点见。"});
        conversations_.push_back(std::move(conversation));
    }

    auto& model = conversations_[selected_].messages_;
    if (count > model.size()) {
        std::vector<ChatMessage> messages;
        messages.reserve(count + 256);
        const auto preceding = count - model.size();
        for (std::size_t index = 0; index < preceding; ++index) {
            const bool sent = index % 3 == 0;
            messages.push_back(
                {sent ? "林舟" : "夏禾",
                 sent ? "舟" : "夏",
                 sent ? "#CBDDD5" : "#F4DBCC",
                 "09:20",
                 "行程记录 " + std::to_string(index + 1),
                 {},
                 sent});
            if (index % 17 == 0) {
                messages.back().photo_ = "coast.jpg";
            }
        }
        messages.insert(
            messages.end(),
            std::make_move_iterator(model.begin()),
            std::make_move_iterator(model.end()));
        model = std::move(messages);
    }
    UpdateList();
    UpdateHistory(historyHead);
    list_->ScrollTo(0);
    history_->ScrollToIndex(model.size());
}

/**
 * @brief Measure the UI layout and Skia raster pass with two fully populated lists.
 * @param output Diagnostic stream for model counts, active rows and timing.
 * @return True when the viewport stays bounded and both lists remain usable.
 */
bool ChatDemo::CheckPerformance(std::ostream& output) {
    using Clock           = Window::Clock;
    using Milliseconds    = std::chrono::duration<double, std::milli>;
    constexpr int kFrames = 300;
    constexpr int kScale  = 2;
    constexpr int kWidth  = 1200;
    constexpr int kHeight = 800;

    auto surface =
        SkSurfaces::Raster(SkImageInfo::MakeN32Premul(kWidth * kScale, kHeight * kScale));
    if (!surface) {
        return false;
    }
    auto& canvas = *surface->getCanvas();
    canvas.scale(kScale, kScale);
    const auto draw = [&](int width, int height) {
        root_->Layout(SkSize::Make(width, height));
        canvas.clear(SK_ColorWHITE);
        root_->Paint(canvas);
    };

    const auto historyCount = conversations_[selected_].messages_.size();
    draw(kWidth, kHeight);
    const auto historyEnd = history_->GetScrollOffset();
    list_->ScrollToIndex(conversations_.size() - 1);
    const auto listEnd = list_->GetScrollOffset();
    if (historyCount != conversations_.size() || listEnd <= 0 || historyEnd <= 0) {
        return false;
    }

    std::array<double, kFrames / 2> scrollSamples{};
    std::array<double, kFrames / 2> refreshSamples{};
    std::size_t                     maxConversations = 0;
    std::size_t                     maxMessages      = 0;
    std::size_t                     section          = 0;
    double                          historyTop       = 0;
    double                          listTop          = 0;
    for (int frameIndex = 0; frameIndex < kFrames; ++frameIndex) {
        const auto begin = Clock::now();
        if (frameIndex % 60 == 0) {
            const auto fraction = static_cast<double>(section++) / 5;
            historyTop          = fraction * historyEnd;
            listTop             = fraction * listEnd;
        }
        list_->ScrollTo(listTop);
        history_->ScrollTo(historyTop);
        const bool refresh = frameIndex % 2 != 0;
        if (refresh && (!list_->RefreshItems(0, filtered_.size()) ||
                        !history_->RefreshItems(0, historyCount))) {
            return false;
        }
        const bool compact = frameIndex % 120 >= 96;
        draw(compact ? 900 : kWidth, compact ? 610 : kHeight);
        auto& samples           = refresh ? refreshSamples : scrollSamples;
        samples[frameIndex / 2] = Milliseconds(Clock::now() - begin).count();

        maxConversations = std::max(maxConversations, list_->GetRealizedCount());
        maxMessages      = std::max(maxMessages, history_->GetRealizedCount());
        historyTop += 6;
        listTop += 5;
    }

    list_->ScrollTo(0);
    history_->ScrollTo(0);
    const bool atStart = list_->GetScrollOffset() == 0 && history_->GetScrollOffset() == 0;
    list_->ScrollToIndex(conversations_.size());
    history_->ScrollToIndex(historyCount);
    const bool atEnd = list_->GetScrollOffset() > 0 && history_->GetScrollOffset() > 0;

    const auto inputStart = Clock::now();
    const bool inputReady = composer_->SetText("压力验证发送成功。");
    SendMessage();
    draw(kWidth, kHeight);
    const auto inputTime = Milliseconds(Clock::now() - inputStart).count();

    const auto report = [&](std::string_view operation, auto& samples) {
        std::sort(samples.begin(), samples.end());
        output << samples.size() << ' ' << operation << " at scale " << kScale << " (ms)"
               << std::fixed << std::setprecision(2) << "  p50 " << samples[samples.size() / 2]
               << "  p95 " << samples[(samples.size() * 95 + 99) / 100 - 1] << "  max "
               << samples.back() << '\n';
    };
    output << "Conversations: " << conversations_.size() << "  Messages: " << historyCount << '\n'
           << "Peak realized rows: " << maxConversations << " + " << maxMessages << '\n';
    report("scroll and raster frames", scrollSamples);
    report("scroll, refresh realized rows and raster frames", refreshSamples);
    output << "Send and repaint (ms): " << inputTime << '\n';
    return atStart && atEnd && inputReady &&
           conversations_[selected_].messages_.size() == historyCount + 1 && maxConversations > 0 &&
           maxConversations <= 24 && maxMessages > 0 && maxMessages <= 24;
}

}
