/**
 * @file font-tests.cc
 * @brief Verify the picker without requiring a desktop session or a particular installed font.
 */
#include "app/sr3d/components/act/font/cache.h"
#include "app/sr3d/components/act/font/m.h"
#include "app/sr3d/components/act/font/row.h"
#include "app/sr3d/components/act/font/v.h"
#include "app/sr3d/components/act/host/modal.h"
#include "components/ui/view/controller/container/list-view.h"
#include <array>
#include <iostream>

namespace XOS::Sr3d::Detail {
namespace {

bool Search() {
    std::vector<SystemFonts::Font> faces(5);
    faces[0].family_          = "Alpha";
    faces[1].family_          = "Test Family";
    faces[1].style_           = "Bold";
    faces[1].postscript_name_ = "TestFamily-Bold";
    faces[1].family_names_.emplace_back(0x804, "测试字族");
    faces[2].family_ = "Test Family";
    faces[2].style_  = "Regular";
    faces[3]         = faces[1];
    faces[4].family_ = ".Private";
    FontModel model;
    model.Build(faces, "zh", 1);
    if (model.Count() != 2 || model.Result() != 1 || model.Style() != 1) {
        return false;
    }
    model.Search("测试");
    if (model.Count() != 1 || model.At(0).name_ != "测试字族" || model.At(0).faces_.size() != 2 ||
        model.Result() != 2) {
        return false;
    }
    model.Search("test family_BOLD");
    if (model.Result() != 1) {
        return false;
    }
    model.Search("missing");
    if (model.Count() || model.Result() != -1) {
        return false;
    }
    model.Search("");
    return model.Result() == 1 && model.Row() == 1;
}

bool Eviction() {
    FontCache                                               cache;
    std::array<SystemFonts::Font, FontCache::kCapacity + 1> faces;
    for (std::size_t i = 0; i < FontCache::kCapacity; ++i) {
        cache.Store(&faces[i], {}, {});
    }
    const std::array<Face, 1> pinned{&faces[0]};
    if (!cache.Find(&faces[1])) {
        return false;
    }
    cache.Store(&faces.back(), {}, pinned);
    return cache.Size() == FontCache::kCapacity && cache.Find(&faces[0]) && cache.Find(&faces[1]) &&
           !cache.Find(&faces[2]) && cache.Find(&faces.back());
}

bool Windows() {
    using Backend = UI::BackendKind;
    for (auto backend : {Backend::APPKIT, Backend::WINDOWS, Backend::X11, Backend::WAYLAND}) {
        UI::WindowOptions main;
        main.custom_title_bar_ = true;
        main.min_width_        = 960;
        main.min_height_       = 600;
        auto modal             = ModalOptions(main, backend);
        modal.width_           = kFontWindowWidth;
        modal.height_          = kFontContentHeight;
        UseWorkspaceFrame(modal, kFontTitleHeight * .5f);
        const bool mac = backend == Backend::APPKIT;
        if (!modal.ResolveTitleBar(backend) || modal.borderless_ == mac ||
            modal.extend_content_into_titlebar_ != mac || modal.hide_titlebar_buttons_ ||
            modal.GetRole() != UI::WindowRole::TOOL || !modal.closable_ || modal.min_width_ ||
            modal.min_height_ || modal.resizable_ || !modal.modal_ || modal.width_ != 268 ||
            modal.height_ != 540 || modal.titlebar_button_center_ != 18) {
            return false;
        }
    }
    return true;
}

bool Scroll() {
    FontModel model;
    model.Build(SystemFonts::List(), "zh", -1);
    FontSample sample;
    FontFamily family;
    family.name_ = "Example";
    for (std::size_t i = 0; i < model.Count(); ++i) {
        sample = PrepareSample(model.AtFace(i), model.At(i).name_);
        if (sample.name_ && sample.width_ > 0) {
            family = model.At(i);
            break;
        }
    }
    if (model.Count() && (!sample.name_ || !sample.face_ || sample.width_ <= 0)) {
        return false;
    }
    std::size_t  created = 0;
    UI::ListView list;
    list.SetRowHeight(FontRow::kHeight);
    if (!list.SetItems(
            100000,
            [&] {
                ++created;
                return std::make_shared<FontRow>([](std::size_t) {});
            },
            [&](UI::Element& row, std::size_t index) {
                static_cast<FontRow&>(row).Bind(
                    index, family, index == 1, index % 2 ? &sample : nullptr);
            })) {
        return false;
    }
    for (std::size_t i = 0; i < 400; ++i) {
        list.ScrollTo((i * 7919 % 99980) * FontRow::kHeight);
        // Exercise both the compact seven-row picker and the larger recycled viewport.
        list.Layout(
            i < 200 ? SkSize::Make(kSampleWidth - 8, 7 * FontRow::kHeight)
                    : SkSize::Make(310, 344));
        if (!list.GetRealizedCount() || list.GetRealizedCount() > 16 || created > 16) {
            return false;
        }
    }
    std::cout << model.Count() << " installed families, " << created
              << " row views for 100000 entries\n";
    return list.SetUniformItemCount(0) && !list.GetRealizedCount() &&
           list.SetUniformItemCount(12) && list.RefreshItems(0, 12) && list.GetRealizedCount() > 0;
}

}
}

int main() {
    using namespace XOS::Sr3d::Detail;
    if (!Search()) {
        return 1;
    }
    if (!Eviction()) {
        return 2;
    }
    if (!Windows()) {
        return 3;
    }
    if (!Scroll()) {
        return 4;
    }
    return 0;
}
