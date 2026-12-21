#pragma once

#include "ui/view/views.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkFont.h"
#include "include/core/SkTypeface.h"

#include <array>
#include <filesystem>
#include <stdexcept>

namespace XOS::UI::Sample {
using Group = std::shared_ptr<ElementGroup>;
using Node = std::shared_ptr<Element>;
using Pointer = PointerEvent::Type;

struct Board {
    const char* name;
    const char* title;
    int width, height;
};

inline constexpr Board boards[]{
    {"aidea", "AiDEA", 1440, 900},
    {"blender", "Blender", 1920, 1080},
    {"cinema", "Cinema 4D", 1920, 1080},
    {"lava", "Live Viewer", 1615, 1080},
    {"glass", "Liquid Glass", 450, 920}
};

inline const std::filesystem::path assets{NXR_UI_FIGMA_ASSETS};

inline void Place(Element& view, float x, float y, float w, float h) {
    view.EditLayout([=](YGNodeRef node) {
        YGNodeStyleSetPositionType(node, YGPositionTypeAbsolute);
        YGNodeStyleSetPosition(node, YGEdgeLeft, x);
        YGNodeStyleSetPosition(node, YGEdgeTop, y);
        YGNodeStyleSetWidth(node, w);
        YGNodeStyleSetHeight(node, h);
    });
}

template<class T = ElementGroup>
std::shared_ptr<T> Add(const Group& root, float x, float y, float w, float h,
                       SkColor color = 0, float radius = 0) {
    auto node = std::make_shared<T>();
    Place(*node, x, y, w, h);
    node->SetBackground(color);
    node->SetCornerRadius(radius);
    if (!root->AddChild(node)) throw std::runtime_error("Could not attach view");
    return node;
}

inline Node Find(const Group& root, std::string_view id) {
    if (auto node = root->FindViewById(id)) return node;
    throw std::runtime_error("Missing layer " + std::string(id));
}

template<class Action>
void Click(const Node& node, Action action) {
    node->SetCursorStyle("pointer");
    node->SetPointerHandler([action = std::move(action)](const PointerEvent& e) mutable {
        if (e.type_ == Pointer::UP) action();
        return e.type_ == Pointer::DOWN || e.type_ == Pointer::UP;
    });
}

SkFont Font(float size, bool bold = false);
std::shared_ptr<Label> Text(const Group& p, float x, float y, float w, float h,
                            std::string_view s, float size, SkColor color,
                            bool bold = false, bool center = false);
Group Dashboard();
Group MakeBoard(int index);
}
