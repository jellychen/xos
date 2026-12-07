/**
 * @file dashboard.cc
 * @brief Implements the local dashboard's search, section navigation and sidebar disclosure.
 */

#include "dashboard.h"

#include "ui/platform/system-fonts.h"
#include "ui/renderer/text/text-layout.h"
#include "ui/view/views.h"

#include "include/core/SkTypeface.h"
#include "modules/skparagraph/include/FontCollection.h"
#include "modules/skparagraph/include/TypefaceFontProvider.h"

#include <algorithm>
#include <array>
#include <iostream>

namespace XOS::UI::Sample {
namespace {

/**
 * @brief Fold an English sample string without changing bytes in UTF-8 sequences.
 * @param letter Input byte.
 * @return ASCII lowercase byte or the original byte.
 */
char LowerAscii(char letter) {
    return letter >= 'A' && letter <= 'Z' ? static_cast<char>(letter + ('a' - 'A')) : letter;
}

/**
 * @brief Match a search term against the displayed labels inside one row.
 * @param element Current row or descendant.
 * @param search Text from the search field.
 * @return True when a rendered label contains the search term.
 */
bool MatchesRow(const Element& element, std::string_view search) {
    if (search.empty()) {
        return true;
    }
    if (const auto* label = dynamic_cast<const Label*>(&element)) {
        return !std::ranges::search(
                    label->GetText(), search, std::ranges::equal_to{}, LowerAscii, LowerAscii)
                    .empty();
    }
    if (const auto* group = dynamic_cast<const ElementGroup*>(&element)) {
        return std::ranges::any_of(
            group->GetChildren(), [&](const auto& child) { return MatchesRow(*child, search); });
    }
    return false;
}

/**
 * @brief Filter rows in a section and show feedback when its search finds no matches.
 * @param section Parent containing the data rows or table.
 * @param prefix Row ID prefix scoped to the section.
 * @param search Current query.
 */
void FilterSection(ElementGroup& section, std::string_view prefix, std::string_view search) {
    bool matched = false;
    // The compact fixture has six source rows in each section.
    for (std::size_t number = 1; number <= 6; ++number) {
        if (const auto row = section.FindViewById(std::string(prefix) + std::to_string(number))) {
            const bool show = MatchesRow(*row, search);
            row->SetVisible(show);
            matched |= show;
        }
    }
    if (const auto feedback = section.FindViewById(std::string(section.GetId()) + "-empty")) {
        feedback->SetVisible(!matched);
    }
}

}

/**
 * @brief Load all source typefaces into a private font manager for this preview process.
 * @param directory Directory containing the four original Inter faces.
 * @return True when the font manager was installed.
 */
bool ConfigureDashboardFonts(const std::filesystem::path& directory) {
    // Load the whole family before publishing it so a bad asset cannot change the active fonts.
    constexpr std::array kFaces = {
        "Inter-Regular.ttf", "Inter-Medium.ttf", "Inter-SemiBold.ttf", "Inter-Bold.ttf"};
    const auto system = GetSystemFontManager();
    if (!system) {
        return false;
    }
    auto fonts = sk_make_sp<skia::textlayout::TypefaceFontProvider>();
    for (const char* face : kFaces) {
        const auto path     = (directory / face).u8string();
        auto       typeface = system->makeFromFile(reinterpret_cast<const char*>(path.c_str()));
        if (!typeface) {
            return false;
        }
        fonts->registerTypeface(std::move(typeface), SkString("Inter"));
    }
    Detail::GetTextFonts()->setAssetFontManager(std::move(fonts));
    return true;
}

/**
 * @brief Respond to a search edit, section activation or Sales disclosure.
 * @param root Complete dashboard view tree.
 * @param directory Directory containing the sidebar arrow assets.
 * @param action Action label supplied by the layout.
 * @param event Original control event.
 */
void HandleDashboardAction(
    ElementGroup&                root,
    const std::filesystem::path& directory,
    std::string_view             action,
    const ViewEvent&             event) {
    if (action == "filter") {
        if (const auto* search = std::get_if<std::string>(&event.GetValue())) {
            for (const auto& [id, prefix] : {
                     std::pair{"customers",    "customer-"},
                     { "products",     "product-"},
                     {  "billing", "transaction-"}
            }) {
                if (const auto section =
                        std::dynamic_pointer_cast<ElementGroup>(root.FindViewById(id))) {
                    FilterSection(*section, prefix, *search);
                }
            }
        }
        return;
    }
    if (action == "sales") {
        const auto submenu = root.FindViewById("sales-submenu");
        const auto arrow   = std::dynamic_pointer_cast<SvgView>(root.FindViewById("sales-arrow"));
        if (submenu && arrow) {
            const bool expand = !submenu->IsVisible();
            submenu->SetVisible(expand);
            const auto path =
                (directory / (expand ? "chevron-up.svg" : "chevron-down.svg")).u8string();
            static_cast<void>(arrow->LoadFile(
                std::string_view(reinterpret_cast<const char*>(path.data()), path.size())));
        }
        return;
    }
    if (const auto scroll =
            std::dynamic_pointer_cast<ScrollView>(root.FindViewById("dashboard-scroll"))) {
        if (action == "overview") {
            scroll->ScrollTo(0);
        } else if (const auto section = root.FindViewById(action)) {
            scroll->ScrollTo(section->GetBounds().top() - 16);
        }
    }
}

/**
 * @brief Exercise keyboard text input, focus activation and scroll navigation after first paint.
 * @param root Complete dashboard view tree.
 * @param host Input host of the laid-out native window.
 * @return True when each interaction produces the expected view state.
 */
bool CheckDashboardInteractions(ElementGroup& root, ElementHost& host) {
    const auto search  = std::dynamic_pointer_cast<TextField>(root.FindViewById("search"));
    const auto neil    = root.FindViewById("customer-1");
    const auto bonnie  = root.FindViewById("customer-2");
    const auto submenu = root.FindViewById("sales-submenu");
    const auto sales   = root.FindViewById("sales-button");
    const auto billing = root.FindViewById("billing-button");
    const auto scroll =
        std::dynamic_pointer_cast<ScrollView>(root.FindViewById("dashboard-scroll"));
    if (!search || !neil || !bonnie || !submenu || !sales || !billing || !scroll ||
        !search->RequestFocus()) {
        std::cerr << "Dashboard smoke check could not focus the search field.\n";
        return false;
    }
    const TextInputEvent input{.type_ = TextInputEvent::Type::COMMIT, .text_ = u"BONNIE"};
    if (!host.OnTextInput(input) || search->GetText() != "BONNIE" || neil->IsVisible() ||
        !bonnie->IsVisible() || !host.OnTextInput(MakeTextCommand(TextCommand::UNDO)) ||
        !search->GetText().empty() || !neil->IsVisible()) {
        std::cerr << "Dashboard search did not filter and restore the expected rows.\n";
        return false;
    }
    const auto activate = [&](Element& target) {
        return target.RequestFocus() && host.OnTextInput(MakeTextCommand(TextCommand::ACTIVATE));
    };
    if (!activate(*sales) || submenu->IsVisible()) {
        std::cerr << "Dashboard sidebar did not collapse.\n";
        return false;
    }
    if (!activate(*sales) || !submenu->IsVisible() || !activate(*billing) ||
        scroll->GetScrollOffset() <= 0) {
        std::cerr << "Dashboard sidebar did not expand and scroll to the transactions.\n";
        return false;
    }
    std::cout << "Dashboard search, undo, disclosure and scroll passed.\n";
    return true;
}

}
