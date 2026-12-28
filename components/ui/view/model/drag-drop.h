#pragma once

#include "command-history.h"
#include "data-model.h"
#include "include/core/SkPoint.h"

#include <any>

namespace XOS::UI {

class Element;
class Window;

/** In-process transfer group. Native handoff sends no application data out of the process. */
class DragDrop final : public std::enable_shared_from_this<DragDrop> {
public:

    struct Row {
        std::shared_ptr<DataModel> model_;
        RowId                      id_;
        std::uint64_t              revision_;
    };

    struct Target {
        std::function<bool(const std::any&, SkPoint)> accept_;
        std::function<void(std::optional<SkPoint>)>   preview_;
        std::function<bool(const std::any&, SkPoint)> drop_;
    };

    explicit DragDrop(std::shared_ptr<CommandHistory> history = {}) : history_(std::move(history)) {
    }

    DragDrop(const DragDrop&)            = delete;
    DragDrop& operator=(const DragDrop&) = delete;

    [[nodiscard]] std::shared_ptr<CommandHistory> GetHistory() const noexcept {
        return history_;
    }

    [[nodiscard]] Observation Register(Element& target, Target callbacks);
    /** Begin after crossing the gesture threshold. Points are local to the captured source. */
    bool Begin(Element& source, SkPoint point, std::any payload);
    bool Update(SkPoint point);
    bool Drop(SkPoint point);
    bool Cancel();

    [[nodiscard]] bool IsActive() const noexcept {
        return static_cast<bool>(session_);
    }

    [[nodiscard]] bool IsNative() const noexcept;
    [[nodiscard]] bool IsSource(const Element& source) const noexcept;

private:

    struct Receiver;
    struct Session;
    bool Route(SkPoint point, bool release);
    bool Deliver(std::shared_ptr<Window> window, SkPoint point, bool release);
    bool ClearPreview(const std::shared_ptr<Session>& session);
    std::vector<std::weak_ptr<Receiver>> targets_;
    std::shared_ptr<Session>             session_;
    std::shared_ptr<CommandHistory>      history_;
};

}
