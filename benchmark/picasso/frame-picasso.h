/**
 * @file frame-picasso.h
 * @brief Picasso adapter for renderer-independent CPU frame workloads.
 */

#ifndef XOS_BENCHMARK_PICASSO_FRAME_PICASSO_H
#define XOS_BENCHMARK_PICASSO_FRAME_PICASSO_H

#include "frame-scene.h"
#include "components/picasso/picasso.h"

#include <array>

namespace XOS::Picasso::Benchmark {

/**
 * @brief Owns a CPU raster and the reusable drawing resources for benchmark frames.
 */
class PicassoFrame {
public:

    /**
     * @brief Allocates the target and prepares the shared path, sprite, and gradient.
     */
    PicassoFrame() {
        symbol_.MoveTo({1, 23});
        symbol_.CubicTo({20, -10}, {40, 6}, {71, 26});
        symbol_.CubicTo({60, 49}, {20, 43}, {1, 23});
        symbol_.Close();

        fill_.SetColor(49, 136, 202);
        stroke_.SetColor(234, 190, 80);
        stroke_.SetStyle(PaintStyle::STROKE);
        stroke_.SetStrokeWidth(2.5);
        const std::array stops{
            ColorStop{0, 0xff38547a},
            ColorStop{1, 0xff686294}
        };
        header_.SetGradient(Gradient::Linear({226, 16}, {1264, 16}, stops));

        for (int y = 0; y < kSpriteSize; ++y) {
            for (int x = 0; x < kSpriteSize; ++x) {
                sprite_.Pixels()[static_cast<std::size_t>(y * kSpriteSize + x)] = SpritePixel(x, y);
            }
        }
    }

    /**
     * @brief Replaces every frame pixel.
     * @param color Opaque native ARGB32 background.
     */
    void Clear(std::uint32_t color) {
        canvas_.Clear(color);
    }

    /**
     * @brief Saves state and intersects an integer-aligned rectangle with the active clip.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     */
    void SaveClip(int x, int y, int width, int height) {
        canvas_.Save();
        Path path;
        path.AddRectangle({double(x), double(y)}, width, height);
        canvas_.Clip(path);
    }

    /**
     * @brief Restores the previous transform and clip.
     */
    void Restore() {
        canvas_.Restore();
    }

    /**
     * @brief Blends a solid rectangle using the current clip.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     * @param color Straight ARGB32 fill color.
     */
    void Rect(int x, int y, int width, int height, std::uint32_t color) {
        solid_.SetColor((color >> 16) & 255, (color >> 8) & 255, color & 255, color >> 24);
        canvas_.DrawRect(x, y, width, height, solid_);
    }

    /**
     * @brief Draws the prepared horizontal header gradient.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     * @param width Rectangle width.
     * @param height Rectangle height.
     */
    void Header(int x, int y, int width, int height) {
        canvas_.DrawRect(x, y, width, height, header_);
    }

    /**
     * @brief Draws a translated fill or stroke of the shared cubic silhouette.
     * @param x Translation on the horizontal axis.
     * @param y Translation on the vertical axis.
     * @param outline Whether to stroke the path.
     */
    void Symbol(int x, int y, bool outline) {
        canvas_.Draw(symbol_, {double(x), double(y)}, outline ? stroke_ : fill_);
    }

    /**
     * @brief Composites the shared source image with native-size sampling.
     * @param x Left boundary in pixels.
     * @param y Top boundary in pixels.
     */
    void Image(int x, int y) {
        canvas_.DrawImage(sprite_, {double(x), double(y)});
    }

    /**
     * @brief Updates only the two rows affected by a selection change in a retained frame.
     * @param previous Previous dashboard phase.
     * @param phase New dashboard phase.
     */
    void DrawDashboardDamage(unsigned previous, unsigned phase) {
        const int oldRow = static_cast<int>(previous % 11);
        const int newRow = static_cast<int>(phase % 11);
        if (oldRow != newRow) {
            Region damage;
            for (const int row : {oldRow, newRow}) {
                const int top = 101 + row * 50;
                damage.Add({238, top, 1242, top + 41});
            }
            canvas_.Clear(damage, 0xff161a21);
            DrawDashboardRow(*this, oldRow, phase);
            DrawDashboardRow(*this, newRow, phase);
        }
        Flush();
    }

    /**
     * @brief Finishes the frame on the synchronous memory target.
     */
    void Flush() {
        canvas_.Flush();
    }

    /**
     * @brief Borrows the current image for comparison.
     * @return Contiguous native premultiplied frame pixels.
     */
    [[nodiscard]] std::span<const std::uint32_t> Pixels() const noexcept {
        return image_.Pixels();
    }

private:

    /**
     * @brief CPU frame buffer.
     */
    Picasso::Image image_{kFrameWidth, kFrameHeight};

    /**
     * @brief Drawing context borrowing the frame buffer.
     */
    Canvas canvas_{image_};

    /**
     * @brief Immutable cubic geometry shared by filled and outlined symbols.
     */
    Path symbol_;

    /**
     * @brief Premultiplied procedural bitmap for image draws.
     */
    Picasso::Image sprite_{kSpriteSize, kSpriteSize};

    /**
     * @brief Chart symbol fill settings.
     */
    Paint fill_;

    /**
     * @brief Chart symbol outline settings.
     */
    Paint stroke_;

    /**
     * @brief Horizontal header gradient settings.
     */
    Paint header_;

    /**
     * @brief Reused per-rectangle solid paint.
     */
    Paint solid_;
};

}

#endif
