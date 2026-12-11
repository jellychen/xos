/**
 * @file frame-scene.h
 * @brief Renderer-independent drawing workloads for complete CPU frames.
 */

#ifndef XOS_BENCHMARK_PICASSO_FRAME_SCENE_H
#define XOS_BENCHMARK_PICASSO_FRAME_SCENE_H

#include <cmath>
#include <cstdint>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Common raster width in device pixels.
 */
inline constexpr int kFrameWidth = 1280;

/**
 * @brief Common raster height in device pixels.
 */
inline constexpr int kFrameHeight = 720;

/**
 * @brief Extent in pixels of the shared alpha-bearing sprite.
 */
inline constexpr int kSpriteSize = 96;

/**
 * @brief Selects a complete frame workload.
 */
enum class Scene {
    /**
     * @brief Panel layout with a gradient header and a scrolling row selection.
     */
    DASHBOARD,

    /**
     * @brief Translated cubic symbols and outlined paths under nested clips.
     */
    VECTOR_VIEW,

    /**
     * @brief A scrollable grid of overlapping transparent bitmap previews.
     */
    IMAGE_GRID,
};

/**
 * @brief Generates an alpha-bearing premultiplied pixel for the shared preview.
 * @param x Horizontal pixel coordinate within the sprite.
 * @param y Vertical pixel coordinate within the sprite.
 * @return Native ARGB32 value.
 */
inline std::uint32_t SpritePixel(int x, int y) noexcept {
    const auto alpha = static_cast<unsigned>((x * 13 + y * 7) & 255);
    return (alpha << 24) | ((alpha / 2) << 16) | ((alpha / 3) << 8) | (alpha / 7);
}

/**
 * @brief Paints one opaque dashboard row and its three indicators.
 * @param target Renderer adapter.
 * @param row Zero-based row index.
 * @param phase Animation phase selecting the highlighted row.
 */
void DrawDashboardRow(auto& target, int row, unsigned phase) {
    const int  y     = 101 + row * 50;
    const auto color = row == static_cast<int>(phase % 11) ? 0xff5073a6u : 0xff293241u;
    target.Rect(238, y, 1004, 41, color);
    target.Rect(258, y + 10, 230 + 11 * row, 20, 0xff7988a0);
    target.Rect(796, y + 12, 76 + 12 * row, 17, 0xff6853a4);
    target.Rect(1001, y + 12, 173 - 7 * row, 17, 0xff426b64);
}

/**
 * @brief Issues one dashboard frame with a moving selection and a fixed header gradient.
 * @param target Renderer adapter using device-pixel coordinates.
 * @param phase Animation position from zero to fifteen.
 */
void DrawDashboard(auto& target, unsigned phase) {
    target.Clear(0xff161a21);
    target.Rect(0, 0, 210, kFrameHeight, 0xff212831);
    target.Rect(25, 25, 160, 30, 0xff414d64);
    for (int i = 0; i < 9; ++i) {
        target.Rect(26, 90 + 49 * i, 152, 19, 0xff354258);
    }
    target.SaveClip(226, 16, 1038, 688);
    target.Header(226, 16, 1038, 68);
    for (int row = 0; row < 11; ++row) {
        DrawDashboardRow(target, row, phase);
    }
    target.Image(1136, 5);
    target.Restore();
}

/**
 * @brief Renders a panning collection of paths under fixed and nested rectangular clips.
 * @param target Renderer adapter using device-pixel coordinates.
 * @param phase Animation position from zero to fifteen.
 */
void DrawVectorView(auto& target, unsigned phase) {
    target.Clear(0xff182232);
    target.Rect(0, 0, kFrameWidth, 47, 0xff37425c);
    target.SaveClip(24, 64, 1230, 632);
    for (int row = 0; row < 6; ++row) {
        const int y = 65 + row * 106;
        target.SaveClip(30, y + 4, 1220, 93);
        for (int column = 0; column < 10; ++column) {
            const int x = 24 + column * 126 - static_cast<int>(phase);
            target.Rect(x + 3, y + 7, 114, 89, 0xff27354a);
            target.Symbol(x + 15, y + 22, false);
            target.Symbol(x + 29, y + 40, true);
        }
        target.Restore();
    }
    target.Restore();
}

/**
 * @brief Renders alpha-bearing thumbnails and translucent selection overlays.
 * @param target Renderer adapter using device-pixel coordinates.
 * @param phase Animation position from zero to fifteen.
 */
void DrawImageGrid(auto& target, unsigned phase) {
    target.Clear(0xff131922);
    target.Rect(0, 0, kFrameWidth, 68, 0xff3a4454);
    target.SaveClip(28, 80, 1224, 608);
    for (int row = 0; row < 7; ++row) {
        const int y = 84 + row * 94 - static_cast<int>(phase);
        for (int column = 0; column < 13; ++column) {
            const int x = 28 + column * 94;
            target.Rect(x + 1, y + 1, 91, 91, 0xff26364c);
            target.Image(x - 1, y - 3);
            if ((row + column + phase) % 4 == 0) {
                target.Rect(x + 1, y + 60, 91, 24, 0x883668ddu);
            }
        }
    }
    target.Restore();
}

/**
 * @brief Draws one full frame on an immediate CPU renderer.
 * @param target Renderer adapter.
 * @param scene Workload identifier.
 * @param frame Frame number used for the repeating animation.
 */
void DrawFrame(auto& target, Scene scene, unsigned frame) {
    const unsigned phase = frame % 16;
    switch (scene) {
    case Scene::DASHBOARD:   DrawDashboard(target, phase); break;
    case Scene::VECTOR_VIEW: DrawVectorView(target, phase); break;
    case Scene::IMAGE_GRID:  DrawImageGrid(target, phase); break;
    }
    target.Flush();
}

}

#endif
