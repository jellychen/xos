/**
 * @file changes.cc
 * @brief Search complete version differences in an owner-modal virtual list.
 */

#include "inspector.h"
#include "search.h"
#include "../dialog/modal.h"
#include "../files/file-icon.h"
#include "../shared/virtual-list.h"
#include "../../biz/settings/files.h"
#include <components/ui/view/controller/basic/svg.h>
#include <array>

namespace XOS::PocketFolder::Detail {

namespace {

/**
 * @brief One small row reused as changed paths scroll into view.
 */
class ChangeRow final : public Group {
public:

    /**
     * @brief Keep file and state labels aligned independently of the path length.
     */
    ChangeRow() {
        Style(
            *this,
            {
                {    "flex-direction",     "row"},
                {       "align-items",  "center"},
                {               "gap",      "10"},
                {"padding-horizontal",      "10"},
                {     "corner-radius",       "6"},
                {  "hover-background", "#303030"}
        });
        icon_ = std::make_shared<UI::SvgView>();
        icon_->SetSize(SkSize::Make(22, 22));
        AddChild(icon_);
        name_ = Line(*this, "", 13);
        name_->SetAttribute("id", "change-path");
        Grow(*name_);
        kind_ = Line(*this, "", 12);
        kind_->SetAttribute("id", "change-kind");
    }

    /**
     * @brief Read cached metadata only. Deleted items use the older endpoint's type.
     * @param path Absolute historical path.
     * @param type Resolved change and file type.
     */
    void Bind(const std::string& path, ChangeType type) {
        const auto art = type.folder_ ? std::string_view("images/folder.svg") : FileIcon(path);
        if (art_ != art) {
            art_ = art;
            (void)icon_->LoadBundledFile(DisplayPath(Platform::Assets() / HostPath(art)));
        }
        name_->SetText(std::string_view(path).substr(1));
        name_->SetAttribute("accessibility-label", path);
        const bool added   = type.kind_ == ChangeKind::ADDED;
        const bool removed = type.kind_ == ChangeKind::DELETED;
        kind_->SetText(Text(added ? "changeNew" : removed ? "changeGone" : "changeEdit"));
        kind_->SetTextColor(added ? kGreen : removed ? kRemoved : kLink);
    }

private:

    /**
     * @brief Reusable glyph, its currently loaded asset and two text columns.
     */
    std::shared_ptr<UI::SvgView> icon_;
    std::string                  art_;
    Label                        name_;
    Label                        kind_;
};

/**
 * @brief Bind the filtered list without duplicating the original path strings.
 */
struct ChangeView : std::enable_shared_from_this<ChangeView> {
    /**
     * @brief Bind search slices to the application's UI loop.
     * @param app Event loop that outlives this dialog.
     */
    explicit ChangeView(UI::Application& app) : app_(app) {
    }

    /**
     * @brief Immutable rows and selected row indices, never a second copy of the paths.
     */
    Comparison               data_;
    std::vector<std::size_t> matches_;
    /**
     * @brief Dialog controls are referenced weakly so closing the window releases its model.
     */
    std::weak_ptr<UI::ListView>             list_;
    std::weak_ptr<UI::Label>                message_;
    std::weak_ptr<UI::Label>                count_;
    std::array<std::weak_ptr<UI::Label>, 3> totals_;
    /**
     * @brief UI scheduler and latest search state. Only one continuation may be pending.
     */
    UI::Application&           app_;
    std::string                query_;
    std::array<std::size_t, 3> counts_{};
    std::size_t                cursor_  = 0;
    bool                       ready_   = false;
    bool                       pending_ = false;

    /**
     * @brief Replace the result rows after a filter edit or job completion.
     * @param query Committed query text.
     */
    void Filter(std::string_view query) {
        auto list    = list_.lock();
        auto count   = count_.lock();
        auto message = message_.lock();
        if (!ready_ || !list || !count || !message) {
            return;
        }
        // Detach the old index mapping before editing its backing vector.
        (void)list->SetItems(0, {}, {});
        matches_.clear();
        cursor_ = 0;
        query_  = query;
        counts_ = query.empty() ? data_.counts_ : std::array<std::size_t, 3>{};
        if (query.empty()) {
            Publish();
            return;
        }
        if (!pending_) {
            Scan();
        } else {
            Waiting();
        }
    }

    /**
     * @brief Hide stale totals while the latest query is being processed.
     */
    void Waiting() {
        if (auto caption = count_.lock()) {
            caption->SetText(Text("changeSearching"));
        }
        for (auto& weak : totals_) {
            if (auto label = weak.lock()) {
                label->SetText("");
            }
        }
        if (auto message = message_.lock()) {
            message->SetVisible(false);
        }
    }

    /**
     * @brief Yield between batches so typing, scrolling and closing remain responsive.
     */
    void Scan() {
        using namespace std::chrono;
        const auto until = steady_clock::now() + milliseconds(2);
        const auto stop  = std::min(data_.paths_.size(), cursor_ + 1024);
        while (cursor_ < stop) {
            const auto i = cursor_++;
            if (Contains(data_.paths_[i], query_)) {
                matches_.push_back(i);
                ++counts_[static_cast<std::size_t>(data_.types_[i].kind_)];
            }
            if ((cursor_ & 63) == 0 && steady_clock::now() >= until) {
                break;
            }
        }
        if (cursor_ == data_.paths_.size()) {
            Publish();
            return;
        }
        Waiting();
        pending_ = app_.StartTimer(milliseconds(1), false, [weak = weak_from_this()] {
            if (auto self = weak.lock()) {
                self->pending_ = false;
                if (!self->query_.empty()) {
                    self->Scan();
                }
            }
        }) != 0;
        if (!pending_) {
            if (auto caption = count_.lock()) {
                caption->SetText(Text("error"));
            }
        }
    }

    /**
     * @brief Publish the final counts and virtual rows together for the current query.
     */
    void Publish() {
        auto list    = list_.lock();
        auto count   = count_.lock();
        auto message = message_.lock();
        if (!list || !count || !message) {
            return;
        }
        constexpr std::array keys{"changeNew", "changeEdit", "changeGone"};
        for (std::size_t i = 0; i < keys.size(); ++i) {
            if (auto label = totals_[i].lock()) {
                label->SetText(Text(keys[i]) + " " + std::to_string(counts_[i]));
                label->SetTextColor(counts_[i] ? std::array{kGreen, kLink, kRemoved}[i] : kQuiet);
            }
        }
        const auto size = query_.empty() ? data_.paths_.size() : matches_.size();
        count->SetText(std::to_string(size) + " " + Text(size == 1 ? "changeOne" : "changeTotal"));
        const bool bound = list->SetItems(
            size,
            [] { return std::make_shared<ChangeRow>(); },
            [self = shared_from_this(), filtered = !query_.empty()](
                UI::Element& row, std::size_t index) {
                const auto i = filtered ? self->matches_[index] : index;
                static_cast<ChangeRow&>(row).Bind(self->data_.paths_[i], self->data_.types_[i]);
            });
        list->ScrollTo(0);
        message->SetText(
            !bound ? Text("error") : Text(data_.paths_.empty() ? "noDiff" : "changeNone"));
        message->SetVisible(!bound || !size);
    }

    /**
     * @brief Replace the loading state or report a failed read without showing partial rows.
     * @param field Current search text, including edits before the scan ended.
     * @param status Comparison result.
     * @param data Complete rows on success.
     */
    void Finish(const UI::TextField& field, Status status, Comparison data) {
        if (status != Status::SUCCESS) {
            if (auto message = message_.lock()) {
                message->SetText(Explain(status));
                message->SetTextColor(kRisk);
            }
            return;
        }
        data_  = std::move(data);
        ready_ = true;
        Filter(field.GetText());
    }
};

/**
 * @brief Collect small comparisons promptly without waiting for the periodic disk poll.
 * @param desktop Session owner.
 * @param owner Lifetime of this exact dialog.
 */
void CheckComparison(Desktop& desktop, std::weak_ptr<ChangeView> owner) {
    (void)desktop.app_.StartTimer(std::chrono::milliseconds(16), false, [&desktop, owner] {
        if (owner.expired() || !desktop.disk_ || desktop.window_->IsClosed()) {
            return;
        }
        auto& task = desktop.disk_->comparison_;
        task.Poll();
        if (task.Active()) {
            CheckComparison(desktop, owner);
        }
    });
}

}  // namespace

/**
 * @brief Present searchable changes between two immutable snapshots.
 * @param desktop Active session.
 * @param from Baseline snapshot.
 * @param to Selected snapshot.
 */
void Changes(Desktop& desktop, std::int64_t from, std::int64_t to) {
    const auto caption =
        Text("compared") + "   v" + std::to_string(from) + "  →  v" + std::to_string(to);
    auto form   = Form(caption);
    auto model  = std::make_shared<ChangeView>(desktop.app_);
    auto search = Box(*form, 6, true);
    Style(
        *search,
        {
            {       "height", "34"},
            {"corner-radius",  "8"},
            { "padding-left", "11"},
            {"padding-right",  "5"}
    });
    search->SetPhysicalBorder(1, kRule);
    search->SetBackground(0xff1d1d1d);
    Art(*search, "icons/Search.svg", 15);
    auto query = Input(*search, Text("changeSearch"));
    query->SetBackground(SK_ColorTRANSPARENT);
    query->SetPhysicalBorder(0, SK_ColorTRANSPARENT);
    Grow(*query);
    Style(
        *query,
        {
            {   "outline-width",         "0"},
            {"hover-background", "#00000000"},
            {"focus-background", "#00000000"},
            {         "padding",         "0"}
    });
    auto clear = Act(*search, "", {}, 0xff1d1d1d, "X");
    Style(
        *clear,
        {
            {                 "id",      "change-clear"},
            {          "icon-size",                "14"},
            {              "width",                "24"},
            {             "height",                "24"},
            {            "padding",                 "0"},
            {"accessibility-label", Text("clearSearch")}
    });
    clear->SetVisible(false);
    query->AddEventListener("focus", [](UI::ViewEvent& event) {
        if (auto frame = event.GetTarget().GetParent()) {
            frame->SetPhysicalBorder(1, 0xff75aaff);
        }
    });
    query->AddEventListener("blur", [](UI::ViewEvent& event) {
        if (auto frame = event.GetTarget().GetParent()) {
            frame->SetPhysicalBorder(1, kRule);
        }
    });
    clear->SetOnClick([model, input = std::weak_ptr(query), button = std::weak_ptr(clear)] {
        if (auto field = input.lock()) {
            (void)field->RequestFocus();
            (void)field->SetText("");
            model->Filter("");
        }
        if (auto control = button.lock()) {
            control->SetVisible(false);
        }
    });
    query->SetAttribute("id", "change-search");
    query->SetAttribute("height", "30");
    query->SetAttribute("accessibility-label", Text("changeSearch"));
    auto stats = Box(*form, 16, true);
    auto count = Line(*stats, desktop.selected_, 13);
    count->SetAttribute("id", "change-count");
    Grow(*count);
    model->count_ = count;
    constexpr std::array colors{kGreen, kLink, kRemoved};
    for (std::size_t i = 0; i < colors.size(); ++i) {
        auto label = Line(*stats, "", 12, colors[i]);
        label->SetAttribute("id", "change-total-" + std::to_string(i));
        model->totals_[i] = label;
    }
    auto box = Box(*form);
    Style(
        *box,
        {
            {       "height", "281"},
            {"corner-radius",  "10"},
            {      "padding",   "5"}
    });
    box->SetBackground(0xff202020);
    box->SetPhysicalBorder(1, 0xff363636);
    auto list = VirtualList(*box, 0, 38, desktop.Motion(), {}, {});
    if (!list) {
        desktop.Refresh(Text("error"));
        return;
    }
    list->SetAttribute("id", "change-list");
    model->list_ = list;
    auto message = Line(*box, Text("changeReading"), 13, kQuiet);
    Style(
        *message,
        {
            {        "id", "change-message"},
            {  "position",       "absolute"},
            {     "width",           "100%"},
            {       "top",            "125"},
            {"text-align",         "center"}
    });
    model->message_ = message;
    query->SetOnTextChanged([model, clear](UI::TextField& field) {
        clear->SetVisible(!field.GetText().empty());
        model->Filter(field.GetText());
    });
    (void)Present(
        desktop, form, caption, Text("done"), [] { return std::string{}; }, false, kChangesWidth);
    if (!desktop.modal_ || desktop.modal_->IsClosed()) {
        return;
    }
    auto done = [weak = std::weak_ptr(model), input = std::weak_ptr(query)](
                    Status status, Comparison data) {
        auto view  = weak.lock();
        auto field = input.lock();
        if (view && field && field->GetElementHost()) {
            view->Finish(*field, status, std::move(data));
        }
    };
    auto& disk = *desktop.disk_;
    disk.comparison_.Poll();
    const auto result = disk.comparison_.Start(
        disk.Catalog(), disk.Connection(), desktop.selected_, from, to, model, done);
    if (result != Status::SUCCESS) {
        done(result, {});
    } else {
        CheckComparison(desktop, model);
    }
}

}  // namespace XOS::PocketFolder::Detail
