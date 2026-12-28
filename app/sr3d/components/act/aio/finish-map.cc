/**
 * @file finish-map.cc
 * @brief Read one immutable texture for the object and channel that opened the file picker.
 */
#include "c.h"
#include "components/file-selector/file-selector.h"
#include "components/nerion/asset/image/decode-raster.h"
#include "components/nerion/scene/texture.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Replace only the initial channel after a confirmed, valid native selection.
 */
void AioController::ChooseFinishMap() {
    const auto& state = model_.Get();
    if (!state.CanFinish() || state.menu_ != Menu::FINISH_MAP) {
        return;
    }
    const int  index    = state.active_;
    const int  channel  = state.map_channel_;
    const auto original = state.objects_[index];
    model_.Apply(Command::DISMISS, 0);
    view_->Update(model_.Get());
    const auto weak = std::weak_ptr<AioView>(view_);
    const auto file = FileSelector::SelectFile({
        .extensions_ = {"png", "jpg", "jpeg"},
          .title_ = Translate("@pbrLoad")
    });
    if (weak.expired()) {
        return;
    }
    const auto& now = model_.Get();
    if (!now.CanFinish() || now.active_ != index || now.objects_[index] != original) {
        return;
    }
    const auto failed = [this] {
        auto next         = model_.Get();
        next.file_status_ = "@pbrFailed";
        model_.Restore(std::move(next));
        view_->Update(model_.Get());
    };
    if (!file) {
        if (file.GetError() != std::errc::operation_canceled) {
            failed();
        }
        return;
    }
    auto image = std::make_shared<FinishImage>();
    try {
        const auto  texture = Nerion::Detail::DecodeRasterImage(file.GetValue(), {4096, 4096});
        const auto& bitmap  = texture->GetImage();
        image->width_       = bitmap.size_.width_;
        image->height_      = bitmap.size_.height_;
        image->rgba_        = bitmap.pixels_;
    } catch (const std::exception&) {
        failed();
        return;
    }
    auto before               = now;
    auto next                 = before;
    auto surface              = next.Surface();
    surface.StartEmission(static_cast<Channel>(channel));
    surface.maps_.at(channel) = {4, std::move(image)};
    next.objects_[index].finishes_.Store(std::move(surface));
    next.file_status_.clear();
    model_.Restore(std::move(next));
    Remember(std::move(before));
    view_->Update(model_.Get());
}
}
