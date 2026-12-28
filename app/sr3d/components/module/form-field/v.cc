/**
 * @file v.cc
 * @brief Provide a dark editable text field with an explicit accessible name.
 */

#include "v.h"
#include "components/ui/view/controller/basic/text-field.h"

namespace XOS::Sr3d::Detail {

/**
 * @brief Provide a dark editable text field with an explicit accessible name.
 * @param id Stable identifier for lookup.
 * @param label Accessible caption key.
 * @param text Current input text.
 * @param submit Optional dialog action for an explicit Return outside IME composition.
 * @return A detached declaration owned by the caller.
 */
Node FormField(Key id, Key label, Key text, const Click& submit) {
    auto input = Build::Input(Translate(label))
                     .Id(id)
                     .Attr("text", text)
                     .Attr("accessibility-label", Translate(label))
                     .FontSize(kBodySize)
                     .Height(34)
                     .PaddingHorizontal(12)
                     .Color(kText)
                     .Attr("outline-width", .5f)
                     .Attr("border-width", .5f)
                     .Attr("border-color", Tone("#505156", "#c2c9d2"))
                     .Attr("hover-border-color", Tone("#a6ffffff", "#77909e"))
                     .Attr("focus-border-color", Tone("#ffffff", "#1964c6"))
                     .Background(Tone("#181819", "#ffffff"))
                     .Attr("hover-background", Tone("#202023", "#f7faff"))
                     .Attr("focus-background", Tone("#222225", "#f7faff"))
                     .Transition()
                     .Radius(8);
    if (submit) {
        input.OnCreate<UI::TextField>([submit](UI::TextField& field) {
            const auto weak =
                std::weak_ptr(std::static_pointer_cast<UI::TextField>(field.shared_from_this()));
            field.AddEventListener("key-command", [weak, submit](UI::ViewEvent& event) {
                const auto key    = std::get_if<UI::TextCommand>(&event.GetValue());
                const auto source = weak.lock();
                if (key && *key == UI::TextCommand::ENTER && source && source->IsEnabled() &&
                    !source->HasMarkedText()) {
                    event.PreventDefault();
                    submit();
                }
            });
        });
    }
    return input;
}

}
