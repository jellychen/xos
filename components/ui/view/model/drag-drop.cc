/**
 * @file drag-drop.cc
 * @brief Transfer application-owned payloads between participating views during a drag.
 */

#include "drag-drop.h"
#include "drop-receiver.h"

#include "../base/element-host.h"
#include "../base/element.h"

#include <utility>

namespace XOS::UI {
namespace {
/**
 * @brief Check whether the element can participate in a drag session.
 * @param view View involved in this operation.
 * @return True if the operation succeeds.
 */
bool Available(const Element& view) {
    for (auto* item = &view; item; item = item->GetParent()) {
        if (!item->IsVisible() || !item->IsEnabled()) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Check the interaction state of the candidate drop target.
 * @param window Native window associated with the operation.
 * @return True if the operation succeeds.
 */
bool Interactive(const std::shared_ptr<Window>& window) {
    return window && !window->IsClosed() && !window->IsInputBlocked();
}
}

/**
 * @brief Source, payload and feedback retained until a drag ends or is cancelled.
 */
struct DragDrop::Session {
    /**
     * @brief Origin of the data retained for the current operation.
     */
    std::weak_ptr<Element> source_;

    /**
     * @brief Weak reference to the origin so the drag drop does not extend its lifetime.
     */
    std::weak_ptr<Window> origin_;

    /**
     * @brief Data offered to a prospective drop target.
     */
    std::any payload_;

    /**
     * @brief Temporary feedback shown before committing a change.
     */
    std::weak_ptr<Receiver> preview_;

    /**
     * @brief Whether this session uses platform drag facilities.
     */
    bool native_ = false;
};

/**
 * @brief Associate a new entry with its owner.
 * @param target Destination of the operation.
 * @param callbacks Callbacks.
 * @return A token that keeps the subscription active until released.
 */
Observation DragDrop::Register(Element& target, Target callbacks) {
    if (!callbacks.drop_ || target.weak_from_this().expired()) {
        return {};
    }
    std::erase_if(targets_, [](const auto& item) { return item.expired(); });
    auto receiver =
        std::make_shared<Receiver>(Receiver{target.weak_from_this(), std::move(callbacks)});
    targets_.push_back(receiver);
    return Observation(std::move(receiver));
}

/**
 * @brief Check whether the drag drop is native.
 * @return True when the drag drop is native.
 */
bool DragDrop::IsNative() const noexcept {
    return session_ && session_->native_;
}

/**
 * @brief Check whether the drag drop is source.
 * @param source Originating element.
 * @return True when the drag drop is source.
 */
bool DragDrop::IsSource(const Element& source) const noexcept {
    const auto owner = source.weak_from_this();
    return session_ && !owner.owner_before(session_->source_) &&
           !session_->source_.owner_before(owner);
}

/**
 * @brief Begin after crossing the gesture threshold. Points are local to the captured source.
 * @param source Originating element.
 * @param point Position to test in the target coordinate space.
 * @param payload Payload.
 * @return True if the operation succeeds.
 */
bool DragDrop::Begin(Element& source, SkPoint point, std::any payload) {
    const auto self = weak_from_this().lock();
    if (!self || !payload.has_value() || !point.isFinite() || !Available(source)) {
        return false;
    }
    if (session_ && session_->source_.expired()) {
        Cancel();
    }
    if (session_) {
        return false;
    }
    auto host   = source.GetElementHost();
    auto window = host ? host->GetWindow() : nullptr;
    if (!Interactive(window)) {
        return false;
    }
    const auto transform = host->GetTransformToWindow(source);
    if (!transform || !transform->mapPoint(point).isFinite()) {
        return false;
    }
    auto session      = std::make_shared<Session>();
    session->source_  = source.weak_from_this();
    session->origin_  = window;
    session->payload_ = std::move(payload);
    session_          = session;
    if (!window->GetDesktopClientBounds()) {
        /*
         * Transferring capture can synchronously cancel the original pointer sequence.
         */
        session->native_ = true;
        session->native_ = window->BeginSurfaceDrag(
            nullptr,
            transform->mapPoint(point),
            [weak = weak_from_this(), token = std::weak_ptr(session)](
                Window::SurfaceDragPhase phase, std::weak_ptr<Window> target, SkPoint local) {
                auto owner = weak.lock();
                if (!owner || !owner->session_ || owner->session_ != token.lock()) {
                    return;
                }
                if (phase == Window::SurfaceDragPhase::CANCEL) {
                    owner->Cancel();
                } else {
                    owner->Deliver(target.lock(), local, phase == Window::SurfaceDragPhase::DROP);
                }
            });
    }
    return session_ == session;
}

/**
 * @brief Track the current drop target under the pointer.
 * @param point Position to test in the target coordinate space.
 * @return True if the operation succeeds.
 */
bool DragDrop::Update(SkPoint point) {
    return Route(point, false);
}

/**
 * @brief Offer the payload to the target at the release position.
 * @param point Position to test in the target coordinate space.
 * @return True if the operation succeeds.
 */
bool DragDrop::Drop(SkPoint point) {
    return Route(point, true);
}

/**
 * @brief Route the drag event through the element tree.
 * @param point Position to test in the target coordinate space.
 * @param release Release.
 * @return True if the operation succeeds.
 */
bool DragDrop::Route(SkPoint point, bool release) {
    const auto session = session_;
    if (!session || session->native_) {
        return false;
    }
    auto source = session->source_.lock();
    auto host   = source ? source->GetElementHost() : nullptr;
    auto origin = session->origin_.lock();
    if (!host || host->GetWindow() != origin || !Interactive(origin) || !point.isFinite()) {
        Cancel();
        return false;
    }
    const auto transform = host->GetTransformToWindow(*source);
    if (!transform) {
        Cancel();
        return false;
    }
    const auto  client  = transform->mapPoint(point);
    auto        desktop = origin->GetDesktopClientBounds();
    const auto  size    = origin->GetMetrics();
    const float w = size.GetLogicalWidth(), h = size.GetLogicalHeight();
    if (!desktop || desktop->isEmpty() || w <= 0 || h <= 0 ||
        SkRect::MakeWH(w, h).contains(client.x(), client.y())) {
        return Deliver(origin, client, release);
    }

    /*
     * Scale each surface independently. Window desktop units may be physical pixels.
     */
    const float             x = desktop->left() + client.x() * desktop->width() / w;
    const float             y = desktop->top() + client.y() * desktop->height() / h;
    std::shared_ptr<Window> destination;
    SkPoint                 local{};
    for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
        auto receiver = it->lock();
        auto view     = receiver ? receiver->view_.lock() : nullptr;
        auto other    = view ? view->GetElementHost() : nullptr;
        auto window   = other ? other->GetWindow() : nullptr;
        if (window == origin || !Interactive(window) ||
            (destination && !window->IsPointerInside())) {
            continue;
        }
        const auto rect = window->GetDesktopClientBounds();
        if (!rect || !rect->contains(x, y)) {
            continue;
        }
        const auto metrics = window->GetMetrics();
        local              = {
            (x - rect->left()) * metrics.GetLogicalWidth() / rect->width(),
            (y - rect->top()) * metrics.GetLogicalHeight() / rect->height()};
        destination = window;
        if (window->IsPointerInside()) {
            break;
        }
    }
    return Deliver(std::move(destination), local, release);
}

/**
 * @brief Remove transient drop feedback from the current target.
 * @param session Session.
 * @return True if the operation succeeds.
 */
bool DragDrop::ClearPreview(const std::shared_ptr<Session>& session) {
    auto previous = std::exchange(session->preview_, {}).lock();
    if (previous && previous->callbacks_.preview_) {
        previous->callbacks_.preview_(std::nullopt);
    }
    return session_ == session;
}

/**
 * @brief Check whether the drag drop can cel.
 * @return True when the drag drop can cel.
 */
bool DragDrop::Cancel() {
    const auto keep    = weak_from_this().lock();
    const auto session = std::exchange(session_, {});
    if (!session) {
        return false;
    }
    ClearPreview(session);
    return true;
}

/**
 * @brief Dispatch a drag event to the chosen target.
 * @param window Native window associated with the operation.
 * @param point Position to test in the target coordinate space.
 * @param release Release.
 * @return True if the operation succeeds.
 */
bool DragDrop::Deliver(std::shared_ptr<Window> window, SkPoint point, bool release) {
    const auto keep    = weak_from_this().lock();
    const auto session = session_;
    if (!session) {
        return false;
    }
    auto source = session->source_.lock();
    auto origin = session->origin_.lock();
    auto host   = source ? source->GetElementHost() : nullptr;
    if (!host || !Available(*source) || !Interactive(origin) || host->GetWindow() != origin ||
        !host->GetTransformToWindow(*source)) {
        Cancel();
        return false;
    }

    const auto hit = Interactive(window) && point.isFinite() ? window->PickElement(point) : nullptr;
    std::shared_ptr<Receiver> target;
    for (auto* item = hit.get(); item && !target; item = item->GetParent()) {
        for (auto it = targets_.rbegin(); it != targets_.rend(); ++it) {
            if (auto candidate = it->lock(); candidate && candidate->view_.lock().get() == item) {
                target = std::move(candidate);
                break;
            }
        }
    }
    auto    view  = target ? target->view_.lock() : nullptr;
    auto    other = view ? view->GetElementHost() : nullptr;
    SkPoint local{};
    if (other && other->GetWindow() == window && Available(*view)) {
        const auto transform = other->GetTransformToWindow(*view);
        SkMatrix   inverse;
        if (!transform || !transform->invert(&inverse) ||
            !(local = inverse.mapPoint(point)).isFinite() ||
            (target->callbacks_.accept_ && !target->callbacks_.accept_(session->payload_, local))) {
            target.reset();
        }
    } else {
        target.reset();
    }
    if (session_ != session) {
        return false;
    }
    if ((release || target != session->preview_.lock()) && !ClearPreview(session)) {
        return false;
    }
    if (release) {
        session_.reset();
    }

    /*
     * An application callback can detach its view or unsubscribe synchronously.
     */
    if (!target || target.use_count() == 1 || !Available(*view) ||
        view->GetElementHost() != other || !Interactive(window) ||
        source->GetElementHost() != host || !Available(*source)) {
        return false;
    }
    if (release) {
        return target->callbacks_.drop_(session->payload_, local);
    }
    session->preview_ = target;
    if (target->callbacks_.preview_) {
        target->callbacks_.preview_(local);
    }
    return session_ == session;
}
}
