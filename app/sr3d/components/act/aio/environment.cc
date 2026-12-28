/**
 * @file environment.cc
 * @brief Import image-based lighting into the originating desktop document.
 */
#include "c.h"
#include "../../res/ibl.h"
#include "components/file-selector/file-selector.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Bind the shared default before the first viewport frame, without a history item.
 */
void AioController::InitializeEnvironment() {
    auto state = model_.Get();
    try {
        state.lighting_.panorama_ = BuiltinPanorama(0);
        state.lighting_.enabled_  = true;
    } catch (const std::exception&) {
        state.file_status_ = "@hdrError";
    }
    model_.Restore(std::move(state));
}

/**
 * @brief Select a local image and post the completed prefilter to this window only.
 * @details Keep the previous environment mounted until the new asset has been validated.
 */
void AioController::ChoosePanorama() {
    if (!model_.Get().LightsReady()) {
        return;
    }
    const auto weak = std::weak_ptr<AioView>(view_);
    const auto file = FileSelector::SelectFile({
        .extensions_ = {"hdr", "jpg", "jpeg", "png"},
        .title_      = Translate(model_.Get().lighting_.panorama_ ? "@hdrReplace" : "@hdrOpen")
    });
    if (weak.expired()) {
        return;
    }
    if (file) {
        LoadPanorama(file.GetValue(), -1);
    } else if (file.GetError() != std::errc::operation_canceled) {
        auto state         = model_.Get();
        state.file_status_ = "@hdrError";
        model_.Restore(std::move(state));
        view_->Update(model_.Get());
    }
}

/**
 * @brief Publish only successfully decoded replacements, leaving cancellation and failure safe.
 * @param path Local file, unused for a preset.
 * @param preset Catalog index or -1 for a user file.
 */
void AioController::LoadPanorama(const std::filesystem::path& path, int preset) {
    auto state = model_.Get();
    if (!state.LightsReady() || preset < -1 || preset >= int(kIblNames.size()) ||
        (preset < 0 && path.empty()) ||
        (preset >= 0 && preset == IblIndex(state.lighting_.panorama_))) {
        return;
    }
    state.mesh_busy_ = state.project_busy_ = true;
    state.file_status_                     = "@hdrLoading";
    model_.Restore(std::move(state));
    view_->Update(model_.Get());
    mesh_worker_ = std::jthread(
        [events = events_, ticket = ++mesh_ticket_, path, preset](std::stop_token stop) {
            GeometryReady result{ticket, Command::IBL_LOAD};
            try {
                result.lighting_.panorama_ =
                    preset < 0 ? Panorama::Load(path) : BuiltinPanorama(preset);
                result.ok_ = true;
            } catch (const std::exception&) {
                result.ok_ = false;
            }
            while (!stop.stop_requested()) {
                const auto bus = events.lock();
                if (!bus || bus->TryPost(result)) {
                    break;
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(16));
            }
        });
}
}
