/**
 * @file win32-accessibility.cc
 * @brief Adapts the live scene to native Windows UI Automation providers.
 */

#include "win32-accessibility.h"

#include "win32-accessibility-state.h"
#include "../../unicode.h"
#include "../../window.h"

#include <ole2.h>
#include <uiautomation.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <iterator>
#include <limits>
#include <new>
#include <utility>

namespace XOS::UI::Detail {
namespace {

/**
 * @brief Map a portable semantic role to its native control type.
 * @param role Current role of a live node.
 * @return UI Automation control type identifier.
 */
CONTROLTYPEID ControlType(AccessibilityRole role) noexcept {
    switch (role) {
    case AccessibilityRole::COMBO_BOX:      return UIA_ComboBoxControlTypeId;
    case AccessibilityRole::IMAGE:          return UIA_ImageControlTypeId;
    case AccessibilityRole::SCROLL_BAR:     return UIA_ScrollBarControlTypeId;
    case AccessibilityRole::SLIDER:         return UIA_SliderControlTypeId;
    case AccessibilityRole::PROGRESS_BAR:   return UIA_ProgressBarControlTypeId;
    case AccessibilityRole::LABEL:          return UIA_TextControlTypeId;
    case AccessibilityRole::LINK:           return UIA_HyperlinkControlTypeId;
    case AccessibilityRole::BUTTON:         return UIA_ButtonControlTypeId;
    case AccessibilityRole::CHECK_BOX:      return UIA_CheckBoxControlTypeId;
    case AccessibilityRole::RADIO_BUTTON:   return UIA_RadioButtonControlTypeId;
    case AccessibilityRole::TEXT_FIELD:
    case AccessibilityRole::TEXT_AREA:
    case AccessibilityRole::PASSWORD_FIELD: return UIA_EditControlTypeId;
    case AccessibilityRole::LIST:           return UIA_ListControlTypeId;
    case AccessibilityRole::ROW:            return UIA_ListItemControlTypeId;
    case AccessibilityRole::NONE:           return UIA_PaneControlTypeId;
    }
    return UIA_PaneControlTypeId;
}

/**
 * @brief Convert a portable string to COM-owned storage.
 * @param text Borrowed UTF-8 text.
 * @param output Empty field receiving the BSTR.
 * @return COM status.
 */
HRESULT AssignString(std::string_view text, BSTR& output) {
    const auto wide = ToUtf16(text);
    if (wide.size() > std::numeric_limits<UINT>::max()) {
        return E_OUTOFMEMORY;
    }
    output = SysAllocStringLen(
        reinterpret_cast<const wchar_t*>(wide.data()), static_cast<UINT>(wide.size()));
    return output ? S_OK : E_OUTOFMEMORY;
}

/**
 * @brief Contain allocation failures or application exceptions at COM entry points.
 * @param action Provider operation executed on the owning UI thread.
 * @return Operation result as a COM status.
 */
template <typename Action>
HRESULT Guard(Action&& action) noexcept {
    try {
        return action();
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    } catch (...) {
        return E_FAIL;
    }
}

/**
 * @brief Decide if an accessible node represents an editor with a public value.
 * @param node Live semantic node.
 * @return True for a non-private text editor.
 */
bool CanSetValue(const AccessibilityNode& node) noexcept {
    return node.role_ == AccessibilityRole::TEXT_FIELD ||
           node.role_ == AccessibilityRole::TEXT_AREA;
}

/**
 * @brief Decide if a node has a direct activation action.
 * @param node Live semantic node.
 * @return True for an invokable button or logical item.
 */
bool CanInvoke(const AccessibilityNode& node) noexcept {
    return node.role_ == AccessibilityRole::BUTTON || node.role_ == AccessibilityRole::LINK ||
           node.role_ == AccessibilityRole::RADIO_BUTTON ||
           (node.role_ == AccessibilityRole::ROW && node.row_pressable_);
}

}

/**
 * @brief Represents a fragment root, a live semantic control or a logical list row.
 */
class Win32AccessibilityProvider final : public IRawElementProviderSimple,
                                         public IRawElementProviderFragment,
                                         public IRawElementProviderFragmentRoot,
                                         public IInvokeProvider,
                                         public IExpandCollapseProvider,
                                         public IValueProvider,
                                         public IRangeValueProvider,
                                         public IToggleProvider,
                                         public IScrollItemProvider {
public:

    /**
     * @brief Hold stable handles independently of the lifetime of Skia views.
     * @param state Owning fragment's shared state.
     * @param element Weak semantic owner, empty for the window root.
     * @param row Optional model row, identified without retaining a reusable row view.
     * @param identity Semantic owner identifier, zero for the fragment root.
     */
    Win32AccessibilityProvider(
        std::shared_ptr<Win32AccessibilityState> state,
        std::weak_ptr<Element>                   element  = {},
        std::optional<AccessibilityRowId>        row      = {},
        std::uint64_t                            identity = 0) noexcept
        : state_(std::move(state)), element_(std::move(element)), row_(row), identity_(identity) {
    }

    /**
     * @brief Provide COM interfaces with a single canonical IUnknown identity.
     * @param iid Requested interface.
     * @param output Destination for one retained reference.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        if (iid == __uuidof(IUnknown) || iid == __uuidof(IRawElementProviderSimple)) {
            *output = static_cast<IRawElementProviderSimple*>(this);
        } else if (iid == __uuidof(IRawElementProviderFragment)) {
            *output = static_cast<IRawElementProviderFragment*>(this);
        } else if (iid == __uuidof(IRawElementProviderFragmentRoot) && IsRoot()) {
            *output = static_cast<IRawElementProviderFragmentRoot*>(this);
        } else if (!IsRoot() && iid == __uuidof(IInvokeProvider)) {
            *output = static_cast<IInvokeProvider*>(this);
        } else if (!IsRoot() && iid == __uuidof(IExpandCollapseProvider)) {
            *output = static_cast<IExpandCollapseProvider*>(this);
        } else if (!IsRoot() && iid == __uuidof(IRangeValueProvider)) {
            *output = static_cast<IRangeValueProvider*>(this);
        } else if (!IsRoot() && iid == __uuidof(IValueProvider)) {
            *output = static_cast<IValueProvider*>(this);
        } else if (!IsRoot() && iid == __uuidof(IToggleProvider)) {
            *output = static_cast<IToggleProvider*>(this);
        } else if (row_ && iid == __uuidof(IScrollItemProvider)) {
            *output = static_cast<IScrollItemProvider*>(this);
        }
        if (!*output) {
            return E_NOINTERFACE;
        }
        AddRef();
        return S_OK;
    }

    /**
     * @brief Retain this native object. @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE AddRef() override {
        return ++references_;
    }

    /**
     * @brief Drop one native reference. @return Updated reference count.
     */
    ULONG STDMETHODCALLTYPE Release() override {
        const auto remaining = --references_;
        if (remaining == 0) {
            delete this;
        }
        return remaining;
    }

    /**
     * @brief Request server-side UI Automation calls on the provider's STA.
     * @param output Destination for the native flags.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_ProviderOptions(ProviderOptions* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = static_cast<ProviderOptions>(
            ProviderOptions_ServerSideProvider | ProviderOptions_UseComThreading);
        return S_OK;
    }

    /**
     * @brief Offer the pattern supported by the current semantic model.
     * @param pattern Requested pattern identifier.
     * @param output Destination for a retained interface or null.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE GetPatternProvider(PATTERNID pattern, IUnknown** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return Guard([&]() -> HRESULT {
            if (IsRoot()) {
                return LockWindow() ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (pattern == UIA_RangeValuePatternId &&
                std::holds_alternative<double>(node->value_)) {
                *output = static_cast<IRangeValueProvider*>(this);
            } else if (pattern == UIA_InvokePatternId && CanInvoke(*node)) {
                *output = static_cast<IInvokeProvider*>(this);
            } else if (
                pattern == UIA_ExpandCollapsePatternId &&
                (node->role_ == AccessibilityRole::COMBO_BOX || node->row_expandable_)) {
                *output = static_cast<IExpandCollapseProvider*>(this);
            } else if (
                pattern == UIA_ValuePatternId &&
                (CanSetValue(*node) || node->role_ == AccessibilityRole::COMBO_BOX)) {
                *output = static_cast<IValueProvider*>(this);
            } else if (
                pattern == UIA_TogglePatternId && node->role_ == AccessibilityRole::CHECK_BOX) {
                *output = static_cast<IToggleProvider*>(this);
            } else if (pattern == UIA_ScrollItemPatternId && row_) {
                *output = static_cast<IScrollItemProvider*>(this);
            }
            if (*output) {
                AddRef();
            }
            return S_OK;
        });
    }

    /**
     * @brief Expose native properties from the current scene.
     * @param property UI Automation property identifier.
     * @param output Destination VARIANT owned by the caller.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE GetPropertyValue(PROPERTYID property, VARIANT* output) override {
        if (!output) {
            return E_POINTER;
        }
        VariantInit(output);
        return Guard([&]() -> HRESULT {
            const auto window = LockWindow();
            if (!window) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (IsRoot()) {
                return S_OK;
            }
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto setFlag = [&](bool flag) {
                output->vt      = VT_BOOL;
                output->boolVal = flag ? VARIANT_TRUE : VARIANT_FALSE;
            };
            switch (property) {
            case UIA_ControlTypePropertyId:
                output->vt   = VT_I4;
                output->lVal = node->row_level_                       ? UIA_TreeItemControlTypeId
                               : node->list_ && node->list_->outline_ ? UIA_TreeControlTypeId
                                                                      : ControlType(node->role_);
                break;
            case UIA_NamePropertyId:
                output->vt = VT_BSTR;
                if (node->name_.empty() && node->role_ == AccessibilityRole::LABEL) {
                    if (const auto* label = std::get_if<std::string>(&node->value_)) {
                        return AssignString(*label, output->bstrVal);
                    }
                }
                return AssignString(node->name_, output->bstrVal);
            case UIA_IsControlElementPropertyId:
            case UIA_IsContentElementPropertyId: setFlag(true); break;
            case UIA_IsEnabledPropertyId:        setFlag(node->enabled_); break;
            case UIA_HasKeyboardFocusPropertyId: setFlag(node->focused_); break;
            case UIA_IsKeyboardFocusablePropertyId:
                setFlag(node->enabled_ && node->focusable_ && !row_);
                break;
            case UIA_IsOffscreenPropertyId: setFlag(node->bounds_.isEmpty()); break;
            case UIA_IsPasswordPropertyId:
                setFlag(node->role_ == AccessibilityRole::PASSWORD_FIELD);
                break;
            }
            return S_OK;
        });
    }

    /**
     * @brief Delegate native window properties only at the fragment root.
     * @param output Destination for the native host provider.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE
    get_HostRawElementProvider(IRawElementProviderSimple** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        if (!LockWindow()) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        return IsRoot() ? UiaHostProviderFromHwnd(state_->handle_, output) : S_OK;
    }

    /**
     * @brief Traverse semantic peers or logical rows without realizing them.
     * @param direction Requested relationship.
     * @param output Destination for a retained fragment or null.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE
    Navigate(NavigateDirection direction, IRawElementProviderFragment** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return Guard([&]() -> HRESULT {
            const auto window = LockWindow();
            if (!window) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto element = element_.lock();
            const auto node =
                element ? window->QueryAccessibilityNode(*element, AccessibilityQuery::METADATA)
                        : std::nullopt;
            if (!IsRoot() && !MatchesTarget(node)) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (direction == NavigateDirection_Parent) {
                if (row_) {
                    *output = MakeElement(element);
                } else if (!IsRoot()) {
                    state_->root_->AddRef();
                    *output = state_->root_;
                }
            } else if (row_) {
                if (direction == NavigateDirection_NextSibling &&
                    row_->index_ + 1 < node->list_->count_) {
                    *output = MakeElement(
                        element, AccessibilityRowId{row_->generation_, row_->index_ + 1});
                } else if (direction == NavigateDirection_PreviousSibling && row_->index_ > 0) {
                    *output = MakeElement(
                        element, AccessibilityRowId{row_->generation_, row_->index_ - 1});
                }
            } else if (
                direction == NavigateDirection_FirstChild ||
                direction == NavigateDirection_LastChild) {
                const bool first = direction == NavigateDirection_FirstChild;
                if (IsRoot()) {
                    const auto children = window->GetAccessibleElements();
                    if (!children.empty()) {
                        *output = MakeElement(first ? children.front() : children.back());
                    }
                } else if (node->list_ && node->list_->count_ != 0) {
                    *output = MakeElement(
                        element,
                        AccessibilityRowId{
                            node->list_->generation_, first ? 0 : node->list_->count_ - 1});
                }
            } else if (!IsRoot()) {
                const auto children = window->GetAccessibleElements();
                const auto found    = std::ranges::find(children, element);
                if (found != children.end()) {
                    if (direction == NavigateDirection_NextSibling &&
                        std::next(found) != children.end()) {
                        *output = MakeElement(*std::next(found));
                    } else if (
                        direction == NavigateDirection_PreviousSibling &&
                        found != children.begin()) {
                        *output = MakeElement(*std::prev(found));
                    }
                }
            }
            return S_OK;
        });
    }

    /**
     * @brief Assign stable child IDs scoped to the native HWND provider.
     * @param output Destination for a SAFEARRAY of integers.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE GetRuntimeId(SAFEARRAY** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output           = nullptr;
        const auto window = LockWindow();
        if (!window) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        if (IsRoot()) {
            return S_OK;
        }
        return Guard([&]() -> HRESULT {
            const auto element = element_.lock();
            if (!element || !MatchesTarget(window->QueryAccessibilityNode(
                                *element, AccessibilityQuery::METADATA))) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto bits = [](std::uint64_t value) {
                return static_cast<LONG>(static_cast<std::uint32_t>(value));
            };
            const std::array<LONG, 6> values{
                UiaAppendRuntimeId,
                bits(identity_),
                bits(identity_ >> 32),
                row_ ? bits(row_->generation_) : 0,
                row_ ? bits(row_->generation_ >> 32) : 0,
                row_ ? static_cast<LONG>(row_->index_) : 0};
            const LONG length = row_ ? 6 : 3;
            auto*      ids    = SafeArrayCreateVector(VT_I4, 0, length);
            if (!ids) {
                return E_OUTOFMEMORY;
            }
            for (LONG index = 0; index < length; ++index) {
                auto       value  = values[index];
                const auto status = SafeArrayPutElement(ids, &index, &value);
                if (FAILED(status)) {
                    SafeArrayDestroy(ids);
                    return status;
                }
            }
            *output = ids;
            return S_OK;
        });
    }

    /**
     * @brief Convert Skia's clipped logical bounds to physical screen coordinates.
     * @param output Native rectangle, zero for an offscreen row.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_BoundingRectangle(UiaRect* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = {};
        return Guard([&]() -> HRESULT {
            const auto window = LockWindow();
            if (!window) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            POINT origin{};
            if (!ClientToScreen(state_->handle_, &origin)) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto metrics = window->GetMetrics();
            if (IsRoot()) {
                *output = {
                    static_cast<double>(origin.x),
                    static_cast<double>(origin.y),
                    static_cast<double>(metrics.pixel_width_),
                    static_cast<double>(metrics.pixel_height_)};
            } else {
                const auto node = ReadNode();
                if (!node) {
                    return UIA_E_ELEMENTNOTAVAILABLE;
                }
                if (!node->bounds_.isEmpty()) {
                    *output = {
                        origin.x + node->bounds_.left() * metrics.scale_,
                        origin.y + node->bounds_.top() * metrics.scale_,
                        node->bounds_.width() * metrics.scale_,
                        node->bounds_.height() * metrics.scale_};
                }
            }
            return S_OK;
        });
    }

    /**
     * @brief Leave separately hosted HWND providers attached to their native windows.
     * @param output Destination for the optional embedded roots array.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE GetEmbeddedFragmentRoots(SAFEARRAY** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return S_OK;
    }

    /**
     * @brief Route accessibility focus to the scene's normal focus logic.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE SetFocus() override {
        if (IsRoot()) {
            return LockWindow() ? S_OK : UIA_E_ELEMENTNOTAVAILABLE;
        }
        return RunAction(AccessibilityAction::FOCUS);
    }

    /**
     * @brief Retain the live fragment root for child navigation.
     * @param output Destination for the native root interface.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_FragmentRoot(IRawElementProviderFragmentRoot** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        if (!LockWindow()) {
            return UIA_E_ELEMENTNOTAVAILABLE;
        }
        state_->root_->AddRef();
        *output = state_->root_;
        return S_OK;
    }

    /**
     * @brief Pick a visible semantic control using its physical screen position.
     * @param x Screen X in physical pixels.
     * @param y Screen Y in physical pixels.
     * @param output Destination for the closest native fragment.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE
    ElementProviderFromPoint(double x, double y, IRawElementProviderFragment** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return Guard([&]() -> HRESULT {
            const auto window = LockWindow();
            POINT      origin{};
            if (!window || !ClientToScreen(state_->handle_, &origin)) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto metrics = window->GetMetrics();
            const auto hit     = window->HitTestAccessibility(
                SkPoint::Make(
                    static_cast<float>((x - origin.x) / metrics.scale_),
                    static_cast<float>((y - origin.y) / metrics.scale_)));
            if (hit.element_) {
                *output = MakeElement(hit.element_, hit.row_);
            } else if (
                x >= origin.x && x < origin.x + metrics.pixel_width_ && y >= origin.y &&
                y < origin.y + metrics.pixel_height_) {
                AddRef();
                *output = this;
            }
            return S_OK;
        });
    }

    /**
     * @brief Return the currently focused Skia control for the native client.
     * @param output Destination for the focused fragment provider.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE GetFocus(IRawElementProviderFragment** output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return Guard([&]() -> HRESULT {
            const auto window = LockWindow();
            if (!window) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (const auto element = window->GetAccessibleFocus()) {
                *output = MakeElement(element);
            }
            return S_OK;
        });
    }

    /**
     * @brief Activate a button or logical row. @return COM status.
     */
    HRESULT STDMETHODCALLTYPE Invoke() override {
        return RunAction(AccessibilityAction::PRESS);
    }

    /**
     * @brief Toggle a check box through its normal action. @return COM status.
     */
    HRESULT STDMETHODCALLTYPE Toggle() override {
        return RunAction(AccessibilityAction::PRESS);
    }

    /**
     * @brief Return the current checked state.
     * @param output Destination for the native toggle state.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_ToggleState(ToggleState* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = ToggleState_Off;
        return Guard([&]() -> HRESULT {
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (const auto* value = std::get_if<bool>(&node->value_)) {
                *output = *value ? ToggleState_On : ToggleState_Off;
            }
            return S_OK;
        });
    }

    /**
     * @brief Reveal a logical list row. @return COM status.
     */
    HRESULT STDMETHODCALLTYPE ScrollIntoView() override {
        return RunAction(AccessibilityAction::SCROLL_TO_VISIBLE);
    }

    /**
     * @brief Expose the children of this accessible item.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE Expand() override {
        return RunAction(AccessibilityAction::EXPAND);
    }

    /**
     * @brief Hide the children of this accessible item.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE Collapse() override {
        return RunAction(AccessibilityAction::COLLAPSE);
    }

    /**
     * @brief Read the disclosure state of this item.
     * @param output Receives the current state on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_ExpandCollapseState(ExpandCollapseState* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = ExpandCollapseState_LeafNode;
        return Guard([&]() -> HRESULT {
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (node->role_ != AccessibilityRole::COMBO_BOX && !node->row_expandable_) {
                return UIA_E_NOTSUPPORTED;
            }
            *output =
                node->expanded_ ? ExpandCollapseState_Expanded : ExpandCollapseState_Collapsed;
            return S_OK;
        });
    }

    /**
     * @brief Replace a public editor value using its existing undoable input path.
     * @param value NUL-terminated native text.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE SetValue(LPCWSTR value) override {
        if (!value) {
            return E_INVALIDARG;
        }
        return Guard([&]() -> HRESULT {
            const std::wstring_view wide(value);
            return RunAction(
                AccessibilityAction::SET_TEXT, std::u16string(wide.begin(), wide.end()));
        });
    }

    /**
     * @brief Read a public editor value without exposing password contents.
     * @param output Destination for COM-owned text.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_Value(BSTR* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = nullptr;
        return Guard([&]() -> HRESULT {
            const auto node = ReadNode(AccessibilityQuery::FULL);
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (!CanSetValue(*node) && node->role_ != AccessibilityRole::COMBO_BOX) {
                return UIA_E_NOTSUPPORTED;
            }
            const auto* value = std::get_if<std::string>(&node->value_);
            return AssignString(value ? std::string_view(*value) : std::string_view{}, *output);
        });
    }

    /**
     * @brief Report whether the exposed value can be replaced.
     * @param output Destination for the COM boolean.
     * @return COM status.
     */
    HRESULT STDMETHODCALLTYPE get_IsReadOnly(BOOL* output) override {
        if (!output) {
            return E_POINTER;
        }
        *output = TRUE;
        return Guard([&]() -> HRESULT {
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            *output = !node->enabled_ ||
                      (!IsEditableRange(node->role_) && (!CanSetValue(*node) || !node->focusable_));
            return S_OK;
        });
    }

    /**
     * @brief Request a numeric value through the range provider.
     * @param value New value in the accessible range.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE SetValue(double value) override {
        if (!(value >= 0 && value <= 1)) {
            return E_INVALIDARG;
        }
        return Guard([&]() -> HRESULT {
            const auto window  = LockWindow();
            const auto element = element_.lock();
            const auto node    = ReadNode();
            if (!window || !element || !node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (!node->enabled_) {
                return UIA_E_ELEMENTNOTENABLED;
            }
            if (row_ || !IsEditableRange(node->role_)) {
                return UIA_E_NOTSUPPORTED;
            }
            return window->SetAccessibilityRangeValue(*element, value) ? S_OK : UIA_E_NOTSUPPORTED;
        });
    }

    /**
     * @brief Read the current value of the accessible range.
     * @param out Receives the numeric result on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_Value(double* out) override {
        return ReadRange(out);
    }

    /**
     * @brief Read the lower bound of the accessible range.
     * @param out Receives the numeric result on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_Minimum(double* out) override {
        return ReadRange(out, 0.);
    }

    /**
     * @brief Read the upper bound of the accessible range.
     * @param out Receives the numeric result on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_Maximum(double* out) override {
        return ReadRange(out, 1.);
    }

    /**
     * @brief Read the fine adjustment step of the accessible range.
     * @param out Receives the numeric result on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_SmallChange(double* out) override {
        return ReadRange(out, .01, true);
    }

    /**
     * @brief Read the coarse adjustment step of the accessible range.
     * @param out Receives the numeric result on success.
     * @return COM status, including an error for an unavailable element.
     */
    HRESULT STDMETHODCALLTYPE get_LargeChange(double* out) override {
        return ReadRange(out, .1, true);
    }

    /**
     * @brief Invalidate all related providers before releasing the native window.
     */
    void Disconnect() noexcept {
        state_->root_ = nullptr;
        state_->window_.reset();
        state_->element_ids_.clear();
    }

private:

    /**
     * @brief Determine whether this handle represents the window root. @return Root status.
     */
    [[nodiscard]] bool IsRoot() const noexcept {
        return identity_ == 0;
    }

    /**
     * @brief Resolve the live scene only on its owner thread.
     * @return Retained window or empty after detachment or an invalid call.
     */
    [[nodiscard]] std::shared_ptr<Window> LockWindow() const noexcept {
        if (GetCurrentThreadId() != state_->thread_ || !state_->root_) {
            return {};
        }
        auto window = state_->window_.lock();
        return window && !window->IsClosed() ? window : nullptr;
    }

    /**
     * @brief Read semantic properties from the current window client.
     * @param query Attributes needed by the UI Automation operation.
     * @return Live element or logical row data.
     */
    [[nodiscard]] std::optional<AccessibilityNode> ReadNode(
        AccessibilityQuery query = AccessibilityQuery::METADATA) const {
        const auto window  = LockWindow();
        const auto element = element_.lock();
        if (!window || !element) {
            return {};
        }
        return row_ ? window->GetAccessibilityRow(*element, *row_)
                    : window->QueryAccessibilityNode(*element, query);
    }

    /**
     * @brief Validate a logical row against its owner's current model generation and size.
     * @param owner Current semantic data for the owning control.
     * @return True while this native handle still identifies a live target.
     */
    [[nodiscard]] bool MatchesTarget(const std::optional<AccessibilityNode>& owner) const noexcept {
        return owner && (!row_ || (owner->list_ && row_->generation_ == owner->list_->generation_ &&
                                   row_->index_ < owner->list_->count_));
    }

    /**
     * @brief Create a retained native child sharing this fragment's identity registry.
     * @param element Live semantic control.
     * @param row Optional logical row scoped to the control.
     * @return New COM handle with one reference.
     */
    [[nodiscard]] Win32AccessibilityProvider* MakeElement(
        const std::shared_ptr<Element>&   element,
        std::optional<AccessibilityRowId> row = {}) {
        const auto key = std::weak_ptr<Element>(element);
        if (const auto found = state_->element_ids_.find(key);
            found != state_->element_ids_.end()) {
            return new Win32AccessibilityProvider(state_, key, row, found->second);
        }
        if ((state_->next_id_ & 255) == 0) {
            std::erase_if(
                state_->element_ids_, [](const auto& item) { return item.first.expired(); });
        }
        const auto identity = state_->next_id_++;
        state_->element_ids_.emplace(key, identity);
        return new Win32AccessibilityProvider(state_, key, row, identity);
    }

    /**
     * @brief Read the current numeric bounds and step sizes.
     * @param out Receives the requested result on success.
     * @param fixed Fixed.
     * @param step Step.
     * @return COM status for the requested operation.
     */
    HRESULT ReadRange(double* out, std::optional<double> fixed = {}, bool step = false) {
        if (!out) {
            return E_POINTER;
        }
        *out = 0;
        return Guard([&]() -> HRESULT {
            const auto node = ReadNode();
            if (!node) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto* value = std::get_if<double>(&node->value_);
            if (!value) {
                return UIA_E_NOTSUPPORTED;
            }
            *out = step && node->role_ == AccessibilityRole::PROGRESS_BAR
                       ? std::numeric_limits<double>::quiet_NaN()
                       : fixed.value_or(*value);
            return S_OK;
        });
    }

    /**
     * @brief Validate a native action and dispatch it to the application model.
     * @param action Native accessibility operation.
     * @param value Optional replacement text for an editor.
     * @return COM status.
     */
    HRESULT RunAction(AccessibilityAction action, std::u16string_view value = {}) {
        return Guard([&]() -> HRESULT {
            const auto window  = LockWindow();
            const auto element = element_.lock();
            if (!window || !element) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            const auto node =
                window->QueryAccessibilityNode(*element, AccessibilityQuery::METADATA);
            if (!MatchesTarget(node)) {
                return UIA_E_ELEMENTNOTAVAILABLE;
            }
            if (!node->enabled_) {
                return UIA_E_ELEMENTNOTENABLED;
            }
            const bool handled =
                row_ ? window->PerformAccessibilityRowAction(*element, *row_, action)
                     : window->PerformAccessibilityAction(*element, action, value);
            if (handled && action == AccessibilityAction::FOCUS && LockWindow()) {
                ::SetFocus(state_->handle_);
            }
            return handled ? S_OK : UIA_E_NOTSUPPORTED;
        });
    }

    /**
     * @brief COM references can be added or released by native callers on different threads.
     */
    std::atomic<ULONG> references_{1};

    /**
     * @brief Shared fragment state owned independently of the Win32 window.
     */
    std::shared_ptr<Win32AccessibilityState> state_;

    /**
     * @brief Borrowed semantic target, expired when its component is retired.
     */
    std::weak_ptr<Element> element_;

    /**
     * @brief Logical row identity when one model item is exposed.
     */
    std::optional<AccessibilityRowId> row_;

    /**
     * @brief Nonzero control identifier within the fragment.
     */
    std::uint64_t identity_;
};

/**
 * @brief Bind the HWND and the provider root to the owning STA.
 * @param handle Hosting native window.
 * @param window Weak scene owner.
 */
Win32Accessibility::Win32Accessibility(HWND handle, std::weak_ptr<Window> window) noexcept {
    initialized_ = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED));
    if (initialized_) {
        static_cast<void>(Guard([&]() -> HRESULT {
            auto state     = std::make_shared<Win32AccessibilityState>();
            state->window_ = std::move(window);
            state->handle_ = handle;
            state->thread_ = GetCurrentThreadId();
            root_          = new Win32AccessibilityProvider(state);
            state->root_   = root_;
            return S_OK;
        }));
    }
}

/**
 * @brief Retire the HWND provider and its apartment reference.
 */
Win32Accessibility::~Win32Accessibility() {
    if (root_) {
        root_->Disconnect();
        UiaDisconnectProvider(root_);
        root_->Release();
    }
    if (initialized_) {
        CoUninitialize();
    }
}

/**
 * @brief Match the UI Automation object identifier without altering other native providers.
 * @param lParam Value from WM_GETOBJECT.
 * @return True when this request is for the client-area fragment.
 */
bool Win32Accessibility::HandlesRequest(LPARAM lParam) noexcept {
    return static_cast<LONG>(lParam) == UiaRootObjectId;
}

/**
 * @brief Publish the fragment in response to WM_GETOBJECT.
 * @param handle Hosting native window.
 * @param wParam Original message word.
 * @param lParam Original message data.
 * @return Native UI Automation result.
 */
LRESULT Win32Accessibility::Respond(HWND handle, WPARAM wParam, LPARAM lParam) const noexcept {
    return root_ ? UiaReturnRawElementProvider(handle, wParam, lParam, root_) : 0;
}

/**
 * @brief Raise the standard UI Automation focus event for the current semantic focus.
 */
void Win32Accessibility::NotifyFocusChanged() const noexcept {
    if (!root_ || !UiaClientsAreListening()) {
        return;
    }
    IRawElementProviderFragment* focused = nullptr;
    if (SUCCEEDED(root_->GetFocus(&focused)) && focused) {
        IRawElementProviderSimple* provider = nullptr;
        if (SUCCEEDED(focused->QueryInterface(
                __uuidof(IRawElementProviderSimple), reinterpret_cast<void**>(&provider)))) {
            UiaRaiseAutomationEvent(provider, UIA_AutomationFocusChangedEventId);
            provider->Release();
        }
        focused->Release();
    }
}

/**
 * @brief Send one root structure notification for a committed scene update.
 */
void Win32Accessibility::NotifyTreeChanged() const noexcept {
    if (root_ && UiaClientsAreListening()) {
        UiaRaiseStructureChangedEvent(root_, StructureChangeType_ChildrenInvalidated, nullptr, 0);
    }
}
}
