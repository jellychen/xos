/**
 * @file workspace.cc
 * @brief Edits workspace version retention and backup behavior.
 */

#include "controls.h"
#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../dialog/fields.h"
#include "../../biz/history/retention.h"
#include <components/ui/i18n/localization-manager.h>
#include "../../biz/settings/files.h"
#include <charconv>
#include <limits>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Parse an entire positive decimal limit, rejecting partial and overflowing input.
 * @param text Current editor value.
 * @return Valid limit or zero.
 */
std::int64_t ReadLimit(std::string_view text) {
    std::int64_t value  = 0;
    const auto   end    = text.data() + text.size();
    const auto   result = std::from_chars(text.data(), end, value);
    return result.ec == std::errc{} && result.ptr == end && value > 0 ? value : 0;
}

/**
 * @brief Require explicit confirmation for the exact number of versions to be removed.
 * @param desktop Session owner.
 * @param delta Initial adjustment from the current persisted limit.
 */
void EditLimit(Desktop& desktop, int delta) {
    const auto name  = desktop.selected_;
    const auto scope = desktop.disk_->Scope(name);
    auto       plan  = std::make_shared<RetentionPlan>();
    const auto status =
        desktop.disk_->Use(name, [&](Workspace& space) { return InspectRetention(space, *plan); });
    if (status != Status::SUCCESS || scope.empty()) {
        desktop.Refresh(status == Status::SUCCESS ? Text("error") : Explain(status));
        return;
    }
    const auto limit = plan->limit_;
    if ((delta < 0 && limit <= 1) ||
        (delta > 0 && limit == std::numeric_limits<std::int64_t>::max())) {
        desktop.Refresh();
        return;
    }
    auto       form    = Form(Text("retentionLabel"));
    const auto total   = std::to_string(plan->versions_.size());
    const auto maximum = std::to_string(limit);
    const auto saved   = UI::LocalizationManager::GetInstance()
                             .Format(
                                 "retainedCount",
                                 {
                                     {"count",   total},
                                     {"limit", maximum}
    })
                             .value_or(total + " / " + maximum);
    Subject(*form, "icons/History.svg", name, saved);
    auto field = LabeledField(*form, "retention");
    auto input = Input(*field, Text("retention"), std::to_string(limit + delta));
    input->SetAttribute("id", "dialog-single-line");
    input->SetSelection(0, std::numeric_limits<std::size_t>::max());

    auto feedback = Box(*form, 0);
    Style(
        *feedback,
        {
            {            "height",     "46"},
            {"padding-horizontal",     "12"},
            {   "justify-content", "center"},
            {     "corner-radius",     "10"}
    });
    auto acknowledgement = Option(*feedback, "pruneConfirm", false);
    auto hint            = Paragraph(*feedback, Text("retainHint"));
    hint->SetAttribute("id", "limit-hint");
    auto submit = Present(
        desktop,
        form,
        Text("retentionLabel"),
        Text("apply"),
        [&desktop, name, scope, input, plan, acknowledgement] {
            const auto value = ReadLimit(input->GetText());
            if (!value || input->HasMarkedText()) {
                return Text("numberInvalid");
            }
            if (!desktop.disk_ || !desktop.disk_->Online() || desktop.selected_ != name ||
                desktop.disk_->Scope(name) != scope) {
                return Text("limitConflict");
            }
            const auto result = desktop.disk_->Use(name, [&](Workspace& space) {
                return ApplyRetention(space, *plan, value, acknowledgement->IsChecked());
            });
            if (result == Status::CONFLICT) {
                return Text("limitConflict");
            }
            if (result == Status::SUCCESS && plan->Excess(value)) {
                desktop.revision_ = 0;
                desktop.version_  = 0;
            }
            return Complete(desktop, result);
        });
    if (!submit) {
        return;
    }
    auto update = [feedback, acknowledgement, hint, plan, weak = std::weak_ptr(submit)](
                      UI::TextField& field) {
        const auto value  = ReadLimit(field.GetText());
        const auto excess = plan->Excess(value);
        acknowledgement->SetChecked(false);
        acknowledgement->SetVisible(excess > 0);
        acknowledgement->SetAttribute("height", excess ? "24" : "0");
        acknowledgement->SetAttribute("min-height", excess ? "24" : "0");
        hint->SetVisible(!excess);
        hint->EditLayout([excess](YGNodeRef node) {
            YGNodeStyleSetDisplay(node, excess ? YGDisplayNone : YGDisplayFlex);
        });
        if (excess) {
            const auto count   = std::to_string(excess);
            const auto message = UI::LocalizationManager::GetInstance()
                                     .Format(
                                         excess == 1 ? "pruneOne" : "pruneMany",
                                         {
                                             {"count", count}
            })
                                     .value_or(Text("pruneConfirm") + " " + count);
            acknowledgement->SetText(message);
            acknowledgement->SetTextColor(0xffffb9b9);
            acknowledgement->SetAttribute("accessibility-label", message);
        } else {
            hint->SetText(Text(value ? "retainHint" : "numberInvalid"));
            hint->SetTextColor(value ? kQuiet : kRisk);
        }
        feedback->SetBackground(excess ? 0xff392729 : 0xff222222);
        feedback->SetPhysicalBorder(1, excess ? 0xff694045 : 0xff363636);
        if (auto button = weak.lock()) {
            button->SetEnabled(value && !excess);
            button->SetOpacity(button->IsEnabled() ? 1.f : .47f);
        }
    };
    acknowledgement->SetOnCheckedChanged([weak = std::weak_ptr(submit)](bool checked) {
        if (auto button = weak.lock()) {
            button->SetEnabled(checked);
            button->SetOpacity(checked ? 1.f : .47f);
        }
    });
    update(*input);
    input->SetOnTextChanged(std::move(update));
}

}

/**
 * @brief Build workspace version settings.
 * @param desktop Session owner.
 * @param list Scrollable settings.
 */
void WorkspaceSettings(Desktop& desktop, Group& list) {
    if (!desktop.disk_ || !desktop.disk_->Online() || desktop.selected_.empty()) {
        Line(
            list,
            Text(
                !desktop.disk_             ? "notAvailable"
                : !desktop.disk_->Online() ? "offline"
                                           : "noSpaces"),
            14,
            kQuiet)
            ->SetAttribute("margin-top", "24");
        if (desktop.disk_ && desktop.disk_->Online()) {
            Workspaces(desktop, list);
        }
        return;
    }
    const auto scope = desktop.disk_->Scope(desktop.selected_);
    if (scope.empty()) {
        Paragraph(list, Text("error"));
        return;
    }
    auto versions = Category(list, "versionSection");
    auto retention =
        Setting(*versions, "History", 0xff397de9, "retentionLabel", Text("retentionNote"));
    std::int64_t limit  = 0;
    const auto   status = desktop.disk_->Use(
        desktop.selected_, [&](Workspace& workspace) { return workspace.GetRetention(limit); });
    if (status == Status::SUCCESS) {
        auto stepper = Box(*retention, 1, true);
        stepper->SetBackground(0xff191c20);
        stepper->SetCornerRadius(8);
        stepper->SetPhysicalBorder(1, 0xff363b42);
        auto adjust = [&](int delta) {
            auto key    = delta < 0 ? "fewer" : delta > 0 ? "moreVersions" : "retention";
            auto button = Act(
                *stepper,
                delta == 0 ? std::to_string(limit) : std::string{},
                [&desktop, delta] { EditLimit(desktop, delta); },
                delta == 0 ? kSidebar : 0xff22252a,
                delta < 0   ? "Minus"
                : delta > 0 ? "Plus"
                            : "");
            Style(
                *button,
                {
                    {                 "id",                      key},
                    {              "width", delta == 0 ? "71" : "30"},
                    { "padding-horizontal",                      "3"},
                    {             "height",                     "32"},
                    {          "icon-size",                     "14"},
                    {"accessibility-label",                Text(key)}
            });
            button->SetEnabled(
                delta == 0 ||
                (delta < 0 ? limit > 1 : limit < std::numeric_limits<std::int64_t>::max()));
        };
        adjust(-1);
        adjust(0);
        adjust(1);
        if (Language() == "zh") {
            Line(*retention, Text("retentionUnit"), 13, kQuiet)->SetAttribute("margin-left", "-7");
        }
    } else {
        Line(*retention, Explain(status), 12, kRisk);
    }
    auto backup = Setting(*versions, "ShieldCheck", 0xff7060ca, "backup", Text("backupNote"));
    Toggle(desktop, *backup, "backup", scope + "backup", true);
    auto note = Box(list, 8, true);
    note->SetAttribute("height", "44");
    Art(*note, "icons/Info.svg", 14);
    Status      result{};
    const auto* summary = desktop.disk_->Describe(desktop.selected_, result);
    const auto  count   = summary ? std::to_string(summary->count_) : std::string{};
    const auto  caption = UI::LocalizationManager::GetInstance()
                              .Format(
                                  summary ? "workspaceScope" : "scopeHint",
                                  {
                                      { "name", desktop.selected_},
                                      {"count",             count}
    })
                              .value_or(desktop.selected_);
    Grow(*Line(*note, caption, 12, kQuiet));
}

}  // namespace XOS::PocketFolder
