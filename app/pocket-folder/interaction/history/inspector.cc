/**
 * @file inspector.cc
 * @brief Display immutable revision metadata and a bounded preview of adjacent changes.
 */

#include "../../biz/history/version-log.h"
#include "../shared/workspace-art.h"
#include "inspector.h"
#include "thumbnail.h"
#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../files/file-icon.h"
#include "../files/preview.h"

#include <algorithm>
#include <array>
#include <components/ui/intl/localization-manager.h>

namespace XOS::PocketFolder::Detail {

namespace {

/**
 * @brief Resolve a changed path at both retained endpoints, including deleted files.
 * @param desktop Active session for opening a selected change.
 * @param owner Workspace borrowed only during inspection.
 * @param groups Modified, new and removed rows in display order.
 * @param photo First visible image that exists in the selected snapshot.
 * @param path Absolute path in the changed set.
 * @param previous Older snapshot identifier.
 * @param version Selected snapshot identifier.
 * @return SUCCESS after adding a row or an endpoint error.
 */
Status ChangeRow(
    Desktop&                    desktop,
    Workspace&                  owner,
    const std::array<Panel, 3>& groups,
    Panel&                      photo,
    const std::string&          path,
    std::int64_t                previous,
    std::int64_t                version) {
    Strata::Version left;
    Strata::Version right;
    const auto      from = owner.At(previous).Stat(path, left);
    const auto      to   = owner.At(version).Stat(path, right);
    if (from != Status::SUCCESS && from != Status::NOT_FOUND) {
        return from;
    }
    if (to != Status::SUCCESS && to != Status::NOT_FOUND) {
        return to;
    }
    if (from == Status::NOT_FOUND && to == Status::NOT_FOUND) {
        return Status::NOT_FOUND;
    }
    const bool  added   = from == Status::NOT_FOUND;
    const bool  deleted = to == Status::NOT_FOUND;
    const auto& entry   = deleted ? left : right;
    const bool  folder  = (entry.mode_ & 0170000) == 0040000;
    auto        line    = Box(*groups[deleted ? 2 : added ? 1 : 0], 9, true);
    line->SetAttribute("height", "36");
    line->SetAttribute("corner-radius", "6");
    const auto icon = folder ? "images/folder.svg" : FileIcon(path);
    if (!photo && !deleted && icon == "files/photo.svg") {
        photo = Box(*line);
        Art(*photo, icon, 21);
    } else {
        Art(*line, icon, 21);
    }
    auto name = Line(*line, std::string_view(path).substr(1));
    Grow(*name);
    name->SetAttribute("id", "diff-path");
    auto state = Line(
        *line,
        Text(
            added     ? "changeNew"
            : deleted ? "changeGone"
                      : "changeEdit"),
        12,
        added     ? kGreen
        : deleted ? kRemoved
                  : kLink);
    state->SetAttribute("id", added ? "diff-added" : deleted ? "diff-deleted" : "diff-modified");
    const auto source = deleted ? previous : version;
    auto       open =
        RowAction(*line, path + " · v" + std::to_string(source), [&desktop, path, source, folder] {
            if (folder) {
                Browse(desktop, source, path);
            } else {
                PreviewFile(desktop, path, source);
            }
        });
    open->SetAttribute("id", added ? "open-added" : deleted ? "open-deleted" : "open-modified");
    return Status::SUCCESS;
}

/**
 * @brief Compare against the actual predecessor even if a search hides it.
 * @param desktop Active session.
 * @param list Scrollable content column.
 * @param image Cover area for a small photo from the selected revision.
 * @param previous Previous retained snapshot.
 * @param version Selected snapshot.
 * @return Full cover file path for preview, or empty if there is no cover.
 */
std::string
Preview(Desktop& desktop, Group& list, Group& image, std::int64_t previous, std::int64_t version) {
    Rule(list);
    if (!previous) {
        Paragraph(list, Text("firstRetained"))->SetAttribute("margin-top", "15");
        return {};
    }
    auto head = Box(list, 3, true);
    head->SetAttribute("height", "40");
    const auto caption = UI::LocalizationManager::GetInstance()
                             .Format(
                                 "versus",
                                 {
                                     {"previous", std::to_string(previous)}
    })
                             .value_or("v" + std::to_string(previous));
    auto       label   = Line(*head, Text("fileChangesTitle"));
    label->SetAttribute("font-weight", "500");
    auto count = Line(*head, "", 12, kQuiet);
    count->SetAttribute("margin-left", "5");
    Grow(*Box(*head));
    auto link = Box(*head, 3, true);
    Style(
        *link,
        {
            {       "height", "28"},
            {"corner-radius",  "5"}
    });
    auto compare = Line(*link, caption, 12, kQuiet);
    compare->SetAttribute("id", "diff-previous");
    auto more = RowAction(
        *link, caption, [&desktop, previous, version] { Changes(desktop, previous, version); });
    more->SetAttribute("id", "diff-all");
    const std::array         groups{Box(list), Box(list), Box(list)};
    Panel                    photo;
    std::size_t              cover   = 0;
    bool                     partial = false;
    std::vector<std::string> paths;
    const auto               status = desktop.disk_->Use(desktop.selected_, [&](Workspace& owner) {
        auto result = owner.PreviewDiff(previous, version, paths, partial);
        if (result != Status::SUCCESS) {
            return result;
        }
        for (std::size_t i = 0; i < std::min<std::size_t>(3, paths.size()); ++i) {
            if (!photo) {
                cover = i;
            }
            result = ChangeRow(desktop, owner, groups, photo, paths[i], previous, version);
            if (result != Status::SUCCESS) {
                return result;
            }
        }
        return Status::SUCCESS;
    });
    if (status != Status::SUCCESS) {
        Paragraph(list, Explain(status))->SetTextColor(kRisk);
        return {};
    }
    if (photo) {
        ShowThumbnail(desktop, image, *photo, version, paths[cover]);
    }
    if (partial) {
        Line(list, Text("partialDiff"), 12, kQuiet);
    } else {
        count->SetText(std::to_string(paths.size()));
        if (paths.empty()) {
            Paragraph(list, Text("noDiff"));
        }
    }
    return photo ? paths[cover] : std::string{};
}

}  // namespace

/**
 * @brief Replace only the inspector and preserve the current scroll position.
 * @param desktop Active session.
 * @param slot Fixed right rail.
 * @param item Selected saved version.
 * @param previous Next older retained version before filtering or zero for the earliest.
 */
void InspectVersion(
    Desktop&                desktop,
    Group&                  slot,
    const Strata::Snapshot& item,
    std::int64_t            previous) {
    if (!slot.GetChildren().empty()) {
        (void)slot.RemoveChild(*slot.GetChildren().front());
    }
    const auto version = item.version_;
    const auto caption = VersionCaption(item);
    const auto name    = caption.empty() ? Text("saved") : caption;
    auto       panel   = Box(slot);
    Grow(*panel);
    Style(
        *panel,
        {
            {  "padding-left", "18"},
            { "padding-right", "18"},
            {"padding-bottom", "15"}
    });
    auto heading = Box(*panel, 6, true);
    heading->SetAttribute("height", "44");
    auto revision = Line(*heading, Text("revision"), 13);
    revision->SetAttribute("font-weight", "500");
    Grow(*revision);
    Art(*heading, "icons/LockKeyhole.svg", 13);
    Line(*heading, Text("historyReadOnly"), 12, kQuiet);
    auto content = Scroll(*panel);
    content->SetAttribute("padding-right", "0");
    auto image = Box(*content);
    Style(
        *image,
        {
            {         "height",    "135"},
            {    "align-items", "center"},
            {"justify-content", "center"},
            {  "corner-radius",     "10"}
    });
    image->SetBackgroundGradient(22, 0xff203952, 0xff302e48);
    WorkspaceArt(*image, desktop.disk_->Color(desktop.selected_), 118);
    auto browse = [&desktop, version, name] { Browse(desktop, version, "/", name); };
    auto title  = Box(*content, 6);
    Style(
        *title,
        {
            {   "margin-top", "14"},
            {"margin-bottom", "19"}
    });
    auto headingText = Line(*title, name, 17, 0xffeeeeee);
    headingText->SetAttribute("id", "history-title");
    headingText->SetAttribute("font-weight", "500");
    Line(*title, "v" + std::to_string(version) + "   ·   " + ShortDate(item.time_), 12, kQuiet);
    if (!item.message_.empty()) {
        Paragraph(*title, item.message_)->SetAttribute("id", "history-note");
    }
    const auto cover = Preview(desktop, *content, *image, previous, version);
    if (cover.empty()) {
        RowAction(*image, Text("browse"), browse);
    } else {
        RowAction(*image, cover, [&desktop, cover, version] {
            PreviewFile(desktop, cover, version);
        })->SetAttribute("id", "open-cover");
    }

    Rule(*panel);
    auto actions = Box(*panel, 8, true);
    actions->SetAttribute("margin-top", "14");
    auto open = Act(*actions, Text("browse"), browse, kControl, "FolderOpen");
    open->SetAttribute("id", "browse-version");
    auto restore = Act(
        *actions,
        Text("restoreAction"),
        [&desktop, version, name] { ConfirmRestore(desktop, version, name); },
        kControl,
        "RotateCcw");
    restore->SetTextColor(kLink);
    restore->SetAttribute("id", "restore-version");
    for (const auto& button : {open, restore}) {
        Grow(*button);
        button->SetAttribute("padding-horizontal", "5");
    }
    Reveal(*panel, desktop.Motion());
}

}  // namespace XOS::PocketFolder::Detail
