/**
 * @file thumbnail.cc
 * @brief Defer snapshot previews until selection settles and decode on a bounded worker.
 */

#include "thumbnail.h"
#include "../shared/motion.h"

#include <common/thread/task-thread.h>
#include <components/ui/view/controller/basic/image.h>
#include "../shared/preview-image.h"
#include <include/core/SkImage.h>

namespace XOS::PocketFolder::Detail {

namespace {

/**
 * @brief Bound the encoded bytes retained by one preview request.
 */
constexpr std::size_t kMaxBytes = 4 * 1024 * 1024;

/**
 * @brief Share one decoded frame between the preview and the matching change row.
 */
struct Targets {
    std::weak_ptr<UI::ImageView> cover_;
    std::weak_ptr<UI::ImageView> small_;
    std::weak_ptr<Group>         expand_;
};

}  // namespace

/**
 * @brief Attach an optional snapshot image to the newly selected inspector.
 * @param desktop Active session owning the UI event loop.
 * @param box Preview frame with a folder fallback and a read-only browse action.
 * @param icon Matching file icon in the change list.
 * @param version Immutable revision to read. The live path is never consulted.
 * @param path Absolute file name in the snapshot.
 */
void ShowThumbnail(
    Desktop&           desktop,
    Group&             box,
    Group&             icon,
    std::int64_t       version,
    const std::string& path) {
    auto view = std::make_shared<UI::ImageView>();
    Style(
        *view,
        {
            {     "position", "absolute"},
            {          "top",        "0"},
            {         "left",        "0"},
            {        "width",     "100%"},
            {       "height",     "100%"},
            {"corner-radius",       "10"}
    });
    view->SetCover(true);
    view->SetClipToOutline(true);
    view->SetVisible(false);
    box.AddChild(view);
    auto small = std::make_shared<UI::ImageView>();
    Style(
        *small,
        {
            {     "position", "absolute"},
            {          "top",        "0"},
            {         "left",        "0"},
            {        "width",       "21"},
            {       "height",       "21"},
            {"corner-radius",        "5"}
    });
    small->SetCover(true);
    small->SetClipToOutline(true);
    small->SetVisible(false);
    icon.AddChild(small);
    auto expand = Box(box);
    Style(
        *expand,
        {
            {       "position", "absolute"},
            {          "right",        "7"},
            {         "bottom",        "7"},
            {          "width",       "24"},
            {         "height",       "24"},
            {  "corner-radius",        "7"},
            {    "align-items",   "center"},
            {"justify-content",   "center"}
    });
    expand->SetBackground(0x88000000);
    Art(*expand, "icons/Expand.svg", 14);
    expand->SetVisible(false);
    const Targets target{view, small, expand};
    const auto    identity = desktop.disk_->Scope(desktop.selected_);
    if (identity.empty()) {
        return;
    }
    /*
     * The timer only borrows the workspace on the UI thread. A superseded view
     * releases the destination and never receives a later selection's pixels.
     */
    (void)desktop.app_.StartTimer(
        std::chrono::milliseconds(75), false, [&desktop, identity, version, path, target] {
            if (target.cover_.expired() || desktop.page_ != Page::HISTORY || !desktop.disk_ ||
                desktop.revision_ != version ||
                desktop.disk_->Scope(desktop.selected_) != identity) {
                return;
            }
            static const auto worker = Common::TaskThread::Start(2);
            if (!worker) {
                return;
            }
            std::vector<unsigned char> bytes;
            auto result = desktop.disk_->Use(desktop.selected_, [&](Workspace& owner) {
                return owner.At(version).ReadFile(path, bytes, kMaxBytes);
            });
            if (result != Status::SUCCESS || bytes.empty()) {
                return;
            }
            const auto origin = desktop.app_.GetTaskRunner();
            const auto motion = desktop.Motion();
            (void)worker.GetValue()->TryPost([target, bytes = std::move(bytes), origin, motion] {
                if (target.cover_.expired()) {
                    return;
                }
                auto image =
                    DecodeArtwork({reinterpret_cast<const char*>(bytes.data()), bytes.size()}, 576);
                if (!image || target.cover_.expired()) {
                    return;
                }
                (void)origin.TryPost(
                    Common::SequencedTaskRunner::Task(
                        [target, motion, image = std::move(image)]() mutable {
                            if (auto current = target.cover_.lock()) {
                                if (auto tile = target.small_.lock()) {
                                    tile->SetBackground(ArtworkBackdrop(*image));
                                    tile->SetImage(image);
                                    tile->SetVisible(true);
                                }
                                if (auto glyph = target.expand_.lock()) {
                                    glyph->SetVisible(true);
                                }
                                current->SetBackground(ArtworkBackdrop(*image));
                                current->SetImage(std::move(image));
                                current->SetAttribute("id", "history-thumbnail");
                                current->SetVisible(true);
                                if (motion) {
                                    Enter(*current, 0, 0, .6f);
                                }
                            }
                        }));
            });
        });
}

}  // namespace XOS::PocketFolder::Detail
