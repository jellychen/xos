#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <utility>
#include <vector>

namespace XOS::UI {

/** Own a UI-thread subscription. Destroying or resetting the handle disconnects it. */
class Observation final {
public:

    Observation() = default;

    explicit Observation(std::shared_ptr<void> slot) : slot_(std::move(slot)) {
    }

    Observation(Observation&&) noexcept            = default;
    Observation& operator=(Observation&&) noexcept = default;

    void Reset() noexcept {
        slot_.reset();
    }

    explicit operator bool() const noexcept {
        return static_cast<bool>(slot_);
    }

private:

    std::shared_ptr<void> slot_;
};

namespace Detail {

// Only the subscriber retains its callback. Snapshot the initial length, not
// the vector. Changes during delivery take effect without copying any handlers.
template <class... Args>
class Observers final {
public:

    using Handler = std::function<void(Args...)>;

    Observation Add(Handler handler) {
        if (!handler) {
            return {};
        }
        if (!depth_) {
            std::erase_if(slots_, [](const auto& slot) { return slot.expired(); });
        }
        auto slot = std::make_shared<Handler>(std::move(handler));
        slots_.push_back(slot);
        return Observation(std::move(slot));
    }

    void Notify(Args... args) {
        struct Scope {
            unsigned& depth;

            ~Scope() {
                --depth;
            }
        } scope{depth_};

        ++depth_;
        for (std::size_t i = 0, end = slots_.size(); i < end; ++i) {
            if (const auto callback = slots_[i].lock()) {
                (*callback)(args...);
            } else {
                expired_ = true;
            }
        }
        if (expired_ && depth_ == 1) {
            std::erase_if(slots_, [](const auto& slot) { return slot.expired(); });
            expired_ = false;
        }
    }

    [[nodiscard]] bool IsNotifying() const noexcept {
        return depth_ != 0;
    }

private:

    unsigned                            depth_   = 0;
    bool                                expired_ = false;
    std::vector<std::weak_ptr<Handler>> slots_;
};

}

}
