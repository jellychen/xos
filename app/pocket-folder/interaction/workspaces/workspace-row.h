/**
 * @file workspace-row.h
 * @brief Keeps selection, keyboard focus and hover feedback local to one workspace.
 */

#ifndef APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_ROW_H
#define APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_ROW_H

#include "../shared/view.h"
#include "../shared/hairline.h"
#include <components/ui/view/base/element-state.h>
#include <algorithm>
#include <chrono>
#include <cmath>

namespace XOS::PocketFolder {

/**
 * @brief One retained list or grid entry with an independent trailing menu.
 */
class WorkspaceRow final : public Group {
public:

    /**
     * @brief Record the edit state without retaining the borrowed storage summary.
     * @param summary Cached description or null if the workspace cannot be read.
     */
    explicit WorkspaceRow(const Summary* summary)
        : known_(summary != nullptr), changed_(summary && summary->changed_) {
    }

    /**
     * @brief Consume two consecutive activations on this selected row as one open.
     * @return True on the second click within the file browser's activation interval.
     */
    [[nodiscard]] bool DoubleClick() {
        const auto now  = std::chrono::steady_clock::now();
        const bool open = selected_ && last_click_ != std::chrono::steady_clock::time_point{} &&
                          now - last_click_ < std::chrono::milliseconds(450);
        last_click_     = open ? std::chrono::steady_clock::time_point{} : now;
        return open;
    }

    /** @brief Whether a reliable edit state is available. */
    [[nodiscard]] bool Known() const {
        return known_;
    }

    /** @brief Whether this workspace has unsaved edits. */
    [[nodiscard]] bool Changed() const {
        return changed_;
    }

    /** @brief Number of workspaces in a visual line, including narrow grids. */
    [[nodiscard]] int Columns() const {
        return columns_;
    }

    /**
     * @brief Add a client-frame selection marker below the row hit target.
     */
    void AddMarker() {
        marker_ = Box(*this);
        Style(
            *marker_,
            {
                {     "position", "absolute"},
                {         "left",        "0"},
                {          "top",      "9.5"},
                {        "width",        "3"},
                {       "height",       "30"},
                {"corner-radius",      "1.5"}
        });
        marker_->SetBackground(0xff66b1ff);
    }

    /**
     * @brief Bind controls after the row is assembled.
     * @param label Workspace name.
     * @param more Menu anchor, if present.
     * @param rule Optional bottom separator.
     * @param selected Initial selection.
     */
    void Bind(Label label, Button more, std::shared_ptr<Hairline> rule, bool selected) {
        label_ = std::move(label);
        more_  = std::move(more);
        rule_  = std::move(rule);
        if (more_) {
            AddEventListener("pointer-move", UI::EventPhase::CAPTURE, [this](UI::ViewEvent&) {
                more_->SetOpacity(1);
            });
            more_->AddEventListener(
                "focus", [](UI::ViewEvent& event) { event.GetTarget().SetOpacity(1); });
            more_->AddEventListener("blur", [](UI::ViewEvent& event) {
                if (auto* parent = event.GetTarget().GetParent()) {
                    if (auto* row = dynamic_cast<WorkspaceRow*>(parent)) {
                        row->UpdateMenu();
                    } else if (auto* row = dynamic_cast<WorkspaceRow*>(parent->GetParent())) {
                        row->UpdateMenu();
                    }
                }
            });
        }
        Select(selected);
    }

    /**
     * @brief Filter the row and its adjacent separator as one list entry.
     * @param visible Whether this workspace matches the current query.
     */
    void SetMatch(bool visible) {
        SetVisible(visible);
        if (rule_) {
            rule_->SetVisible(visible);
        }
    }

    /**
     * @brief Repaint the selected state without rebuilding or scrolling the list.
     * @param selected New selection.
     */
    void Select(bool selected) {
        selected_ = selected;
        if (!selected) {
            last_click_ = {};
        }
        SetBackground(selected ? kSelected : rule_ ? kCanvas : 0xff1c1c1c);
        SetPhysicalBorder(!marker_ && (selected || !rule_) ? 1 : 0, selected ? 0xff414141 : kRule);
        if (marker_) {
            marker_->SetVisible(selected);
        }
        SetAttribute("hover-background", selected ? "#3b3b3b" : "#262626");
        label_->SetTextColor(selected ? SK_ColorWHITE : 0xffe3e3e3);
        UpdateMenu();
    }

private:

    /**
     * @brief Size tiles against the actual viewport, keeping the final line left aligned.
     */
    void OnLayout() override {
        if (rule_ || !GetParent() || !IsVisible()) {
            return;
        }
        const auto width = GetParent()->GetBounds().width() - 2;
        if (width <= 0 || width == available_) {
            return;
        }
        available_              = width;
        constexpr float gap     = 8;
        constexpr float minimum = 150;
        columns_                = std::max(1, static_cast<int>((width + gap) / (minimum + gap)));
        const auto tile         = std::floor((width + gap) * 2 / columns_) * .5f - gap;
        EditLayout([tile](YGNodeRef node) { YGNodeStyleSetWidth(node, tile); });
    }

    // Values are stable until the next catalog update.
    bool  known_, changed_;
    float available_ = 0;
    int   columns_   = 1;
    Panel marker_;

    /**
     * @brief Hide inactive row actions when the pointer leaves.
     */
    void OnPointerLeave() noexcept override {
        UpdateMenu();
    }

    /**
     * @brief Preserve visibility for a selected row or keyboard navigation.
     */
    void UpdateMenu() noexcept {
        if (more_) {
            more_->SetOpacity(
                selected_ || GetState() == UI::ElementState::HOVER ||
                        more_->GetState() == UI::ElementState::FOCUS
                    ? 1.f
                    : 0.f);
        }
    }

    /**
     * @brief Controls retained by the row.
     */
    Label                     label_;
    Button                    more_;
    std::shared_ptr<Hairline> rule_;
    /**
     * @brief Current selection.
     */
    bool selected_ = false;

    /** @brief First click pending a second activation on this same entry. */
    std::chrono::steady_clock::time_point last_click_{};
};

}  // namespace XOS::PocketFolder

#endif  // APP_POCKET_FOLDER_INTERACTION_WORKSPACES_WORKSPACE_ROW_H
