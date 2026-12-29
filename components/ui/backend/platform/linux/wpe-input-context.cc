/**
 * @file wpe-input-context.cc
 * @brief Adapts WebKit's input method signals to the existing native text-input protocol.
 */

#include "wpe-input-context.h"

#if defined(NXR_UI_WPE)
#include "../../unicode.h"

#include <algorithm>
#include <limits>
#include <string_view>
#include <utility>

namespace XOS::UI::Detail {

namespace {

/**
 * @brief Input state owned by the WebKit context on the UI thread.
 */
class InputState {
public:

    /**
     * @brief Last committed context and caret reported by the web process.
     */
    TextInputState editor_;

    /**
     * @brief Unconfirmed text in the format required by WebKit's preedit callback.
     */
    std::string preedit_;

    /**
     * @brief UTF-16 length of the pending preedit.
     */
    std::size_t preedit_length_ = 0;

    /**
     * @brief UTF-16 caret offset returned to WebKit for the current preedit.
     */
    unsigned cursor_ = 0;

    /**
     * @brief Callback to publish a native input method state change.
     */
    std::function<void()> observer_;

    /**
     * @brief Deliver a notification without unwinding through GLib.
     */
    void Notify() const noexcept {
        try {
            if (const auto observer = observer_) {
                observer();
            }
        } catch (...) {
            /*
             * GLib callbacks cannot propagate application exceptions.
             */
        }
    }

    /**
     * @brief Advance the document generation after a local edit or changed web snapshot.
     */
    void InvalidateDocument() noexcept {
        editor_.document_revision_ = editor_.document_revision_.value_or(0) + 1;
        ++editor_.revision_;
    }

    /**
     * @brief Forget surrounding text and selection when the editor session ends.
     */
    void ClearSurrounding() noexcept {
        editor_.text_.clear();
        editor_.anchor_ = 0;
        editor_.caret_  = 0;
        editor_.marked_replacement_.reset();
        InvalidateDocument();
    }

    /**
     * @brief Drop local preedit data before notifying WebKit.
     */
    void ClearPreedit() noexcept {
        preedit_.clear();
        preedit_length_ = 0;
        cursor_         = 0;
        editor_.marked_replacement_.reset();
        ++editor_.revision_;
    }
};

/**
 * @brief GObject instance wrapping the C++ state for the WebKit virtual methods.
 */
struct SceneInputContext {
    /**
     * @brief Native parent at offset zero for GObject casts.
     */
    WebKitInputMethodContext parent_;

    /**
     * @brief Owned per-instance state initialized by the GObject factory.
     */
    InputState* state_;
};

/**
 * @brief GObject class with the base WebKit class layout.
 */
using SceneInputContextClass = WebKitInputMethodContextClass;

G_DEFINE_TYPE(SceneInputContext, scene_input_context, WEBKIT_TYPE_INPUT_METHOD_CONTEXT)

/**
 * @brief Access the state of an installed scene input context.
 * @param context Native instance created by this adapter.
 * @return State valid while the GObject remains alive.
 */
InputState& GetState(WebKitInputMethodContext* context) noexcept {
    return *reinterpret_cast<SceneInputContext*>(context)->state_;
}

/**
 * @brief Release C++ storage before finalizing the GObject base.
 * @param object Scene input context instance.
 */
void Finalize(GObject* object) {
    delete reinterpret_cast<SceneInputContext*>(object)->state_;
    G_OBJECT_CLASS(scene_input_context_parent_class)->finalize(object);
}

/**
 * @brief Copy the current preedit to WebKit.
 * @param context Native context.
 * @param text Optional destination for an owned UTF-8 string.
 * @param underlines Optional destination for a native underline list.
 * @param cursor Optional destination for the UTF-16 caret offset.
 */
void ReadPreedit(
    WebKitInputMethodContext* context,
    char**                    text,
    GList**                   underlines,
    unsigned*                 cursor) {
    const auto& state = GetState(context);
    if (text) {
        *text = g_strdup(state.preedit_.c_str());
    }
    if (underlines) {
        *underlines = nullptr;
    }
    if (cursor) {
        *cursor = state.cursor_;
    }
}

/**
 * @brief Mark the page's editor as active before native text input is enabled.
 * @param context Native context.
 */
void FocusIn(WebKitInputMethodContext* context) {
    auto& state            = GetState(context);
    state.editor_.enabled_ = true;
    ++state.editor_.revision_;
    state.Notify();
}

/**
 * @brief Retire selection, composition and candidate geometry on focus loss.
 * @param context Native context.
 */
void FocusOut(WebKitInputMethodContext* context) {
    auto& state            = GetState(context);
    state.editor_.enabled_ = false;
    state.editor_.height_  = 0;
    state.ClearSurrounding();
    state.ClearPreedit();
    state.Notify();
}

/**
 * @brief Forget preedit canceled by WebKit.
 * @param context Native context.
 */
void Reset(WebKitInputMethodContext* context) {
    auto& state = GetState(context);
    state.ClearPreedit();
    state.Notify();
}

/**
 * @brief Publish native browser-local candidate geometry.
 * @param context Native context.
 * @param x Caret left in logical viewport pixels.
 * @param y Caret top in logical viewport pixels.
 * @param width Caret width, unused by the toolkit's text input state.
 * @param height Caret height in logical viewport pixels.
 */
void SetCaret(WebKitInputMethodContext* context, int x, int y, int width, int height) {
    static_cast<void>(width);
    auto& state           = GetState(context);
    state.editor_.x_      = static_cast<float>(x);
    state.editor_.y_      = static_cast<float>(y);
    state.editor_.height_ = static_cast<float>(height);
    state.Notify();
}

/**
 * @brief Preserve WebKit's current text window and convert its byte indices to UTF-16.
 * @param context Native context.
 * @param text Borrowed UTF-8 context from the web process.
 * @param length Length in bytes.
 * @param cursor Byte offset of the active selection endpoint.
 * @param anchor Byte offset of the other selection endpoint.
 */
void SetSurrounding(
    WebKitInputMethodContext* context,
    const char*               text,
    unsigned                  length,
    unsigned                  cursor,
    unsigned                  anchor) noexcept {
    auto& state = GetState(context);
    if (state.editor_.password_) {
        return;
    }
    try {
        const std::string_view value(text ? text : "", text ? length : 0);
        const auto             caretOffset  = GetUtf16Offset(value, cursor);
        const auto             anchorOffset = GetUtf16Offset(value, anchor);
        if (!caretOffset || !anchorOffset) {
            state.ClearSurrounding();
        } else if (state.preedit_.empty()) {
            auto decoded = ToUtf16(value);
            if (state.editor_.text_ != decoded) {
                state.editor_.text_ = std::move(decoded);
                state.InvalidateDocument();
            }
            state.editor_.caret_  = *caretOffset;
            state.editor_.anchor_ = *anchorOffset;
            ++state.editor_.revision_;
        }
        state.Notify();
    } catch (...) {
        state.ClearSurrounding();
    }
}

/**
 * @brief Refresh the native input mode before advertising any surrounding context.
 * @param object Scene input context.
 * @param property Changed property descriptor.
 * @param data Unused GLib user data.
 */
void SetPurpose(GObject* object, GParamSpec* property, gpointer data) {
    static_cast<void>(property);
    static_cast<void>(data);
    auto*      context      = WEBKIT_INPUT_METHOD_CONTEXT(object);
    auto&      state        = GetState(context);
    const auto purpose      = webkit_input_method_context_get_input_purpose(context);
    const bool privateInput = purpose == WEBKIT_INPUT_PURPOSE_PASSWORD;
    if (privateInput != state.editor_.password_) {
        state.ClearSurrounding();
        state.editor_.password_ = privateInput;
    }
    state.editor_.numeric_ = purpose == WEBKIT_INPUT_PURPOSE_DIGITS ||
                             purpose == WEBKIT_INPUT_PURPOSE_NUMBER ||
                             purpose == WEBKIT_INPUT_PURPOSE_PHONE;
    state.Notify();
}

/**
 * @brief Register the WebKit virtual methods and resource destructor.
 * @param type Native class being initialized.
 */
void scene_input_context_class_init(SceneInputContextClass* type) {
    G_OBJECT_CLASS(type)->finalize = Finalize;
    type->get_preedit              = ReadPreedit;
    type->notify_focus_in          = FocusIn;
    type->notify_focus_out         = FocusOut;
    type->notify_cursor_area       = SetCaret;
    type->notify_surrounding       = SetSurrounding;
    type->reset                    = Reset;
}

/**
 * @brief Construct the C++ data for one input context instance.
 * @param context Native instance allocated by GObject.
 */
void scene_input_context_init(SceneInputContext* context) {
    context->state_ = new InputState;
}

/**
 * @brief Validate and execute an explicit surrounding replacement through native IME signals.
 * @param context Native context.
 * @param state Current editor state.
 * @param event Requested edit, with a committed UTF-16 range.
 * @return True when the edit is representable using WebKit's input method API.
 */
bool Replace(WebKitInputMethodContext* context, InputState& state, const TextInputEvent& event) {
    if (!event.replacement_ || state.editor_.password_ || !state.preedit_.empty()) {
        return false;
    }

    const auto [first, last]  = *event.replacement_;
    const auto text           = std::u16string_view(state.editor_.text_);
    const auto selectionStart = std::min(state.editor_.anchor_, state.editor_.caret_);
    const auto selectionEnd   = std::max(state.editor_.anchor_, state.editor_.caret_);
    const auto offset =
        static_cast<std::int64_t>(first) - static_cast<std::int64_t>(selectionStart);
    if (first > last || !IsUtf16Boundary(text, first) || !IsUtf16Boundary(text, last) ||
        offset < std::numeric_limits<int>::min() || offset > std::numeric_limits<int>::max() ||
        last - first > std::numeric_limits<unsigned>::max()) {
        return false;
    }

    /*
     * A single signal can delete one span and leave a collapsed caret at the span.
     */
    const auto expected = first + event.text_.size();
    if (first > selectionStart || last < selectionEnd ||
        (event.selection_after_ && *event.selection_after_ != std::pair(expected, expected))) {
        return false;
    }

    const auto committed = ToUtf8(event.text_);
    state.InvalidateDocument();
    g_signal_emit_by_name(
        context,
        "delete-surrounding",
        static_cast<int>(offset),
        static_cast<unsigned>(last - first));
    if (!committed.empty()) {
        g_signal_emit_by_name(context, "committed", committed.c_str());
    }
    return true;
}

}

/**
 * @brief Install a custom WebKit text input context.
 * @param browser Live web view receiving text-method signals.
 * @return Owned reference also retained by the browser.
 */
WebKitInputMethodContext* CreateWpeInputContext(WebKitWebView* browser) {
    auto* context =
        WEBKIT_INPUT_METHOD_CONTEXT(g_object_new(scene_input_context_get_type(), nullptr));
    g_signal_connect(context, "notify::input-purpose", G_CALLBACK(SetPurpose), nullptr);
    webkit_web_view_set_input_method_context(browser, context);
    return context;
}

/**
 * @brief Set the callback that wakes the native text input method.
 * @param context Installed WPE editor context.
 * @param observer Callback used on the browser thread.
 */
void ObserveWpeInput(WebKitInputMethodContext* context, std::function<void()> observer) {
    GetState(context).observer_ = std::move(observer);
}

/**
 * @brief Copy only the context requested by the platform.
 * @param context Installed WPE editor context.
 * @param query Controls whether to include text or candidate geometry.
 * @return Latest active editor snapshot.
 */
TextInputState QueryWpeInput(WebKitInputMethodContext* context, TextInputQuery query) {
    const auto&    state  = GetState(context);
    const auto&    source = state.editor_;
    TextInputState result;
    result.enabled_           = source.enabled_;
    result.numeric_           = source.numeric_;
    result.password_          = source.password_;
    result.revision_          = source.revision_;
    result.document_revision_ = source.document_revision_;
    if (query != TextInputQuery::SUMMARY && query != TextInputQuery::TEXT) {
        result.x_      = source.x_;
        result.y_      = source.y_;
        result.height_ = source.height_;
    }
    if (!result.enabled_ || result.password_) {
        return result;
    }
    result.anchor_             = source.anchor_;
    result.caret_              = source.caret_;
    result.text_length_        = source.text_.size();
    result.marked_length_      = state.preedit_length_;
    result.marked_start_       = state.cursor_;
    result.marked_end_         = state.cursor_;
    result.marked_replacement_ = source.marked_replacement_;
    if (query == TextInputQuery::TEXT || query == TextInputQuery::FULL) {
        result.text_   = source.text_;
        result.marked_ = ToUtf16(state.preedit_);
    }
    if (query == TextInputQuery::SURROUNDING || query == TextInputQuery::VISIBLE_SURROUNDING) {
        result.surrounding_ =
            MakeUtf8SurroundingText(source.text_, result, kNativeSurroundingLimit);
    }
    return result;
}

/**
 * @brief Translate a portable composition or commit to WebKit IME signals.
 * @param context Installed WPE editor context.
 * @param event Edit requested by the host input method.
 * @return True when WebKit accepted the operation.
 */
bool ApplyWpeInput(WebKitInputMethodContext* context, const TextInputEvent& event) {
    auto& state = GetState(context);
    if (!state.editor_.enabled_ || !IsWellFormedUtf16(event.text_) ||
        event.text_.find(u'\0') != std::u16string::npos) {
        return false;
    }

    switch (event.type_) {
    case TextInputEvent::Type::MARK:
        if (event.replacement_) {
            return false;
        }
        if (event.text_.empty()) {
            CancelWpeInput(context);
            return true;
        }
        if (!IsUtf16Boundary(event.text_, event.mark_end_) ||
            event.mark_end_ > std::numeric_limits<unsigned>::max()) {
            return false;
        }
        if (state.preedit_.empty()) {
            if (!state.editor_.password_) {
                state.editor_.marked_replacement_ =
                    std::minmax(state.editor_.anchor_, state.editor_.caret_);
            }
            g_signal_emit_by_name(context, "preedit-started");
        }
        state.preedit_        = ToUtf8(event.text_);
        state.preedit_length_ = event.text_.size();
        state.cursor_         = static_cast<unsigned>(event.mark_end_);
        ++state.editor_.revision_;
        g_signal_emit_by_name(context, "preedit-changed");
        return true;
    case TextInputEvent::Type::COMMIT:
    case TextInputEvent::Type::CONFIRM_MARKED: {
        if (event.replacement_ ||
            (event.type_ == TextInputEvent::Type::CONFIRM_MARKED && state.preedit_.empty())) {
            return false;
        }
        const auto text =
            event.type_ == TextInputEvent::Type::COMMIT ? ToUtf8(event.text_) : state.preedit_;
        state.ClearPreedit();
        state.InvalidateDocument();
        g_signal_emit_by_name(context, "committed", text.c_str());
        return true;
    }
    case TextInputEvent::Type::REPLACE: return Replace(context, state, event);
    case TextInputEvent::Type::UNMARK:  CancelWpeInput(context); return true;
    case TextInputEvent::Type::COMMAND:
        if (event.command_ == TextCommand::ESCAPE && !state.preedit_.empty()) {
            CancelWpeInput(context);
            return true;
        }
        return false;
    case TextInputEvent::Type::MARK_SELECTION: return false;
    }
    return false;
}

/**
 * @brief End an active preedit without committing its text.
 * @param context Installed WPE editor context.
 */
void CancelWpeInput(WebKitInputMethodContext* context) noexcept {
    auto& state = GetState(context);
    if (!state.preedit_.empty()) {
        state.ClearPreedit();
        g_signal_emit_by_name(context, "preedit-finished");
    }
}

}
#endif
