/** @file timeline-tests.cc
 *  @brief Native offscreen transport, scene physics and project round-trip checks.
 */
#include "app/sr3d/components/module/timeline/v.h"
#include "app/sr3d/components/module/base/palette.h"
#include "app/sr3d/components/module/physics-settings/v.h"
#include "app/sr3d/components/module/inspector-reveal/v.h"
#include "app/sr3d/components/module/section/v.h"
#include "app/sr3d/components/module/toggle-cell/v.h"
#include "app/sr3d/components/act/aio/m.h"
#include "app/sr3d/model/playback.h"
#include "app/sr3d/historical/items/transform.h"
#include "app/sr3d/model/project-part.h"
#include "components/nerion/scene/group.h"
#include "common/thread/run-loop.h"
#include "include/core/SkCanvas.h"
#include "include/core/SkSurface.h"
#include "include/core/SkStream.h"
#include "components/nerion/utils/write-png.h"
#include "components/ui/view/controller/basic/switch.h"
#include "components/ui/backend/key-event.h"
#include "components/ui/backend/text-input-event.h"
#include <iostream>
#include <stdexcept>

namespace XOS::Sr3d::Detail {
std::filesystem::path FindAssets() {
    return SR3D_TEST_ASSETS;
}

namespace {
void Check(bool ok, const char* message) {
    if (!ok) {
        throw std::runtime_error(message);
    }
}

void Write(SkSurface& surface, const std::string& path) {
    const int     w = surface.width(), h = surface.height();
    Nerion::Image image{
        {w, h},
        {}
    };
    image.pixels_.resize(w * h * 4);
    Check(
        surface.readPixels(
            SkImageInfo::Make(w, h, kRGBA_8888_SkColorType, kPremul_SkAlphaType),
            image.pixels_.data(),
            w * 4,
            0,
            0),
        "read pixels");
    Nerion::Detail::WritePng(image, path, true);
}

void Paint(UI::Element& node, int w, int h, const std::string& output) {
    auto  surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(2 * w, 2 * h));
    auto* canvas  = surface->getCanvas();
    canvas->clear(0xff111112);
    canvas->scale(2, 2);
    node.Paint(*canvas);
    if (output.empty()) {
        return;
    }
    Write(*surface, output);
}

/**
 * @brief Assert that a rebuild neither flashes the endpoint nor repeats an action.
 */
void TestToggleMotion() {
    std::string buildError;
    const auto  row = UI::BuildLayout(ToggleCell("@lightPreview", true, [] {}), {}, buildError);
    Check(bool(row), "localized rows have stable non-localized artwork identifiers");
    const auto mark = [](bool on) {
        std::string error;
        const auto  root =
            UI::BuildLayout(Build::Column().Children(SwitchMark(on, "motion-probe")), {}, error);
        Check(bool(root), "mount switch track");
        root->Layout(SkSize::Make(40, 30));
        return std::static_pointer_cast<UI::ElementGroup>(root);
    };
    const auto off = mark(false);
    const auto on  = mark(true);
    TransitionBodies(*off, *on);
    const auto track = std::static_pointer_cast<UI::ElementGroup>(on->GetChildren().front());
    const auto thumb = on->FindViewById("motion-probe");
    Check(thumb && thumb->GetTransform().getTranslateX() == 0, "start at visible thumb");
    track->GetChildren().front()->SetOpacity(.5f);
    const auto reverse = mark(false);
    TransitionBodies(*on, *reverse);
    const auto restored = reverse->FindViewById("motion-probe");
    Check(restored->GetTransform().getTranslateX() == 6.5f, "thumb reverses halfway");
    Check(
        reverse->GetChildren().front()->FinishAnimation(1) &&
            restored->GetTransform().getTranslateX() == 0,
        "track and thumb reach off together");
    Check(
        track->FinishAnimation(1) && thumb->GetTransform().getTranslateX() == 13,
        "track and thumb reach on together");
}

/** @brief Verify low-contrast dividers on standard, fractional and Retina displays. */
void TestPanelRule() {
    std::string error;
    const auto node = UI::BuildLayout(Build::Column().Width(32).Children(SectionRule()), {}, error);
    Check(bool(node), "build panel rule");
    node->Layout(SkSize::Make(32, 4));
    for (const auto scale : {1.f, 1.5f, 2.f}) {
        auto  surface = SkSurfaces::Raster(SkImageInfo::MakeN32Premul(96, 12));
        auto* canvas  = surface->getCanvas();
        canvas->clear(SK_ColorTRANSPARENT);
        canvas->scale(scale, scale);
        node->Paint(*canvas);
        SkPixmap pixels;
        Check(surface->peekPixels(&pixels), "read panel rule");
        const auto alpha = SkColorGetA(pixels.getColor(5, 0));
        Check(
            alpha > 0 && alpha < 32 && !SkColorGetA(pixels.getColor(5, 1)),
            "one subdued device pixel across desktop scales");
    }
}

void Physics(const Motion& motion, Simulation world) {
    auto root          = std::make_shared<Nerion::Group>();
    root->position_.z_ = 100;
    const auto before  = Playback::Read(*root);
    {
        Playback player(24, world);
        player.Add(0, root, motion, true, {}, glm::vec3(20));
        player.Seek(2);
        const auto two = Playback::Read(*root);
#ifdef NXR_HAS_JOLT
        Check(two[2] < 90 && two[2] > 40, "millimeters to meters");
        Check(two[0] > 0, "gravity direction");
        player.Seek(1, .5f);
        const auto mid = Playback::Read(*root);
        player.Seek(1);
        Check(mid[2] < root->position_.z_ && mid[2] > two[2], "display pose between frames");
        player.Seek(2, -.5f);
        Check(mid == Playback::Read(*root), "reverse uses identical subframes");
        auto faster          = std::make_shared<Nerion::Group>();
        faster->position_.z_ = 100;
        Playback highRate(60, world);
        highRate.Add(0, faster, motion, true, {}, glm::vec3(20));
        highRate.Seek(5);
        Check(Playback::Read(*faster) == two, "24 and 60 fps coincide at the same physical time");
#endif
        player.Seek(60);
#ifdef NXR_HAS_JOLT
        Check(root->position_.z_ >= 6, "Z=0 bed");
        const auto displayed = Playback::Read(*root);
        MotionKeys captured;
        while (captured.size() < 241) {
            player.BakeThrough(0, 240, captured);
        }
        Check(
            captured.size() == 241 && captured.at(2) == two && Playback::Read(*root) == displayed,
            "bake does not move the viewport");
        auto frozen         = motion;
        frozen.baked_       = std::make_shared<const MotionKeys>(captured);
        auto changed        = world;
        changed.gravity_    = {0, 0, 0};
        auto     frozenRoot = std::make_shared<Nerion::Group>();
        Playback baked(24, changed);
        baked.Add(0, frozenRoot, frozen, true, {}, glm::vec3(20));
        baked.Seek(2);
        Check(Playback::Read(*frozenRoot) == two, "baked body holds against gravity changes");
        player.Seek(240);
        Check(Playback::Read(*root) == captured.at(240), "long rolling take preserves exact pose");
        auto a = before, b = before;
        a[5]            = 3.12f;
        b[5]            = -3.12f;
        auto crossing   = frozen;
        crossing.baked_ = std::make_shared<MotionKeys>(MotionKeys{
            {0, a},
            {1, b}
        });
        Check(std::abs(crossing.Sample(.5f, before)[5]) > 3.14f, "no spin across Euler wrap");
#endif
        player.Seek(2);
        Check(two == Playback::Read(*root), "reverse pose");
        Check(player.Authored(0, *root) == before, "non-destructive save");
    }
    Check(Playback::Read(*root) == before, "original pose on exit");
#ifdef NXR_HAS_JOLT
    {
        Playback longShot(24, {});
        longShot.Add(0, root, motion, true, {}, glm::vec3(20));
        auto progress = longShot.Prepare(kLastFrame);
        while (progress < 1) {
            Check(Playback::Read(*root) == before, "no intermediate pose during seek");
            Check(longShot.Prepare(0) == 1, "cached seek jumps ahead of pending work");
            const auto next = longShot.Prepare(kLastFrame);
            Check(next > progress, "preparation makes progress");
            progress = next;
        }
        longShot.Seek(kLastFrame);
        const auto rest = Playback::Read(*root);
        longShot.Seek(120);
        Check(rest == Playback::Read(*root), "resting cache remains exact after 9999 frames");
    }
#endif
    world.enabled_ = false;
    Playback inactive(24, world);
    inactive.Add(0, root, motion, true, {}, glm::vec3(20));
    inactive.Seek(24);
    Check(Playback::Read(*root) == before, "world off");
}

void TestDrop(Motion motion) {
#ifdef NXR_HAS_JOLT
    auto ball          = std::make_shared<Nerion::Group>();
    auto fixed         = std::make_shared<Nerion::Group>();
    ball->position_.z_ = 10;
    fixed->position_.Set(100, 0, 150);
    const auto before  = Playback::Read(*ball);
    const auto partner = Playback::Read(*fixed);
    {
        Playback trial(24, {}, 0);
        motion.bounce_ = 82;
        trial.Add(0, ball, motion, true, {}, glm::vec3(20));
        trial.Add(1, fixed, motion, false, {}, glm::vec3(40));
        trial.Seek(0);
        const auto top = ball->position_.z_;
        Check(trial.Rate() == 120 && trial.Trial() == 0 && top >= 34, "raised for trial");
        trial.Seek(6);
        Check(ball->position_.z_ < top && ball->position_.z_ > 10, "drop advances");
        Check(trial.Authored(0, *ball) == before, "save original during trial");
        trial.Seek(9);
        const float contact = ball->position_.z_;
        trial.Seek(16);
        Check(ball->position_.z_ > contact + 4, "small high-bounce body rebounds");
        trial.Seek(120);
        DropCurve curve;
        trial.CopyDrop(curve, 120);
        Check(curve.launch_ && (*curve.launch_)[2] == top, "retain launch in scene space");
        auto another          = std::make_shared<Nerion::Group>();
        another->position_.z_ = 158;
        {
            Playback repeat(24, {}, 0);
            repeat.Add(0, another, motion, true, {}, glm::vec3(20), curve.launch_);
            repeat.Seek(120);
            DropCurve second;
            repeat.CopyDrop(second, 120);
            Check(second.z_ == curve.z_, "compare the same release after changing the playhead");
        }
        Check(another->position_.z_ == 158, "second trial returns to its own pose");
        Check(Playback::Read(*fixed) == partner, "freeze other bodies and their animation");
    }
    Check(Playback::Read(*ball) == before, "restore original after drop");

    {
        auto paused = std::make_shared<Playback>(24);
        paused->Add(0, ball, motion, true, {}, glm::vec3(20));
        paused->Seek(1);
        const auto frame = Playback::Read(*ball);
        Check(frame != before, "paused away from authored pose");
        auto test = std::make_shared<Playback>(120, Simulation{}, 0, std::move(paused));
        test->Add(0, ball, motion, true, {}, glm::vec3(20));
        test->Seek(0);
        Check(
            ball->position_.z_ > frame[2] && test->Authored(0, *ball) == before,
            "trial borrows paused pose without changing save data");
        test = test->Resume();
        Check(Playback::Read(*ball) == frame, "resume paused scene without resimulating");
    }
    Check(Playback::Read(*ball) == before, "restore authored scene after nested preview");

    // A ball must not sleep at the apex of a small bounce in reduced gravity.
    Simulation moon;
    moon.gravity_ = Simulation::kGravity[1];
    moon.quality_ = 1;
    motion.keys_.reset();
    motion.bounce_     = 82;
    ball->position_.z_ = 105;
    fixed->position_.Set(0, 0, 5);
    Playback player(24, moon);
    player.Add(0, ball, motion, true, {}, glm::vec3(30));
    Motion platform;
    platform.enabled_ = true;
    platform.body_    = 1;
    player.Add(1, fixed, platform, false, {}, glm::vec3(178, 68, 10));
    player.Seek(12);
    Check(ball->position_.z_ > 65, "lunar rebound");
    player.Seek(120);
    Check(std::abs(ball->position_.z_ - 25) < 1, "lunar rebound settles on platform");
#endif
}

void ProjectTest(Motion motion, const Simulation& simulation) {
    auto cage     = std::make_shared<Cage>();
    cage->points_ = {
        { 0,  0, 0},
        {10,  0, 0},
        { 0, 10, 0}
    };
    cage->corners_ = {0, 1, 2};
    cage->offsets_ = {0, 3};
    ProjectPart part;
    part.cage_           = cage;
    part.pose_.scale_    = {1, 1, 1};
    part.pose_.residual_ = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
    part.motion_         = motion;
    const auto path =
        std::filesystem::temp_directory_path() /
        ("sr3d-motion-" +
         std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()) + ".sr3d");
    Check(SaveProject({part}, path, {}, nullptr, simulation), "save");
    Simulation loaded;
    auto       parts = LoadProject(path, nullptr, nullptr, &loaded);
    Check(
        parts && parts->size() == 1 && loaded == simulation && parts->front().motion_.keys_ &&
            *parts->front().motion_.keys_ == *motion.keys_,
        "round trip");
    auto extended   = simulation;
    extended.range_ = {35, 2400, 60};
    auto take       = std::make_shared<MotionKeys>();
    take->emplace(0, motion.keys_->begin()->second);
    take->emplace(1, motion.keys_->rbegin()->second);
    part.motion_.baked_  = take;
    part.motion_.easing_ = Easing::IN;
    auto longer          = std::make_shared<MotionKeys>(*motion.keys_);
    (*longer)[2400]      = take->at(1);
    part.motion_.keys_   = longer;
    Check(SaveProject({part}, path, {}, nullptr, extended), "write long take");
    auto readLong = LoadProject(path, nullptr, nullptr, &loaded);
    Check(
        readLong && loaded == extended && readLong->at(0).motion_.Baked() &&
            readLong->at(0).motion_.easing_ == Easing::IN &&
            *readLong->at(0).motion_.baked_ == *take && *readLong->at(0).motion_.keys_ == *longer,
        "preserve source, timing, easing and baked take");
    auto  curves = std::make_shared<MotionCurves>();
    auto& x      = curves->channels_[0];
    x[0]         = {
        0, Easing::BEZIER, {},
          {.5f, 8}
    };
    x[8] = {
        8, Easing::BEZIER, {.25f, -4},
          {}
    };
    x[16]                   = {2};
    curves->channels_[2][4] = {99};
    curves->channels_[5][3] = {.3f};
    curves->muted_          = 1 << 2;
    curves->locked_         = 1 << 5;
    MotionPose rest{10, 20, 30, 0, 0, 0, 1, 1, 1};
    // u=.5 on the time cubic (0,4,6,8) is frame 4.75. The value cubic is (0,8,4,8).
    const auto at = curves->Sample(4.75f, rest, Easing::IN);
    Check(
        std::abs(at[0] - 5.5f) < .0001f && at[1] == 20 && at[2] == 30 && at[5] == .3f,
        "weighted time and sparse channels");
    Check(
        MoveHandle(x, 8, false, {.25f, -2}, Easing::IN, true) &&
            std::abs(x.at(8).left_.offset_ - 2) < .0001f,
        "linked handle slope");
    part.motion_.SetCurves(curves);
    Check(SaveProject({part}, path, {}, nullptr, extended), "save independent animation");
    const auto restored = LoadProject(path);
    Check(
        restored && restored->at(0).motion_.curves_ &&
            *restored->at(0).motion_.curves_ == *curves &&
            *restored->at(0).motion_.baked_ == *take &&
            *restored->at(0).motion_.keys_ == *part.motion_.keys_,
        "restore handles, masks and take");
    auto invalid                            = std::make_shared<MotionCurves>(*curves);
    invalid->channels_[0][0].right_.weight_ = 1.1f;
    part.motion_.curves_                    = invalid;
    Check(
        !SaveProject({part}, path, {}, nullptr, extended) && LoadProject(path),
        "invalid handles do not replace good file");
    part.motion_.curves_ = curves;
    MotionCurves smooth;
    auto&        line = smooth.channels_[0];
    line[0]           = {0, Easing::BEZIER};
    line[1]           = {20, Easing::BEZIER};
    line[71]          = {25, Easing::BEZIER};
    line[87]          = {10};
    for (float f = 0; f < 87; f += .125f) {
        const auto v = smooth.Sample(f, rest, Easing::LINEAR)[0];
        Check(
            v >= 0 && v <= 25.0001f && (f < 1 || f > 71 || v >= 20),
            "automatic tangents keep extrema");
    }
    extended.range_.end_ = 10000;
    Check(
        !SaveProject({part}, path, {}, nullptr, extended) && LoadProject(path),
        "bad timing rejected without replacing saved project");
    motion.keys_.reset();
    parts->front().motion_.keys_.reset();
    Check(motion == parts->front().motion_, "settings");
    Check(
        SaveProject({}, path) && LoadProject(path, nullptr, nullptr, &loaded) &&
            loaded == Simulation{},
        "legacy defaults");
    std::filesystem::remove(path);
}
}

class TimelineTest {
public:

    static void Run(const std::string& dir) {
        Check(SetLanguage("zh"), "locale");
        TestPanelRule();
        TestToggleMotion();
        XOS::Common::RunLoop loop(16);
        auto                 bus         = std::make_shared<WindowEvents>(loop.GetTaskRunner());
        int                  pinRequests = 0;
        auto                 view        = std::make_shared<Timeline>(bus, [&] { ++pinRequests; });
        auto                 root        = std::make_shared<UI::ElementGroup>();
        root->SetSize("820", "400");
        root->AddChild(view);
        AioModel model;
        model.Apply(Command::PHYSICS_PIN, 0);
        Check(model.Get().physics_pinned_, "pin shared inspector");
        model.Apply(Command::PHYSICS_PIN, 0);
        Check(!model.Get().physics_pinned_, "restore shared inspector");
        model.Apply(Command::PHYSICS_ENABLED, 0);
        model.Apply(Command::PHYSICS_MASS, 120);
        model.Apply(Command::WORLD_GRAVITY_X, 100);
        State s = model.Get();
        Check(s.objects_[0].motion_.enabled_ && s.objects_[0].motion_.mass_ == 120, "individual");
        s.animate_          = false;
        s.objects_[0].kind_ = 2;
        Physics(s.objects_[0].motion_, s.simulation_);
        MotionPose pose{0, 0, 100, 0, 0, 0, 1, 1, 1};
        auto       keys = std::make_shared<MotionKeys>();
        for (int i : {0, 24, 42, 60, 88, 108, 120}) {
            pose[0]    = i;
            (*keys)[i] = pose;
        }
        s.objects_[0].motion_.keys_ = keys;
        Check(s.objects_[0].motion_.Sample(30, pose)[0] == 30, "interpolation");
        Check(s.objects_[0].motion_.Sample(41.75f, pose)[0] == 41.75f, "fraction before exact key");
        auto eased    = s.objects_[0].motion_;
        eased.easing_ = Easing::SMOOTH;
        Check(eased.Sample(6, pose)[0] == 3.75f, "smooth cubic");
        eased.easing_ = Easing::IN;
        Check(eased.Sample(6, pose)[0] == .375f, "ease in");
        eased.easing_ = Easing::OUT;
        Check(eased.Sample(6, pose)[0] == 13.875f, "ease out");
        eased.easing_ = Easing::HOLD;
        Check(
            eased.Sample(23.5f, pose)[0] == 0 && eased.Sample(24, pose)[0] == 24, "hold until key");
        ProjectTest(s.objects_[0].motion_, s.simulation_);
        model.Restore(s);
        model.Apply(Command::PHYSICS_SURFACE, 1);
        const auto bouncy = model.Get().objects_[0].motion_;
        Check(
            bouncy.bounce_ == 82 && bouncy.friction_ == 65 && bouncy.mass_ == 120 &&
                bouncy.keys_ == keys,
            "surface preset only changes contact parameters");
        model.Apply(Command::PHYSICS_BODY, 2);
        model.Apply(Command::PHYSICS_RESET, 0);
        const auto reset = model.Get().objects_[0].motion_;
        Check(
            reset.enabled_ && reset.body_ == 2 && reset.mass_ == 100 && reset.keys_ == keys,
            "reset keeps animation and motion type");
        model.Apply(Command::WORLD_TOGGLE, 0);
        model.Apply(Command::WORLD_GROUND, 0);
        model.Apply(Command::WORLD_GRAVITY_PRESET, 1);
        Check(
            model.Get().simulation_.gravity_ == std::array{0, 0, -162} &&
                !model.Get().simulation_.ground_ && !model.Get().simulation_.enabled_,
            "moon preset");
        model.Apply(Command::WORLD_RESET, 0);
        Check(
            !model.Get().simulation_.enabled_ && model.Get().simulation_.ground_ &&
                model.Get().objects_[0].motion_ == reset,
            "world reset keeps power and body");
        model.Restore(s);
        const auto out = [&](const char* name) {
            return dir.empty() ? dir : dir + "/" + name + ".png";
        };
        std::string error;
        Dispatch    send      = [](Command, int) {};
        const auto  inspector = [&](const State& state, int width = 306) {
            auto panels = Build::Column().Width(width).Gap(kPanelGap);
            AppendPhysicsSettings(panels, state, send);
            return UI::BuildLayout(std::move(panels), {}, error);
        };
        auto panel = inspector(s);
        if (!panel) {
            throw std::runtime_error(error);
        }
        const auto renderPanelImage = [&](const auto& node, int width, const char* name) {
            node->Layout(SkSize::Make(width, 1050));
            const auto scene =
                std::static_pointer_cast<UI::ElementGroup>(node)->FindViewById("scene-physics");
            const int height = int(std::ceil(scene->GetBounds().bottom()));
            Check(height > 30 && height < 1050, "natural inspector height");
            Paint(*node, width, height, out(name));
        };
        renderPanelImage(panel, 306, "Sr3D-Physics-Native");
        for (const auto* id : {"physics-enabled", "world-enabled", "world-ground"}) {
            auto control = std::dynamic_pointer_cast<UI::Switch>(
                std::static_pointer_cast<UI::ElementGroup>(panel)->FindViewById(id));
            Check(control && control->IsChecked(), id);
        }
        const auto settings = std::static_pointer_cast<UI::ElementGroup>(panel);
        Check(
            settings->FindViewById("world-fields") &&
                !settings->FindViewById("scene-physics-expand"),
            "World parameters must be visible without a disclosure button");
        auto compact        = s;
        compact.simulation_ = {};
        compact.objects_[0].motion_.keys_.reset();
        compact.objects_[0].motion_.friction_ = 65;
        compact.objects_[0].motion_.bounce_   = 82;
        auto quick = std::static_pointer_cast<UI::ElementGroup>(inspector(compact, 288));
        Check(
            quick->FindViewById("world-fields") && quick->FindViewById("physics-advanced") &&
                !quick->FindViewById("physics-expand") && quick->FindViewById("physics-drop"),
            "quick access");
        renderPanelImage(quick, 288, "Sr3D-Physics-Quick");
        renderPanelImage(inspector(compact), 306, "Sr3D-Physics-Details");
        Check(SetLanguage("en"), "English controls");
        renderPanelImage(inspector(compact, 288), 288, "Sr3D-Physics-Narrow");
        Check(SetLanguage("zh"), "Chinese controls");
        auto off                 = compact;
        off.simulation_.enabled_ = false;
        auto disabled            = std::static_pointer_cast<UI::ElementGroup>(inspector(off, 288));
        Check(
            !disabled->FindViewById("physics-drop") && !disabled->FindViewById("physics-play") &&
                disabled->FindViewById("world-enabled") &&
                !disabled->FindViewById("world-fields") && !disabled->FindViewById("world-ground"),
            "a disabled scene keeps the switch without inactive settings");
        renderPanelImage(disabled, 288, "Sr3D-Physics-Off");
        Check(
            disabled->FindViewById("scene-physics")->GetBounds().top() ==
                quick->FindViewById("scene-physics")->GetBounds().top(),
            "the world switch stays under the pointer when transport changes");

        /*
         * A cleared selection may still remember the most recent object index.
         * An explicit timeline pin is the only reason to configure an empty simulation.
         */
        const auto mounted = [&](const State& snapshot) {
            auto group = std::dynamic_pointer_cast<UI::ElementGroup>(inspector(snapshot, 288));
            Check(bool(group), "mount disclosure fixture");
            group->Layout(SkSize::Make(288, 1050));
            return group;
        };
        auto inactive                         = compact;
        inactive.objects_[0].motion_.enabled_ = false;
        const auto header                     = mounted(inactive);
        Check(
            header->FindViewById("physics-enabled") && !header->FindViewById("physics-fields") &&
                !header->FindViewById("scene-physics"),
            "no inactive object controls or orphan world panel");
        inactive.selected_objects_.clear();
        Check(mounted(inactive)->GetChildren().empty(), "deselection leaves no object card");
        inactive.physics_pinned_ = true;
        const auto pinned        = mounted(inactive);
        Check(
            pinned->FindViewById("world-enabled") && !pinned->FindViewById("physics-enabled"),
            "explicit scene settings without an active body");

        /*
         * Each freshly mounted clip owns just one transition. Resolve the first track
         * synchronously so the tests run without a screen, timer or native frame rate.
         */
        const auto opening = mounted(compact);
        TransitionBodies(*header, *opening);
        const auto bounds = SkSize::Make(288, 1050);
        opening->Layout(bounds);
        const auto clip   = opening->FindViewById("inspector-reveal-rigid-body");
        const auto fields = opening->FindViewById("physics-fields");
        Check(
            clip && clip->GetBounds().height() == 0 && fields &&
                fields->GetBounds().height() > 100 && fields->GetBounds().top() == 0,
            "reveal keeps the original content scale under the heading");
        clip->SetHeight(63);
        opening->Layout(bounds);
        inactive.physics_pinned_   = false;
        inactive.selected_objects_ = compact.selected_objects_;
        const auto noBody          = mounted(inactive);
        Check(bool(noBody), "mount closed body");
        TransitionBodies(*opening, *noBody);
        noBody->Layout(bounds);
        const auto exit = noBody->FindViewById("inspector-reveal-rigid-body");
        Check(
            exit && exit->GetBounds().height() == 63 && !noBody->FindViewById("physics-bake"),
            "reverse at the visible edge without retaining interactive fields");
        const auto resume = mounted(compact);
        TransitionBodies(*noBody, *resume);
        resume->Layout(bounds);
        const auto resumed = resume->FindViewById("inspector-reveal-rigid-body");
        Check(
            resumed && resumed->GetBounds().height() == 63 && resumed->FinishAnimation(1),
            "interrupted expansion restarts at the displayed height");
        resume->Layout(bounds);
        Check(
            resumed->GetBounds().height() ==
                resume->FindViewById("physics-fields")->GetBounds().height(),
            "completion restores intrinsic height");
        Check(exit->FinishAnimation(1), "exit track completed");
        noBody->Layout(bounds);
        Check(exit->GetBounds().height() == 0, "no residual height after closing");
        auto noGround                = compact;
        noGround.simulation_.ground_ = false;
        const auto floorOff          = mounted(noGround);
        Check(
            floorOff->FindViewById("world-ground") && !floorOff->FindViewById("ground-fields"),
            "surface controls leave the tab order with their switch");
        view->Synchronize(compact);
        view->ObservePhysics(BindPhysicsControls(*quick, compact));
        view->ObserveDrop(BindDropChart(*quick));
        std::vector<PreviewStatus> transitions;
        auto                       feedback = bus->Subscribe<PreviewStatus>(
            [&](PreviewStatus status) { transitions.push_back(status); });
        int  tick          = -1;
        bool reject        = false;
        auto ball          = std::make_shared<Nerion::Group>();
        ball->position_.z_ = 105;
        std::unique_ptr<Playback> drop;
        auto trials = bus->Subscribe<SeekTimeline>([&](const SeekTimeline& event) {
            if (event.trial_ >= 0) {
                tick = event.frame_;
                if (reject && event.failed_) {
                    *event.failed_ = true;
                    return;
                }
                if (!drop) {
                    drop = std::make_unique<Playback>(event.fps_, event.simulation_, 0);
                    drop->Add(
                        0,
                        ball,
                        compact.objects_[0].motion_,
                        true,
                        {},
                        glm::vec3(30),
                        event.curve_ ? event.curve_->launch_ : std::nullopt);
                }
                drop->Seek(tick, event.subframe_, event.trial_weight_);
                if (event.curve_) {
                    drop->CopyDrop(*event.curve_, tick);
                }
            } else {
                drop.reset();
            }
        });
        view->TryDrop();
        Check(
            tick == 0 && view->status_ == PreviewStatus::DROPPING &&
                quick->FindViewById("physics-restore")->IsEnabled(),
            "trial started");
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(500));
        Check(tick == 30 && view->frame_ == 0, "slow motion leaves timeline untouched");
        Check(
            transitions == std::vector{PreviewStatus::DROPPING},
            "one overlay update per transition");
        renderPanelImage(quick, 288, "Sr3D-Physics-Drop");
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(2000));
        Check(view->trial_ == -1 && ball->position_.z_ == 105, "trial auto return");
#ifdef NXR_HAS_JOLT
        Check(
            view->status_ == PreviewStatus::MEASURED &&
                quick->FindViewById("physics-restore")->IsEnabled() &&
                transitions.back() == PreviewStatus::MEASURED,
            "offer to clear recorded trace");
        Check(
            tick == 120 && view->trace_.current_.last_ == 120 &&
                view->trace_.current_.z_[0] > 105 && view->trace_.current_.z_[16] < 70 &&
                view->trace_.current_.z_[48] > 0,
            "complete trace across dropped display ticks");
        const auto first             = view->trace_.current_.z_;
        compact.simulation_.gravity_ = Simulation::kGravity[1];
        view->Synchronize(compact);
        view->TryDrop();
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(2020));
        Check(
            view->trace_.previous_.z_ == first && view->trace_.current_.z_[20] > first[20],
            "compare gravity at the same physical time");
        auto compared = std::static_pointer_cast<UI::ElementGroup>(inspector(compact, 288));
        view->ObservePhysics(BindPhysicsControls(*compared, compact));
        view->ObserveDrop(BindDropChart(*compared));
        renderPanelImage(compared, 288, "Sr3D-Physics-Compare");
        Check(compared->FindViewById("physics-trace")->GetBounds().height() > 45, "chart rebound");
        view->TryDrop();
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(450));
        view->Stop();
        Check(
            view->trace_.previous_.z_ == first && view->trace_.current_.last_ == 120,
            "cancelling a third test preserves both completed runs");
        view->RestorePreview();
        Check(
            view->trace_.current_.last_ == -1 && view->status_ == PreviewStatus::IDLE &&
                !compared->FindViewById("physics-restore")->IsEnabled(),
            "clear trial history");
        compact.animate_ = true;
        view->Synchronize(compact);
        view->TryDrop();
        Check(ball->position_.z_ == 105, "lift starts from the displayed pose");
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(70));
        Check(
            tick == 0 && ball->position_.z_ > 105 && ball->position_.z_ < 130 &&
                view->trace_.current_.z_[0] == 130,
            "lift does not affect measured data");
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(2220));
        const float lastHeight = view->trace_.current_.z_[120];
        Check(
            tick == 120 && ball->position_.z_ > lastHeight && ball->position_.z_ < 105,
            "smooth return outside the trace");
        view->OnFrame(view->drop_start_ + std::chrono::milliseconds(2400));
        Check(
            ball->position_.z_ == 105 && view->trace_.current_.z_[120] == lastHeight &&
                view->trial_ == -1,
            "exact pose after the return");
        compact.animate_ = false;
        view->Synchronize(compact);
#endif
        view->Seek(18);
        view->TryDrop();
        UI::KeyEvent escape;
        escape.pressed_ = true;
        escape.symbol_  = 27;
        Check(
            view->Shortcut(escape) && view->status_ == PreviewStatus::PAUSED && view->frame_ == 18,
            "escape returns to paused frame");
        view->TogglePreview();
        Check(
            view->direction_ == 1 && view->status_ == PreviewStatus::PLAYING,
            "inspector plays transport");
        compact.objects_[0].motion_.friction_ = 71;
        view->Synchronize(compact);
        view->RefreshPreview();
        Check(
            view->direction_ == 1 && view->status_ == PreviewStatus::PLAYING && view->frame_ == 18,
            "live parameter edit preserves running playback");
        view->TogglePreview();
        compact.objects_[0].motion_.friction_ = 72;
        view->Synchronize(compact);
        view->RefreshPreview();
        Check(
            view->status_ == PreviewStatus::PAUSED && view->frame_ == 18,
            "re-evaluate changed settings");
        view->RestorePreview();
        Check(
            view->status_ == PreviewStatus::IDLE && view->frame_ == 0, "revert to authored poses");
        Check(
            view->trace_.current_.last_ == -1 && view->trace_.previous_.last_ == -1,
            "reset removes comparison history");
        reject = true;
        view->TryDrop();
        Check(view->status_ == PreviewStatus::FAILED && view->trial_ < 0, "failed trial stops");
        reject = false;
        view->RestorePreview();
        view->ObservePhysics({});
        view->ObserveDrop({});
        view->Synchronize(off);
        view->TryDrop();
        Check(view->trial_ == -1, "no drop when scene disabled");
        TestDrop(s.objects_[0].motion_);
        auto layout = [&] {
            auto area = view->Arrange(SkRect::MakeWH(820, 400), s);
            root->Layout(SkSize::Make(820, 400));
            return area;
        };
        view->Synchronize(s);
        Check(layout().bottom() == 400 - 84 - kPanelGap, "compact height");
        using Type   = UI::PointerEvent::Type;
        auto pointer = [&](float x, float y, Type type) {
            UI::PointerEvent sample;
            sample.type_ = type;
            sample.x_    = x;
            sample.y_    = y;
            Check(view->OnPointer(sample), "pointer");
        };
        auto tap = [&](float x, float y) {
            pointer(x, y, Type::DOWN);
            pointer(x, y, Type::UP);
        };
        auto read =
            bus->Subscribe<ReadMotionPose>([&](const ReadMotionPose& msg) { msg.receive_(pose); });
        auto commit = bus->Subscribe<EditMotion>([&](const EditMotion& edit) {
            if (edit.range_) {
                s.simulation_.range_ = *edit.range_;
            }
            for (auto& [i, k] : edit.tracks_) {
                s.objects_[i].motion_.keys_ = std::make_shared<MotionKeys>(k);
            }
            for (auto& [i, curve] : edit.easing_) {
                s.objects_[i].motion_.easing_ = curve;
            }
            for (auto& [i, curves] : edit.curves_) {
                s.objects_[i].motion_.SetCurves(curves);
            }
            for (auto& [i, capture] : edit.bakes_) {
                s.objects_[i].motion_.baked_ = capture;
            }
            view->Synchronize(s);
        });
        tap(view->X(42), 36);
        Check(view->frame_ == 42, "scrub");
        auto paint = [&](const char* name) {
            layout();
            auto surface =
                SkSurfaces::Raster(SkImageInfo::MakeN32Premul(1640, int(2 * view->height_)));
            auto* canvas = surface->getCanvas();
            canvas->scale(2, 2);
            canvas->translate(0, -view->GetBounds().top());
            root->Paint(*canvas);
            if (dir.empty()) {
                return;
            }
            Write(*surface, out(name));
        };
        paint("Sr3D-Timeline-Native");
#ifdef NXR_HAS_JOLT
        Check(!view->ShowPhysics(410) && view->ShowPhysics(820), "keep center controls clear");
        Check(
            view->ShowPhysics(490) && view->PhysicsWidth(490) == 24 && view->ShowAuto(490),
            "compact physics icon leaves recording visible");
        tap(132, 13);
        Check(pinRequests == 1 && view->frame_ == 42, "physics shortcut keeps playhead");
        s.physics_pinned_ = true;
        view->Synchronize(s);
        view->OnPointerLeave();
        paint("Sr3D-Timeline-Physics");
        s.physics_pinned_ = false;
        view->Synchronize(s);
#endif
        const auto keypress = [&](unsigned symbol, bool shift = false) {
            UI::KeyEvent key;
            key.symbol_  = symbol;
            key.pressed_ = true;
            key.shift_   = shift;
            Check(view->OnKeyInput(key), "timeline key");
        };
        const auto close = [](float a, float b) { return std::abs(a - b) < .01f; };
        Check(
            view->Hit(view->X(42), 47) == Timeline::Target::RULER &&
                view->Hit(view->X(42) + 5, 59) == Timeline::Target::KEY,
            "ruler separate from key lane");
        Check(
            view->ScrubFrame(view->X(43), true) == 42 && view->ScrubFrame(view->X(43), false) == 43,
            "snap");
        tap(774, 13);
        for (char c : std::string("2400")) {
            keypress(c);
        }
        keypress(13);
        Check(
            view->end_ == 2400 && view->span_ == 2400 && s.simulation_.range_.end_ == 2400,
            "set long document range by typing");
        tap(55, 13);
        for (char c : std::string("1728")) {
            keypress(c);
        }
        const auto command = [&](UI::TextCommand cmd, bool shift = false) {
            Check(
                view->OnTextInput(UI::MakeTextCommand(cmd, shift)),
                "native timeline control command");
        };
        command(UI::TextCommand::BACKSPACE);
        keypress('8');
        command(UI::TextCommand::ENTER);
        Check(view->frame_ == 1728, "jump to typed frame");
        command(UI::TextCommand::RIGHT);
        Check(view->frame_ == 1729, "native frame stepping");
        command(UI::TextCommand::LEFT);
        command(UI::TextCommand::ACTIVATE);
        Check(view->direction_ == 1, "native play");
        command(UI::TextCommand::ACTIVATE);
        Check(view->direction_ == 0, "native stop");
        UI::KeyEvent space{.symbol_ = ' ', .pressed_ = true, .shift_ = true};
        Check(
            view->Shortcut(space) && view->Shortcut(space) && view->direction_ == -1,
            "physical space repeat cannot toggle transport twice");
        space.pressed_ = false;
        view->Shortcut(space);
        space.pressed_ = true;
        Check(view->Shortcut(space) && view->direction_ == 0, "second press stops playback");
        space.pressed_ = false;
        view->Shortcut(space);
        paint("Sr3D-Long-Timeline");
        {
            int  requests = 0;
            auto slow     = bus->Subscribe<SeekTimeline>([&](const SeekTimeline& event) {
                if (event.prepared_ && event.frame_ > 2000 && ++requests < 3) {
                    *event.prepared_ = .42f;
                }
            });
            view->Seek(2200);
            Check(view->prepared_ < 1 && view->frame_ == 2200, "interactive seek yields");
            keypress(27);
            Check(view->prepared_ == 1 && view->frame_ == 1728, "cancel returns to displayed pose");
            view->Seek(2100);
            view->OnFrame(Timeline::Clock::now());
            Check(
                view->prepared_ == 1 && view->frame_ == 2100 && requests == 3,
                "seek resumes latest target");
        }
        tap(774, 13);
        keypress('2');
        keypress(27);
        Check(view->end_ == 2400, "escape cancels numeric edit");
        tap(774, 13);
        keypress('1');
        keypress('2');
        keypress('0');
        keypress(13);
        Check(view->frame_ == 120 && view->span_ == 120, "shorten range safely");
        tap(view->X(42), 36);
        tap(view->AutoLeft(820) + 12, 13);
        Check(view->auto_key_, "arm automatic key recording");
        auto recorded                = s;
        recorded.objects_[0].motion_ = {};
        SavedTransform prior{};
        prior.index_         = 0;
        prior.scale_         = {1, 1, 1};
        auto changed         = prior;
        changed.position_[0] = 78;
        TransformItem gesture{{prior}, {changed}};
        view->RecordKeys(gesture, recorded);
        Check(
            gesture.keys_.size() == 1 && !gesture.keys_[0].before_ &&
                gesture.keys_[0].after_->size() == 2 && gesture.keys_[0].after_->contains(0) &&
                recorded.objects_[0].motion_.keys_->at(42)[0] == 78,
            "first auto-key preserves start pose");
        Check(
            gesture.keys_[0].next_curves_ &&
                gesture.keys_[0].next_curves_->channels_[0].size() == 2 &&
                gesture.keys_[0].next_curves_->channels_[1].empty() &&
                gesture.keys_[0].next_curves_->channels_[7].empty(),
            "auto-key records only changed properties");
        TransformItem physical{{prior}, {changed}};
        view->RecordKeys(physical, s);
        Check(physical.keys_.empty(), "do not auto-key simulated bodies");
        tap(view->AutoLeft(820) + 12, 13);
        Check(!view->auto_key_, "disarm automatic key recording");
        const auto original = s;
        view->chosen_       = {
            {0, 24},
            {0, 42},
            {0, 60}
        };
        pointer(view->X(60), 45, Type::DOWN);
        Check(view->pressed_ == Timeline::Target::SCALE_RIGHT, "range handle");
        pointer(view->X(72), 45, Type::MOVE);
        Check(
            view->Moved(24) == 24 && view->Moved(42) == 48 && view->Moved(60) == 72,
            "retime a block around the fixed edge");
        paint("Sr3D-Stretch");
        pointer(view->X(72), 45, Type::UP);
        Check(
            view->Keys(0).contains(48) && view->Keys(0).contains(72) &&
                view->Keys(0).at(48)[0] == 42,
            "retime keeps exact values");
        view->chosen_ = {
            {0, 48}
        };
        keypress('d', true);
        Check(
            view->Keys(0).contains(49) && view->Keys(0).at(49) == view->Keys(0).at(48),
            "duplicate without overwriting");
        view->chosen_ = {
            {0, 48}
        };
        keypress('d', true);
        Check(
            view->Keys(0).contains(50) && view->Keys(0).contains(49),
            "duplicate skips occupied frames");
        view->chosen_ = {
            {0, 108},
            {0, 120}
        };
        keypress('d', true);
        Check(
            view->Keys(0).contains(121) && view->Keys(0).contains(133) && view->end_ == 133,
            "duplicating the last phrase extends the document");
        s = original;
        view->Synchronize(s);
        tap(view->X(42), 36);
        view->SetWindow(20, 40, false);
        pointer(view->X(42), 59, Type::DOWN);
        pointer(831, 59, Type::MOVE);
        view->OnFrame(view->drag_time_ + std::chrono::milliseconds(40));
        Check(view->left_ > 20, "key at edge pans timeline");
        keypress(27);
        Check(
            close(view->left_, 20) && view->Keys(0).contains(42),
            "cancel restores viewport and keys");
        view->Fit(false);
        tap(view->X(42), 36);
        const float x0 = view->OverviewX(0), x1 = view->OverviewX(120);
        const float distance = (x1 - x0) / 4;
        pointer(x0, 77, Type::DOWN);
        pointer(x0 + distance, 77, Type::UP);
        Check(close(view->left_, 30) && close(view->span_, 90), "left navigator grip");
        pointer(x1, 77, Type::DOWN);
        pointer(x1 - distance, 77, Type::UP);
        Check(close(view->left_, 30) && close(view->span_, 60), "right navigator grip");
        pointer(410, 77, Type::DOWN);
        pointer(410 - distance / 2, 77, Type::UP);
        Check(close(view->left_, 15) && close(view->span_, 60), "navigator pan");
        paint("Sr3D-Zoom-Native");
        pointer(400, 77, Type::DOWN);
        pointer(510, 77, Type::MOVE);
        keypress(27);
        Check(close(view->left_, 15) && close(view->span_, 60), "cancel navigator gesture");
        tap(350, 77);
        tap(350, 77);
        Check(view->left_ == 0 && view->span_ == 120, "double click overview");
        pointer(x1, 77, Type::DOWN);
        pointer(x0, 77, Type::UP);
        Check(close(view->span_, 8), "minimum span");
        tap(500, 77);
        Check(close(view->OverviewX(view->left_ + view->span_ * .5f), 500), "centered viewport");
        tap(500, 77);
        Check(view->span_ == 120, "reset from outside the span");
        pointer(view->X(42), 59, Type::DOWN);
        pointer(view->X(60), 59, Type::MOVE);
        Check(view->blocked_, "preview collision");
        paint("Sr3D-Conflict-Native");
        pointer(view->X(60), 59, Type::UP);
        Check(view->Keys(0).contains(42) && view->Keys(0).at(60)[0] == 60, "no overwrite");
        keypress('f');
        Check(view->span_ == 8 && close(view->X(42), 410), "frame selected keys");
        keypress(0xf729);
        keypress(0xf703, true);
        Check(view->frame_ == 60, "skip forward");
        keypress(0xf702, true);
        Check(view->frame_ == 42, "skip back");
        s.animate_ = true;
        view->Synchronize(s);
        const auto anchor = view->X(42);
        view->Zoom(anchor, -.4f, true);
        view->OnFrame(view->zoom_start_ + std::chrono::milliseconds(55));
        Check(
            view->zooming_ && view->span_ < 120 && view->span_ > 80 && close(view->X(42), anchor),
            "anchored zoom");
        view->OnFrame(view->zoom_start_ + std::chrono::milliseconds(170));
        Check(!view->zooming_ && close(view->X(42), anchor), "settled zoom");
        int   samples = 0, displaySamples = 0;
        float displayedFrame = 0;
        auto  playback       = bus->Subscribe<SeekTimeline>([&](const SeekTimeline& seek) {
            if (!seek.reset_) {
                if (seek.subframe_ == 0) {
                    ++samples;
                } else {
                    ++displaySamples;
                }
                displayedFrame = seek.frame_ + seek.subframe_;
            }
        });
        view->Play(1);
        view->OnFrame(view->start_time_ + std::chrono::milliseconds(20));
        Check(
            samples == 1 && displaySamples == 1 && close(displayedFrame, 42.48f),
            "viewport follows the continuous playhead");
        Check(
            view->frame_ == 42 && close(view->subframe_, .48f), "smooth head, integer simulation");
        view->Stop();
        Check(view->subframe_ == 0 && displayedFrame == 42 && samples == 2, "pause on exact frame");
        view->Play(-1);
        view->OnFrame(view->start_time_ + std::chrono::milliseconds(20));
        Check(close(displayedFrame, 41.52f), "continuous reverse display");
        view->Stop();
        s.animate_ = false;
        view->Synchronize(s);
        view->Fit(false);
        Check(!view->zooming_ && view->span_ == 120, "instant fit");
        pointer(300, 1, Type::DOWN);
        pointer(300, -2, Type::UP);
        Check(view->Summary() && view->height_ == 84, "small resize keeps compact view");
        tap(419, 13);
        view->OnFrame(view->start_time_ + std::chrono::milliseconds(100));
        Check(view->frame_ == 44, "play");
        tap(400, 13);
        view->OnFrame(view->start_time_ + std::chrono::milliseconds(100));
        Check(view->frame_ == 42, "reverse");
        tap(400, 13);
        tap(438, 13);
        Check(view->frame_ == 60, "next");
        tap(381, 13);
        Check(view->frame_ == 42, "previous");
        pointer(view->X(42), 59, Type::DOWN);
        pointer(view->X(46), 59, Type::MOVE);
        pointer(view->X(46), 59, Type::UP);
        Check(view->Keys(0).contains(46) && !view->Keys(0).contains(42), "key drag");
        tap(view->X(42), 36);
        tap(89, 13);
        Check(view->Keys(0).contains(42), "insert");
        tap(806, 13);
        Check(layout().bottom() == 400 - 26 - kPanelGap, "fold");
        tap(806, 13);
        Check(layout().bottom() == 400 - 84 - kPanelGap, "unfold compact height");
        tap(16, 13);
        paint("Sr3D-Tracks-Native");
        tap(126, 13);
        paint("Sr3D-Curves-Native");
        tap(72, 108);
        Check(s.objects_[0].motion_.easing_ == Easing::SMOOTH, "interpolation chip");
        paint("Sr3D-Ease-Curves");
        for (int i = 0; i < 4; ++i) {
            tap(72, 108);
        }
        Check(view->TrackEasing() == Easing::LINEAR, "all interpolation modes");
#ifdef NXR_HAS_JOLT
        {
            auto     capturedRoot = std::make_shared<Nerion::Group>();
            Playback capture(24, s.simulation_);
            capture.Add(0, capturedRoot, s.objects_[0].motion_, true, {}, glm::vec3(20));
            auto baker        = bus->Subscribe<SeekTimeline>([&](const SeekTimeline& event) {
                if (event.bake_) {
                    capture.BakeThrough(event.bake_->index_, event.frame_, event.bake_->samples_);
                }
            });
            auto originalKeys = s.objects_[0].motion_.keys_;
            view->ToggleBake();
            view->Stop();
            Check(view->baking_ == -1 && !s.objects_[0].motion_.Baked(), "cancel before capture");
            view->ToggleBake();
            Check(view->status_ == PreviewStatus::BAKING, "bake armed");
            for (int n = 0; n < 125 && view->baking_ >= 0; ++n) {
                view->OnFrame(Timeline::Clock::now());
            }
            Check(
                s.objects_[0].motion_.Baked() && s.objects_[0].motion_.baked_->size() == 121 &&
                    view->frame_ == 42 && view->Keys(0).empty(),
                "bake replaces no source data");
            Check(!view->insertable_, "baked keys are read-only");
            auto held = std::static_pointer_cast<UI::ElementGroup>(inspector(s, 288));
            Check(
                held->FindViewById("physics-unbake") && !held->FindViewById("physics-drop"),
                "frozen inspector");
            renderPanelImage(held, 288, "Sr3D-Physics-Baked");
            view->ToggleBake();
            Check(
                !s.objects_[0].motion_.Baked() && originalKeys == s.objects_[0].motion_.keys_ &&
                    view->Keys(0).contains(42),
                "release restores original animation");
        }
#endif
        tap(64, 84);
        Check(view->solo_ == 1 && view->CurveAxis(view->X(42), view->CurveY(0)) == 1, "isolate Y");
        tap(64, 84);
        Check(view->solo_ == -1, "restore channels");
        {
            const auto originalMotion      = s.objects_[0].motion_;
            s.objects_[0].motion_.enabled_ = false;
            view->Synchronize(s);
            const auto at = [&](int axis, int frame) {
                return SkPoint{view->X(frame), view->CurveY(view->Curve(axis).at(frame).value_)};
            };
            const auto pick = [&](int axis, int frame) {
                auto p = at(axis, frame);
                tap(p.x(), p.y());
                Check(view->focus_axis_ == axis && view->PointFrame() == frame, "pick scalar key");
            };
            const auto move = [&](SkPoint from, SkPoint to) {
                pointer(from.x(), from.y(), Type::DOWN);
                pointer(to.x(), to.y(), Type::MOVE);
                pointer(to.x(), to.y(), Type::UP);
            };
            pick(0, 60);
            const auto handle = view->HandlePos(false);
            Check(bool(handle), "visible right handle");
            const auto grab = *handle;
            pointer(grab.x(), grab.y(), Type::DOWN);
            pointer(grab.x() + 9, grab.y() - 18, Type::MOVE);
            Check(view->draft_ && !s.objects_[0].motion_.curves_, "handle drag is local");
            keypress(27);
            Check(
                !view->draft_ && !s.objects_[0].motion_.curves_,
                "cancel leaves original untouched");
            move(grab, {grab.x() + 9, grab.y() - 18});
            Check(
                s.objects_[0].motion_.curves_ && view->SegmentMode() == Easing::BEZIER &&
                    view->Curve(0).at(60).right_.weight_ > .35f &&
                    s.objects_[0].motion_.Sample(70, pose)[0] > 70,
                "weighted handle commit");
            tap(107, 126);
            Check(view->linked_, "link tangents");
            const auto leftGrip = view->HandlePos(true);
            Check(bool(leftGrip), "incoming handle");
            move(*leftGrip, {leftGrip->x(), leftGrip->y() + 4});
            Check(
                view->Curve(0).at(60).left_.offset_ < 0 && view->Curve(0).at(60).right_.offset_ > 0,
                "aligned pair");
            tap(107, 126);
            keypress('v');
            Check(
                !view->Curve(0).at(60).right_.weight_ && !view->Curve(0).at(60).left_.weight_,
                "auto handles");
            keypress('t');
            Check(
                view->SegmentMode() == Easing::LINEAR &&
                    view->Curve(1).at(60).mode_ == Easing::INHERIT,
                "local interpolation");
            tap(42, 126);
            for (char c : std::string("-12.75")) {
                keypress(c);
            }
            keypress(13);
            Check(close(view->Curve(0).at(60).value_, -12.75f), "negative exact entry");
            tap(86, 105);
            Check(view->AxisLocked() && !view->HandlePos(false), "lock hides grips");
            keypress(127);
            Check(view->Curve(0).contains(60), "locked key survives delete");
            tap(86, 105);
            tap(107, 105);
            Check(
                view->AxisMuted(0) && s.objects_[0].motion_.Sample(60, pose)[0] == pose[0],
                "mute restores rest");
            tap(107, 105);
            const auto here = at(0, 60);
            pointer(here.x(), here.y(), Type::DOWN);
            pointer(view->X(65), here.y() - 8, Type::MOVE);
            keypress('x');
            pointer(view->X(65), here.y() - 8, Type::UP);
            Check(close(view->Curve(0).at(65).value_, -12.75f), "time constraint preserves value");
            Check(
                view->Curve(0).contains(65) && !view->Curve(0).contains(60) &&
                    view->Curve(1).contains(60) && !view->Curve(1).contains(65),
                "retime just X");
            keypress('D', true);
            Check(view->Curve(0).contains(66) && !view->Curve(1).contains(66), "duplicate just X");
            keypress(127);
            Check(!view->Curve(0).contains(66), "remove just X");
            tap(64, 84);
            pick(1, 60);
            const auto y = at(1, 60);
            move(y, {view->X(65), y.y()});
            Check(
                view->Curve(0).contains(65) && view->Curve(1).contains(65) &&
                    view->Curve(2).contains(60),
                "different axes can share a destination");
            view->Seek(73);
            tap(89, 13);
            Check(view->Curve(1).contains(73) && !view->Curve(0).contains(73), "insert just Y");
            tap(86, 105);
            tap(126, 13);
            Check(view->view_ == Timeline::View::TRACKS, "return to dope sheet");
            view->chosen_ = {
                {0, 65}
            };
            view->Commit(true);
            Check(
                !s.objects_[0].motion_.curves_->channels_[0].contains(65) &&
                    s.objects_[0].motion_.curves_->channels_[1].contains(65),
                "track delete respects locks");
            tap(126, 13);
            auto composed = std::make_shared<MotionCurves>();
            using Point   = std::array<float, 4>;
            for (auto [frame, x, y, z] : {
                     Point{  0,  8, 28,  5},
                     Point{ 24, 16, 12, 58},
                     Point{ 48, 68, 35, 18},
                     Point{ 72, 30, 60,  6},
                     Point{ 96, 53, 27, 41},
                     Point{120,  6, 34, 16}
            }) {
                composed->channels_[0][int(frame)] = {x, Easing::BEZIER};
                composed->channels_[1][int(frame)] = {y, Easing::BEZIER};
                composed->channels_[2][int(frame)] = {z, Easing::BEZIER};
            }
            s.objects_[0].motion_.SetCurves(composed);
            view->Synchronize(s);
            pick(0, 48);
            const auto grip = view->HandlePos(false);
            Check(bool(grip), "paint handle");
            move(*grip, {grip->x() + 18, grip->y() + 7});
            paint("Sr3D-Bezier");
            ApplyPalette(ThemeMode::LIGHT, false);
            view->Synchronize(s);
            paint("Sr3D-Bezier-Light");
            ApplyPalette(ThemeMode::DARK, true);
            view->Synchronize(s);
            keypress(27);
            UI::PointerEvent box;
            box.extend_selection_ = true;
            box.type_             = Type::DOWN;
            box.x_                = view->X(16);
            box.y_                = 53;
            Check(
                view->OnPointer(box) && view->pressed_ == Timeline::Target::BOX, "start graph box");
            box.type_ = Type::UP;
            box.x_    = view->X(52);
            box.y_    = 135;
            Check(
                view->OnPointer(box) && view->chosen_.size() == 2 &&
                    view->chosen_.contains({0, 24}) && view->chosen_.contains({0, 48}),
                "box selects focused channel");
            tap(16, 13);
            Check(view->Summary(), "close graph");
            tap(view->X(48), 59);
            tap(view->X(48), 59);
            Check(
                view->view_ == Timeline::View::CURVES && view->PointFrame() == 48 &&
                    view->focus_axis_ == 0,
                "double click opens graph with handles");
            const auto point = at(0, 48);
            pointer(point.x(), point.y(), Type::DOWN);
            pointer(view->X(56), point.y() + 9, Type::MOVE);
            keypress('y');
            pointer(view->X(56), point.y() + 9, Type::UP);
            Check(
                view->Curve(0).at(48).value_ < 68 && !view->Curve(0).contains(56),
                "value constraint preserves time");
            // A selected point can cross its neighbor. Recompute both adjoining spans
            // while dragging, and release the temporary preview when cancelled.
            const auto cross = at(0, 48);
            pointer(cross.x(), cross.y(), Type::DOWN);
            pointer(view->X(74), cross.y(), Type::MOVE);
            Check(
                view->draft_ && view->draft_->contains(74) && !view->draft_->contains(48) &&
                    std::prev(view->draft_->find(74))->first == 72,
                "sorted crossing preview");
            Paint(*root, 820, 400, "");
            pointer(view->X(72), cross.y(), Type::MOVE);
            Check(view->blocked_ && !view->draft_, "blocked neighbor is not overwritten");
            pointer(view->X(78), cross.y(), Type::MOVE);
            Check(view->draft_ && view->draft_->contains(78), "recover from blocked drag");
            keypress(27);
            Check(!view->draft_ && view->Curve(0).contains(48), "cancel crossing");
            auto dense = std::make_shared<MotionCurves>();
            for (int c = 0; c < 9; ++c) {
                auto& keys = dense->channels_[c];
                for (int f = 0; f <= kLastFrame; ++f) {
                    const float v = 1 + std::sin((f + 10 * c) * .025f);
                    keys.emplace_hint(keys.end(), f, CurveKnot{v, Easing::BEZIER});
                }
            }
            s.objects_[0].motion_.SetCurves(dense);
            view->Synchronize(s);
            view->Fit(false);
            Paint(*root, 820, 400, "");
            view->SetWindow(5040, 20, false);
            pick(0, 5050);
            const auto denseGrip = view->HandlePos(false);
            Check(bool(denseGrip), "zoom reveals grips in dense scene");
            pointer(denseGrip->x(), denseGrip->y(), Type::DOWN);
            for (int i = 0; i < 50; ++i) {
                pointer(denseGrip->x() + 3, denseGrip->y() + i * .25f, Type::MOVE);
            }
            Check(
                view->draft_ && view->draft_->size() == 10000 &&
                    dense->channels_[0].at(5050).right_.weight_ == 0,
                "no write during drag");
            Paint(*root, 820, 400, "");
            keypress(27);
            view->Fit(false);
            s.objects_[0].motion_ = originalMotion;
            view->FocusAxis(-1);
            view->Synchronize(s);
            view->Seek(42);
        }
        view->Zoom(view->X(42), -.3f);
        const float span = view->span_, left = view->left_;
        s.mode_          = Mode::RENDER;
        auto renderPanel = std::static_pointer_cast<UI::ElementGroup>(inspector(s));
        Check(
            renderPanel && renderPanel->FindViewById("physics-enabled")->IsEnabled() &&
                renderPanel->FindViewById("world-ground")->IsEnabled(),
            "shared render inspector");
        model.Restore(s);
        model.Apply(Command::WORLD_GRAVITY_Y, 250);
        model.Apply(Command::PHYSICS_MASS, 240);
        auto edited  = model.Get();
        edited.mode_ = Mode::OBJECT;
        model.Restore(edited);
        Check(
            model.Get().simulation_.gravity_[1] == 250 &&
                model.Get().objects_[0].motion_.mass_ == 240,
            "keep physical settings between viewports");
        edited.selected_objects_.clear();
        auto emptyPanel = std::static_pointer_cast<UI::ElementGroup>(inspector(edited));
        Check(
            emptyPanel && !emptyPanel->FindViewById("physics-enabled") &&
                emptyPanel->FindViewById("world-ground"),
            "global only without selection");
        view->Synchronize(s);
        Check(
            layout().bottom() == 400 - 150 - kPanelGap && view->IsVisible() && view->ready_ &&
                view->frame_ == 42 && view->span_ == span && view->left_ == left,
            "render timeline");
        tap(view->X(48), 36);
        Check(view->frame_ == 48, "render scrub");
        tap(89, 13);
        Check(view->Keys(0).contains(48), "render insert");
        tap(806, 13);
        s.mode_ = Mode::OBJECT;
        view->Synchronize(s);
        Check(
            layout().bottom() == 400 - 26 - kPanelGap && view->frame_ == 48, "keep fold and frame");
        view->ChangeView(Timeline::View::TRACKS);
        for (int i = 0; i < 10000; ++i) {
            s.objects_.emplace_back().motion_.keys_ = keys;
        }
        s.animate_ = true;
        view->Synchronize(s);
        layout();
        UI::PointerEvent wheel;
        wheel.type_     = Type::SCROLL;
        wheel.x_        = 250;
        wheel.y_        = 90;
        wheel.scroll_y_ = 10000000;
        view->OnPointer(wheel);
        Check(view->Row(view->LaneBottom() - 5) == int(s.objects_.size()) - 1, "last track");
        Paint(*root, 820, 400, "");
        tap(806, 13);
        view->OnFrame(view->transition_ + std::chrono::milliseconds(80));
        Check(view->height_ > 26 && view->height_ < 150, "fold in progress");
        view->OnFrame(view->transition_ + std::chrono::milliseconds(180));
        Check(view->height_ == 26 && !view->transitioning_, "fold settled");
        s.mode_ = Mode::SCULPT;
        view->Synchronize(s);
        view->OnFrame(view->slide_start_ + std::chrono::milliseconds(85));
        const auto mid = layout().bottom();
        Check(mid > 370 && mid < 400 && view->IsVisible(), "slide down");
        s.mode_ = Mode::RENDER;
        view->Synchronize(s);
        Check(layout().bottom() == mid, "reverse without a jump");
        view->OnFrame(view->slide_start_ + std::chrono::milliseconds(250));
        Check(layout().bottom() == 370 && view->IsVisible(), "restore folded height");
        s.mode_ = Mode::SCULPT;
        view->Synchronize(s);
        view->OnFrame(view->slide_start_ + std::chrono::milliseconds(200));
        Check(layout().bottom() == 400 && !view->IsVisible(), "mode visibility");
        s.mode_ = Mode::OBJECT;
        view->Synchronize(s);
        layout();
        Check(view->IsVisible() && !view->GetBounds().isEmpty(), "entry receives native frames");
        view->OnFrame(view->slide_start_ + std::chrono::milliseconds(90));
        Check(layout().bottom() > 370 && layout().bottom() < 400, "slide up");
        view->OnFrame(view->slide_start_ + std::chrono::milliseconds(250));
        Check(layout().bottom() == 370 && view->IsVisible(), "slide settled");
        s.animate_ = false;
        s.mode_    = Mode::EDIT;
        view->Synchronize(s);
        Check(layout().bottom() == 400 && !view->IsVisible(), "reduced motion");
        // Reuse the live document timeline for the action view, including its pointer capture.
        auto rig    = std::make_shared<RigView>();
        rig->stage_ = RigStage::POSE;
        rig->names_ = {"Upper", "Lower"};
        rig->bones_.resize(2);
        rig->tracks_ = std::make_shared<const RigLanes>(RigLanes{
            {0, 24, 80},
            {24, 60}
        });
        s.rig_       = rig;
        s.mode_      = Mode::OBJECT;
        view->Synchronize(s);
        Check(layout().bottom() < 300 && view->sheet_ && view->IsVisible(), "docked actions");
        Paint(*root, 820, 400, "");
        RigRequest latest;
        auto subscription = bus->Subscribe<RigRequest>([&](const RigRequest& q) { latest = q; });
        const auto at     = [](float f) { return 820 * .155f + 16 + (820 * .845f - 32) * f / 120; };
        tap(at(31), 12);
        Check(latest.op_ == RigOp::SEEK && latest.index_ == 31, "action ruler seek");
        pointer(at(24), 81, Type::DOWN);
        Check(
            latest.op_ == RigOp::TRACK_SEEK && latest.index_ == 1 && latest.value_ == 24,
            "bone and key");
        pointer(at(32), 81, Type::MOVE);
        pointer(at(32), 81, Type::UP);
        Check(
            latest.op_ == RigOp::TRACK_MOVE && latest.index_ == 8 && latest.selection_.size() == 1,
            "retime by dragging a diamond");
        pointer(at(19), 49, Type::DOWN);
        pointer(at(28), 90, Type::MOVE);
        pointer(at(28), 90, Type::UP);
        Check(
            view->RigSelection(RigOp::EASE) && latest.op_ == RigOp::TRACK_EASING &&
                latest.selection_.size() == 2,
            "box-select two bone tracks");
        Check(
            view->RigSelection(RigOp::ERASE) && latest.op_ == RigOp::TRACK_ERASE &&
                latest.selection_.size() == 2,
            "delete both selected keys");
        auto shortcut = [&](uint32_t k, bool shift = false) {
            UI::KeyEvent key{};
            key.symbol_  = k;
            key.pressed_ = true;
            key.shift_   = shift;
            Check(view->RigShortcut(key), "Rig keyboard focus");
        };
        tap(at(24), 81);
        shortcut('g');
        shortcut('8');
        shortcut(13);
        Check(latest.op_ == RigOp::TRACK_MOVE && latest.index_ == 8, "G retime by number");
        tap(at(24), 81);
        shortcut('s');
        shortcut('2');
        shortcut(13);
        Check(
            latest.op_ == RigOp::TRACK_SCALE && latest.scale_ == 2 && latest.pivot_ == 0 &&
                latest.value_ == 0,
            "S time scaling");
        tap(at(24), 81);
        shortcut('d', true);
        shortcut('6');
        shortcut(27);
        Check(latest.op_ == RigOp::TRACK_SEEK, "Cancel duplicate");
        shortcut('d', true);
        shortcut('7');
        shortcut(13);
        Check(latest.op_ == RigOp::TRACK_DUPLICATE && latest.index_ == 7, "Duplicate at offset");
        tap(at(24), 35);
        Check(latest.op_ == RigOp::SEEK && latest.index_ == 24, "Summary jump");
        UI::KeyEvent copyKeys{};
        copyKeys.pressed_ = true;
        copyKeys.control_ = true;
        copyKeys.symbol_  = 'c';
        Check(
            view->RigShortcut(copyKeys) && latest.op_ == RigOp::COPY_KEYS &&
                latest.selection_.size() == 2,
            "Copy whole column");
        shortcut('g');
        shortcut('5');
        shortcut(13);
        Check(
            latest.op_ == RigOp::TRACK_MOVE && latest.index_ == 5 && latest.selection_.size() == 2,
            "Summary retime");
        copyKeys.symbol_ = 'v';
        Check(view->RigShortcut(copyKeys) && latest.op_ == RigOp::PASTE_KEYS, "Paste at playhead");
        auto isolated       = std::make_shared<RigView>(*rig);
        isolated->active_   = 1;
        isolated->selected_ = {1};
        isolated->isolate_  = true;
        s.rig_              = isolated;
        view->Synchronize(s);
        tap(at(24), 58);
        Check(latest.op_ == RigOp::TRACK_SEEK && latest.index_ == 1, "Visible track maps to bone");
        tap(at(24), 35);
        Check(
            view->RigSelection(RigOp::COPY_KEYS) && latest.selection_ ==
                                                        std::vector<std::pair<int, int>>{
                                                            {1, 24}
        },
            "Filtered summary excludes hidden bones");
        shortcut('a');
        Check(
            view->RigSelection(RigOp::COPY_KEYS) && latest.selection_.size() == 2,
            "Visible select all");
        s.rig_ = rig;
        view->Synchronize(s);
        auto graph    = std::make_shared<RigView>(*rig);
        auto curves   = std::make_shared<RigGraph>();
        curves->at(3) = {
            {24, 0, 3.},
            {40, 0, 3.}
        };
        graph->graph_       = true;
        graph->curves_      = curves;
        graph->frame_       = 24;
        graph->channels_[3] = 3.;
        s.rig_              = graph;
        view->Synchronize(s);
        layout();
        Paint(*root, 820, 400, "");
        shortcut('i');
        Check(latest.op_ == RigOp::EDIT_CURVE && latest.modifier_ == 2, "Single curve insert");
        shortcut('g');
        shortcut('y');
        shortcut('-');
        shortcut('2');
        shortcut('.');
        shortcut('5');
        shortcut(13);
        Check(
            latest.index_ == 24 && latest.pivot_ == 24 && latest.value_ == .5,
            "Value-only curve move");
        shortcut('g');
        shortcut('x');
        shortcut('1');
        shortcut('6');
        shortcut(13);
        Check(latest.value_ == .5, "Curve collision rejected");
        shortcut('d', true);
        shortcut('x');
        shortcut('6');
        shortcut(13);
        Check(
            latest.modifier_ == 3 && latest.pivot_ == 30 && latest.value_ == 3, "Curve duplicate");
        auto nla     = std::make_shared<RigView>(*rig);
        nla->strips_ = {
            {0, 36, 24}
        };
        s.rig_ = nla;
        view->Synchronize(s);
        shortcut('h');
        Check(latest.op_ == RigOp::MUTE_STRIP, "NLA mute");
        shortcut('s');
        shortcut('2');
        shortcut(13);
        Check(
            latest.op_ == RigOp::EDIT_STRIP && latest.pivot_ == 36 && latest.value_ == 48,
            "NLA time scaling");
        shortcut('g');
        shortcut('-');
        shortcut('4');
        shortcut(13);
        Check(latest.pivot_ == 32 && latest.value_ == 24, "NLA move");
        tap(at(51), 35);
        tap(at(51), 35);
        Check(latest.op_ == RigOp::OPEN_SOURCE && latest.pivot_ == 51, "Open source at click time");
        s.rig_.reset();
        view->Synchronize(s);
        Check(!view->sheet_ && layout().bottom() == 370, "restore scene timeline");
        std::cout << "Timeline, physics and project checks passed\n";
    }
};
}

int main(int argc, char** argv) {
    XOS::Sr3d::Detail::TimelineTest::Run(argc > 1 ? argv[1] : "");
}
