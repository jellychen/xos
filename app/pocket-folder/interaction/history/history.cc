/**
 * @file history.cc
 * @brief Search retained workspace versions while keeping immutable comparison boundaries.
 */

#include "../../biz/history/version-log.h"
#include "inspector.h"
#include "search.h"
#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../shared/virtual-list.h"
#include "../shared/version-rail.h"
#include <ctime>
#include "../shared/hairline.h"
#include "../shared/browser.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <components/ui/platform/pointer-event.h>
#include <components/ui/i18n/localization-manager.h>

namespace XOS::PocketFolder {

namespace {

/**
 * @brief Recycled timeline row height in logical points.
 */
constexpr float kRowHeight = 54;
constexpr float kDayHeight = 30;

/**
 * @brief Keep absolute snapshot positions separate from filtered row positions.
 */
struct Timeline : std::enable_shared_from_this<Timeline> {
    /**
     * @brief Newest-first snapshots. Search never mutates this order.
     */
    std::vector<Strata::Snapshot> saved_;

    // Authoritative parent nodes are indexed by absolute snapshot position.
    std::vector<std::pair<std::int64_t, std::int64_t>> parents_;
    std::vector<VersionTracks>                         tracks_;
    std::vector<std::int64_t>                          sources_;

    // Dragging belongs to the viewport so row recycling never cancels pointer capture.
    bool  dragging_     = false;
    float pointer_      = 0;
    bool  edge_pending_ = false;

    // Negative entries are either unseen (-1) or unavailable within the preview budget (-2).
    std::vector<int> counts_;
    bool             counts_pending_ = false;

    /**
     * @brief Sample only visible adjacent changes outside row layout, two previews per tick.
     * @param desktop Session owning the mounted or local workspace.
     */
    void RequestCounts(Desktop& desktop) {
        if (counts_pending_ || saved_.size() < 2 || dragging_) {
            return;
        }
        counts_pending_ =
            desktop.app_.StartTimer(
                std::chrono::milliseconds(28), false, [weak = weak_from_this(), &desktop] {
                    auto self = weak.lock();
                    if (!self) {
                        return;
                    }
                    self->counts_pending_ = false;
                    auto list             = self->viewport_.lock();
                    if (!list || !desktop.host_ || list->GetElementHost() != desktop.host_ ||
                        desktop.page_ != Page::HISTORY || !desktop.disk_ ||
                        self->matches_.empty()) {
                        return;
                    }
                    if (self->dragging_ || desktop.Owner() != desktop.window_) {
                        return;
                    }
                    self->ReadCounts(desktop, *list);
                }) != 0;
    }

    /**
     * @brief Display exact counts only. A truncated diff is never presented as a total.
     * @param desktop Active desktop.
     * @param list Current viewport.
     */
    void ReadCounts(Desktop& desktop, UI::ListView& list) {
        const auto                 top   = list.GetScrollOffset();
        const auto                 end   = top + list.GetBounds().height();
        const auto                 first = std::upper_bound(offsets_.begin(), offsets_.end(), top);
        auto                       i     = static_cast<std::size_t>(first - offsets_.begin() - 1);
        std::array<std::size_t, 2> rows{};
        std::size_t                used = 0;
        for (; i < matches_.size() && offsets_[i] < end; ++i) {
            const auto index = matches_[i];
            if (index + 1 < saved_.size() && counts_[index] == -1) {
                if (used == rows.size()) {
                    RequestCounts(desktop);
                    break;
                }
                rows[used++] = i;
            }
        }
        if (!used) {
            return;
        }
        const auto result = desktop.disk_->Use(desktop.selected_, [&](Workspace& space) {
            std::vector<std::string> paths;
            for (std::size_t row = 0; row < used; ++row) {
                const auto index   = matches_[rows[row]];
                bool       partial = false;
                const auto status  = space.PreviewDiff(
                    saved_[index + 1].version_, saved_[index].version_, paths, partial);
                if (status != Status::SUCCESS) {
                    return status;
                }
                counts_[index] = partial ? -2 : static_cast<int>(paths.size());
            }
            return Status::SUCCESS;
        });
        if (result == Status::SUCCESS) {
            for (std::size_t row = 0; row < used; ++row) {
                (void)list.RefreshItem(rows[row]);
            }
        }
    }

    /**
     * @brief Join retained parent edges only when both endpoints survive the current filter.
     */
    void BuildGraph() {
        tracks_.assign(matches_.size(), {});
        sources_.assign(matches_.size(), 0);
        std::array<std::size_t, 3> ends{};
        for (std::size_t i = 0; i + 1 < matches_.size(); ++i) {
            const auto index           = matches_[i];
            const auto [parent, merge] = parents_[index];
            if (!parent || merge || saved_[index + 1].version_ == parent) {
                continue;
            }
            const auto target = std::lower_bound(
                matches_.begin() + i + 1,
                matches_.end(),
                parent,
                [this](std::size_t item, std::int64_t id) { return saved_[item].version_ > id; });
            if (target == matches_.end() || saved_[*target].version_ != parent) {
                continue;
            }
            sources_[i]   = parent;
            const auto to = static_cast<std::size_t>(target - matches_.begin());
            for (std::size_t lane = 0; lane < ends.size(); ++lane) {
                if (ends[lane] > i) {
                    continue;
                }
                ends[lane]     = to;
                const auto bit = static_cast<std::uint8_t>(1u << lane);
                tracks_[i].start_ |= bit;
                tracks_[to].end_ |= bit;
                for (auto j = i + 1; j < to; ++j) {
                    tracks_[j].through_ |= bit;
                }
                break;
            }
        }
    }

    /**
     * @brief Actual workspace baseline, kept separate from the preview selection.
     */
    std::int64_t baseline_ = 0;

    /**
     * @brief Absolute positions matching the current query.
     */
    std::vector<std::size_t> matches_;

    /**
     * @brief Local date labels and cumulative offsets for grouped virtual rows.
     */
    std::vector<std::string> dates_;
    std::vector<float>       offsets_;
    bool                     changed_ = false;

    /**
     * @brief Index into the filtered timeline when nonempty.
     */
    std::size_t selected_ = 0;

    /**
     * @brief Borrow the viewport from handlers retained by the list.
     */
    std::weak_ptr<UI::ListView> viewport_;

    /**
     * @brief Fixed inspector slot, independent of recycled rows.
     */
    Panel slot_;

    /**
     * @brief Preview the nearest row and scroll at the viewport edges while the mouse is down.
     * @param desktop Active session.
     */
    void Scrub(Desktop& desktop) {
        auto list = viewport_.lock();
        if (!dragging_ || !list || matches_.empty() || desktop.Owner() != desktop.window_) {
            return;
        }
        const auto height = list->GetBounds().height();
        const auto offset = list->GetScrollOffset();
        const auto y      = offset + std::clamp(pointer_, 0.f, height);
        // A marker sits 27 points above its row bottom, even below a date separator.
        const auto next =
            std::lower_bound(offsets_.begin() + 1, offsets_.end(), y + kRowHeight / 2);
        auto index = static_cast<std::size_t>(next - offsets_.begin() - 1);
        if (index && (next == offsets_.end() || 2 * y < offsets_[index] + *next - kRowHeight)) {
            --index;
        }
        Select(desktop, index);
        const auto step = pointer_ < 20 ? -6 : pointer_ > height - 20 ? 6 : 0;
        if (edge_pending_ || !step || (step < 0 ? offset <= 0 : offset >= list->GetScrollLimit())) {
            return;
        }
        edge_pending_ =
            desktop.app_.StartTimer(
                std::chrono::milliseconds(16), false, [weak = weak_from_this(), &desktop] {
                    auto model = weak.lock();
                    if (!model) {
                        return;
                    }
                    model->edge_pending_ = false;
                    auto view            = model->viewport_.lock();
                    if (!view || !model->dragging_ || desktop.Owner() != desktop.window_) {
                        return;
                    }
                    const float y     = model->pointer_;
                    const int   delta = y < 20 ? -6 : y > view->GetBounds().height() - 20 ? 6 : 0;
                    if (delta) {
                        view->ScrollTo(view->GetScrollOffset() + delta);
                        model->Scrub(desktop);
                    }
                }) != 0;
    }

    /**
     * @brief Capture only the graph strip, leaving row buttons and the scrollbar independent.
     * @param desktop Active session.
     * @param event Input in viewport coordinates.
     * @return True for a handled drag or cancellation.
     */
    bool Pointer(Desktop& desktop, const UI::PointerEvent& event) {
        using Type = UI::PointerEvent::Type;
        auto list  = viewport_.lock();
        if (!list) {
            return false;
        }
        if (event.type_ == Type::DOWN && event.x_ >= 0 && event.x_ < 55 && !matches_.empty() &&
            event.y_ + list->GetScrollOffset() < offsets_.back()) {
            dragging_ = true;
            list->ScrollTo(list->GetScrollOffset());
            list->SetCursor(UI::Cursor{.shape_ = UI::CursorKind::GRABBING});
        }
        if (!dragging_) {
            return false;
        }
        if (event.type_ == Type::DOWN || event.type_ == Type::MOVE || event.type_ == Type::UP) {
            pointer_ = event.y_;
            Scrub(desktop);
        }
        if (event.type_ == Type::UP || event.type_ == Type::CANCEL) {
            dragging_ = false;
            RequestCounts(desktop);
            list->SetCursor(std::nullopt);
        }
        return true;
    }

    /**
     * @brief Draw the active version against the previous unfiltered snapshot.
     * @param desktop Active session.
     */
    void Inspect(Desktop& desktop) const {
        const auto  i     = matches_[selected_];
        const auto& item  = saved_[i];
        desktop.revision_ = item.version_;
        Detail::InspectVersion(
            desktop, *slot_, item, i + 1 < saved_.size() ? saved_[i + 1].version_ : 0);
    }

    /**
     * @brief Highlight a visible row and bring it into view when navigating with the keyboard.
     * @param desktop Active session.
     * @param index Position among matching results.
     */
    void Select(Desktop& desktop, std::size_t index) {
        auto list = viewport_.lock();
        if (!list || index >= matches_.size() || selected_ == index) {
            return;
        }
        const auto old = selected_;
        selected_      = index;
        Inspect(desktop);
        (void)list->RefreshItem(old);
        (void)list->RefreshItem(index);
        if (dragging_) {
            return;
        }
        const auto position = list->GetScrollOffset();
        const auto top      = offsets_[index];
        const auto bottom   = offsets_[index + 1] - list->GetBounds().height();
        if (top < position) {
            list->ScrollTo(top);
        } else if (bottom > position) {
            list->ScrollTo(bottom);
        }
    }
};

/**
 * @brief Collapse a pane without keeping an empty strip in the Yoga layout.
 * @param view Target element.
 * @param visible True to restore flex layout.
 */
void Show(UI::Element& view, bool visible) {
    view.EditLayout([visible](YGNodeRef node) {
        YGNodeStyleSetDisplay(node, visible ? YGDisplayFlex : YGDisplayNone);
    });
    view.SetVisible(visible);
}

/**
 * @brief Build a version badge, label, timestamp and full-width pointer target.
 * @return Reusable row without snapshot-specific handlers.
 */
Panel HistoryRow() {
    auto row = std::make_shared<Group>();
    auto day = Box(*row, 12, true);
    Style(
        *day,
        {
            {       "height", "30"},
            { "padding-left", "60"},
            {"padding-right", "14"}
    });
    Line(*day, "", 12, kQuiet);
    auto rule = std::make_shared<Hairline>(kRule);
    Grow(*rule);
    day->AddChild(rule);
    auto body = Box(*row, 9, true);
    Style(
        *body,
        {
            {       "height", "54"},
            { "padding-left", "60"},
            {"padding-right", "14"},
            {"corner-radius",  "8"}
    });
    auto labels = Box(*body, 2);
    Grow(*labels);
    Line(*labels, "", 13);
    auto subtitle = Box(*labels, 10, true);
    Line(*subtitle, "", 12, kQuiet);
    auto source = Box(*subtitle, 3, true);
    Art(*source, "icons/RotateCcw.svg", 12);
    Line(*source, "", 12, 0xffc7a5ff);
    auto marker = Line(*body, Text("atVersion"), 11, VersionInk(0));
    Style(
        *marker,
        {
            {     "corner-radius",  "5"},
            {            "height", "20"},
            {"padding-horizontal",  "6"}
    });
    marker->SetBackground(0xff48391e);
    Line(*body, "", 12, kQuiet);
    auto rail = std::make_shared<VersionRail>();
    Style(
        *rail,
        {
            {"position", "absolute"},
            {    "left",        "0"},
            {   "width",       "55"},
            {     "top",        "0"},
            {  "bottom",        "0"}
    });
    rail->SetCursor(UI::Cursor{.shape_ = UI::CursorKind::GRAB});
    row->AddChild(rail);
    auto hit = RowAction(*body, "", {});
    hit->SetAttribute("id", "history-select");
    hit->SetAttribute("left", "55");
    return row;
}

/**
 * @brief Rebind every state affected by scrolling, filtering or selection.
 * @param desktop Active session.
 * @param model Retained timeline.
 * @param row Recycled row.
 * @param index Filtered position.
 */
void BindRow(
    Desktop&                         desktop,
    const std::shared_ptr<Timeline>& model,
    UI::Element&                     row,
    std::size_t                      index) {
    const auto  absolute = model->matches_[index];
    const auto& item     = model->saved_[absolute];
    const auto& cells    = static_cast<Group&>(row).GetChildren();
    auto&       body     = static_cast<Group&>(*cells[1]);
    const auto& content  = body.GetChildren();
    const auto& labels   = static_cast<Group&>(*content[0]).GetChildren();
    const bool  selected = model->selected_ == index;
    const bool  current  = item.version_ == model->baseline_ && !model->changed_;
    const bool  header   = !model->dates_[index].empty();
    const auto  caption  = VersionCaption(item);
    const auto  name     = caption.empty() ? Text("saved") : caption;
    const auto  version  = "v" + std::to_string(item.version_);
    Show(*cells[0], header);
    static_cast<UI::Label&>(*static_cast<Group&>(*cells[0]).GetChildren()[0])
        .SetText(model->dates_[index]);
    const auto ink = VersionInk(item.version_);
    /*
     * Use a dark, opaque selection surface for every lane. Six-digit colors keep
     * pointer feedback independent of the platform's alpha byte order.
     */
    body.SetBackground(selected ? 0xff253447 : kCanvas);
    body.SetPhysicalBorder(selected ? 1 : 0, 0xff425874);
    body.SetAttribute("hover-background", selected ? "#2c3e54" : "#262626");
    body.SetAttribute("hover-border-color", selected ? "#587496" : "#383838");
    auto& title = static_cast<UI::Label&>(*labels[0]);
    title.SetText(name);
    title.SetTextColor(selected ? SK_ColorWHITE : kInk);
    title.SetAttribute("font-weight", selected ? "600" : "500");
    const auto  date     = Date(item.time_);
    const auto& subtitle = static_cast<Group&>(*labels[1]).GetChildren();
    auto&       time     = static_cast<UI::Label&>(*subtitle[0]);
    auto&       origin   = static_cast<Group&>(*subtitle[1]);
    auto&       source   = static_cast<UI::Label&>(*origin.GetChildren()[1]);
    const auto  parent   = model->sources_[index];
    source.SetFontSize(11.5f);
    source.SetText(parent ? Text("versionSource") + std::to_string(parent) : std::string{});
    source.SetAttribute("id", parent ? "history-source" : "");
    Show(origin, parent != 0);
    auto       subtitleText = date.size() >= 17 ? date.substr(12) : date;
    const auto count        = model->counts_[absolute];
    if (count >= 0) {
        subtitleText +=
            "  ·  " + std::to_string(count) + " " + Text(count == 1 ? "changeOne" : "changeTotal");
    } else if (count == -1 && absolute + 1 < model->saved_.size()) {
        model->RequestCounts(desktop);
    }
    time.SetText(subtitleText);
    time.SetAttribute("id", selected ? "history-subtitle" : "");
    time.SetTextColor(selected ? 0xffc4d6ea : kQuiet);
    time.SetFontSize(11.5f);
    Show(*content[1], current);
    auto& badge = static_cast<UI::Label&>(*content[2]);
    badge.SetText(version);
    badge.SetTextColor(ink);
    const auto accent = [&](std::size_t i) {
        return VersionInk(model->saved_[model->matches_[i]].version_);
    };
    const bool draft = model->changed_ && desktop.history_query_.empty();
    static_cast<VersionRail&>(*cells[2]).Bind(
        index   ? accent(index - 1)
        : draft ? VersionInk(0)
                : SK_ColorTRANSPARENT,
        index + 1 < model->matches_.size() ? accent(index + 1) : SK_ColorTRANSPARENT,
        current,
        selected,
        item.version_,
        header ? kDayHeight : 0,
        model->tracks_[index]);
    auto& action = static_cast<UI::Button&>(*content[3]);
    action.SetAttribute("pressed-color", "#0dffffff");
    action.SetAttribute("accessibility-label", version + " " + name);
    action.SetOnClick([&desktop, model, index] { model->Select(desktop, index); });
}

/**
 * @brief Support search navigation without swallowing IME composition or unrelated shortcuts.
 * @param desktop Active session.
 * @param model Current timeline.
 * @param filter Updates the visible subset in place.
 */
void SearchKeys(
    Desktop&                                       desktop,
    const std::shared_ptr<Timeline>&               model,
    const std::function<void(const std::string&)>& filter) {
    desktop.search_->AddEventListener(
        "key-command", [&desktop, model, filter](UI::ViewEvent& event) {
            auto& input = static_cast<UI::TextField&>(event.GetTarget());
            if (input.HasMarkedText() || desktop.Owner() != desktop.window_) {
                return;
            }
            const auto command = std::get<UI::TextCommand>(event.GetValue());
            if (command == UI::TextCommand::ESCAPE && !desktop.history_query_.empty()) {
                event.PreventDefault();
                (void)input.SetText("");
                filter("");
            } else if (!model->matches_.empty()) {
                if (command == UI::TextCommand::ENTER) {
                    event.PreventDefault();
                    Browse(
                        desktop,
                        desktop.revision_,
                        "/",
                        model->saved_[model->matches_[model->selected_]].label_);
                } else if (command == UI::TextCommand::UP || command == UI::TextCommand::DOWN) {
                    event.PreventDefault();
                    if (command == UI::TextCommand::DOWN) {
                        model->Select(desktop, model->selected_ + 1);
                    } else if (model->selected_) {
                        model->Select(desktop, model->selected_ - 1);
                    }
                }
            }
        });
}

}  // namespace

/**
 * @brief Explain version navigation and the scope of recovery.
 * @param desktop Active session.
 */
void HistoryHelp(Desktop& desktop) {
    auto form = Form(Text("historyGuide"));
    Subject(*form, "icons/History.svg", Text("history"), Text("historyGuideText"));
    Paragraph(*form, Text("guideHistory"));
    (void)Present(desktop, form, Text("historyGuide"), Text("done"), [] { return std::string{}; });
}

/**
 * @brief Format a draft count only when a saved baseline is available.
 * @param count Number of changed paths, or minus one before the first save.
 * @return Localized subtitle.
 */
std::string DraftSubtitle(std::int64_t count) {
    auto text = Text("unsavedVersion");
    if (count >= 0) {
        text +=
            "  ·  " + std::to_string(count) + " " + Text(count == 1 ? "changeOne" : "changeTotal");
    }
    return text;
}

/**
 * @brief Build workspace history.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void History(Desktop& desktop, Group& body) {
    Style(
        body,
        {
            {"padding", "0"}
    });
    auto layout = Box(body, 0, true);
    Grow(*layout);
    auto main = Box(*layout);
    Grow(*main);
    Style(
        *main,
        {
            {            "height", "100%"},
            {"padding-horizontal",   "14"}
    });
    auto title = Box(*main, 8, true);
    Style(
        *title,
        {
            {            "height", "66"},
            {"padding-horizontal",  "6"}
    });
    Line(*title, Text("history"), 20);
    auto counter = Line(*title, "", 12, 0xffbbbbbb);
    Style(
        *counter,
        {
            {     "corner-radius",  "6"},
            {"padding-horizontal",  "6"},
            {            "height", "23"}
    });
    counter->SetAttribute("min-width", "28");
    counter->SetAttribute("text-align", "center");
    counter->SetBackground(kControl);
    Grow(*Box(*title));
    if (!desktop.sidebar_) {
        SpacePicker(desktop, *title, "history-workspace");
    }
    auto save = Act(*title, Text("save"), [&desktop] { VersionDialog(desktop); }, kAccent, "Plus");
    save->SetAttribute("id", "save-history");
    auto         model       = std::make_shared<Timeline>();
    std::int64_t limit       = 0;
    bool         changed     = false;
    std::int64_t differences = -1;
    const auto   status      = desktop.disk_->Use(desktop.selected_, [&](Workspace& space) {
        auto result = space.GetRetention(limit);
        if (result == Status::SUCCESS) {
            result = space.GetVersionGraph(model->saved_, model->parents_);
        }
        return result == Status::SUCCESS
                   ? space.GetVersionState(changed, model->baseline_, differences)
                   : result;
    });
    save->SetEnabled(status == Status::SUCCESS && changed);
    if (status != Status::SUCCESS) {
        Paragraph(*main, Explain(status))->SetTextColor(kRisk);
        return;
    }
    counter->SetText(std::to_string(model->saved_.size()));
    model->counts_.assign(model->saved_.size(), -1);
    model->changed_       = changed;
    desktop.file_changed_ = changed;
    auto live             = Box(*main);
    if (changed) {
        auto day = Box(*live, 12, true);
        Style(
            *day,
            {
                {       "height", "30"},
                { "padding-left", "60"},
                {"padding-right", "14"}
        });
        Line(*day, Text("today"), 12, kQuiet);
        auto divider = std::make_shared<Hairline>(kRule);
        Grow(*divider);
        day->AddChild(divider);
        auto notice = Box(*live, 12, true);
        Style(
            *notice,
            {
                {       "height",              "54"},
                {"corner-radius",               "8"},
                {           "id", "history-pending"}
        });
        auto rail = std::make_shared<VersionRail>();
        rail->SetSize(SkSize::Make(48, 54));
        const auto first = model->saved_.empty() ? SK_ColorTRANSPARENT
                                                 : VersionInk(model->saved_.front().version_);
        rail->Bind(SK_ColorTRANSPARENT, first, true, false, 0);
        notice->AddChild(rail);
        auto lines   = Box(*notice, 2);
        auto heading = Box(*lines, 8, true);
        Line(*heading, Text("liveFiles"), 13);
        auto tag = Line(*heading, Text("atVersion"), 11, VersionInk(0));
        Style(
            *tag,
            {
                {     "corner-radius",  "5"},
                {            "height", "20"},
                {"padding-horizontal",  "6"}
        });
        tag->SetBackground(0xff48391e);
        desktop.history_draft_ = Line(*lines, DraftSubtitle(differences), 12, kQuiet);
        Grow(*lines);
        Art(*notice, "icons/CircleDot.svg", 14)->SetAttribute("margin-right", "14");
        RowAction(*notice, Text("liveFiles"), [&desktop] { Browse(desktop, 0, "/"); });
    }
    desktop.history_limit_ = limit;
    desktop.history_count_ = std::make_shared<UI::Label>();
    desktop.history_count_->SetFontSize(12);
    desktop.history_count_->SetTextColor(kQuiet);
    desktop.history_count_->SetAttribute("id", "history-count");
    auto none = Box(*main, 10);
    Grow(*none);
    Style(
        *none,
        {
            {    "align-items",        "center"},
            {"justify-content",        "center"},
            {             "id", "history-empty"}
    });
    Art(*none, "icons/History.svg", 28);
    const bool empty = model->saved_.empty();
    Line(*none, Text(empty ? "noHistory" : "matchNone"), 17);
    Paragraph(*none, Text(empty ? "noHistoryHint" : "matchHint"))
        ->SetAttribute("text-align", "center");
    auto reset =
        Act(*none,
            Text(empty ? "spacesButton" : "clearSearch"),
            {},
            kControl,
            empty ? "FolderOpen" : "X");
    auto border = std::make_shared<Hairline>(kRule, true);
    border->SetAttribute("height", "100%");
    auto slot = Box(*layout);
    Style(
        *slot,
        {
            {       "width",  "300"},
            {      "height", "100%"},
            {"padding-left",    "1"}
    });
    slot->SetBackground(kCanvas);
    Style(
        *border,
        {
            {"position", "absolute"},
            {    "left",        "0"},
            {     "top",        "0"}
    });
    slot->AddChild(border);
    auto inspector = Box(*slot);
    Grow(*inspector);
    model->slot_ = inspector;
    auto bind    = [&desktop, model](UI::Element& row, std::size_t i) {
        BindRow(desktop, model, row, i);
    };
    auto list = VirtualList(*main, 0, kRowHeight, desktop.Motion(), HistoryRow, bind);
    if (!list) {
        return;
    }
    model->viewport_ = list;
    list->SetAttribute("id", "history-list");
    list->SetPointerHandler([&desktop, model](const UI::PointerEvent& event) {
        return model->Pointer(desktop, event);
    });
    // Keep the scroll thumb in the trailing inset even when filtering hides it.
    list->SetAttribute("scrollbar-gutter", "stable");
    list->SetAttribute("margin-right", "-12");
    list->SetAttribute("margin-top", "0");
    list->SetAccessibleRows([model](std::size_t i) {
        if (i >= model->matches_.size()) {
            return std::string{};
        }
        const auto& item = model->saved_[model->matches_[i]];
        return "v" + std::to_string(item.version_) + " " + VersionCaption(item);
    });
    auto filter =
        [&desktop, model, bind, blank = std::weak_ptr(none), slot, live](const std::string& query) {
            auto owner       = model->viewport_.lock();
            auto placeholder = blank.lock();
            if (!owner || !placeholder) {
                return;
            }
            desktop.history_query_ = query;
            if (desktop.clear_search_) {
                desktop.clear_search_->SetVisible(!query.empty());
            }
            model->dragging_ = false;
            owner->SetCursor(std::nullopt);
            const bool pending = model->changed_ && query.empty();
            Show(*live, pending);
            auto& matches = model->matches_;
            matches.clear();
            model->selected_ = 0;
            for (std::size_t i = 0; i < model->saved_.size(); ++i) {
                const auto& item = model->saved_[i];
                if (!query.empty() && !Contains(item.label_, query) &&
                    !Contains(item.message_, query) &&
                    !Contains("v" + std::to_string(item.version_), query) &&
                    !Contains(Date(item.time_), query) && !Contains(ShortDate(item.time_), query)) {
                    continue;
                }
                if (item.version_ == desktop.revision_) {
                    model->selected_ = matches.size();
                }
                matches.push_back(i);
            }
            const auto total = std::to_string(matches.size());
            const auto caption =
                total + " " + Text(matches.size() == 1 ? "versionUnit" : "versionUnits");
            desktop.history_count_->SetText(
                query.empty() && matches.size() != 1 ? UI::LocalizationManager::GetInstance()
                                                           .Format(
                                                               "historyRetained",
                                                               {
                                                                   {"count", total}
            })
                                                           .value_or(caption)
                                                     : caption);
            Show(*placeholder, matches.empty());
            Show(*owner, !matches.empty());
            Show(*slot, !matches.empty());
            const auto today =
                Date(static_cast<std::int64_t>(std::time(nullptr)) * 1000000).substr(0, 10);
            std::vector<float> heights;
            heights.reserve(matches.size());
            model->dates_.clear();
            model->offsets_.assign(1, 0);
            std::string previous = pending ? today : std::string{};
            for (const auto i : matches) {
                const auto date   = Date(model->saved_[i].time_).substr(0, 10);
                const bool header = previous != date;
                model->dates_.push_back(
                    header ? (date == today ? Text("today") : date) : std::string{});
                heights.push_back(kRowHeight + (header ? kDayHeight : 0));
                model->offsets_.push_back(model->offsets_.back() + heights.back());
                previous = date;
            }
            model->BuildGraph();
            (void)owner->SetSizedItems(heights, HistoryRow, bind);
            if (!matches.empty()) {
                owner->ScrollToIndex(model->selected_);
                if (model->slot_->GetChildren().empty() ||
                    desktop.revision_ != model->saved_[matches[model->selected_]].version_) {
                    model->Inspect(desktop);
                }
            }
        };
    reset->SetOnClick([&desktop, empty, filter] {
        if (empty) {
            Browse(desktop, 0, "/");
        } else if (desktop.search_) {
            (void)desktop.search_->SetText("");
            filter("");
        }
    });
    filter(desktop.history_query_);
    if (desktop.search_) {
        desktop.BindSearch(filter);
        SearchKeys(desktop, model, filter);
    }
}

}  // namespace XOS::PocketFolder
