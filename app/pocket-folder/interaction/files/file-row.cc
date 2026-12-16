/**
 * @file file-row.cc
 * @brief Recycle list and grid content without retaining previous image requests.
 */

#include "file-row.h"
#include "file-icon.h"
#include "../shared/hairline.h"
#include "../../platform/desktop.h"
#include "../../biz/settings/files.h"

namespace XOS::PocketFolder {

/**
 * @brief Construct one persistent set of cells for a list entry or tile.
 * @param grid True for a tile inside a virtual row.
 */
FileRow::FileRow(bool grid) {
    Style(
        *this,
        {
            {       "align-items",                "center"},
            {     "corner-radius",                     "9"},
            {"padding-horizontal",                    "10"},
            {               "gap",        grid ? "9" : "8"},
            {    "flex-direction", grid ? "column" : "row"},
            {   "justify-content",                "center"}
    });
    if (grid) {
        Grow(*this);
        SetAttribute("height", "147");
        SetAttribute("corner-radius", "12");
        SetAttribute("padding-top", "6");
    }
    frame_ = Box(*this);
    Style(
        *frame_,
        {
            {          "width", grid ? "82" : "39"},
            {         "height", grid ? "56" : "31"},
            {    "align-items",           "center"},
            {"justify-content",           "center"}
    });
    icon_ = std::make_shared<UI::SvgView>();
    icon_->SetSize(grid ? SkSize::Make(54, 54) : SkSize::Make(32, 31));
    frame_->AddChild(icon_);
    name_ = Line(*this, "");
    name_->SetAttribute("text-overflow", "ellipsis");
    if (grid) {
        name_->SetAttribute("max-width", "100%");
        name_->SetFontSize(14);
        name_->SetAttribute("font-weight", "500");
        detail_ = Line(*this, "", 12, kQuiet);
    } else {
        Grow(*name_);
        name_->SetAttribute("min-width", "89");
        modified_ = Line(*this, "", 12, kQuiet);
        modified_->SetAttribute("width", "129");
        detail_ = Line(*this, "", 12, kQuiet);
        detail_->SetAttribute("width", "93");
        kind_ = Line(*this, "", 12, kQuiet);
        kind_->SetAttribute("width", "53");
        for (const auto& label : {modified_, detail_, kind_}) {
            label->SetAttribute("flex-shrink", "1");
        }
        rule_ = std::make_shared<Hairline>(0xff292929);
        Style(
            *rule_,
            {
                {"position", "absolute"},
                {    "left",       "13"},
                {   "right",       "13"},
                {  "bottom",        "0"}
        });
        AddChild(rule_);
        preview_ = Act(*this, "", {}, kSidebar, "ChevronRight");
        Style(
            *preview_,
            {
                {           "width",        "25"},
                {          "height",        "26"},
                {         "padding",         "3"},
                {       "icon-size",        "14"},
                {"hover-background", "#20ffffff"}
        });
    }
    open_ = RowAction(*this, "", {}, false, grid ? 0 : 37);
}

/**
 * @brief Rebind all visible content, actions and accessibility labels.
 * @param name File basename.
 * @param art Vector asset path.
 * @param detail Size or folder indicator.
 * @param action Action for the current path.
 * @param modified Modification date.
 * @param selected Highlight this row.
 * @param preview Independent trailing preview action when available.
 */
void FileRow::Bind(
    const std::string&    name,
    std::string_view      art,
    const std::string&    detail,
    std::function<void()> action,
    std::string_view      modified,
    bool                  selected,
    std::function<void()> preview) {
    // A selection change rebinds the same visible cell. Keep its in-flight
    // request or completed image until a different entry takes its place.
    if (photo_ && (name_->GetText() != name || art_ != art || detail_->GetText() != detail ||
                   (modified_ && modified_->GetText() != modified))) {
        (void)frame_->RemoveChild(*photo_);
        photo_.reset();
    }
    if (art_ != art) {
        art_ = art;
        (void)icon_->LoadBundledFile(DisplayPath(Platform::Assets() / HostPath(art)));
        if (kind_) {
            kind_->SetText(FileKind(art));
        }
    }
    name_->SetText(name);
    detail_->SetText(detail);
    if (preview_) {
        modified_->SetText(modified);
        rule_->SetVisible(!selected);
        preview_->SetAttribute(
            "accessibility-label",
            Text(art.starts_with("images/") ? "open" : "previewFile") + " " + name);
        preview_->SetOnClick(preview ? std::move(preview) : action);
    }
    open_->SetAttribute("accessibility-label", name);
    open_->SetAttribute("id", "file-select-" + name);
    open_->SetOnClick(std::move(action));
    SetBackground(selected ? kSelected : preview_ ? kCanvas : kPaper);
    SetPhysicalBorder(selected || !preview_ ? 1 : 0, selected ? 0xff414141 : kRule);
    SetAttribute("hover-background", selected ? "#3b3b3b" : "#262626");
}

/**
 * @brief Overlay the fallback icon with a unique weakly addressed image host.
 * @return A new host only when a request is needed.
 */
Panel FileRow::Photo() {
    if (photo_) {
        return {};
    }
    photo_ = Box(*frame_);
    Style(
        *photo_,
        {
            {"position", "absolute"},
            {     "top",        "0"},
            {    "left",        "0"},
            {   "width",     "100%"},
            {  "height",     "100%"}
    });
    return photo_;
}

}  // namespace XOS::PocketFolder
