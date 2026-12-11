/**
 * @file recorder-tests.cc
 * @brief Compares deferred commands with immediate rendering and checks ownership and clipping.
 */

#include "components/picasso/picasso.h"

#include <algorithm>
#include <stdexcept>

namespace XOS::Picasso::Benchmark {
namespace {

/**
 * @brief Reports a violated recorder invariant to the existing test harness.
 * @param ok Expected condition.
 * @param message Descriptive failure.
 */
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

/**
 * @brief Issues mixed commands, destroying and mutating all temporary resources before replay.
 * @param canvas Immediate or recording target.
 */
void Scene(Canvas& canvas) {
    canvas.Clear(0xff281411);
    Paint solid;
    solid.SetColor(0xff125704);
    for (int i = 0; i < 12; ++i) {
        canvas.DrawRect(i, 0, 3, 4, solid);
    }
    solid.SetColor(0xff613024);
    canvas.DrawRect(2, 1, 4, 4, solid);
    canvas.SetTransform({.tx_ = 2, .ty_ = 1});
    canvas.DrawRect(3, 1, 4, 4, solid);
    canvas.ResetTransform();
    solid.SetColor(0xff125704);
    Path path;
    path.AddRectangle({0.5, 2.25}, 15.25, 10.5);
    canvas.Draw(path, {2.0, 1.5}, solid);
    canvas.Save();
    canvas.Concat({.tx_ = 3, .ty_ = 2});
    canvas.Clip(path);
    path.Clear();
    canvas.DrawRect(1, 1, 9, 7, solid);
    const Region region(PixelRect{5, 4, 12, 11});
    canvas.Clear(region, 0xff113361);
    canvas.Clip(region);
    canvas.DrawRegion(region, solid);
    canvas.ResetClip();
    Paint layer;
    layer.SetOpacity(183);
    const GaussianBlur blur(1);
    layer.SetContentBlur(&blur);
    layer.SetBackgroundBlur(&blur);
    canvas.SaveLayer({2, 1, 19, 15}, layer);
    Image im(7, 5);
    Canvas(im).Clear(0x80402018);
    canvas.DrawImage(im, {2, 4});
    Canvas(im).Clear(0xd0702040);
    canvas.DrawMask(im, {6, 5}, solid);
    canvas.DrawImage(ImageSnapshot(im), {10, 1});
    canvas.Restore();
    canvas.Restore();
    canvas.Save();
    canvas.Clip(region);
    canvas.DrawPaint(solid);
    canvas.Restore();
}
}

/**
 * @brief Verifies replay, nested pictures, a reset recorder, managed blur invalidation and
 * readback.
 */
void TestRecorder() {
    Image          direct(32, 24), actual(32, 24);
    Canvas         plain(direct), target(actual);
    CanvasRecorder recorder(32, 24);
    auto*          capture = recorder.GetCanvas();
    Check(
        capture->GetInfo().target_ == CanvasTarget::RECORDING && capture->Width() == 32 &&
            capture->Height() == 24 && !capture->Restore(),
        "Recorder metadata");
    Scene(plain);
    Scene(*capture);
    Check(std::ranges::equal(capture->Target().Pixels(), direct.Pixels()), "Deferred preview");
    recorder.Replay(target);
    Check(std::ranges::equal(actual.Pixels(), direct.Pixels()), "Direct and replayed pixels");
    auto picture = recorder.Finish();
    Check(
        picture.CommandCount() > 10 && recorder.GetCanvas() == capture && !capture->HasClip(),
        "Finish resets canvas");
    CanvasRecorder outer(32, 24);
    picture.Replay(*outer.GetCanvas());
    auto nested = outer.Finish();
    target.Clear();
    nested.Replay(target);
    Check(std::ranges::equal(actual.Pixels(), direct.Pixels()), "Nested picture lifetime");

    capture->SaveLayer();
    capture->Clear(0xff703020);
    Check(capture->Target().Pixels().front() == 0, "Preview excludes uncomposited layers");
    auto open = recorder.Finish();
    target.Clear();
    open.Replay(target);
    Check(
        actual.Pixels().front() == 0xff703020 && !target.Restore(),
        "Replay closes unfinished layer");

    CanvasRecorder positioned(8, 6);
    auto*          c = positioned.GetCanvas();
    c->Clear(0xff605040);
    c->Clip(Region(PixelRect{0, 0, 2, 2}));
    Check(c->HasClip(), "Recording reports clip");
    c->ResetClip();
    c->ResetTransform();
    Paint ink;
    ink.SetColor(0xff402010);
    c->DrawRect(0, 0, 3, 2, ink);
    target.Clear();
    target.SetTransform({.tx_ = 4, .ty_ = 5});
    target.Clip(Region(PixelRect{5, 4, 14, 14}));
    positioned.Replay(target);
    for (int y = 0; y < 24; ++y) {
        for (int x = 0; x < 32; ++x) {
            const auto pixel = x >= 5 && x < 12 && y >= 5 && y < 11
                                   ? (x < 7 && y < 7 ? 0xff402010u : 0xff605040u)
                                   : 0u;
            Check(actual.Row(y)[x] == pixel, "Playback respects destination transform and clip");
        }
    }
    Check(
        target.HasClip() && target.GetTransform().tx_ == 4 && !target.Restore(),
        "Destination state isolation");

    Image              input(37, 19), result(37, 19), reference(37, 19);
    const GaussianBlur exact(1.5, BlurQuality::EXACT);
    BlurWorkspace      scratch;
    auto               retained = input.Row(7);
    for (unsigned mode = 0; mode < 2; ++mode) {
        if (mode) {
            input.UsePixelNotifications();
        }
        for (unsigned i = 0; i < 12; ++i) {
            if (i == 4 || i == 10) {
                retained[8] ^= 0xff804020;
                input.NotifyPixelsChanged();
            }
            if (i == 7) {
                Canvas(input).Clear(0xff481807);
            }
            Canvas(result).Clear(0xff05a102);
            exact.Apply(input, result);
            exact.Apply(input, reference, scratch);
            Check(
                std::ranges::equal(result.Pixels(), reference.Pixels()),
                "Cached blur observes aliases and Canvas writes");
        }
    }
    input.SetFilterCacheBudget(0);
    const std::array<std::uint8_t, 4> rgba{200, 140, 60, 255};
    auto                              frozen = ImageSnapshot::FromRgba(1, 1, rgba);
    Check(frozen.Raster().Row(0).front() == 0xffc88c3c, "Immutable import owns converted pixels");
}
}
