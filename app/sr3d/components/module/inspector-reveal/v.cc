/**
 * @file v.cc
 * @brief Animate inspector height on the display clock without scaling text or controls.
 */

#include "v.h"
#include "../toggle-cell/v.h"
#include "components/ui/view/controller/basic/switch.h"

#include "include/core/SkCanvas.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"

#include <algorithm>
#include <cmath>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Match only reveal anchors, never arbitrary parameters with a similar caption.
 */
constexpr Key kPrefix = "inspector-reveal-";

/**
 * @brief Retain drawing commands during exit without keeping live fields or event handlers.
 */
class ClosingBody final : public UI::Element {
public:

    /**
     * @brief Record one local body, reusing the same picture across interrupted exits.
     * @param body Outgoing unscaled fields, already measured at their natural width.
     * @param scale Window pixels per logical unit, including fractional desktop scaling.
     */
    ClosingBody(UI::Element& body, SkSize scale) : scale_(scale) {
        const auto bounds = body.GetBounds();
        SetHeight(bounds.height());
        SetAttribute("flex-shrink", "0");
        SetEnabled(false);
        if (const auto* exit = dynamic_cast<const ClosingBody*>(&body)) {
            picture_ = exit->picture_;
            scale_   = exit->scale_;
            return;
        }
        SkPictureRecorder recorder;
        /*
         * Match the live canvas so a single device pixel stays that thin during exit.
         */
        auto* canvas = recorder.beginRecording(
            bounds.width() * scale_.width(), bounds.height() * scale_.height());
        canvas->scale(scale_.width(), scale_.height());
        canvas->translate(-bounds.left(), -bounds.top());
        body.Paint(*canvas);
        picture_ = recorder.finishRecordingAsPicture();
    }

private:

    /**
     * @brief The parent clips the picture to its shrinking visible portion.
     * @param canvas Local display surface.
     * @param bounds Original body area.
     */
    void OnDraw(SkCanvas& canvas, const SkRect& bounds) override {
        if (picture_ && !bounds.isEmpty()) {
            const auto local = SkMatrix::Scale(1.f / scale_.width(), 1.f / scale_.height());
            canvas.drawPicture(picture_.get(), &local, nullptr);
        }
    }

    /**
     * @brief Immutable drawing released when the short exit completes or is interrupted.
     */
    sk_sp<SkPicture> picture_;
    SkSize           scale_;
};

/**
 * @brief Drop the temporary exit image and restore intrinsic sizing for future layouts.
 * @param element Only the local clip, never the surrounding panel or scroll view.
 */
void Finish(UI::Element& element) {
    auto&      slot     = static_cast<UI::ElementGroup&>(element);
    const auto children = slot.GetChildren();
    if (!children.empty() && dynamic_cast<ClosingBody*>(children.front().get())) {
        static_cast<void>(slot.RemoveChild(*children.front()));
    }
    slot.SetAttribute("height", "auto");
}

/**
 * @brief Animate a changed clip or resume one interrupted by a declarative rebuild.
 * @param prior Last committed layout of the same slot.
 * @param slot New slot containing either a natural-height body or no live children.
 * @param scale Window pixels per logical unit.
 * @return True if this clip is handling the transition of its entire subtree.
 */
bool Retarget(const UI::ElementGroup& prior, UI::ElementGroup& slot, SkSize scale) {
    const auto  old     = prior.GetChildren();
    const bool  opening = !slot.GetChildren().empty();
    const float start   = prior.GetBounds().height();
    if (opening) {
        if (!old.empty() && !dynamic_cast<ClosingBody*>(old.front().get()) &&
            start >= old.front()->GetBounds().height()) {
            return false;
        }
    } else {
        if (old.empty() || start <= 0) {
            return false;
        }
        slot.AddChild(std::make_shared<ClosingBody>(*old.front(), scale));
    }

    /*
     * Keep the controls anchored at the top. The unshrunk child provides the
     * actual target after Yoga resolves width, translation and font metrics.
     */
    slot.SetHeight(start);
    const auto curve = UI::Easing::CubicBezier(.23, .72, .22, 1).value_or(UI::Easing::EaseOut());
    const auto id    = slot.Animate(
        std::chrono::milliseconds(opening ? 215 : 155),
        curve,
        [start, opening](UI::Element& element, double progress) {
            const auto body = static_cast<UI::ElementGroup&>(element).GetChildren();
            if (!body.empty()) {
                const float end = opening ? body.front()->GetBounds().height() : 0.f;
                element.SetHeight(std::lerp(start, end, float(progress)));
            }
        },
        Finish);
    if (!id) {
        Finish(slot);
    }
    return true;
}

}

/**
 * @brief Give optional rows a constant top anchor without retaining hidden controls.
 * @param key Unique, stable group name.
 * @param body Dependent content or no value for an inactive setting.
 * @return An auto-height clip, empty when the setting is off.
 */
Node RevealBody(Key key, std::optional<Node> body) {
    if (body) {
        body->Attr("flex-shrink", 0);
    }
    return Build::Column()
        .Id(std::string(kPrefix) + std::string(key))
        .Attr("flex-shrink", 0)
        .Attr("clip-to-outline", true)
        .OnCreate([](UI::Element& clip) {
            /*
             * Give Yoga an unbounded main axis for child measurement even at
             * zero clip height. Scrolling still belongs to the inspector alone.
             */
            clip.EditLayout([](YGNodeRef node) { YGNodeStyleSetOverflow(node, YGOverflowScroll); });
        })
        .Children(std::move(body));
}

/**
 * @brief Match within this inspector only. An absent previous key means a new context.
 * @param previous Prior property list.
 * @param current Incoming branch, excluding unrelated dashboard and scene tree controls.
 * @param scale Window pixels per logical unit.
 */
void TransitionBodies(const UI::ElementGroup& previous, UI::ElementGroup& current, SkSize scale) {
    for (const auto& child : current.GetChildren()) {
        const auto id = child->GetId();
        if (!id.empty()) {
            if (auto* control = dynamic_cast<UI::Switch*>(child.get())) {
                const auto old = std::dynamic_pointer_cast<UI::Switch>(previous.FindViewById(id));
                if (old) {
                    control->TransitionFrom(*old);
                }
                continue;
            }
        }
        auto* group = dynamic_cast<UI::ElementGroup*>(child.get());
        if (!group) {
            continue;
        }
        if (id.starts_with(kTogglePrefix)) {
            const auto old = std::dynamic_pointer_cast<UI::ElementGroup>(previous.FindViewById(id));
            if (old) {
                TransitionMark(*old, *group);
            }
            continue;
        }
        if (id.starts_with(kPrefix)) {
            const auto prior =
                std::dynamic_pointer_cast<UI::ElementGroup>(previous.FindViewById(id));
            if (!prior || Retarget(*prior, *group, scale)) {
                continue;
            }
        }
        TransitionBodies(previous, *group, scale);
    }
}

}
