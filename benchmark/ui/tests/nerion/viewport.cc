/**
 * @file viewport.cc
 * @brief Verifies actual rendered colors and submission counts through public UI operations.
 */
#include "viewport.h"
#include "../../../../components/nerion/isolated.h"
#include "../../../../components/nerion/scene/camera/perspective.h"
#include "../../../../components/nerion/scene/mesh.h"
#include "../../../../components/nerion/scene/scene.h"
#include "../../../../components/ui/builder/layout-builder.h"
#include "../../../../components/ui/renderer/paint-device-transform.h"
#include "../../../../components/ui/view/base/element-group.h"
#include "../../../../components/ui/view/controller/ext/nerion-view.h"

#include "include/core/SkBitmap.h"
#include "include/core/SkPicture.h"
#include "include/core/SkPictureRecorder.h"

#include <cstdlib>
#include <stdexcept>

namespace {
using namespace XOS;

/**
 * @brief Fail with the condition that first diverged across backends.
 */
void Require(bool pass, const std::string& reason) {
    if (!pass) {
        throw std::runtime_error(reason);
    }
}

/**
 * @brief Read exactly one final UI pixel for the integration assertion.
 */
SkColor Pixel(SkSurface& surface, int x, int y) {
    SkBitmap result;
    result.allocN32Pixels(1, 1);
    Require(surface.readPixels(result, x, y), "Readback of composed test pixel failed");
    return result.getColor(0, 0);
}
}

/**
 * @brief Run identical asymmetric composition and resource lifetime checks on each device.
 */
void VerifyViewport(SkSurface& surface) {
    using namespace XOS;
    std::string error;
    const auto  ui = std::dynamic_pointer_cast<UI::ElementGroup>(UI::BuildLayoutXml(
        R"(<Flex width="100%" height="100%" background="#112233" tile-cache="true">
            <NerionView id="scene" width="64" height="48" margin="8"/>
            <View position="absolute" left="36" top="25" width="8" height="8" background="#00ff00"/>
        </Flex>)",
        {},
        error));
    Require(bool(ui), error);
    const auto element  = ui->FindViewById("scene");
    const auto viewport = std::dynamic_pointer_cast<UI::NerionView>(element);
    Require(bool(viewport), "Missing NerionView XML registration");
    auto scene           = std::make_shared<Nerion::Scene>();
    auto camera          = std::make_shared<Nerion::PerspectiveCamera>();
    camera->position_.z_ = 4;
    auto mesh            = scene->CreateChild<Nerion::Mesh>(
        Nerion::Geometry::Box(),
        Nerion::MeshBasicMaterial{
                       {1, 0, 0, 1}
    });
    viewport->SetScene(scene, camera);
    ui->Layout({96, 64});
    auto& canvas = *surface.getCanvas();
    ui->Paint(canvas);
    if (!surface.recordingContext()) {
        Require(
            !viewport->GetLastError().empty() && Pixel(surface, 43, 33) == 0xff112233,
            "A raster host must leave the viewport transparent and report the missing GPU");
        return;
    }
    Require(viewport->GetLastError().empty(), viewport->GetLastError());
    Require(
        Pixel(surface, 39, 28) == SK_ColorGREEN && Pixel(surface, 43, 33) == SK_ColorRED &&
            Pixel(surface, 10, 10) == 0xff112233,
        "Mesh, UI overlay or transparent background differs");
    /*
     * RGB primaries are identical in linear and sRGB encodings. Check a midtone after
     * Skia has sampled the shared texture to catch missing or doubled display conversion.
     */
    mesh->SetMaterial(Nerion::MeshBasicMaterial{{0.18f, 0.5f, 0.02f, 1}});
    viewport->Invalidate();
    ui->Paint(canvas);
    const auto midtone = Pixel(surface, 43, 33);
    Require(
        std::abs(int(SkColorGetR(midtone)) - 118) <= 1 &&
            std::abs(int(SkColorGetG(midtone)) - 188) <= 1 &&
            std::abs(int(SkColorGetB(midtone)) - 39) <= 1 && SkColorGetA(midtone) == 255,
        "Embedded linear material did not reach the UI as sRGB");
    mesh->visible_ = false;
    ui->Invalidate();
    ui->Paint(canvas);
    Require(Pixel(surface, 43, 33) == midtone, "Unrelated UI repaint rendered the scene again");
    element->Invalidate();
    ui->Paint(canvas);
    Require(Pixel(surface, 43, 33) == 0xff112233, "Element invalidation did not update the mesh");

#if defined(NXR_HAS_SKIA)
    int     updates = 0;
    SkColor color   = SK_ColorRED;
    viewport->SetContent(std::make_shared<Nerion::SkiaView>([&](SkCanvas& layer) {
        ++updates;
        layer.clear(SK_ColorTRANSPARENT);
        SkPaint paint;
        paint.setColor(color);
        layer.drawRect(SkRect::MakeWH(48, 16), paint);
    }));
    ui->Paint(canvas);
    Require(viewport->GetLastError().empty(), viewport->GetLastError());
    Require(
        updates == 1 && Pixel(surface, 12, 12) == SK_ColorRED &&
            Pixel(surface, 12, 40) == 0xff112233,
        "Top-left orientation or transparent alpha differs");

    /*
     * Retain a deferred UI draw from before the mutation. It must still sample the red
     * texture after the live viewport has become blue and even after removing the element.
     */
    SkPictureRecorder recorder;
    auto*             recording = recorder.beginRecording(SkRect::MakeWH(96, 64));
    {
        UI::Detail::PaintDeviceTransform device(*recording, SkMatrix::I(), canvas);
        viewport->Paint(*recording);
    }
    auto previous = recorder.finishRecordingAsPicture();
    color         = SK_ColorBLUE;
    element->Invalidate();
    element->Invalidate();
    Require(updates == 1, "Invalidate synchronously drew the scene");
    ui->Paint(canvas);
    ui->Paint(canvas);
    Require(
        updates == 2 && Pixel(surface, 12, 12) == SK_ColorBLUE, "Dirty requests did not coalesce");
    Require(viewport->SetSize({70, 48}), "Resize rejected");
    ui->Layout({96, 64});
    ui->Paint(canvas);
    Require(updates == 3, "Resize did not cause exactly one update");
    canvas.save();
    canvas.scale(1.25f, 1.25f);
    ui->Paint(canvas);
    ui->Paint(canvas);
    canvas.restore();
    Require(updates == 4, "Pixel density changes did not refresh exactly once");
    viewport->SetVisible(false);
    element->Invalidate();
    ui->Paint(canvas);
    Require(updates == 4, "Hidden element submitted a frame");
    viewport->SetContent({});
    Require(ui->RemoveChild(*viewport) == viewport, "Detach failed");
    canvas.clear(SK_ColorBLACK);
    canvas.drawPicture(previous);
    Require(Pixel(surface, 12, 12) == SK_ColorRED, "Deferred UI picture lost its original texture");
    viewport->SetVisible(true);
    viewport->SetScene(scene, camera);
    Require(ui->AddChild(viewport), "Could not reattach viewport");
    ui->Layout({96, 64});
    ui->Paint(canvas);
    Require(viewport->GetLastError().empty(), viewport->GetLastError());
#endif
}
