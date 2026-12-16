/**
 * @file plans.cc
 * @brief Shows buyout prices, configurable checkout and signed license activation.
 */

#include "../main/pages.h"
#include "../dialog/modal.h"
#include "../dialog/fields.h"
#include <components/ui/platform/external-link.h>

namespace XOS::PocketFolder {

namespace {
/**
 * @brief Check an offline license without overwriting a valid grant on failure.
 * @param desktop Current desktop.
 */
void Activate(Desktop& desktop) {
    auto form = Form(Text("activateTitle"));
    auto note = Paragraph(*form, Text("activateNote"));
    note->SetFontSize(12);
    auto field = LabeledField(*form, "activationKey");
    auto code  = Input(*field, Text("paste"));
    code->SetAttribute("id", "activation-code");
    (void)code->SetMultiline(true);
    InputStyle(*code, Text("paste"), 122);
    code->SetAttribute("accessibility-label", Text("activationKey"));
    auto verify = Present(desktop, form, Text("activateTitle"), Text("verify"), [&desktop, code] {
        switch (desktop.license_.Activate(code->GetText())) {
        case Activation::UNCONFIGURED: return Text("unconfigured");
        case Activation::TOO_LONG:     return Text("codeTooLong");
        case Activation::INVALID:      return Text("invalidCode");
        case Activation::SAVE_FAILED:  return Text("writeError");
        case Activation::DOWNGRADE:    return Text("downgrade");
        case Activation::ACCEPTED:     desktop.Refresh(Text("verified")); return std::string{};
        }
        return Text("error");
    });
    if (!verify) {
        return;
    }
    verify->SetEnabled(false);
    verify->SetOpacity(.47f);
    code->SetOnTextChanged([weak = std::weak_ptr(verify)](UI::TextField& field) {
        if (auto button = weak.lock()) {
            button->SetEnabled(field.GetText().find_first_not_of(" \t\r\n") != std::string::npos);
            button->SetOpacity(button->IsEnabled() ? 1.f : .47f);
        }
    });
}
}

/**
 * @brief Show buyout pricing and activation state.
 * @param desktop Current desktop.
 * @param body Interior pane.
 */
void Plans(Desktop& desktop, Group& body) {
    Style(
        body,
        {
            {"padding-horizontal", "24"},
            {  "padding-vertical", "11"},
            {    "padding-bottom",  "0"},
            {               "gap",  "4"}
    });
    (void)Heading(body, Text("plans"));
    auto list = Scroll(body, 0);
    list->GetParent()->SetAttribute("margin-right", "-16");
    list->SetAttribute("padding-right", "16");
    list->SetAttribute("padding-bottom", "16");
    auto hero = Box(*list, 20, true);
    Style(
        *hero,
        {
            {            "height", "138"},
            {     "corner-radius",  "16"},
            {"padding-horizontal",  "26"}
    });
    hero->SetBackgroundGradient(18, 0xff213655, 0xff222a37);
    hero->SetPhysicalBorder(1, 0xff33486b);
    Brand(*hero, 80);
    auto description = Box(*hero, 7);
    Grow(*description);
    auto title = Box(*description, 12, true);
    Line(*title, Text("app"), 21, 0xfff5f5f5)->SetAttribute("font-weight", "500");
    Line(*title, desktop.license_.Name(), 14, 0xffa9ccff)->SetAttribute("id", "current-edition");
    auto planNote = Paragraph(*description, Text("planNote"));
    planNote->SetFontSize(14);
    planNote->SetTextColor(0xffafbed2);
    Act(
        *hero, Text("activate"), [&desktop] { Activate(desktop); }, kAccent, "LockKeyhole")
        ->SetAttribute("id", "enter-code");
    auto subtitle = Line(*list, Text("planTitle"), 15);
    Style(
        *subtitle,
        {
            {"margin-top", "22"},
            {    "height", "47"}
    });
    auto tiers = Section(*list);
    tiers->SetCornerRadius(13);
    tiers->SetPhysicalBorder(1, 0xff303030);
    tiers->SetBackground(0xff232323);
    tiers->SetAttribute("padding-vertical", "1");
    tiers->SetAttribute("padding-bottom", "2");
    const auto current     = desktop.license_.Current();
    bool       missingPlus = false;
    bool       missingPro  = false;
    auto       plan        = [&](Edition            edition,
                                 const char*        name,
                                 const char*        image,
                                 const std::string& price,
                                 const char*        usd) {
        if (edition != Edition::FREE) {
            InsetRule(*tiers, 22);
        }
        auto row = Box(*tiers, 16, true);
        Style(
            *row,
            {
                {            "height",             "89"},
                {  "hover-background",        "#282828"},
                {     "corner-radius",             "10"},
                {        "transition", "115ms ease-out"},
                {"padding-horizontal",             "23"}
        });
        auto glyph = Box(*row);
        Style(
            *glyph,
            {
                {         "height",     "42"},
                {          "width",     "42"},
                {  "corner-radius",     "12"},
                {    "align-items", "center"},
                {"justify-content", "center"}
        });
        glyph->SetBackground(0xff2b394d);
        Art(*glyph, image, 22);
        auto words = Box(*row, 3);
        Grow(*words);
        Line(*words, name, 18)->SetAttribute("font-weight", "500");
        Line(*words, Text(edition == Edition::FREE ? "free" : "forever"), 13, kQuiet);
        auto cost = Box(*row, 10, true);
        cost->SetAttribute("width", "181");
        Line(*cost, price, 20, 0xffdadada)->SetAttribute("font-weight", "500");
        if (usd) {
            Line(*cost, "/", 14, 0xff72839a);
            Line(*cost, usd, 15, 0xffb6b6b6);
        }
        auto slot = Box(*row, 6, true);
        Style(
            *slot,
            {
                {          "width", Language() == "en" ? "128" : "113"},
                {"justify-content",                           "center"}
        });
        if (current == edition) {
            Art(*slot, "icons/CheckGreen.svg", 16);
            Line(*slot, Text("edition"), 13, kGreen);
        } else if (edition == Edition::FREE || current == Edition::PRO) {
            Line(*slot, Text("includedPlan"), 13, kQuiet);
        } else {
            auto link     = StoreLink(Platform::Assets() / "config/store.ini", edition);
            auto purchase = Act(
                *slot,
                Text("buy"),
                [&desktop, link] {
                    if (!IsStoreLink(link) || !UI::Detail::OpenExternalLink(link)) {
                        desktop.Refresh(Text("error"));
                    }
                },
                kControl,
                "ArrowUpRight");
            Grow(*purchase);
            purchase->SetAttribute("id", edition == Edition::PLUS ? "buy-plus" : "buy-pro");
            purchase->SetEnabled(!link.empty());
            if (link.empty()) {
                purchase->SetOpacity(.47f);
                if (edition == Edition::PLUS) {
                    missingPlus = true;
                } else {
                    missingPro = true;
                }
            }
        }
    };
    plan(Edition::FREE, "Free", "icons/FolderBlue.svg", Text("priceFree"), nullptr);
    plan(Edition::PLUS, "Plus", "icons/LayersBlue.svg", "¥65", "US$9.90");
    plan(Edition::PRO, "Pro", "icons/SparklesBlue.svg", "¥180", "US$29.90");
    if (missingPlus || missingPro || !desktop.license_.Configured()) {
        auto note = Box(*list, 7, true);
        note->SetAttribute("margin-top", "16");
        Art(*note, "icons/Info.svg", 14);
        std::string message;
        if (missingPlus || missingPro) {
            message = Text(
                missingPro && missingPlus ? "shopBoth"
                : missingPlus             ? "shopPlus"
                                          : "shopPro");
        }
        if (!desktop.license_.Configured()) {
            message += (message.empty() ? "" : " ") + Text("noIssuer");
        }
        Grow(*Line(*note, message, 12, kQuiet));
    }
    Reveal(*hero, desktop.Motion());
}

}  // namespace XOS::PocketFolder
