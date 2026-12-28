/**
 * @file v.cc
 * @brief Edit one lighting tint without rebuilding the inspector during pointer capture.
 */
#include "v.h"
#include "../layout/v.h"
#include "../label/v.h"
#include "../button/v.h"
#include "../icon/v.h"
#include "../transform-field/v.h"
#include "components/ui/view/x/color-picker-surface.h"
#include "common/format/format.h"
#include <charconv>

namespace XOS::Sr3d::Detail {
namespace {
using Surface = UI::Detail::ColorPickerSurface;
using Kind    = Surface::Kind;

/** @brief Hold only weak control references so dismissing the layer releases the entire draft. */
class ColorDraft final {
public:

    /** @brief Initialize the original color and its HSV representation. */
    ColorDraft(int rgb, Command command, Dispatch send)
        : original_(rgb), rgb_(rgb), command_(command), send_(std::move(send)) {
        SkColorToHSV(Argb(), hsv_.data());
    }

    /** @brief Update hue independently of the current saturation, including grayscale. */
    void Drag(Kind channel, float x, float y) {
        if (channel == Kind::HUE) {
            hsv_[0] = std::min(x * 360.f, 359.999f);
        } else {
            hsv_[1] = x;
            hsv_[2] = y;
        }
        const int next = SkHSVToColor(hsv_.data()) & 0xffffff;
        Sync(next, -1, false);
    }

    /** @brief Resolve the packed readout for a single RGB component. */
    int Component(int channel) const {
        return (rgb_ >> (16 - 8 * channel)) & 255;
    }

    /** @brief Preserve the other two channels when scrubbing or typing an RGB value. */
    void Channel(int channel, int value) {
        const auto shift = 16 - 8 * channel;
        FromRgb((rgb_ & ~(255 << shift)) | (value << shift), channel);
    }

    /** @brief Reconcile hue after a direct edit and retain it when moving through gray. */
    void FromRgb(int next, int source) {
        const auto hue = hsv_[0];
        SkColorToHSV(0xff000000u | next, hsv_.data());
        if (hsv_[1] == 0) {
            hsv_[0] = hue;
        }
        Sync(next, source, source == 3);
    }

    /** @brief Accept six hex digits with an optional leading hash. */
    void ReadHex(UI::TextField& input) {
        if (syncing_) {
            return;
        }
        const auto       text = input.GetText();
        std::string_view digits(text);
        if (digits.starts_with('#')) {
            digits.remove_prefix(1);
        }
        int        value  = 0;
        const auto end    = digits.data() + digits.size();
        const auto parsed = std::from_chars(digits.data(), end, value, 16);
        valid_ = digits.size() == 6 && parsed.ec == std::errc{} && parsed.ptr == end && value >= 0;
        if (valid_) {
            FromRgb(value, 3);
        } else {
            input.SetAttribute("accent-color", Tone("#ff956c", "#9a4705"));
            if (const auto button = accept_.lock()) {
                button->SetEnabled(false);
            }
        }
    }

    /** @brief Send exactly one history-producing action for the entire draft. */
    void Apply() const {
        if (valid_) {
            send_(rgb_ == original_ ? Command::DISMISS : command_, rgb_);
        }
    }

    /** @brief Return the current color with opaque coverage. */
    SkColor Argb() const {
        return 0xff000000u | rgb_;
    }

    /** @brief Format the six digits without the static prefix. */
    std::string Hex() const {
        return Common::Format("{:06X}", rgb_);
    }

    int                                          original_;
    std::array<float, 3>                         hsv_{};
    std::array<std::weak_ptr<Surface>, 3>        surfaces_;
    std::array<std::weak_ptr<TransformField>, 3> channels_;
    std::weak_ptr<UI::TextField>                 hex_;
    std::weak_ptr<UI::Element>                   accept_;

private:

    /** @brief Reflect a draft in the other controls, then notify the renderer once. */
    void Sync(int next, int source, bool typing) {
        const bool changed = next != rgb_;
        rgb_               = next;
        syncing_           = true;
        valid_             = true;
        for (int i = 0; i < 3; ++i) {
            if (const auto surface = surfaces_[i].lock()) {
                surface->SetChannels(hsv_, Argb());
            }
            if (const auto input = channels_[i].lock(); input && source != i) {
                input->SyncInteger(Component(i));
            }
        }
        if (const auto field = hex_.lock()) {
            field->SetAttribute("accent-color", Tone("#66aaff", "#155eb4"));
            if (!typing) {
                static_cast<void>(field->SetText(Hex()));
            }
        }
        if (const auto button = accept_.lock()) {
            button->SetEnabled(true);
        }
        syncing_ = false;
        if (changed) {
            send_(Command::COLOR_PREVIEW, rgb_);
        }
    }

    int      rgb_;
    Command  command_;
    Dispatch send_;
    bool     syncing_ = false;
    bool     valid_   = true;
};

/** @brief Reuse the cross-platform native gradient and its keyboard and pointer behavior. */
Node Gradient(const std::shared_ptr<ColorDraft>& draft, Kind kind, int index, float height) {
    return Build::Column().Height(height).OnCreate<UI::ElementGroup>(
        [draft, kind, index](UI::ElementGroup& host) {
            Surface::ChangeHandler change;
            if (kind != Kind::PREVIEW) {
                change = [draft, kind](float x, float y) { draft->Drag(kind, x, y); };
            }
            const auto surface = std::make_shared<Surface>(kind, std::move(change));
            surface->SetSize("100%", "100%");
            surface->SetAppearance({.dark_ = !CurrentPalette().light_, .accent_ = kBlueFill});
            surface->SetOriginalColor(0xff000000u | draft->original_);
            surface->SetChannels(draft->hsv_, draft->Argb());
            draft->surfaces_[index] = surface;
            host.AddChild(surface);
        });
}

/** @brief Link hex edits to the gradient and keep partial entries out of the document. */
Node HexInput(const std::shared_ptr<ColorDraft>& draft, const Dispatch& send) {
    return Build::Input("")
        .Id("light-hex")
        .Attr("text", draft->Hex())
        .Attr("max-length", 7)
        .Attr("outline-width", .5f)
        .Attr("border-width", .5f)
        .Attr("border-color", Tone("#505156", "#c2c9d2"))
        .Attr("hover-border-color", Tone("#a6ffffff", "#77909e"))
        .Attr("accessibility-label", "HEX")
        .Attr("text-color", Tone("#ffffff", "#212733"))
        .Attr("accent-color", Tone("#66aaff", "#155eb4"))
        .FontSize(kBodySize)
        .Height(27)
        .Width(94)
        .Radius(5)
        .Background(Tone("#18181a", "#ffffff"))
        .Attr("focus-background", Tone("#18181a", "#ffffff"))
        .OnCreate<UI::TextField>([draft, send](UI::TextField& field) {
            draft->hex_ = std::static_pointer_cast<UI::TextField>(field.shared_from_this());
            field.SetOnTextChanged([draft](UI::TextField& target) { draft->ReadHex(target); });
            field.AddEventListener("key-command", [draft, send](UI::ViewEvent& event) {
                const auto action = std::get_if<UI::TextCommand>(&event.GetValue());
                if (action &&
                    (*action == UI::TextCommand::ENTER || *action == UI::TextCommand::ESCAPE)) {
                    event.PreventDefault();
                    if (*action == UI::TextCommand::ENTER) {
                        draft->Apply();
                    } else {
                        send(Command::DISMISS, 0);
                    }
                }
            });
        });
}

/** @brief Provide compact channel readouts with the same fine drag as other numeric rows. */
Node Channels(const std::shared_ptr<ColorDraft>& draft) {
    auto                 row = Row(6);
    constexpr std::array labels{"R", "G", "B"};
    for (int i = 0; i < 3; ++i) {
        row.Children(
            Label(labels[i], kCaptionSize, kMuted),
            Build::Column()
                .Grow(1)
                .Attr("flex-basis", 0)
                .Height(26)
                .OnCreate<UI::ElementGroup>([draft, i, name = labels[i]](UI::ElementGroup& host) {
                    auto field =
                        std::make_shared<TransformField>(std::string("tint-") + name, name);
                    host.AddChild(field);
                    draft->channels_[i] = field;
                    field->BindInteger(draft->Component(i), 0, 255, "", [draft, i](float next) {
                        draft->Channel(i, int(next));
                    });
                    const std::weak_ptr<TransformField> weak = field;
                    field->SetScalarPreview([draft, i, weak](std::optional<int> next) {
                        if (const auto target = weak.lock()) {
                            draft->Channel(i, next.value_or(target->CommittedInteger()));
                        }
                    });
                }));
    }
    return row;
}
}

/**
 * @brief Assemble a compact color popover with no alpha channel for physical lights.
 * @param state Originating inspector well and its committed color.
 * @param send Window action sink.
 * @return Floating content anchored by the menu layer.
 */
Node LightPicker(const State& state, const Dispatch& send) {
    const auto& rig     = state.lighting_;
    const bool  lamp    = state.menu_ == Menu::LAMP_TINT && state.LampSelected();
    const bool  finish  = state.menu_ == Menu::FINISH_TINT && state.CanFinish();
    const auto  rgb     = finish ? state.Surface().Get(state.tint_channel_)
                          : lamp ? rig.lamps_[state.active_light_].color_
                                 : rig.ambient_;
    const auto  command = finish ? Command::FINISH_COLOR
                          : lamp ? Command::LIGHT_COLOR
                                 : Command::AMBIENT_COLOR;
    const auto  draft   = std::make_shared<ColorDraft>(rgb, command, send);
    return Build::Column().Width(264).Gap(3).PaddingVertical(4).Children(
        Row(7).PaddingHorizontal(8).Height(27).Children(
            Icon("palette", 16),
            Label(
                finish ? (state.tint_channel_ == Channel::EMISSION ? "@pbrEmission" : "@pbrColor")
                : lamp ? "@lampPicker"
                       : "@ambientPicker",
                kHeadingSize),
            Space(),
            Glyph("rotate-ccw", "@reset", [draft] { draft->FromRgb(draft->original_, -1); })
                .Width(26)
                .Height(26)),
        Gradient(draft, Kind::PLANE, 0, 156).Id("light-plane"),
        Gradient(draft, Kind::HUE, 1, 26).Id("light-hue"),
        Build::Column().PaddingHorizontal(8).PaddingVertical(5).Gap(10).Children(
            Row(6).Children(
                Label("HEX", kBodySize, kMuted),
                HexInput(draft, send),
                Space(),
                Gradient(draft, Kind::PREVIEW, 2, 26).Width(87)),
            Channels(draft),
            Divider(),
            Row(7).Children(
                Button("@cancel", Bind(send, Command::DISMISS), "close", kField)
                    .Height(29)
                    .Grow(1)
                    .Attr("flex-basis", 0),
                Button(
                    "@tintApply", [draft] { draft->Apply(); }, "check", kBlue)
                    .Height(29)
                    .Grow(1)
                    .Attr("flex-basis", 0)
                    .OnCreate<UI::Element>([draft](UI::Element& button) {
                        draft->accept_ = button.shared_from_this();
                    }))));
}
}
