/**
 * @file finish.h
 * @brief Reduce PBR commands without retaining a view or sharing mutable scene state.
 */
#ifndef APP_SR3D_COMPONENTS_ACT_AIO_FINISH_H
#define APP_SR3D_COMPONENTS_ACT_AIO_FINISH_H

#include "app/sr3d/components/module/base/state.h"
#include "app/sr3d/event/command.h"

namespace XOS::Sr3d::Detail {

/** @brief Apply one bounded material action to exactly one unlocked document object. */
inline void EditFinish(State& state, Command action, int value) {
    if (!state.CanFinish()) {
        return;
    }
    auto& book   = state.objects_[state.active_].finishes_;
    auto  finish = book.Current();
    switch (action) {
    case Command::FINISH_KIND:
        if (value >= 0 && value < int(FinishKind::COUNT)) {
            book.Select(static_cast<FinishKind>(value));
        }
        return;
    case Command::FINISH_MENU:
        state.finish_library_.reset();
        state.menu_ = Menu::FINISH_LIST;
        return;
    case Command::FINISH_BROWSE:
        if (value >= 0 && value < int(FinishKind::COUNT)) {
            state.finish_library_ = static_cast<FinishKind>(value);
            state.menu_           = Menu::FINISH_LIST;
        }
        return;
    case Command::FINISH_PICKER:
        state.tint_channel_ = value == int(Channel::EMISSION) ? Channel::EMISSION : Channel::COLOR;
        state.menu_ = Menu::FINISH_TINT;
        return;
    case Command::FINISH_COPY:
        state.copied_finish_ = std::make_shared<const Finish>(finish);
        return;
    case Command::FINISH_SAMPLE:
        state.tab_        = 0;
        state.eyedropper_ = !state.eyedropper_;
        if (state.eyedropper_) {
            state.tool_ = ViewportTool::SELECT;
        }
        return;
    case Command::FINISH_PASTE:
        if (!state.copied_finish_) {
            return;
        }
        finish = *state.copied_finish_;
        break;
    case Command::FINISH_MAP_MENU:
        if (value >= 0 && value < int(Channel::COUNT)) {
            state.map_channel_ = value;
            state.menu_        = Menu::FINISH_MAP;
        }
        return;
    case Command::FINISH_MAP:
        if (state.map_channel_ < 0 || state.map_channel_ >= int(Channel::COUNT) || value < 0 ||
            value > 3) {
            return;
        }
        if (value) {
            finish.StartEmission(static_cast<Channel>(state.map_channel_));
        }
        finish.maps_[state.map_channel_] = {static_cast<uint8_t>(value), {}};
        break;
    case Command::FINISH_VALUE:
        if (!ApplyFinishEdit(finish, value)) {
            return;
        }
        break;
    case Command::FINISH_COLOR:
        finish.Set(state.tint_channel_, value);
        finish.StartEmission(state.tint_channel_);
        state.tint_channel_ = Channel::COLOR;
        break;
    case Command::FINISH_RESET: finish = Recipe(finish.kind_, finish.preset_); break;
    case Command::PRESET:
        if (value < 0 || value >= 4) {
            return;
        }
        finish = state.PresetCandidate(value);
        break;
    default: return;
    }
    book.Store(std::move(finish));
}
}
#endif
