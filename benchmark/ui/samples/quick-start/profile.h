#pragma once

#include "ui/ui.h"
#include "../sample-assets.h"
#include "ui/view/controller/basic/label.h"
#include "ui/view/controller/basic/text-field.h"
#include "ui/view/controller/basic/check-box.h"

namespace Profile {
namespace UI = XOS::UI::Builder;

inline std::filesystem::path File(const char* executable) {
#if defined(UI_PROFILE_DIRECTORY)
    constexpr auto directory = UI_PROFILE_DIRECTORY;
#else
    constexpr auto directory = ".";
#endif
    return XOS::UI::Sample::ResolveSampleAssets(executable, "quick-start", directory) / "profile.xml";
}

inline XOS::UI::LayoutNode Content() {
    return UI::Column().Padding(28).Gap(12).Background("#f6f7fa").Children(
        UI::Text("个人名片").FontSize(23).Color("#182338").Height(36),
        UI::Column().Padding(20).Gap(12).Radius(14).Background("#ffffff").Children(
            UI::Text("显示名称").Color("#42536e").Height(20),
            UI::Input("输入你的名字").Id("name").Height(38).Radius(8),
            UI::CheckBox("使用问候语").Id("greet").Checked(true).Height(24),
            UI::Button("预览名片").Id("preview").Height(40).Radius(8).Primary().OnClick("preview")
        ),
        UI::Text("预览会显示在这里").Id("result").Height(32).Color("#42536e")
    );
}

inline void Preview(XOS::UI::ViewEvent& event) {
    UI::Document doc(event);
    const auto name = doc.QuerySelector<XOS::UI::TextField>("#name");
    const auto greet = doc.QuerySelector<XOS::UI::CheckBox>("#greet");
    const auto result = doc.QuerySelector("#result");
    if (!name || !greet || !result) return;
    auto text = name->GetText();
    if (text.empty()) text = "请先输入显示名称";
    else if (greet->IsChecked()) text.insert(0, "你好，");
    result->SetTextContent(text);
}

}
