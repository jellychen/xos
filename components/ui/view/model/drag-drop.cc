#include "drag-drop.h"

#include "view/base/element-host.h"
#include "view/base/element.h"

#include <utility>

namespace XOS::UI {
namespace {
bool Available(const Element& view) {
    for (auto* item = &view; item; item = item->GetParent()) {
        if (!item->IsVisible() || !item->IsEnabled()) {
            return false;
        }
    }
    return true;
}

bool Interactive(const std::shared_ptr<Window>& window) {
    return window && !window->IsClosed() && !window->IsInputBlocked();
}
}

struct DragDrop::Receiver {
    std::weak_ptr<Element> view_;
    Target                 callbacks_;
};

struct DragDrop::Session {
    std::weak_ptr<Element>  source_;
    std::weak_ptr<Window>   origin_;
    std::any                payload_;
    std::weak_ptr<Receiver> preview_;
    bool                    native_ = false;
};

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

bool DragDrop::IsNative() const noexcept {
    return session_ && session_->native_;
}

bool DragDrop::IsSource(const Element& source) const noexcept {
    const auto owner = source.weak_from_this();
    return session_ && !owner.owner_before(session_->source_) &&
           !session_->source_.owner_before(owner);
}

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
        // Transferring capture can synchronously cancel the original pointer sequence.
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

bool DragDrop::Update(SkPoint point) {
    return Route(point, false);
}

bool DragDrop::Drop(SkPoint point) {
    return Route(point, true);
}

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
    // Scale each surface independently. Window desktop units may be physical pixels.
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

bool DragDrop::ClearPreview(const std::shared_ptr<Session>& session) {
    auto previous = std::exchange(session->preview_, {}).lock();
    if (previous && previous->callbacks_.preview_) {
        previous->callbacks_.preview_(std::nullopt);
    }
    return session_ == session;
}

bool DragDrop::Cancel() {
    const auto keep = weak_from_this().lock();
    const auto session = std::exchange(session_, {});
    if (!session) {
        return false;
    }
    ClearPreview(session);
    return true;
}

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
    // An application callback can detach its view or unsubscribe synchronously.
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
