/**
 * @file bind-elements.cc
 * @brief Creates components from the local factory and XML builder.
 */

#include "dom-node.h"
#include "window-handle.h"
#include "native-method.h"
#include "../view/views.h"
#include "../ui.h"

namespace XOS::UI::Scripter::Detail {
namespace {
/**
 * @brief Normalize supported property values without invoking user conversion hooks.
 * @param value Scalar attribute from script.
 * @return Text accepted by the native component parser.
 * @throws std::invalid_argument If a property is not a scalar.
 */
std::string Attribute(const Value& value) {
    if (value.IsString() || value.IsNumber() || value.IsBool()) {
        if (auto text = value.As<std::string>()) {
            return *text;
        }
    }
    throw std::invalid_argument("Expected a string, number or boolean attribute");
}

/**
 * @brief Construct a component, then attach optional child references and handlers.
 * @param context Context holding the local component registry.
 * @param args Tag, optional property object and trailing child references.
 * @return Shared native wrapper for the constructed component.
 * @throws std::exception If a component, property or callback is invalid.
 */
NodeRef CreateElement(Context& context, const Arguments& args) {
    /*
     * Enumerate keys separately so function-valued handlers retain identity.
     * Constructors receive attributes before child insertion and listener registration.
     */
    LayoutNode spec;
    spec.name_ = args.Get<std::string>(0);
    std::vector<std::pair<std::string, Callback>> handlers;
    if (auto props = args.Get<std::optional<Interpreter::Object>>(1)) {
        auto object = context.engine_.GetGlobalObject("Object");
        for (const auto& key : object.CallMethod<std::vector<std::string>>("keys", *props)) {
            if (key != "on") {
                spec.attributes_.emplace(key, Attribute(props->Get(key)));
                continue;
            }
            auto events = props->GetPropertyObject(key);
            for (const auto& type : object.CallMethod<std::vector<std::string>>("keys", events)) {
                auto callback = events.GetPropertyObject(type);
                if (type.empty() || !callback.IsCallable()) {
                    throw std::invalid_argument("Expected a named event handler");
                }
                handlers.emplace_back(type, std::move(callback));
            }
        }
    }

    /*
     * Keep all child references native. Converting the argument list to JSON
     * would lose object identity and fail for event functions.
     */
    std::string error;
    auto        view =
        BuildLayout(spec, {.factory_ = &context.factory_, .directory_ = context.directory_}, error);
    if (!view) {
        throw std::invalid_argument(error);
    }
    auto node = context.Wrap(view);
    for (std::size_t i = 2; i < args.Size(); ++i) {
        node->Append(args.Get<NodeRef>(i));
    }
    for (auto& [type, fn] : handlers) {
        static_cast<void>(node->Listen(std::move(type), std::move(fn), "target"));
    }
    return node;
}
}

/**
 * @brief Convert a scalar and update a native property.
 * @param name Component attribute name.
 * @param value Script scalar.
 * @return The original element wrapper.
 */
NodeRef DomNode::SetAttribute(std::string_view name, const Value& value) {
    Set(name, Attribute(value));
    return Lock(context_)->Wrap(Require());
}

/**
 * @brief Apply a group of native attributes in order.
 * @param props Object snapshot from the script.
 * @return The original element wrapper.
 */
NodeRef DomNode::SetProperties(const Value& props) {
    if (!props.IsObject()) {
        throw std::invalid_argument("Expected an attribute object");
    }
    for (const auto& entry : props.GetMembers()) {
        Set(entry.key_, Attribute(entry.value_));
    }
    return Lock(context_)->Wrap(Require());
}

/**
 * @brief Set a native identifier.
 * @param id New element ID.
 */
void DomNode::SetId(std::string_view id) {
    Set("id", id);
}

/**
 * @brief Assign the control text.
 * @param text Scalar converted to a text attribute.
 */
void DomNode::SetText(const Value& text) {
    Set("text", Attribute(text));
}

/**
 * @brief Preserve the write-only text contract, including for password controls.
 * @return Undefined for all controls.
 */
Interpreter::Undefined DomNode::Text() const {
    return {};
}

/**
 * @brief Change control availability.
 * @param enabled Whether input is accepted.
 */
void DomNode::SetEnabled(bool enabled) {
    Set("enabled", enabled ? "true" : "false");
}

/**
 * @brief Change visibility.
 * @param visible Whether the control is shown.
 */
void DomNode::SetVisible(bool visible) {
    Set("visible", visible ? "true" : "false");
}

/**
 * @brief Build a tree independently of the session's mounted document.
 * @param xml UTF-8 markup containing one component root.
 * @return Root wrapper for the newly built tree.
 * @throws std::invalid_argument If the builder rejects the input.
 */
NodeRef Context::FromXml(std::string_view xml) {
    /*
     * Track only elements declaring actions. A native owner may retain a detached
     * tree across GC, so delivery cannot depend on a reachable JS wrapper.
     */
    LayoutOptions options{.factory_ = &factory_, .directory_ = directory_};
    options.inspect_ = [this](const LayoutNode& spec, Element& view) {
        auto first = spec.attributes_.lower_bound("on-");
        if (first != spec.attributes_.end() && first->first.starts_with("on-")) {
            if (action_sources_.size() >= source_limit_) {
                std::erase_if(
                    action_sources_, [](const auto& item) { return item.second.expired(); });
                source_limit_ = 64 + action_sources_.size() * 2;
            }
            action_sources_.insert_or_assign(&view, view.weak_from_this());
        }
    };
    options.on_event_ = [weak = weak_from_this()](std::string_view name, ViewEvent& event) {
        auto owner = weak.lock();
        if (!owner || !owner->active_) {
            return;
        }
        auto source = owner->action_sources_.find(&event.GetCurrentTarget());
        if (source == owner->action_sources_.end() || source->second.expired()) {
            return;
        }
        auto action = owner->actions_.find(std::string(name));
        if (action != owner->actions_.end()) {
            owner->Dispatch(action->second, event);
        }
    };

    /*
     * The native builder owns validation, including duplicate IDs and unknown tags.
     */
    std::string error;
    auto        view = Builder::FromXml(xml, error, options);
    if (!view) {
        throw std::invalid_argument(error);
    }
    return Wrap(view);
}

/**
 * @brief Bind element methods and computed properties directly to the interpreter.
 * @param js Borrowed engine.
 * @param api Namespace being assembled.
 * @param context Weak session registry.
 */
void BindElements(Engine& js, Interpreter::Object& api, WeakContext context) {
    using D = DomNode;
    js.BindClass(
        "Element",
        []() -> NodeRef {
            throw std::invalid_argument("Use UI.CreateElement");
    },
        {{"id", &DomNode::Id, &DomNode::SetId},
         {"parentNode", &DomNode::Parent, nullptr},
         {"bounds", &DomNode::Bounds, nullptr},
         {"translation", &DomNode::Translation, nullptr},
         {"enabled", &DomNode::Enabled, &DomNode::SetEnabled},
         {"visible", &DomNode::Visible, &DomNode::SetVisible},
         {"textContent", &DomNode::Text, &DomNode::SetText},
         {"Focus", &DomNode::Focus},
         {"GetWindow", &D::GetWindow},
         {"GetParent", &D::Parent},
         {"GetChildCount", &D::ChildCount},
         {"GetChildAt", &D::ChildAt},
         {"RemoveChild", &D::RemoveChild},
         {"AddChild", &D::Append},
         {"FindViewById", &D::Find},
         {"GetId", &D::Id},
         {"SetId", &D::SetId},
         {"GetBounds", &D::Bounds},
         {"SetSize", &D::SetSize},
         {"SetText", &D::SetText},
         {"GetText", &D::GetText},
         {"GetValue", &D::GetValue},
         {"SetValue", &D::SetValue},
         {"GetSelectedIndex", &D::GetSelectedIndex},
         {"SetFontSize", &D::SetFontSize},
         {"SetSmoothScrolling", &D::SetSmoothScrolling},
         {"SetWidth", kNative<D, &Element::SetWidth>},
         {"SetHeight", kNative<D, &Element::SetHeight>},
         {"Invalidate", kNative<D, &Element::Invalidate>},
         {"SetBackground", kNative<D, &Element::SetBackground>},
         {"SetBackgroundGradient", kNative<D, &Element::SetBackgroundGradient>},
         {"ClearBackgroundGradient", kNative<D, &Element::ClearBackgroundGradient>},
         {"SetBorder", kNative<D, &Element::SetBorder>},
         {"SetPhysicalBorder", kNative<D, &Element::SetPhysicalBorder>},
         {"SetCornerRadius", kNative<D, &Element::SetCornerRadius>},
         {"SetClipToOutline", kNative<D, &Element::SetClipToOutline>},
         {"SetLayerBlur", kNative<D, &Element::SetLayerBlur>},
         {"GetLayerBlur", kNative<D, &Element::GetLayerBlur>},
         {"SetOpacity", kNative<D, &Element::SetOpacity>},
         {"GetOpacity", kNative<D, &Element::GetOpacity>},
         {"GetEffectiveOpacity", kNative<D, &Element::GetEffectiveOpacity>},
         {"SetEnabled", kNative<D, &Element::SetEnabled>},
         {"IsEnabled", kNative<D, &Element::IsEnabled>},
         {"SetFocusable", kNative<D, &Element::SetFocusable>},
         {"SetDesktopTransition", kNative<D, &Element::SetDesktopTransition>},
         {"SetZIndex", kNative<D, &Element::SetZIndex>},
         {"GetZIndex", kNative<D, &Element::GetZIndex>},
         {"StopAnimations", kNative<D, &Element::StopAnimations>},
         {"SetTileCaching", kNative<D, &Element::SetTileCaching>},
         {"ReleaseTileCaches", kNative<D, &Element::ReleaseTileCaches>},
         {"SetBackdropBlur", kNative<D, &Element::SetBackdropBlur>},
         {"GetBackdropBlur", kNative<D, &Element::GetBackdropBlur>},
         {"SetVisible", kNative<D, &Element::SetVisible>},
         {"IsVisible", kNative<D, &Element::IsVisible>},
         {"SetWindowDrag", kNative<D, &Element::SetWindowDrag>},
         {"SetAcceptsFileDrop", kNative<D, &Element::SetAcceptsFileDrop>},
         {"AcceptsFileDrop", kNative<D, &Element::AcceptsFileDrop>},
         {"RequestFocus", kNative<D, &Element::RequestFocus>},
         {"HasEventSubscriber", kNative<D, &Element::HasEventSubscriber>},
         {"MoveChild", kNative<D, &ElementGroup::MoveChild>},
#if !defined(XOS_UI_DISABLE_VIEW_LABEL)
         {"GetFontSize", kNative<D, &Label::GetFontSize>},
         {"SetTextEllipsis", kNative<D, &Label::SetTextEllipsis>},
         {"SetTextColor", kNative<D, &Label::SetTextColor>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_BUTTON)
         {"SetBorderless", kNative<D, &Button::SetBorderless>},
         {"IsBorderless", kNative<D, &Button::IsBorderless>},
         {"SetSvgIcon", kNative<D, &Button::SetSvgIcon>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_CHECK_BOX)
         {"SetChecked", kNative<D, &CheckBox::SetChecked>},
         {"IsChecked", kNative<D, &CheckBox::IsChecked>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
         {"SetItems", kNative<D, &ComboBox::SetItems>},
         {"SetOptionRowHeight", kNative<D, &ComboBox::SetOptionRowHeight>},
         {"SetOptionsGap", kNative<D, &ComboBox::SetOptionsGap>},
         {"SetPopupAnimationEnabled", kNative<D, &ComboBox::SetPopupAnimationEnabled>},
         {"SetSelectedIndex", kNative<D, &ComboBox::SetSelectedIndex>},
         {"OpenOptions", kNative<D, &ComboBox::OpenOptions>},
         {"CloseOptions", kNative<D, &ComboBox::CloseOptions>},
         {"IsOpen", kNative<D, &ComboBox::IsOpen>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TAB_VIEW)
         {"Select", kNative<D, &TabView::Select>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SPIN_BOX)
         {"SetRange", kNative<D, &SpinBox::SetRange>},
         {"SetStep", kNative<D, &SpinBox::SetStep>},
         {"SetWrapping", kNative<D, &SpinBox::SetWrapping>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
         {"SetMultiline", kNative<D, &TextField::SetMultiline>},
         {"SetSelection", kNative<D, &TextField::SetSelection>},
         {"GetSelectionAnchor", kNative<D, &TextField::GetSelectionAnchor>},
         {"GetSelectionCaret", kNative<D, &TextField::GetSelectionCaret>},
         {"SetCaretWidth", kNative<D, &TextField::SetCaretWidth>},
         {"GetCaretWidth", kNative<D, &TextField::GetCaretWidth>},
         {"HasMarkedText", kNative<D, &TextField::HasMarkedText>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SCROLL_VIEW)
         {"ScrollTo", kNative<D, &ScrollView::ScrollTo>},
         {"GetScrollOffset", kNative<D, &ScrollView::GetScrollOffset>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_SVG)
         {"SetSvg", kNative<D, &SvgView::SetSvg>},
         {"SetLayerCachingEnabled", kNative<D, &SvgView::SetLayerCachingEnabled>},
         {"IsLayerCachingEnabled", kNative<D, &SvgView::IsLayerCachingEnabled>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_ACTIVITY_INDICATOR)
         {"SetRunning", kNative<D, &ActivityIndicator::SetRunning>},
         {"IsRunning", kNative<D, &ActivityIndicator::IsRunning>},
#endif
#if !defined(XOS_UI_DISABLE_VIEW_WEB_VIEW)
         {"SetUrl", kNative<D, &WebView::SetUrl>},
         {"SetHtml", kNative<D, &WebView::SetHtml>},
         {"SetCustomUserAgent", kNative<D, &WebView::SetCustomUserAgent>},
         {"Reload", kNative<D, &WebView::Reload>},
         {"StopLoading", kNative<D, &WebView::StopLoading>},
         {"GoBack", kNative<D, &WebView::GoBack>},
         {"GoForward", kNative<D, &WebView::GoForward>},
#endif
         {"FadeIn", &D::FadeIn},
         {"FadeOut", &D::FadeOut},
         {"MoveTo", &D::MoveTo},
         {"ScaleTo", &D::ScaleTo},
         {"Set", &DomNode::SetProperties},
         {"SetAttribute", &DomNode::SetAttribute},
         {"QuerySelector", &DomNode::Find},
         {"AppendChild", &DomNode::Append},
         {"Append", &DomNode::AppendAll},
         {"Remove", &DomNode::Remove},
         {"Dispose", &DomNode::Dispose},
         {"On", &DomNode::On},
         {"Off", &DomNode::Off},
         {"Animate", &DomNode::Animate}},
        &api);
    api.Bind("CreateElement", [context](const Arguments& args) {
        return CreateElement(*Lock(context), args);
    });
    api.Bind("FromXml", [context](std::string_view xml) { return Lock(context)->FromXml(xml); });
    api.Bind("Xml", api.GetPropertyObject("FromXml"));
}
}
