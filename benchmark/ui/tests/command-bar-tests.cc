/** Live command surfaces, keyboard traversal and adaptive overflow. */
#include "ui/ui.h"
#include "ui/view/views.h"
#include "table-window.h"
#include "include/core/SkSurface.h"
#include "include/core/SkCanvas.h"

#include <cstdio>
#include <cstdlib>

#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
namespace {
using namespace XOS::UI;
void Check(bool ok, int line, const char* expression) {
    if (!ok) {
        std::fprintf(stderr, "Command bar failure at %d: %s\n", line, expression);
        std::abort();
    }
}
#define CHECK_BAR(...) Check(static_cast<bool>((__VA_ARGS__)),__LINE__,#__VA_ARGS__)

struct Scene {
    int saved=0,opened=0,folded=0;
    std::shared_ptr<Bindings> scope=std::make_shared<Bindings>();
    std::shared_ptr<Command> save=std::make_shared<Command>("Save",[this]{++saved;});
    std::shared_ptr<Command> open=std::make_shared<Command>("Open",[this]{++opened;});
    std::shared_ptr<Command> fold=std::make_shared<Command>("Fold",[this]{++folded;});
    Scene() {
        CHECK_BAR(scope->AddCommand("save",save,Shortcut{'S'},"save") &&
                  scope->AddCommand("open",open,Shortcut{'o'},"open") &&
                  scope->AddCommand("fold",fold,Shortcut{'f',true},"preview"));
        CHECK_BAR(!scope->AddCommand("other",save,Shortcut{'s'}) &&
                  !scope->AddCommand("bad",save,{},"unknown-icon"));
        CHECK_BAR(!scope->AddMenu("bad","Bad","open|missing") && !scope->AddMenu("bad","Bad","-") &&
                  !scope->AddMenu("bad","Bad","open|-") && !scope->AddMenu("bad","Bad","open||save"));
        CHECK_BAR(scope->AddMenu("file","File","open|-|save") && scope->AddMenu("view","View","fold") &&
                  scope->AddMenu("edit","Edit","save|fold") && !scope->AddMenu("edit","Edit","save"));
        CHECK_BAR(!scope->InstallApplicationMenu("missing"));
    }
};

void TestParity() {
    Scene scene;
    const LayoutOptions options{.bindings_=scene.scope};
    std::string error;
    const auto xml=BuildLayoutXml(
        "<Column><MenuBar bind-menus='file|edit|view'/><ToolBar bind-commands='open|save|-|fold'/>"
        "</Column>",options,error);
    const auto code=BuildLayout(Builder::Column().Children(
        Builder::MenuBar("file|edit|view"),Builder::ToolBar("open|save|-|fold")),options,error);
    CHECK_BAR(xml && code);
    const auto render=[](Element& item, YGDirection dir) {
        auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(268,96));
        surface->getCanvas()->clear(SK_ColorWHITE);
        item.Layout({268,96},dir);
        item.Paint(*surface->getCanvas());
        SkPixmap pix;
        CHECK_BAR(surface->peekPixels(&pix));
        return std::string(static_cast<const char*>(pix.addr()),pix.computeByteSize());
    };
    CHECK_BAR(render(*xml,YGDirectionLTR)==render(*code,YGDirectionLTR));
    scene.save->SetChecked(true);
    scene.open->SetEnabled(false);
    CHECK_BAR(render(*xml,YGDirectionRTL)==render(*code,YGDirectionRTL));
    CHECK_BAR(!BuildLayoutXml("<ToolBar bind-commands='open|typo'/>",options,error) &&
              error.find("bind-commands")!=error.npos && error.find("typo")!=error.npos);
    CHECK_BAR(!BuildLayoutXml("<MenuBar bind-menus='unregistered'/>",options,error) &&
              error.find("unregistered")!=error.npos);
    CHECK_BAR(!BuildLayoutXml("<ToolBar bind-menus='file'/>",options,error));
    CHECK_BAR(!BuildLayoutXml("<MenuBar bind-menus='file'><Button/></MenuBar>",options,error));
    CHECK_BAR(!BuildLayoutXml("<ToolBar bind-commands='save'/>",{},error));
    CHECK_BAR(!BuildLayoutXml("<ToolBar item-height='nan'/>",options,error));
}

void TestLiveBars() {
    Scene scene;
    auto menu=std::make_shared<MenuBar>();
    auto tools=std::make_shared<ToolBar>();
    auto root=std::make_shared<ElementGroup>();
    auto window=std::make_shared<Tests::TableWindow>();
    CHECK_BAR(menu->SetMenus(*scene.scope,"file|edit|view") &&
              tools->SetCommands(*scene.scope,"open|save|-|fold") &&
              root->AddChild(menu) && root->AddChild(tools));
    auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(640,480));
    auto host=ElementHost::Attach(window,root);
    host->SetBindings(scene.scope);
    const auto draw=[&](int width=320,float scale=1) {
        SkAutoCanvasRestore restore(surface->getCanvas(),true);
        surface->getCanvas()->scale(scale,scale);
        host->Draw(*surface->getCanvas(),{width, 240, scale, 60});
    };
    const auto key=[&](TextCommand command){return host->OnTextInput(MakeTextCommand(command));};
    draw();
    auto save=std::dynamic_pointer_cast<Button>(tools->FindItem("save"));
    auto open=tools->FindItem("open");
    auto file=menu->FindItem("file");
    auto edit=menu->FindItem("edit");
    auto fold=tools->FindItem("fold");
    CHECK_BAR(save && save->GetCommand()==scene.save && save->GetText()=="Save" &&
              save->GetTooltip().find("S")!=std::string_view::npos &&
              open && file && edit && tools->GetVisibleCount()==3 && menu->GetVisibleCount()==3 &&
              !menu->OpenOverflow() && !tools->OpenOverflow());
    const auto initial = save->GetBounds();
    const float x = tools->GetBounds().left() + initial.centerX();
    const float y = tools->GetBounds().top() + initial.centerY();
    host->OnPointer({PointerEvent::Type::MOVE,x,y});
    host->OnPointer({PointerEvent::Type::DOWN,x,y});
    CHECK_BAR(save->GetStates().Has(ElementState::PRESSED));
    host->OnPointer({PointerEvent::Type::MOVE,319,y});
    CHECK_BAR(!save->GetStates().Has(ElementState::PRESSED));
    host->OnPointer({PointerEvent::Type::UP,319,y});
    draw();
    CHECK_BAR(!scene.saved && save->GetBounds()==initial);
    std::string menuCall, toolCall;
    menu->SetOnCommand([&](std::string_view key){menuCall=key;});
    tools->SetOnCommand([&](std::string_view key){toolCall=key;});
    CHECK_BAR(open->RequestFocus() && key(TextCommand::RIGHT) && host->GetFocusedElement()==save);
    CHECK_BAR(key(TextCommand::ENTER) && scene.saved==1 && toolCall=="save");
    scene.save->SetEnabled(false);
    CHECK_BAR(!save->IsEnabled() && open->RequestFocus() && key(TextCommand::RIGHT) &&
              host->GetFocusedElement()==fold);
    CHECK_BAR(key(TextCommand::HOME) && host->GetFocusedElement()==open);
    CHECK_BAR(file->RequestFocus() && key(TextCommand::DOWN));
    draw();
    CHECK_BAR(Popup::IsOpen(*file));
    CHECK_BAR(!menu->SetMenus(*scene.scope,"file|bad") && Popup::IsOpen(*file));
    CHECK_BAR(key(TextCommand::RIGHT) && Popup::IsOpen(*edit));
    draw();
    CHECK_BAR(key(TextCommand::ENTER) && scene.folded==1 && menuCall=="fold" && !Popup::IsOpen(*edit));
    scene.save->SetEnabled(true);
    CHECK_BAR(menu->OpenMenu("file") && Popup::IsOpen(*file));
    draw();
    scene.open->SetEnabled(false);
    scene.save->SetTitle("Save as");
    scene.save->SetChecked(true);
    draw();
    CHECK_BAR(key(TextCommand::DOWN) && key(TextCommand::ENTER) && scene.saved==2 &&
              menuCall=="save" && save->GetText()=="Save as" && save->GetStates().Has(ElementState::CHECKED));
    KeyEvent shortcut{.symbol_='s',.pressed_=true};
#if defined(__APPLE__)
    shortcut.super_=true;
#else
    shortcut.control_=true;
#endif
    CHECK_BAR(host->OnKeyInput(shortcut) && scene.saved==3);
    scene.open->SetEnabled(true);
    CHECK_BAR(fold->RequestFocus());
    draw(160,2);
    auto more=tools->GetOverflowButton();
    CHECK_BAR(more->IsVisible() && tools->GetOverflowCount()==3 && tools->GetVisibleCount()==0 &&
              host->GetFocusedElement()==more && !save->IsVisible());
    CHECK_BAR(tools->OpenOverflow());
    draw(160,2);
    CHECK_BAR(key(TextCommand::END) && key(TextCommand::ENTER) && scene.folded==2 && toolCall=="fold");
    CHECK_BAR(menu->GetOverflowCount()>0 && menu->OpenOverflow());
    draw(160,2);
    CHECK_BAR(key(TextCommand::END) && key(TextCommand::ENTER));
    draw(160,2);
    CHECK_BAR(key(TextCommand::ENTER) && scene.folded==3 && menuCall=="fold");
    CHECK_BAR(menu->OpenMenu("view"));
    draw(160,2);
    CHECK_BAR(key(TextCommand::ESCAPE) && !Popup::IsOpen(*menu->GetOverflowButton()));
    draw(320);
    CHECK_BAR(menu->GetOverflowCount()==0 && tools->GetOverflowCount()==0);
    CHECK_BAR(tools->SetShowLabels(false) && save->GetText().empty());
    draw(180);
    auto node = window->GetAccessibilityNode(*save);
    CHECK_BAR(node && node->name_=="Save as" && !tools->GetOverflowCount());
    CHECK_BAR(tools->SetShowLabels(true));
    draw(180);
    CHECK_BAR(tools->GetOverflowCount()>0 && tools->OpenOverflow());
    draw(320);
    CHECK_BAR(!Popup::IsOpen(*more) && !more->IsVisible());
    for (int i=0;i<120;++i) {
        const float scale = 1 + (i%5) * .25f;
        const int width=90+(i*73)%321;
        draw(width,scale);
        CHECK_BAR(tools->GetVisibleCount()+tools->GetOverflowCount()==3);
        for (const auto& child: tools->GetChildren()) {
            if (child->IsVisible()) CHECK_BAR(child->GetBounds().left()>=0 &&
                child->GetBounds().right()<=tools->GetBounds().width()+.001f);
        }
    }
    draw(320);
    CHECK_BAR(menu->OpenMenu("edit"));
    draw();
    CHECK_BAR(root->RemoveChild(*menu) && !Popup::IsOpen(*edit));
    CHECK_BAR(!tools->SetCommands(*scene.scope,"open|-|-|fold") && tools->FindItem("save")==save);
    auto revision=tools->GetPaintRevision();
    CHECK_BAR(tools->SetCommands(*scene.scope,"open|save|-|fold") && revision==tools->GetPaintRevision());
}

void TestReplacement() {
    Scene scene;
    auto bar=std::make_shared<ToolBar>();
    std::weak_ptr<ToolBar> weak=bar;
    auto action=std::make_shared<Command>("Replace",[&] {
        CHECK_BAR(weak.lock()->SetCommands(*scene.scope,"open"));
    });
    CHECK_BAR(scene.scope->AddCommand("replace",action));
    CHECK_BAR(bar->SetCommands(*scene.scope,"replace"));
    auto window=std::make_shared<Tests::TableWindow>();
    auto host=ElementHost::Attach(window,bar);
    auto surface=SkSurfaces::Raster(SkImageInfo::MakeN32Premul(320,240));
    host->Draw(*surface->getCanvas(),window->GetMetrics());
    CHECK_BAR(bar->FindItem("replace")->RequestFocus());
    CHECK_BAR(host->OnTextInput(MakeTextCommand(TextCommand::ENTER)));
    CHECK_BAR(!bar->FindItem("replace") && bar->FindItem("open"));
    action->SetTitle("Obsolete");
    CHECK_BAR(std::static_pointer_cast<Button>(bar->FindItem("open"))->GetText()=="Open");
}
}
#endif

void CheckCommandBars() {
#if !defined(XOS_UI_DISABLE_VIEW_TOOL_BAR) && !defined(XOS_UI_DISABLE_VIEW_MENU_BAR)
    TestParity();
    TestLiveBars();
    TestReplacement();
    std::puts("PASS command bars: shared state, shortcuts, overflow, keyboard, accessibility, DPI, XML and reentry");
#endif
}
