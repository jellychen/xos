/**
 * @file layout-parity.cc
 * @brief Compare desktop views assembled from C++ and XML, including live input.
 */
#include "../samples/quick-start/profile.h"
#include "ui/builder/view-factory.h"
#include "ui/view/attr/theme-session.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkShader.h"
#include "include/core/SkSurface.h"

#include <array>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>
#include <vector>

namespace {
using namespace XOS::UI;
using namespace std::chrono_literals;
namespace UI = XOS::UI::Builder;
std::filesystem::path profileFile;

void Check(bool pass, int line, const std::string& message = {}) {
    if (pass) return;
    std::fprintf(stderr, "Layout parity failure at line %d %s\n", line, message.c_str());
    std::abort();
}
#define VERIFY(condition) Check(static_cast<bool>(condition), __LINE__, error)

void CompareTree(Element& left, Element& right) {
    Check(typeid(left) == typeid(right) && left.GetId() == right.GetId() &&
          left.GetBounds() == right.GetBounds() && left.GetOpacity() == right.GetOpacity() &&
          left.IsVisible() == right.IsVisible() && left.IsEnabled() == right.IsEnabled(), __LINE__);
    const auto* a = dynamic_cast<ElementGroup*>(&left);
    const auto* b = dynamic_cast<ElementGroup*>(&right);
    if (!a) return;
    const auto children = a->GetChildren(), others = b->GetChildren();
    Check(children.size() == others.size(), __LINE__);
    for (std::size_t i = 0; i < children.size(); ++i) CompareTree(*children[i], *others[i]);
}

void ComparePixels(Element& left, Element& right, int width, int height, SkCanvas* gpu = nullptr) {
    const auto info = SkImageInfo::Make(width, height, kRGBA_8888_SkColorType, kPremul_SkAlphaType);
    auto surface = gpu ? gpu->makeSurface(info) : SkSurfaces::Raster(info);
    Check(surface && (!gpu || (gpu->recordingContext() &&
                              surface->recordingContext() == gpu->recordingContext())), __LINE__);
    const auto draw = [&](Element& root) {
        std::vector<unsigned char> pixels(info.computeMinByteSize());
        auto& canvas = *surface->getCanvas();
        canvas.clear(SK_ColorTRANSPARENT);
        root.Layout({float(width), float(height)});
        root.Paint(canvas);
        Check(surface->readPixels(info, pixels.data(), info.minRowBytes(), 0, 0), __LINE__);
        return pixels;
    };
    const auto first = draw(left);
    Check(first == draw(right), __LINE__);
    CompareTree(left, right);
}

void TestProfile() {
    std::string error;
    const auto a = UI::Window("C++").Content(Profile::Content())
                       .Action("preview", Profile::Preview).Build(error);
    VERIFY(a && error.empty());
    const auto b = UI::Window("XML").File(profileFile)
                       .Action("preview", Profile::Preview).Build(error);
    VERIFY(b && error.empty());
    for (int width : {320, 400, 631}) ComparePixels(*a, *b, width, 376);
    for (const auto& root : {a, b}) {
        auto group = std::dynamic_pointer_cast<ElementGroup>(root);
        VERIFY(group);
        auto field = std::dynamic_pointer_cast<TextField>(group->FindViewById("name"));
        auto result = std::dynamic_pointer_cast<Label>(group->FindViewById("result"));
        auto button = group->FindViewById("preview");
        VERIFY(field && result && button && field->SetText("小明"));
        VERIFY(button->EmitEvent("click") && result->GetText() == "你好，小明");
    }
    ComparePixels(*a, *b, 400, 376);
}

void TestTemplateReuse() {
    std::string error;
    VERIFY(!ParseLayoutXml("<Input>", error) && error.find("line 1") != std::string::npos);
    constexpr auto text = "North & <south> \"quoted\"\n\r\t图";
    auto source = UI::Column().Children(UI::Button(text).OnClick("preview"));
    const auto encoded = SerializeLayoutXml(source, error);
    VERIFY(encoded && error.empty());
    const auto decoded = ParseLayoutXml(*encoded, error);
    VERIFY(decoded && decoded->children_[0].attributes_ == source.children_[0].attributes_);
    VERIFY(!SerializeLayoutXml(UI::Button("x").OnClick([] {}), error));
    VERIFY(!SerializeLayoutXml(UI::View("invalid tag"), error));
    auto profile = SerializeLayoutXml(Profile::Content(), error);
    VERIFY(profile);
    const auto restored = UI::Window("roundtrip").Xml(*profile)
        .Action("preview", Profile::Preview).Build(error);
    const auto original = UI::Window("original").Content(Profile::Content())
        .Action("preview", Profile::Preview).Build(error);
    VERIFY(restored && original);
    ComparePixels(*restored, *original, 400, 376);
    VERIFY(!SerializeLayoutXml(UI::Text(std::string_view("x\0y", 3)), error));
    const auto parsed = ParseLayoutXml("<Input text='initial'/>", error);
    VERIFY(parsed && error.empty());
    auto first = std::dynamic_pointer_cast<TextField>(BuildLayout(*parsed, {}, error));
    auto second = std::dynamic_pointer_cast<TextField>(BuildLayout(*parsed, {}, error));
    VERIFY(first && second && first != second && first->SetText("changed"));
    VERIFY(second->GetText() == "initial");

    UI::Window window("reuse");
    window.Xml("<Text>");
    VERIFY(!window.Build(error) && error.find("line 1") != std::string::npos);
    VERIFY(!window.Build(error) && !error.empty());
    window.Xml("<Button on-click='submit'/>");
    VERIFY(!window.Build(error) && error.find("submit") != std::string::npos);
    int clicks = 0;
    window.Action("submit", [&] { ++clicks; });
    auto a = window.Build(error);
    auto b = window.Build(error);
    VERIFY(a && b && a != b && error.empty());
    VERIFY(a->EmitEvent("click") && b->EmitEvent("click") && clicks == 2);
}

void TestDocument() {
    std::string error;
    ViewFactory factory;
    VERIFY(factory.Register<ElementGroup>("PrivateGroup", {.accepts_children_ = false}));
    auto managed = factory.Create("PrivateGroup");
    VERIFY(managed && !UI::Document(managed).AppendChild(*managed, UI::Text("invalid"), error));
    /*
     * Detached XML trees must work in CPU-only, script-free applications.
     * Verify identity, handlers, duplicate rejection and failure atomicity.
     */
    int actions = 0;
    LayoutOptions settings{.factory_ = &factory};
    settings.on_event_ = [&](std::string_view name, ViewEvent&) {
        VERIFY(name == "save");
        ++actions;
    };
    auto section = UI::FromXml(
        "<Column id='card'><Button id='save' on-click='save'/><PrivateGroup/></Column>",
        error, settings);
    VERIFY(section && !section->GetParent() && !section->GetElementHost());
    auto save = UI::Document(section).QuerySelector("#save");
    VERIFY(save && save->EmitEvent("click") && actions == 1);
    auto page = UI::FromXml("<Column id='container'/>", error);
    UI::Document document(page);
    VERIFY(page && document.AppendChild(*page, section, error) == section);
    VERIFY(document.QuerySelector("#save") == save && save->EmitEvent("click") && actions == 2);
    auto duplicate = UI::FromXml("<Row><Text id='save'/></Row>", error);
    VERIFY(duplicate && !document.AppendChild(*page, duplicate, error));
    VERIFY(error.find("duplicate") != error.npos && !duplicate->GetParent());
    VERIFY(!UI::FromXml("<Column><Text/></Row>", error) && !error.empty());
    VERIFY(!UI::FromXml("<Column><UnknownTag/></Column>", error) && !error.empty());
    VERIFY(document.QuerySelector("#card") == section);

    const auto source = UI::Column().Id("page").Children(
        UI::Text("Start").Id("title"), UI::Column().Id("body"));
    const auto xml = SerializeLayoutXml(source, error);
    VERIFY(xml);
    for (const auto& root : {UI::Window("C++").Content(source).Build(error),
                             UI::Window("XML").Xml(*xml).Build(error)}) {
        UI::Document doc(root);
        VERIFY(root && doc.QuerySelector("#page") == root && doc.GetElementById("page") == root);
        auto title = doc.QuerySelector<Label>("#title");
        VERIFY(title && title == doc.GetElementById("title") && title->SetTextContent("Ready"));
        VERIFY(title->GetText() == "Ready" && !doc.QuerySelector<TextField>("#title"));
        for (auto bad : {"", "#", "#missing", "title", ".title", "Text", "#page #title"})
            VERIFY(!doc.QuerySelector(bad));
        auto body = doc.QuerySelector("#body");
        VERIFY(body);
        auto added = doc.AppendChild(*body, UI::Text("Footer").Id("footer"), error);
        VERIFY(added && doc.QuerySelector("#footer") == added);
        VERIFY(!doc.AppendChild(*body, UI::Row().Children(UI::Text("duplicate").Id("title")), error));
        VERIFY(error.find("duplicate") != error.npos);
        VERIFY(!doc.AppendChild(*title, UI::Text("child"), error));
        auto other = std::make_shared<ElementGroup>();
        VERIFY(!doc.AppendChild(*other, UI::Text("outside"), error));
        auto inserted = doc.InsertBefore(*added, UI::Button("New").Id("new"), error);
        VERIFY(inserted && doc.QuerySelector("#new") == inserted);
        auto group = std::dynamic_pointer_cast<ElementGroup>(body);
        VERIFY(group && group->GetChildren().size() == 2 && group->GetChildren().front() == inserted);
        int clicks = 0;
        auto subscription = inserted->Subscribe("click", [&](ViewEvent& event) {
            ++clicks;
            VERIFY(UI::Document(event).GetElementById("new") == inserted);
            VERIFY(event.GetTarget().Remove());
        });
        VERIFY(subscription && inserted->EmitEvent("click") && clicks == 1);
        subscription.Reset();
        VERIFY(!doc.GetElementById("new") && !inserted->GetParent() && !inserted->Remove());
        VERIFY(inserted->EmitEvent("click") && clicks == 1 && !root->Remove());
        LayoutOptions options;
        options.inspect_ = [&](const LayoutNode&, Element&) { added->Remove(); };
        VERIFY(!doc.InsertBefore(*added, UI::Text("late"), error, options));
        VERIFY(!doc.QuerySelector("#footer") && group->GetChildren().empty());
    }
}

void TestCustomControls() {
    struct Meter final : Element { int level = 0; };
    std::string error;
    UI::Window app("Meter");
    ViewFactory external;
    VERIFY(external.Register<Meter>("Existing"));
    app.Options({.factory_ = &external}).Component<Meter>("Meter")
        .Component("Preset", [] { auto m = std::make_shared<Meter>(); m->level = 5; return m; });
    const auto root = app.Xml(R"(<Column><Meter id="a"/><Preset id="b"/><Existing/></Column>)").Build(error);
    UI::Document doc(root);
    VERIFY(root && doc.QuerySelector<Meter>("#a") && doc.QuerySelector<Meter>("#b")->level == 5);
    VERIFY(!external.FindDefinition("Meter") && !UI::Window("Other").Xml("<Meter/>").Build(error));
    app.Component("Template", UI::View("Meter").OnCreate<Meter>([](Meter& m) { m.level = 6; }));
    auto custom = UI::View("Template").Id("test").OnCreate<Meter>([](Meter& m) { m.level *= 2; });
    VERIFY(!SerializeLayoutXml(custom, error));
    app.Content(custom);
    auto one = std::dynamic_pointer_cast<Meter>(app.Build(error));
    auto two = std::dynamic_pointer_cast<Meter>(app.Build(error));
    VERIFY(one && two && one != two && one->level == 12 && two->level == 12);
    VERIFY(!app.Content(UI::Text("wrong").OnCreate<Meter>([](Meter&) {})).Build(error));
    VERIFY(error.find("OnCreate") != std::string::npos);
#if !defined(XOS_UI_DISABLE_VIEW_CANVAS)
    for (bool cache : {false, true}) {
        double amount = 0;
        AnimationHandle animation;
        auto plot = UI::Canvas([&](SkCanvas& canvas, const SkRect& bounds) {
            SkPaint ink;
            ink.setColor(SK_ColorBLUE);
            canvas.drawRect(SkRect::MakeWH(static_cast<float>(amount), bounds.height()), ink);
        }).LayerCache(cache).OnCreate([&](Element& view) {
            animation = view.Animate().Paused().Ease("linear")
                .Value(0, 80, [&](double x) { amount = x; }).Play(100);
        });
        auto live = app.Content(plot).Build(error);
        auto target = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(80, 24));
        VERIFY(live && animation && target);
        live->Layout({80, 24});
        const auto pixel = [&] {
            auto& canvas = *target->getCanvas();
            canvas.clear(SK_ColorTRANSPARENT);
            live->Paint(canvas);
            SkPixmap pixels;
            VERIFY(target->peekPixels(&pixels));
            return pixels.getColor(40, 10);
        };
        VERIFY(animation.SeekProgress(.25) && !pixel());
        VERIFY(animation.SeekProgress(.75) && pixel() == SK_ColorBLUE);
        VERIFY(animation.SeekProgress(.25) && !pixel());
        live->SetVisible(false);
        VERIFY(!animation);
    }
#endif
}

void TestComponents() {
    std::string error;
    int built = 0, clicked = -1;
    auto rows = UI::ForEach(std::views::iota(0, 3), [&](int i) {
        ++built;
        return UI::Button(std::to_string(i)).OnClick([&, i] { clicked = i; });
    });
    auto list = UI::Column().PaddingHorizontal(8).PaddingVertical(4).Children(
        UI::If(false, [&] { ++built; return UI::Text("hidden"); }),
        UI::If(true, [] { return UI::Text("header"); }), rows, UI::Text("footer"));
    VERIFY(built == 3 && list.children_.size() == 5 && rows.size() == 3);
    auto live = std::dynamic_pointer_cast<ElementGroup>(UI::Window("List").Content(list).Build(error));
    VERIFY(live && live->GetChildren().size() == 5);
    VERIFY(live->GetChildren()[3]->EmitEvent("click") && clicked == 2);
    auto cells = UI::Grid(120, std::move(rows), UI::If(false, [] { return UI::Text("unused"); }));
    VERIFY(cells.children_.size() == 3 && cells.children_[1].children_.front().name_ == "Button");
    auto form = UI::Column().Children(
        UI::Input().OnTextChanged([] {}), UI::CheckBox("sync").OnCheckedChanged([] {}));
#if !defined(XOS_UI_DISABLE_VIEW_SLIDER)
    form.Children(UI::Slider(.5f).OnValueChanged([] {}));
#endif
#if !defined(XOS_UI_DISABLE_VIEW_PROGRESS_BAR)
    form.Children(UI::ProgressBar(.25f));
#endif
#if !defined(XOS_UI_DISABLE_VIEW_COMBO_BOX)
    form.Children(UI::ComboBox("One|Two").SelectedIndex(1).OnSelectionChanged([] {}));
#endif
    VERIFY(UI::Window("Form").Content(std::move(form)).Build(error));
    auto card = UI::Column().Padding(8).Children(
        UI::Row().Children(UI::Slot("header")), UI::Slot());
    UI::Window app("Cards");
    app.Component("Card", card).Content(UI::View("Card").Id("example").Children(
        UI::Text("Action").InSlot("header"), UI::Button("Go").Id("go").Transition()));
    const auto code = app.Build(error);
    VERIFY(code);
    app.Xml(R"(<Card id="example"><Text slot="header" text="Action"/><Button id="go" text="Go" transition="desktop"/></Card>)");
    const auto xml = app.Build(error);
    VERIFY(xml);
    code->Layout({320, 220});
    xml->Layout({320, 220});
    CompareTree(*code, *xml);
    VERIFY(!app.Xml(R"(<Card><Text slot="bad"/></Card>)").Build(error) && error.find("bad") != error.npos);
    VERIFY(!app.Component("Loop", UI::View("Loop")).Xml("<Loop/>").Build(error) &&
           error.find("recursive") != error.npos);
    auto grid = std::dynamic_pointer_cast<ElementGroup>(UI::Window("Grid").Content(
        UI::Grid(140, UI::Text("One").Height(24), UI::Text("Two").Height(24)).Gap(8)).Build(error));
    VERIFY(grid);
    grid->Layout({320, 180});
    VERIFY(grid->GetChildren()[1]->GetBounds().y() == 0);
    grid->Layout({220, 180});
    VERIFY(grid->GetChildren()[1]->GetBounds().y() >= 24);
}

void TestValidation() {
    std::string error;
    Element e;
    VERIFY(e.SetLayout({{"width", "70"}, {"height", "30"}}, error));
    e.Layout({100, 100});
    const auto before = e.GetBounds();
    VERIFY(!e.SetLayout({{"width", "12"}, {"gap", "-2"}}, error));
    VERIFY(error.find("[2]") != std::string::npos && error.find("gap") != std::string::npos);
    VERIFY(!e.NeedsLayout({100, 100}) && e.GetBounds() == before);
    VERIFY(e.SetLayout({}, error) && error.empty());
    const auto rejects = [&](const LayoutNode& node, std::string_view xml, std::string_view why) {
        VERIFY(!BuildLayout(node, {}, error) && error.find(why) != std::string::npos);
        VERIFY(!BuildLayoutXml(xml, {}, error) && error.find(why) != std::string::npos);
        VERIFY(error.find("line 1") != std::string::npos);
    };
    rejects(UI::Column().Children(UI::Text("a").Id("a"), UI::Input().Id("a")),
            "<Column><Text text='a' id='a'/><Input id='a'/></Column>", "duplicate id");
    rejects(UI::Input().Id("size").Padding(-1), "<Input id='size' padding='-1'/>", "nonnegative");
    rejects(UI::Button("x").OnClick("missing"), "<Button text='x' on-click='missing'/>", "missing");
    rejects(UI::Text("").Children(UI::Input()), "<Text><Input/></Text>", "child");
    rejects(UI::Password().Opacity(std::numeric_limits<float>::infinity()),
            "<Password opacity='inf'/>", "opacity");
    rejects(UI::View("Unregistered"), "<Unregistered/>", "unknown");
    rejects(UI::Column().Attr("window-backdrop", "frost"),
            "<Column window-backdrop='frost'/>", "sidebar");
    rejects(UI::Column().Children(UI::Text("a").Attr("window-backdrop", "sidebar")),
            "<Column><Text text='a' window-backdrop='sidebar'/></Column>", "root");
    const auto glass = BuildLayoutXml("<Column window-backdrop='sidebar'/>", {}, error);
    VERIFY(glass && glass->GetWindowBackdrop() == WindowBackdrop::SIDEBAR);
    VERIFY(!glass->SetAttribute("window-backdrop", "bad") &&
           glass->GetWindowBackdrop() == WindowBackdrop::SIDEBAR);
    for (auto role : {"none", "window", "sidebar", "transient", "tabbed", "glass"}) {
        VERIFY(glass->SetAttribute("window-backdrop", role));
        VERIFY(glass->GetWindowBackdrop() == ParseWindowBackdrop(role));
    }
    UI::Window preview("Glass");
    preview.Content(UI::Column()).Glass(UI::WindowBackdrop::SIDEBAR);
    auto content = preview.Build(error);
    VERIFY(content && content->GetWindowBackdrop() == WindowBackdrop::SIDEBAR);
    content = preview.FrostedGlass().Build(error);
    VERIFY(content && content->GetWindowBackdrop() == WindowBackdrop::GLASS);
    content = preview.FrostedGlass(false).Build(error);
    VERIFY(content && content->GetWindowBackdrop() == WindowBackdrop::NONE);
    content = preview.Xml("<Column window-backdrop='transient'/>").Glass(WindowBackdrop::NONE).Build(error);
    VERIFY(content && content->GetWindowBackdrop() == WindowBackdrop::NONE);
    VERIFY(!preview.Glass(static_cast<WindowBackdrop>(-1)).Build(error) &&
           error.find("window-backdrop") != std::string::npos);
    auto deep = UI::Column();
    for (int i = 0; i < 128; ++i) deep = UI::Column().Children(std::move(deep));
    VERIFY(!BuildLayout(deep, {}, error) && error.find("128") != std::string::npos);

    int clicks = 0;
    auto original = UI::Button("go").OnClick([&] { ++clicks; });
    auto copy = original;
    copy.OnClick([&](ViewEvent& event) {
        VERIFY(UI::Find<Button>(event, "self"));
        clicks += 2;
    }).Id("self");
    auto first = BuildLayout(original, {}, error);
    auto second = BuildLayout(copy, {}, error);
    VERIFY(first && second && first->EmitEvent("click") && clicks == 1);
    VERIFY(second->EmitEvent("click") && clicks == 3);
    copy.Attr("on-click", "");
    VERIFY(!BuildLayout(copy, {}, error));
    const auto integer = UI::View("View").Attr("z-index", 16777217).Attr("visible", false);
    VERIFY(integer.attributes_.at("z-index") == "16777217" &&
           integer.attributes_.at("visible") == "false");
    auto held = UI::Window("test").Xml("<Button on-click='submit'/>")
                    .Action("submit", [&] { clicks += 5; }).Build(error);
    VERIFY(held && held->EmitEvent("click") && clicks == 8);
}

void TestTheme() {
    std::string error;
    Theme theme;
    theme.SetResource("color/title", "#216bd7");
    theme.SetStyle("headline", {{"font-size", "18"}, {"text-color", "@color/title"}});
    LayoutOptions options;
    options.theme_session_ = std::make_shared<ThemeSession>(theme);
    int changes = 0;
    LayoutActions actions{{"updated", [&](ViewEvent&) { ++changes; }}};
    options.actions_ = &actions;
    auto cpp = UI::Row().On("theme-changed", "updated").Gap(10).Children(
        UI::Text("C++ & XML").Style("headline").Width("50%"),
        UI::Password("密码").Grow(1));
    const auto a = BuildLayout(cpp, options, error);
    const auto b = BuildLayoutXml(
        "<Row on-theme-changed='updated' gap='10'>"
        "<Text text='C++ &amp; XML' style='headline' width='50%'/>"
        "<Password placeholder='密码' flex-grow='1'/></Row>", options, error);
    VERIFY(a && b);
    ComparePixels(*a, *b, 368, 50);
    theme.SetResource("color/title", "#bc3570");
    VERIFY(options.theme_session_->SetTheme(theme) && changes == 2);
    ComparePixels(*a, *b, 368, 50);
}

void TestPaint(SkCanvas* gpu = nullptr) {
    std::string error;
    const auto stop = [](float offset, std::string_view color) {
        return UI::View("Stop").Attr("offset", offset).Attr("color", color);
    };
    auto layer = UI::View("Fill").Attr("kind", "radial").Attr("from", "50% 50%")
        .Attr("to", "1 .5").Attr("axis", ".5 1").Attr("opacity", .8f)
        .Children(stop(0, "#2563eb"), stop(.3f, "#ccddee"), stop(1, "#ffffff"));
    auto node = UI::View("View").Radius(24, 8, 16, 0).Attr("layer-blend-mode", "multiply").Children(
        UI::View("Paint").Children(
            UI::View("Fill").Attr("color", "#101820"),
            layer,
            UI::View("Stroke").Width(3).Attr("color", "#c2c1af").Attr("dashes", "6 4"),
            UI::View("Mask").Attr("kind", "linear").Children(
                stop(0, "#00ffffff"), stop(1, "#ffffff"))));
    auto code = BuildLayout(node, {}, error);
    VERIFY(code);
    auto xml = BuildLayoutXml(R"(
        <View corner-radii="24 8 16 0" layer-blend-mode="multiply">
          <Paint>
            <Fill color="#101820"/>
            <Fill kind="radial" from="50% 50%" to="1 .5" axis=".5 1" opacity=".8">
              <Stop offset="0" color="#2563eb"/>
              <Stop offset=".3" color="#ccddee"/>
              <Stop offset="1" color="#ffffff"/>
            </Fill>
            <Stroke width="3" color="#c2c1af" dashes="6 4"/>
            <Mask kind="linear">
              <Stop offset="0" color="#00ffffff"/>
              <Stop offset="1" color="#ffffff"/>
            </Mask>
          </Paint>
        </View>)", {}, error);
    VERIFY(xml);
    Element direct;
    using Kind = BackgroundFill::Kind;
    VERIFY(direct.SetCornerRadii({24, 8, 16, 0}));
    VERIFY(direct.SetLayerBlendMode(SkBlendMode::kMultiply));
    VERIFY(direct.SetBackgroundFills({
        {.color_ = 0xff101820},
        {.kind_ = Kind::RADIAL, .from_ = {.5f, .5f}, .to_ = {1, .5f}, .axis_ = SkPoint{.5f, 1},
         .stops_ = {{0, 0xff2563eb}, {.3f, 0xffccddee}, {1, 0xffffffff}}, .opacity_ = .8f}}));
    VERIFY(direct.SetOutlineStrokes({{.width_ = 3, .paint_ = {.color_ = 0xffc2c1af},
                                     .dashes_ = {6, 4}}}));
    VERIFY(direct.SetAlphaMaskFill({.kind_ = Kind::LINEAR,
                                    .stops_ = {{0, 0x00ffffff}, {1, 0xffffffff}}}));
    for (int width : {96, 157, 96}) {
        ComparePixels(*code, *xml, width, 64, gpu);
        ComparePixels(*code, direct, width, 64, gpu);
        if (!gpu) {
            auto surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(width, 64));
            code->Paint(*surface->getCanvas());
            SkPixmap pixels;
            VERIFY(surface->peekPixels(&pixels));
            VERIFY(SkColorGetA(pixels.getColor(1, 32)) < 12 &&
                   SkColorGetA(pixels.getColor(width - 2, 32)) > 240);
        }
    }
    const auto filtered = UI::View("View").Background("#ff0000")
        .Attr("clip-path", "evenodd M0 0H64V64H0Z M12 12H32V32H12Z")
        .Attr("layer-color-matrix", "0 0 1 0 0  0 1 0 0 0  1 0 0 0 0  0 0 0 1 0");
    auto converted = BuildLayout(filtered, {}, error);
    auto declared = BuildLayoutXml("<View background='#ff0000' "
        "clip-path='evenodd M0 0H64V64H0Z M12 12H32V32H12Z' "
        "layer-color-matrix='0 0 1 0 0  0 1 0 0 0  1 0 0 0 0  0 0 0 1 0'/>", {}, error);
    VERIFY(converted && declared);
    ComparePixels(*converted, *declared, 64, 64, gpu);
    Element expected;
    expected.SetBackground(SK_ColorBLUE);
    VERIFY(expected.SetAttribute("clip-path", "evenodd M0 0H64V64H0Z M12 12H32V32H12Z"));
    ComparePixels(*converted, expected, 64, 64, gpu);
    direct.SetAlphaMask(nullptr);
    VERIFY(direct.SetAttribute("clip-path", "M 0 0 L 50 0 L 50 30 Z"));
    VERIFY(!direct.SetAttribute("clip-path", "not-a-path"));
    VERIFY(direct.SetAttribute("clip-path", "none"));
    VERIFY(!direct.SetAttribute("layer-blend-mode", "invalid"));
    node.children_[0].children_[1].children_[2].Attr("offset", .1f);
    VERIFY(!BuildLayout(node, {}, error) && error.find("offset") != std::string::npos);
    VERIFY(!BuildLayoutXml("<View><Paint><Stroke color='#ffffff' dashes='1 2 3'/></Paint></View>",
                           {}, error) && error.find("dashes") != std::string::npos);
}

// Readback is confined to this correctness run and uses the live window's GPU context.
class PixelProbe final : public Element {
public:
    bool painted_ = false;
private:
    void OnDraw(SkCanvas& canvas, const SkRect&) override {
        if (painted_) return;
        std::string error;
        auto a = UI::Window("C++").Content(Profile::Content())
                     .Action("preview", Profile::Preview).Build(error);
        auto b = UI::Window("XML").File(profileFile)
                     .Action("preview", Profile::Preview).Build(error);
        VERIFY(a && b);
        auto* gpu = canvas.recordingContext() ? &canvas : nullptr;
        ComparePixels(*a, *b, 400, 376, gpu);
        TestPaint(gpu);
        painted_ = true;
    }
};

void TestNative(RenderMode mode, BackendKind backend) {
    std::string error;
    auto app = Application::Create(backend);
    VERIFY(app && (backend == BackendKind::AUTOMATIC || app->GetBackend() == backend));
    WindowOptions invalid{};
    invalid.backdrop_ = static_cast<WindowBackdrop>(99);
    VERIFY(!app->OpenWindow(invalid));
    for (int i = 0; i < 4; ++i) {
        UI::Window spec("Glass", 240, 140);
        spec.Renderer(mode);
        if (i == 0) spec.Content(UI::Column().Background("#40ffffff")).Glass(WindowBackdrop::SIDEBAR);
        else spec.Xml("<Column window-backdrop='sidebar' background='#40ffffff'/>");
        if (i == 2) spec.Glass();
        if (i == 3) spec.Glass(WindowBackdrop::NONE);
        auto host = spec.Open(*app, error);
        VERIFY(host && !host->GetRoot()->SetAttribute("window-backdrop", "tabbed"));
        auto window = host->GetWindow();
        auto role = i == 3 ? WindowBackdrop::NONE : i == 2 ? WindowBackdrop::WINDOW : WindowBackdrop::SIDEBAR;
        const auto state = window->GetBackdropState();
        VERIFY(state.requested_ == role && state.effective_ == window->GetBackdrop());
        if (app->GetBackend() == BackendKind::APPKIT && role != WindowBackdrop::NONE) {
            VERIFY(state.provider_ == WindowBackdropProvider::APPKIT && state.effective_ == role);
        }
        if (state.provider_ == WindowBackdropProvider::NONE) {
            VERIFY(state.effective_ == WindowBackdrop::NONE && !state.transparent_ &&
                   state.IsFallback() == (role != WindowBackdrop::NONE));
        } else {
            VERIFY(state.effective_ == role && state.transparent_ && !state.IsFallback());
        }
        bool submittedGlass = false;
        window->SetFrameSubmissionCallback([&](const FrameSubmission& frame) {
            VERIFY(frame.render_mode_ == mode);
            submittedGlass = true;
        });
        const auto deadline = Window::Clock::now() + 5s;
        while (!submittedGlass) VERIFY(Window::Clock::now() < deadline && app->Pump(20ms));
        window->SetFrameSubmissionCallback({});
        window->Close();
        app->Pump(0ms);
    }
    std::array<std::shared_ptr<ElementHost>, 2> hosts;
    std::array<int, 2> submitted{};
    for (int i = 0; i < 2; ++i) {
        UI::Window spec(i ? "XML" : "C++", 400, 376);
        if (i) spec.File(profileFile);
        else spec.Content(Profile::Content());
        auto host = spec.Action("preview", Profile::Preview).Renderer(mode).Open(*app, error);
        VERIFY(host);
        hosts[i] = host;
        auto window = host->GetWindow();
        auto root = std::dynamic_pointer_cast<ElementGroup>(host->GetRoot());
        auto probe = std::make_shared<PixelProbe>();
        VERIFY(root && probe->SetSize({2, 2}) && probe->SetAttribute("position", "absolute") &&
               root->AddChild(probe));
        window->SetFrameSubmissionCallback([&, i](const FrameSubmission& frame) {
            VERIFY(frame.render_mode_ == mode);
            ++submitted[i];
        });
        const auto untilPresented = [&](int prior) {
            const auto deadline = Window::Clock::now() + 5s;
            while (submitted[i] <= prior) {
                VERIFY(Window::Clock::now() < deadline && app->Pump(20ms));
            }
        };
        untilPresented(0);
        VERIFY(probe->painted_);
        const auto click = [&](const char* id) {
            auto target = root->FindViewById(id);
            VERIFY(target);
            auto rect = target->GetBounds();
            for (auto parent = target->GetParent(); parent; parent = parent->GetParent()) {
                rect.offset(parent->GetBounds().left(), parent->GetBounds().top());
            }
            host->OnPointer({PointerEvent::Type::DOWN, rect.centerX(), rect.centerY()});
            host->OnPointer({PointerEvent::Type::UP, rect.centerX(), rect.centerY()});
        };
        click("name");
        VERIFY(host->OnTextInput({.type_ = TextInputEvent::Type::COMMIT, .text_ = u"小明"}));
        click("preview");
        auto result = std::dynamic_pointer_cast<Label>(root->FindViewById("result"));
        VERIFY(result && result->GetText() == "你好，小明");
        click("greet");
        click("preview");
        VERIFY(result->GetText() == "小明");
        untilPresented(submitted[i]);
        UI::Document doc(*host);
        auto dynamic = doc.AppendChild(*root, UI::Button("Remove").Id("dynamic")
            .Attr("position", "absolute").Attr("left", 4).Attr("top", 4).Width(90).Height(30)
            .OnClick([](ViewEvent& event) { event.GetTarget().Remove(); }), error);
        VERIFY(dynamic);
        untilPresented(submitted[i]);
        VERIFY(dynamic->GetBounds().width() == 90);
        click("dynamic");
        VERIFY(!doc.QuerySelector("#dynamic"));
        untilPresented(submitted[i]);
        window->SetFrameSubmissionCallback({});
    }
    CompareTree(*hosts[0]->GetRoot(), *hosts[1]->GetRoot());
    for (auto& host : hosts) host->GetWindow()->Close();
    app->Pump(0ms);
    std::puts("PASS real windows, requested renderer, matching pixels and form interaction");
}
}

int main(int argc, char** argv) {
    profileFile = Profile::File(argv[0]);
    TestComponents();
    TestCustomControls();
    TestDocument();
    TestValidation();
    TestTemplateReuse();
    TestTheme();
    TestProfile();
    TestPaint();
    std::puts("PASS code/XML defaults, errors, themes, layout, raster pixels and events");
    if (argc == 1) return 0;
    if ((argc == 3 || argc == 4) && std::string_view(argv[1]) == "--native") {
        const std::string_view mode(argv[2]);
        const std::string_view option = argc == 4 ? argv[3] : "";
        const auto backend = option == "--x11" ? BackendKind::X11
                           : option == "--wayland" ? BackendKind::WAYLAND : BackendKind::AUTOMATIC;
        if ((mode == "cpu" || mode == "gpu") && (argc == 3 || backend != BackendKind::AUTOMATIC)) {
            TestNative(mode == "cpu" ? UI::CPU : UI::GPU, backend);
            return 0;
        }
    }
    std::fprintf(stderr, "Usage: ui_layout_tests [--native cpu|gpu [--x11|--wayland]]\n");
    return 1;
}
