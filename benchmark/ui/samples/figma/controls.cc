#include "boards.h"

#include "ui/builder/layout-builder.h"
#include "include/core/SkMaskFilter.h"
#include "include/core/SkBlurTypes.h"
#include <algorithm>
#include <cmath>

namespace XOS::UI::Sample {
namespace {
void Drag(const Node& control, std::function<void(float, float, bool)> update) {
    control->SetPointerHandler([update = std::move(update), active = false](const PointerEvent& e) mutable {
        if (e.type_ == Pointer::CANCEL) return std::exchange(active, false);
        if (e.type_ == Pointer::DOWN) active = true;
        if (!active) return false;
        if (e.type_ == Pointer::UP) active = false;
        update(e.x_, e.y_, e.type_ == Pointer::DOWN);
        return true;
    });
}

void Glass(const Group& root) {
    root->Layout({450,920});
    auto glow = std::dynamic_pointer_cast<CanvasView>(Find(root, "glow"));
    glow->SetDrawHandler([](SkCanvas& c, const SkRect&) {
        SkPaint light;
        light.setMaskFilter(SkMaskFilter::MakeBlur(kNormal_SkBlurStyle, 100));
        light.setColor(0xB3FFFFFF);
        c.drawCircle(-19, 3, 166, light);
        light.setColor(0xCCFFA6AA);
        c.drawCircle(327.5f, 839.5f, 202.5f, light);
    });
    for (auto id : {"volume", "brightness"}) {
        auto fill = Find(root, std::string(id)+"-fill");
        auto x = std::string_view(id) == "volume" ? 316 : 233;
        auto pad = Add(root, x, 319, 68, 151);
        float start = x == 316 ? 75 : 38;
        Drag(pad, [fill, start](float, float y, bool) {
            fill->SetTransform(SkMatrix::Translate(0, std::clamp(y, 0.f, 151.f)-start));
        });
    }
    for (auto id : {"camera", "silent", "focus", "light", "lock", "mirror", "battery", "music", "connectivity"}) {
        auto tile = Find(root, id);
        const auto r = tile->GetBounds();
        auto pad = Add(root, r.x(), r.y(), r.width(), r.height());
        Click(pad, [tile, active = false]() mutable {
            active = !active;
            tile->SetBackground(active ? 0x885795FF : 0x22FFFFFF);
            tile->Animate().Scale(.95f).Alternate().Loop(2).Play(95);
        });
    }
}

void Transport(const Group& root, const Node& head, float distance, float x, float y, float w, float h) {
    auto play = Add(root, x, y, w, h);
    Click(play, [head, distance, animation = AnimationHandle{}]() mutable {
        if (animation) {
            animation.Stop();
        } else {
            head->SetTransform(SkMatrix::I());
            animation = head->Animate().X(distance).Ease("linear").Loop().Play(8000);
        }
    });
}

void Blender(const Group& root) {
    auto cube = Find(root, "cube");
    auto head = Find(root, "playhead");
    Drag(Add(root, 0, 130, 1510, 792), [cube, dx=0.f, dy=0.f](float x, float y, bool begin) mutable {
        if (begin) {
            dx = x - cube->GetTransform().getTranslateX();
            dy = y - cube->GetTransform().getTranslateY();
        }
        cube->SetTransform(SkMatrix::Translate(std::clamp(x-dx,-680.f,680.f),std::clamp(y-dy,-240.f,340.f)));
    });
    auto eye = Add(root, 1846, 175, 36, 30);
    Click(eye, [cube, weak = eye->weak_from_this()] {
        cube->SetVisible(!cube->IsVisible());
        if (auto icon = weak.lock()) icon->SetBackground(cube->IsVisible() ? 0 : 0xA0202941);
    });
    Drag(Add(root, 34, 968, 1514, 78), [head](float x, float, bool begin) {
        if (begin) head->StopAnimations();
        head->SetTransform(SkMatrix::Translate(std::clamp(x-20,0.f,1473.f),0));
    });
    Transport(root, head, 1473, 795, 932, 70, 36);
}

void Cinema(const Group& root, bool live) {
    auto viewport = Find(root, "viewport");
    auto selected = Add(root, live ? 318 : 154, 1029, 11, 9, SK_ColorWHITE);
    auto ball = Add<ImageView>(root, live ? 1126 : 581, live ? 209 : 145, 98, 101);
    ball->SetVisible(false);
    const int count = live ? 10 : 3;
    auto bar = Add(root, 119, 941, count*82, 105);
    Click(Add(root,109,140,live ? 953 : 409,685), [viewport] {
        viewport->Animate().Opacity(.72f).Loop(2).Alternate().Play(230);
    });
    Drag(bar, [selected, ball, live, count, index = live ? 2 : 0](float x, float, bool) mutable {
        auto next = std::clamp(static_cast<int>(x/82), 0, count-1);
        if (next == index) return;
        constexpr const char* textures[]{"cinema-3","cinema-4","cinema-5","lava-4","lava-5",
                                         "lava-6","lava-7","lava-6","lava-8","lava-9"};
        auto path = assets / (std::string(textures[next])+".png");
        if (!ball->LoadFile(path.string())) return;
        index = next;
        selected->Animate().X((next-(live?2:0))*82).Play(120);
        ball->SetVisible(true);
    });
    auto slider = [&](int x, int y, int at) {
        auto value = Add(root, at, y, 2, 25, SK_ColorWHITE);
        Drag(Add(root,x,y,190,25), [value,x,at](float u,float,bool) {
            value->SetTransform(SkMatrix::Translate(std::clamp(u,0.f,190.f)+x-at,0));
        });
    };
    if (live) {
        auto cursor = Add(root,1457,330,11,11,SK_ColorWHITE,6);
        auto color = Add(root,1450,222,49,25,0xFF8E54FF,4);
        Drag(Add(root,1309,293,214,179), [cursor,color](float x,float y,bool) {
            x = std::clamp(x, 0.f,214.f);
            y = std::clamp(y, 0.f,179.f);
            cursor->SetTransform(SkMatrix::Translate(x-153.5f,y-42.5f));
            color->SetBackground(SkColorSetRGB(int(82 + x*.33f + y*.29f),85,255));
        });
        slider(1333,496,1509);
        slider(1333,542,1445);
        auto scrub = Add(root,342,851,189,14,0xFF888B94,3);
        Transport(root, scrub, 160, 949, 831, 47, 42);
    } else {
        slider(786,223,835);
        slider(786,266,848);
        slider(786,309,898);
        auto head = Add(root,882,757,10,28);
        Add(head,0,0,10,10,0xFF48FF9C);
        Add(head,4,17,2,11,0xFF48FF9C);
        Drag(Add(root,124,746,1145,41), [head](float x,float,bool begin) {
            if (begin) head->StopAnimations();
            head->SetTransform(SkMatrix::Translate(std::clamp(x,0.f,1145.f)-763, 0));
        });
        Transport(root, head, 378, 949, 831, 47, 42);
        auto transform = Find(root, "transform");
        Drag(transform,[weak=transform->weak_from_this(),dx=0.f,dy=0.f](float x, float y, bool begin) mutable {
            auto panel = weak.lock();
            if (!panel) return;
            if (begin) { dx=x; dy=y; }
            auto m = panel->GetTransform();
            panel->SetTransform(SkMatrix::Translate(std::clamp(m.getTranslateX()+x-dx,-1170.f,300.f),
                                                    std::clamp(m.getTranslateY()+y-dy,-400.f,400.f)));
        });
    }
}
}

Group MakeBoard(int index) {
    if (index == 0) return Dashboard();
    std::string error;
    auto layout = assets / (std::string(boards[index].name)+".xml");
    auto root = std::dynamic_pointer_cast<ElementGroup>(BuildLayoutFile(layout, {}, error));
    if (!root) throw std::runtime_error(error);
    if (index == 1) Blender(root);
    else if (index == 4) Glass(root);
    else Cinema(root, index == 3);
    return root;
}
}
