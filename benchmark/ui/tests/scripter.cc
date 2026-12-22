/**
 * @file scripter.cc
 * @brief Exercises binding identity, event delivery and native windows on both engines.
 */

#include "../../../components/ui/scripter/session.h"
#include "../../../components/ui/view/base/element-group.h"
#include "../../../components/ui/backend/application.h"

#include "../../../components/ui/backend/window.h"
#include "../../../components/ui/builder/layout-builder.h"
#include "../../../components/ui/view/base/element-host.h"
#include "../../../components/ui/view/controller/basic/label.h"
#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
#include "../../../components/ui/view/x/alert.h"
#endif

#include "include/core/SkCanvas.h"
#include "include/core/SkStream.h"
#include "include/core/SkSurface.h"
#include "include/encode/SkPngEncoder.h"

#include <cmath>
#include <cstdlib>
#include <iostream>

using namespace XOS::UI;

namespace {
/**
 * @brief Fail a test contract with a diagnostic.
 * @param condition Required predicate.
 * @param message Diagnostic borrowed until the check returns.
 * @throws std::runtime_error If the predicate is false.
 */
void Check(bool condition, std::string_view message) {
    if (!condition) {
        throw std::runtime_error(std::string(message));
    }
}

/**
 * @brief Check explicit registration, context isolation, identity and subscription lifetimes.
 */
void TestBindings() {
    /*
     * Construct the engine before the session so native callbacks are released first.
     */
    XOS::Interpreter::Interpreter js;
    Check(js.Evaluate<bool>("typeof UI === 'undefined'"), "Unexpected automatic registration");

    /*
     * Keep a native reference and diagnostic across script-side tree replacement.
     */
    std::shared_ptr<Element> button;

    /*
     * Collect the native validation diagnostic for the script exception.
     */
    std::string error;
    {
        /*
         * Install bindings explicitly and collect asynchronous event errors.
         */
        Scripter::Session session(js);
        session.OnError([&](std::string_view message) { error = message; });
        js.Run(
            R"JS(
            function check(ok, message) { if (!ok) throw Error(message); }
            function rejects(fn) { try { fn(); } catch { return true; } return false; }
            let clicks = 0, changes = 0, order = "";
            UI.Action("submit", e => { if (e.target === btn) ++clicks; });
            const root = UI.Mount('<Column id="page"><Button id="go" text="Go" on-click="submit"/></Column>');
            globalThis.btn = UI.Get("#go");
            check(root === UI.root && btn.parentNode === root && btn.id === "go", "XML identity");
            check(UI.Get("missing") === null, "missing id");
            btn.enabled = false;
            check(!btn.enabled, "enabled property");
            btn.Set({text:"Submit", enabled:true});
            check(rejects(() => btn.SetAttribute("not-valid", 0)), "invalid attribute");
            check(rejects(() => UI.Mount("<Column>")) && UI.root === root, "failed mount");
            check(rejects(() => btn.On("click", 3)), "invalid callback");
            check(rejects(() => UI.OpenWindow(root)), "application required");
            root.On("change", () => order += "C", "capture");
            root.On("change", e => { if (e.currentTarget === root) order += "B"; }, "bubble");
            const off = btn.On("change", function(e) {
                check(this === btn && e.value === "ok" && e.target === btn, "event payload");
                ++changes;
                order += "T";
                e.PreventDefault();
                off();
            });
        )JS",
            "xml-test.js");
        js.Run(R"JS(
            check(typeof __uiCreate === "undefined" && typeof __uiXml === "undefined", "private globals");
            check(UI.FromXml === UI.Xml && Object.isFrozen(UI), "native namespace");
            for (const surface of [UI, UI.Element.prototype, UI.Animation.prototype,
                                   UI.Window.prototype, UI.ViewEvent.prototype]) {
                for (const name of Object.getOwnPropertyNames(surface)) {
                    const descriptor = Object.getOwnPropertyDescriptor(surface, name);
                    if (name !== "constructor" && typeof descriptor.value === "function") {
                        check(/^[A-Z]/.test(name), "lowercase function " + name);
                    }
                }
            }
            let detachedEvents = 0;
            UI.Action("edit", function(e) {
                check(e.type === "click" && this === e.currentTarget, "event receiver");
                ++detachedEvents;
                return false;
            });
            const card = UI.FromXml('<Row><Button id="edit" on-click="edit"/></Row>');
            globalThis.edit = card.QuerySelector("#edit");
            check(!card.parentNode && !UI.Get("edit") && UI.root === root, "detached tree");
            check(rejects(() => UI.FromXml("<UnknownTag/>")), "unknown component");
            check(rejects(() => UI.CreateElement()), "missing tag");
            check(rejects(() => edit.On("click", {})), "non-callable listener");
            check(rejects(() => edit.enabled = "no"), "invalid setter");
            edit.visible = false;
            check(!edit.visible, "visibility getter");
            edit.visible = true;
            const temp = UI.CreateElement("Row", {}, UI.CreateElement("Button"), UI.CreateElement("Text"));
            check(temp.Append(UI.CreateElement("Text"), UI.CreateElement("Button")) === temp, "variadic append");
        )JS");

#if !defined(XOS_UI_DISABLE_VIEW_CHECK_BOX) && !defined(XOS_UI_DISABLE_VIEW_SLIDER) && \
    !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX) && !defined(XOS_UI_DISABLE_VIEW_TEXT_FIELD)
        js.Run(R"JS(
            {
                const box = UI.CreateElement("CheckBox");
                const slider = UI.CreateElement("Slider");
                const menu = UI.CreateElement("ComboBox");
                const password = UI.CreateElement("Password");
                box.SetChecked(true);
                box.SetBorderless(true);
                check(box.IsChecked() && box.IsBorderless(), "native checkbox state");
                check(slider.SetValue(.75) && slider.GetValue() === .75, "native slider");
                check(rejects(() => slider.SetChecked(false)), "control type guard");
                check(menu.SetItems(["First","Second"]) && menu.SetSelectedIndex(1) &&
                      menu.GetSelectedIndex() === 1, "native combo selection");
                check(rejects(() => password.GetText()), "password text withheld");
                const group = UI.CreateElement("Column", {}, box, slider);
                check(group.MoveChild(0, 1) && group.GetChildAt(0) === slider &&
                      group.RemoveChild(box) && box.GetParent() === null, "native children");
                check(group.SetPhysicalBorder(1, 0xffd6d9e1), "one-pixel border");
                check(slider.MoveTo(10, 20) instanceof UI.Animation, "animation helpers");
                slider.StopAnimations();
            }
        )JS");
#endif

        /*
         * A JS-created tree can be used by native code before attachment. Once
         * retired, a surviving native reference must no longer dispatch into JS.
         */
        auto detached = session.Resolve(js.GetGlobalObject("edit"));
        js.CollectGarbage();
        Check(!detached->EmitEvent("click"), "detached XML action");
        js.Run(R"JS(
            check(detachedEvents === 1 && root.AppendChild(card) === card, "XML append");
            check(UI.Get("#edit") === edit, "attached identity");
            const duplicate = UI.FromXml('<Row><Text id="edit"/></Row>');
            check(rejects(() => root.AppendChild(duplicate)) && !duplicate.parentNode, "duplicate ID");
        )JS");
        Check(!detached->EmitEvent("click"), "attached XML action");
        button = session.Resolve(js.GetGlobalObject("btn"));
        Check(button && button->IsEnabled(), "native state");
        session.Expose("nativeButton", button);

        /*
         * Use another context on the same heap to verify receiver isolation.
         */
        auto              other = js.CreateContext();
        Scripter::Session independent(other);
        Check(other.Evaluate<bool>("UI.root === null"), "context isolation");

        /*
         * A foreign object must fail even though the registered C++ type is identical.
         */
        bool rejected = false;
        try {
            static_cast<void>(independent.Resolve(js.GetGlobalObject("btn")));
        } catch (const std::exception&) {
            rejected = true;
        }
        Check(rejected, "foreign wrapper");
        js.CollectGarbage();
        Check(
            js.Evaluate<bool>("btn === nativeButton && UI.Get('go') === btn"),
            "identity across GC");
        button->EmitEvent("click");
        Check(!button->EmitEvent("change", "ok"), "preventDefault");
        button->EmitEvent("change", "ok");
        Check(error.empty(), error);
        Check(
            js.Evaluate<bool>("clicks === 1 && changes === 1 && order === 'CTBCB'"),
            "event phases");
        js.Run(R"JS(
            btn.On("error-test", () => { throw Error("listener failure"); });
            btn.On("click", () => ++clicks);
        )JS");
        button->EmitEvent("error-test");
        Check(error.find("listener failure") != std::string::npos, "event exception");
        js.Run(
            R"JS(
            const Make = UI.CreateElement;
            const pending = Make("Button");
            pending.On("click", () => pending.Focus());
            pending.Dispose();
            check(rejects(() => pending.Focus()), "detached disposal");
            const panel = Make("Column", {id: "panel"});
            const child = Make("Button", {text: "Go", id: "child", on: {click: () => ++clicks}});
            check(panel.AppendChild(child) === child, "append");
            check(rejects(() => panel.Append(panel)), "cycle");
            check(rejects(() => child.Append(panel)), "leaf");
            UI.Mount(panel);
            check(UI.Get("child") === child, "manual DOM identity");
            check(rejects(() => btn.Focus()), "retired element");
            const samples = [];
            const unsubscribe = child.On("animation-update", event => {
                samples.push([event.value, event.target.translation.x]);
            });
            const track = child.Animate("x(100) duration(200) ease(linear)");
            check(track.Pause() && track.SeekMs(50), "sample native animation");
            const sample = samples[samples.length - 1];
            check(sample[0] === 0.25 && sample[1] === 25, "post-apply pose");
            const count = samples.length;
            unsubscribe();
            check(track.Complete() && samples.length === count, "release animation listener");
            const motion = child.Animate("opacity(0.5) duration(200) ease(linear)");
            check(motion.Pause() && motion.Seek(0.5) && motion.Complete(), "animation");
        )JS",
            "dom-test.js");
        button->EmitEvent("click");
        Check(
            detached->EmitEvent("click") && js.Evaluate<bool>("detachedEvents === 2"),
            "retired XML action");
        Check(!button->HasEventSubscriber("error-test"), "old listener after remount");
        button = std::dynamic_pointer_cast<ElementGroup>(session.Root())->FindViewById("child");
        Check(button != nullptr, "manual DOM root");
        button->EmitEvent("click");
        Check(js.Evaluate<bool>("clicks === 2 && child.Remove() && !UI.Get('child')"), "remove");
        Check(!button->HasEventSubscriber("click"), "listener after remove");
        js.Run("panel.Append(child); child.On('click', () => ++clicks)");
    }
    Check(!button->HasEventSubscriber("click"), "listener after session");
    Check(
        js.Evaluate<bool>("rejects(() => UI.Get('child')) && rejects(() => child.Focus())"),
        "disposed");
}

/**
 * @brief Match the original at design resolution on both the first draw and a cached redraw.
 * @param proof Independent script-created page with no host scaling.
 * @param directory Script directory used to locate the original reference art.
 * @throws std::runtime_error If rendering, export or comparison fails.
 */
void CompareBoard(const std::shared_ptr<Element>& proof, const std::filesystem::path& directory) {
    /*
     * Compare the independent DOM with the original XML on equal raster targets.
     * Neither the sample nor the application host loads this test-only reference.
     */
    std::string diagnostic;
    auto reference = BuildLayoutFile(directory / "../figma/assets/blender.xml", {}, diagnostic);
    Check(reference != nullptr, diagnostic);
    Check(proof != nullptr, "detached board");
    proof->Layout({1920, 1080});
    reference->Layout({1920, 1080});
    const auto raster = [](Element& view) {
        auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1920, 1080));
        Check(surface != nullptr, "board test surface");
        view.Paint(*surface->getCanvas());
        return surface;
    };
    for (int pass = 0; pass < 2; ++pass) {
        auto     actual   = raster(*proof);
        auto     expected = raster(*reference);
        SkPixmap a, b;
        Check(actual->peekPixels(&a) && expected->peekPixels(&b), "raster snapshots");
        if (const auto* path = std::getenv("XOS_UI_BOARD_PNG"); path && pass == 0) {
            SkFILEWStream stream(path);
            Check(stream.isValid() && SkPngEncoder::Encode(&stream, a, {}), "board PNG");
        }
        std::size_t mismatch = 0;
        for (int y = 0; y < a.height(); ++y) {
            for (int x = 0; x < a.width(); ++x) {
                mismatch += a.getColor(x, y) != b.getColor(x, y);
            }
        }
        std::cout << "Blender raster pass " << pass + 1
                  << " pixels differing from XML: " << mismatch << '\n';

        Check(mismatch == 0, "Blender visual mismatch");
    }
}

/**
 * @brief Verify the JavaScript board using real layout and the host's native pointer path.
 * @param app Application whose event loop drives rendering and animation.
 * @param root Script-created viewport attached to a native window.
 * @param proof Independent instance of the page without host DPI or warmed caches.
 * @param directory Script directory used to locate the original reference art.
 * @param error Callback diagnostics retained by the caller.
 * @throws std::runtime_error On mismatched layout, input, animation or visual output.
 */
void TestBoard(
    Application&                    app,
    const std::shared_ptr<Element>& root,
    const std::shared_ptr<Element>& proof,
    const std::filesystem::path&    directory,
    const std::string&              error) {
    /*
     * The first layout must run before coordinates can be mapped into the viewport.
     */
    Check(root != nullptr, "board window");
    auto host = root->GetElementHost();
    Check(host != nullptr, "board host");
    auto board = host->Find("blender");
    auto cube  = host->Find("cube");
    auto head  = host->Find("playhead");
    Check(board && cube && head, "board layers");
    const auto pump = [&](auto ready) {
        const auto deadline = Window::Clock::now() + std::chrono::seconds(3);
        while (!ready()) {
            Check(error.empty(), error);
            Check(
                Window::Clock::now() < deadline && app.Pump(std::chrono::milliseconds(15)),
                "board layout or animation timeout");
        }
        Check(error.empty(), error);
    };
    pump([&] { return !root->GetBounds().isEmpty(); });

    CompareBoard(proof, directory);

    /*
     * Resize to a different aspect ratio. Check the actual centered transform
     * independently before routing input at the reference artwork coordinates.
     */
    const auto before = root->GetBounds();
    Check(host->GetWindow()->SetClientSize(960, 640), "board resize");
    pump([&] { return root->GetBounds() != before; });
    const auto frame     = root->GetBounds();
    const auto transform = board->GetTransform();
    const auto center    = transform.mapPoint({960, 540});
    Check(
        std::abs(transform.getScaleX() - std::min(frame.width() / 1920, frame.height() / 1080)) <
                .001f &&
            transform.getScaleY() == transform.getScaleX() &&
            std::abs(center.x() - frame.centerX()) < .1f &&
            std::abs(center.y() - frame.centerY()) < .1f,
        "board fit");

    /*
     * Send local gestures through the same path as the desktop backend.
     */
    using Pointer   = PointerEvent::Type;
    const auto send = [&](Pointer type, float x, float y) {
        const auto point = transform.mapPoint({x, y});
        host->OnPointer({type, point.x(), point.y()});
        Check(error.empty(), error);
    };
    const auto click = [&](float x, float y) {
        send(Pointer::DOWN, x, y);
        send(Pointer::UP, x, y);
    };
    send(Pointer::DOWN, 780, 480);
    send(Pointer::MOVE, 820, 500);
    send(Pointer::UP, 820, 500);
    Check(
        std::abs(cube->GetTransform().getTranslateX() - 40) < .2f &&
            std::abs(cube->GetTransform().getTranslateY() - 20) < .2f,
        "cube drag");
    click(1864, 190);
    Check(!cube->IsVisible(), "cube hide");
    click(1864, 190);
    Check(cube->IsVisible(), "cube restore");
    send(Pointer::DOWN, 54, 1000);
    send(Pointer::MOVE, 554, 1000);
    send(Pointer::UP, 554, 1000);
    const auto position = [&] { return head->GetTransform().getTranslateX(); };

    /*
     * The moving badge and fixed display must agree with the sampled pose.
     * Frame one uses the original SVG lettering on both surfaces.
     */
    const auto badge   = std::dynamic_pointer_cast<Label>(host->Find("frame-badge"));
    const auto readout = std::dynamic_pointer_cast<Label>(host->Find("current-frame"));
    Check(badge && readout, "timeline counters");
    const auto countersMatch = [&] {
        const auto frame = 1 + std::lround(position() * 249 / 1473);
        if (frame == 1) {
            return !badge->IsVisible() && !readout->IsVisible();
        }
        return badge->IsVisible() && readout->IsVisible() &&
               badge->GetText() == std::to_string(frame) && readout->GetText() == badge->GetText();
    };
    Check(std::abs(position() - 500) < 1 && countersMatch(), "timeline scrub");
    click(844, 950);
    pump([&] { return position() > 510; });
    Check(countersMatch(), "animated frame counters");
    click(844, 950);
    const auto paused = position();
    Check(!host->Find("play-active")->IsVisible(), "pause playback");
    click(814, 950);
    pump([&] { return position() < paused - 10; });
    Check(countersMatch(), "animated frame counters");
    click(755, 950);
    Check(std::abs(position()) < .1f && countersMatch(), "timeline reset");
    click(872, 950);
    Check(std::abs(position() - 1473.f / 249) < .1f && countersMatch(), "next frame");
    click(784, 950);
    Check(std::abs(position()) < .1f && countersMatch(), "previous frame");
    click(901, 950);
    Check(std::abs(position() - 1473) < .1f && countersMatch(), "last frame");
    std::cout << "PASS Blender resize, drag, visibility, scrub, forward, pause, reverse, step "
                 "and frame counters\n";
}

/**
 * @brief Exercise window creation, replacement and teardown through the platform backend.
 */
void TestWindows() {
    /*
     * Keep the desktop application alive until the script session has closed its window.
     */
    auto app = Application::Create();
    Check(app != nullptr, "application");

    /*
     * Construct the engine before the session so native callbacks are released first.
     */
    XOS::Interpreter::Interpreter js;
    Scripter::Session             session(js, app.get());
    js.Run(R"JS(
        UI.OpenWindow('<Column><Text text="XML"/></Column>', {width:350, height:200, renderMode:"cpu", maximizable:false});
        globalThis.retired = UI.root;
        UI.Mount('<Column><Button id="replacement" text="OK"/></Column>');
        globalThis.current = UI.Get("replacement");
        current.On("click", () => UI.Close());
    )JS");

    /*
     * Close from inside a native event to exercise reentrant unsubscription.
     */
    auto current = session.Resolve(js.GetGlobalObject("current"));

    /*
     * Exercise one namespace, real receiver identity and permission checks across a remount.
     */
    Check(
        js.Evaluate<bool>(R"JS(
        typeof ui === "undefined" && typeof UIElement === "undefined" &&
        typeof UIAnimation === "undefined" && typeof UIViewEvent === "undefined" &&
        typeof UIWindow === "undefined" && current instanceof UI.Element &&
        UI.GetWindow() instanceof UI.Window && current.GetWindow() === UI.GetWindow() &&
        UI.GetWindow().root === UI.root && current.GetText() === "OK" &&
        UI.root.GetChildAt(0) === current && UI.root.GetChildCount() === 1 &&
        UI.GetWindow().GetRole() === "normal" &&
        UI.GetWindow().GetRequestedRenderMode() === "cpu" &&
        !UI.GetWindow().AllowsFrameAction("maximize") && !UI.GetWindow().Maximize()
    )JS"),
        "UI namespace and native window identity");
#if !defined(XOS_UI_DISABLE_VIEW_ALERT)
    /*
     * Exercise the actual owner-modal scene with translated keyboard input. A danger
     * prompt must never select its destructive action by default.
     */
    auto owner = current->GetElementHost()->GetWindow();
    for (auto kind : {AlertKind::INFO, AlertKind::SUCCESS, AlertKind::WARNING, AlertKind::DANGER}) {
        std::optional<Alert::Result> decision;
        int                          completions = 0;
        auto                         modal       = Alert::Show(
            *app,
            owner,
            AlertOptions{
                                              .kind_        = kind,
                                              .title_       = "Scene <original>",
                                              .message_     = "Keep changes?",
                                              .primary_     = "Save",
                                              .cancel_      = "Cancel",
                                              .alternative_ = "Discard",
                                              .dark_ = kind == AlertKind::DANGER || kind == AlertKind::SUCCESS},
            [&](Alert::Result result) {
                Check(!owner->IsInputBlocked(), "parent restored before completion");
                decision = result;
                ++completions;
            });
        Check(
            modal && modal->GetRole() == WindowRole::TOOL && modal->IsModal() &&
                owner->IsInputBlocked() &&
                !Alert::Show(*app, owner, "duplicate"),
            "native modal owner");
        /*
         * Wait for the first viewport. A background desktop may not grant native
         * keyboard focus, but Enter still routes through the logical focus target.
         */
        auto elements = modal->GetAccessibleElements();
        for (int i = 0; i < 40 && elements.empty(); ++i) {
            static_cast<void>(app->Pump(std::chrono::milliseconds(10)));
            elements = modal->GetAccessibleElements();
        }
        Check(!elements.empty(), "alert accessible controls");
        auto host = elements.front()->GetElementHost();
        auto focus = host->GetFocusedElement();
        Check(
            focus && focus->GetId() == (kind == AlertKind::DANGER ? "cancel" : "primary"),
            "safe alert default focus");
        if (kind == AlertKind::WARNING) {
            Check(host->Find("alternative")->RequestFocus(), "focus alternative");
        }
        const auto command = kind == AlertKind::SUCCESS ? TextCommand::ESCAPE : TextCommand::ENTER;
        static_cast<void>(host->OnTextInput(MakeTextCommand(command)));
        Check(modal->IsClosed() && !decision, "deferred alert decision");
        for (int i = 0; i < 40 && !decision; ++i) {
            static_cast<void>(app->Pump(std::chrono::milliseconds(10)));
        }
        const auto expected = kind == AlertKind::INFO      ? Alert::Result::PRIMARY
                              : kind == AlertKind::WARNING ? Alert::Result::ALTERNATIVE
                                                           : Alert::Result::CANCEL;
        Check(completions == 1 && decision == expected, "alert keyboard decision");
    }
    js.Run(R"JS(
        globalThis.alertCount = 0;
        globalThis.original = UI.GetWindow();
        globalThis.modal = UI.Alert({kind:"danger", title:"Delete?", message:"Permanent action"},
            choice => { if (choice === "cancel" && !original.IsInputBlocked()) ++alertCount; });
    )JS");
    Check(
        js.Evaluate<bool>(
            "modal && original.IsInputBlocked() && !UI.Alert('duplicate') && !UI.Close()"),
        "modal ownership");
    js.CollectGarbage();
    Check(js.Evaluate<bool>("UI.DismissAlert() && !UI.DismissAlert()"), "one dismissal");
    for (int i = 0; i < 40 && !js.Evaluate<bool>("alertCount === 1"); ++i) {
        static_cast<void>(app->Pump(std::chrono::milliseconds(10)));
    }
    Check(
        js.Evaluate<bool>(
            "alertCount === 1 && !original.IsInputBlocked() && UI.root === original.root"),
        "alert callback");
#endif
    std::cout << "PASS UI namespace, window policy and modal lifecycle\n";
    current->EmitEvent("click");

    /*
     * Bound the wait for deferred native close notifications to 300 milliseconds.
     */
    for (int i = 0; i < 30 && session.Root(); ++i) {
        static_cast<void>(app->Pump(std::chrono::milliseconds(10)));
    }
    Check(!session.Root(), "XML window close");
    Check(!current->HasEventSubscriber("click"), "window close cleanup");
    Check(
        js.Evaluate<bool>(R"JS(
        [retired, current].every(node => {
            try { node.Focus(); } catch { return true; }
            return false;
        })
    )JS"),
        "window wrapper cleanup");
    js.Run(R"JS(
        const Make = UI.CreateElement;
        for (const options of [{role:"unknown"}, {toolWindow:true, role:"normal"},
                               {role:"tool", toolWindow:false}]) {
            let rejected = false;
            try { UI.OpenWindow("<Column/>", options); } catch { rejected = true; }
            if (!rejected || UI.GetWindow()) throw Error("invalid window role");
        }
        const fresh = UI.OpenWindow(
            Make("Column", {}, Make("Button", {text:"Close", on:{click:UI.Close}})),
            {role:"tool", renderMode:"cpu"});
        if (fresh.GetRole() !== "tool" || !fresh.IsFocusable() || fresh.HasCaptionButtons() ||
            fresh.AllowsFrameAction("minimize")) throw Error("tool window policy");
        if (fresh !== UI.GetWindow() || fresh.IsClosed()) throw Error("new window");
        if (typeof original !== "undefined" && !original.IsClosed()) throw Error("old window");
        UI.Close();
    )JS");

    /*
     * Bound the wait for deferred native close notifications to 300 milliseconds.
     */
    for (int i = 0; i < 30 && session.Root(); ++i) {
        static_cast<void>(app->Pump(std::chrono::milliseconds(10)));
    }
    Check(!session.Root(), "DOM window close");
}
}

/**
 * @brief Run the desktop entry point.
 * @param argc Argument count including the executable.
 * @param argv Process arguments borrowed for the duration of main.
 * @return Zero on success, one on a script or host error.
 */
int main(int argc, char** argv) {
    try {
        TestBindings();
        if (argc > 1 && std::string_view(argv[1]) == "--windows") {
            TestWindows();
        }

        /*
         * Optional sample paths exercise the same event contract with both authoring styles.
         */
        for (int i = 2; i < argc; ++i) {
            /*
             * Keep the desktop application alive until the script session has closed its window.
             */
            auto app = Application::Create();
            Check(app != nullptr, "sample application");

            /*
             * Construct the engine before the session so native callbacks are released first.
             */
            XOS::Interpreter::Interpreter js;
            Scripter::Session             session(js, app.get());

            /*
             * Collect the native validation diagnostic for the script exception.
             */
            std::string error;
            session.OnError([&](std::string_view message) { error = message; });
            const auto directory = std::filesystem::absolute(argv[i]).parent_path();
            session.SetResourceDirectory(directory);
            js.RunFile(argv[i]);
            if (std::filesystem::path(argv[i]).filename() == "blender.js") {
                const auto proof = js.Call<XOS::Interpreter::Object>("CreateWorkspace");
                TestBoard(*app, session.Root(), session.Resolve(proof), directory, error);
                js.Run("UI.Close()");
                continue;
            }

            /*
             * Drive the sample through native controls rather than invoking JS callbacks directly.
             */
            auto add   = session.Resolve(js.Evaluate<XOS::Interpreter::Object>("UI.Get('add')"));
            auto reset = session.Resolve(js.Evaluate<XOS::Interpreter::Object>("UI.Get('reset')"));
            Check(!reset->IsEnabled(), "sample initial state");
            add->EmitEvent("click");
            Check(error.empty(), error);
            Check(reset->IsEnabled(), "sample increment");
            reset->EmitEvent("click");
            Check(!reset->IsEnabled(), "sample reset");
            js.Run("UI.Close()");
        }
        std::cout << "UI scripting passed\n";
        return 0;
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
