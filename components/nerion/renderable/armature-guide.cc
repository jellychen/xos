/**
 * @file armature-guide.cc
 * @brief Octahedra, roll axes, rotation arcs and IK targets in the shared editor pass.
 */
#include "armature-guide.h"
#include "guide-frame.h"
#include "../scene/geometry.h"
#include "../scene/material/basic.h"
#include <algorithm>
#include <array>
#include <cmath>

namespace XOS::Nerion {
namespace {
constexpr Color                blue{.11f, .49f, 1}, silver{.80f, .85f, .94f}, white{1, 1, 1};
constexpr Color                ice{.23f, .615f, 1};
constexpr Color                ink{.038f, .053f, .083f}, marine{.012f, .097f, .26f};
constexpr Color                target{.036f, .285f, .93f}, pole{.42f, .33f, .9f};
constexpr std::array<Color, 3> axes{
    {{1, .155f, .18f}, {.205f, .79f, .28f}, {.047f, .163f, 1}}
};

Color Tint(Color c, float f) {
    return {c.r_ * f, c.g_ * f, c.b_ * f, c.a_};
}

struct Lines {
    std::vector<LineSegment> lines;

    void Add(glm::vec2 a, glm::vec2 b, Color color) {
        if (glm::distance(a, b) > .01f) {
            lines.push_back({
                {a.x, a.y, 0},
                {b.x, b.y, 0},
                color, color
            });
        }
    }

    void Flush(const Detail::GuideFrame& f, float width, float opacity) {
        if (lines.empty()) {
            return;
        }
        LineMaterial style;
        style.antialias_     = true;
        style.depth_test_    = false;
        style.depth_write_   = false;
        style.fog_           = false;
        style.vertex_colors_ = true;
        style.color_         = white;
        style.width_         = width;
        f.Stroke(std::make_shared<Geometry>(std::move(lines)), f.Placement({0, 0}), style, opacity);
    }
};

using Profile = std::array<glm::vec2, 24>;

// Unit contours are shared by every instance, including antialiased borders.
Profile Contour(bool box, bool diamond = false) {
    Profile result;
    for (int i = 0; i < int(result.size()); ++i) {
        const float angle = 1.57079633f * (box ? i / 6 + (i % 6) / 5.f : i / 6.f);
        glm::vec2   p{std::cos(angle), std::sin(angle)};
        if (box) {
            const glm::vec2 corner{(i < 6 || i >= 18) ? 1.f : -1.f, i < 12 ? 1.f : -1.f};
            p = corner * .67f + p * .33f;
            if (diamond) {
                p = glm::vec2(p.x - p.y, p.x + p.y) * .70710678f;
            }
        }
        result[i] = p;
    }
    return result;
}

const Profile circle = Contour(false), square = Contour(true), diamond = Contour(true, true);

/** @brief Batch all facets or all handles into one unlit, depth-independent draw. */
struct Faces {
    std::vector<Vertex>   vertices;
    std::vector<uint32_t> indices;
    std::vector<Color>    colors;

    void ReserveCaps(size_t count) {
        const auto steps = count * circle.size();
        vertices.reserve(count + steps * 4);
        colors.reserve(count + steps * 4);
        indices.reserve(steps * 21);
    }

    uint32_t Point(glm::vec2 p, Color c) {
        vertices.push_back({
            .position_ = {p.x, p.y, 0},
              .normal_ = {  0,   0, 1}
        });
        colors.push_back(c);
        return uint32_t(vertices.size() - 1);
    }

    void Triangle(glm::vec2 a, glm::vec2 b, glm::vec2 tip, Color c) {
        indices.push_back(Point(a, c));
        indices.push_back(Point(b, c));
        indices.push_back(Point(tip, Tint(c, 1.12f)));
    }

    // One filled center, one thin rim and a coverage ramp. No intersecting line caps.
    void Badge(
        glm::vec2      p,
        float          r,
        const Profile& shape,
        Color          fill,
        Color          border,
        float          width = 1.15f) {
        const auto pivot = Point(p, fill);
        const auto count = uint32_t(shape.size());
        auto       band  = [&](float distance, Color c) {
            const auto base = uint32_t(vertices.size());
            for (uint32_t j = 0; j < count; ++j) {
                const auto a = Point(p + shape[j] * distance, c), b = base + (j + 1) % count;
                if (base == pivot + 1) {
                    indices.insert(indices.end(), {pivot, a, b});
                } else {
                    indices.insert(indices.end(), {a - count, a, b, b, b - count, a - count});
                }
            }
        };
        if (width > 0) {
            band(r - width - .32f, fill);
            band(r - width + .32f, border);
        }
        band(r - .37f, border);
        border.a_ = 0;
        band(r + .37f, border);
    }

    void Flush(const Detail::GuideFrame& f, float opacity) {
        if (vertices.empty()) {
            return;
        }
        auto mesh = std::make_shared<Geometry>(
            std::move(vertices),
            std::move(indices),
            std::vector<SkinVertex>{},
            std::vector<MorphTarget>{},
            std::vector<Geometry::SecondaryUv>{},
            std::move(colors));
        MeshBasicMaterial style;
        style.fog_                  = false;
        style.depth_test_           = false;
        style.depth_write_override_ = false;
        style.side_                 = MaterialSide::DOUBLE;
        style.force_single_pass_    = true;
        style.transparent_          = true;
        style.opacity_              = opacity;
        f.draws_.push_back(Detail::Draw{
            .geometry_  = mesh,
            .material_  = Detail::DrawMaterial{style},
            .transform_ = f.Placement({0, 0}),
            .model_     = Detail::Matrix{1}});
    }
};

struct Joint {
    glm::vec2 center{};
    float     radius   = 0;
    bool      selected = false, hovered = false;

    void Merge(glm::vec2 p, float r, bool active, bool hot) {
        center = p;
        radius = std::max(radius, r);
        selected |= active;
        hovered |= hot;
    }
};

// Adjacent faces share an outline only where their facing changes.
bool Octahedron(
    const Detail::CameraViewport& view,
    const glm::mat4&              world,
    const BoneControl&            bone,
    glm::vec2                     a,
    glm::vec2                     b,
    Color                         fill,
    Color                         stroke,
    Faces&                        surface,
    Lines&                        outline) {
    const auto               center = glm::mix(bone.head_, bone.tail_, .21f);
    const float              width  = glm::distance(bone.head_, bone.tail_) * .105f;
    std::array<glm::vec2, 4> rim;
    for (int n = 0; n < 4; ++n) {
        auto pt = BoneControl::Project(
            view, world, center + (n < 2 ? width : -width) * bone.basis_[n % 2 ? 2 : 0]);
        if (!pt) {
            return false;
        }
        rim[n] = *pt;
    }
    const float winding = glm::determinant(glm::mat3(world));
    auto        facet   = [&](glm::vec2 p, glm::vec2 q, glm::vec2 t, float light) {
        if (((q.x - p.x) * (t.y - p.y) - (q.y - p.y) * (t.x - p.x)) * winding >= 0) {
            return false;
        }
        surface.Triangle(p, q, t, Tint(fill, light));
        return true;
    };
    constexpr float     light[4]{.72f, .43f, .59f, .96f};
    std::array<bool, 4> head, tail;
    for (int n = 0; n < 4; ++n) {
        auto p = rim[n], q = rim[(n + 1) % 4];
        head[n] = facet(p, q, a, light[n] * .74f);
        tail[n] = facet(q, p, b, light[n]);
    }
    for (int n = 0; n < 4; ++n) {
        int prev = (n + 3) % 4;
        if (head[n] != tail[n]) {
            outline.Add(rim[n], rim[(n + 1) % 4], stroke);
        }
        if (head[n] != head[prev]) {
            outline.Add(rim[n], a, stroke);
        }
        if (tail[n] != tail[prev]) {
            outline.Add(rim[n], b, stroke);
        }
    }
    return true;
}

void Rotation(
    const BoneControl&            bone,
    glm::vec2                     center,
    const Detail::CameraViewport& view,
    const glm::mat4&              world,
    int                           active,
    int                           hover,
    Lines&                        arcs,
    Lines&                        focus) {
    glm::vec2 last = center + glm::vec2(BoneControl::kViewRadius, 0);
    for (int i = 1; i <= 80; ++i) {
        float angle = i * 6.2831853f / 80;
        auto next = center + BoneControl::kViewRadius * glm::vec2(std::cos(angle), std::sin(angle));
        (hover == 3 ? focus : arcs).Add(last, next, hover == 3 ? white : Tint(silver, .65f));
        last = next;
    }
    const auto rings = bone.Rings(view, world);
    for (int axis = 0; axis < 3; ++axis) {
        const auto& arc      = rings[axis];
        bool        selected = (hover >= 0 ? hover : active) == axis;
        Color       color    = Tint(axes[axis], hover == axis ? 1.35f : hover >= 0 ? .53f : 1.f);
        for (size_t n = 1; n < arc.points_.size(); ++n) {
            if (arc.Visible(n)) {
                (selected ? focus : arcs)
                    .Add(
                        center + glm::vec2(arc.points_[n - 1]),
                        center + glm::vec2(arc.points_[n]),
                        color);
            }
        }
    }
}
}

void ArmatureGuide::Record(const Detail::GuideFrame& frame, float opacity) const {
    Faces              surface, caps, handles;
    Lines              links, outline, sticks, cores, arcs, focus, rims, edges, highlights;
    std::vector<Joint> joints(2 * bones_.size());
    auto project = [&](glm::vec3 p) { return BoneControl::Project(frame.view_, world_, p); };

    if (seed_) {
        if (auto p = project(*seed_)) {
            caps.Badge(*p, 6.f, circle, white, ink);
            caps.Flush(frame, opacity);
        }
        return;
    }

    // Read-only references sit behind the opaque rig. Skip coincident joints at rest.
    if (motion_ && pose_) {
        constexpr Color past{.12f, .73f, .96f}, future{.99f, .39f, .23f};
        Lines           shadows, path, ghosts;
        Faces           marks;
        auto            onion = [&](auto& tips, Color color) {
            for (size_t i = 0; i < tips.size() && i < bones_.size(); ++i) {
                if (bones_[i].hidden_) {
                    continue;
                }
                const auto& tip = tips[i];
                auto        a = project(tip.head_), b = project(tip.tail_);
                auto currentA = project(bones_[i].head_), currentB = project(bones_[i].tail_);
                if (!a || !b || glm::distance(*a, *b) < 2.f ||
                    (currentA && currentB && glm::distance(*a, *currentA) < 3 &&
                     glm::distance(*b, *currentB) < 3)) {
                    continue;
                }
                if (!tip.active_ && !bones_[i].selected_) {
                    ghosts.Add(*a, *b, Tint(color, .77f));
                    continue;
                }
                auto middle = glm::mix(*a, *b, .23f);
                auto dir    = glm::normalize(*b - *a);
                auto offset =
                    glm::vec2(-dir.y, dir.x) * std::clamp(glm::length(*b - *a) * .061f, 2.f, 8.f);
                auto tint = tip.active_ ? color : Tint(color, .72f);
                ghosts.Add(*a, middle - offset, tint);
                ghosts.Add(*a, middle + offset, tint);
                ghosts.Add(middle - offset, *b, tint);
                ghosts.Add(middle + offset, *b, tint);
                marks.Badge(*b, 3.2f, circle, tint, ink, .8f);
            }
        };
        onion(motion_->past_, past);
        onion(motion_->future_, future);
        std::optional<glm::vec2> prior, dot;
        int                      previous = -2;
        for (auto& sample : motion_->path_) {
            auto point = project(sample.tip_);
            if (!point) {
                prior.reset();
                continue;
            }
            auto color = sample.time_ <= motion_->time_ ? past : future;
            if (prior && previous + 1 == sample.time_) {
                shadows.Add(*prior, *point, ink);
                path.Add(*prior, *point, color);
            }
            if (sample.key_ || !dot || glm::distance(*dot, *point) > 7.f) {
                if (sample.time_ != motion_->time_) {
                    marks.Badge(
                        *point,
                        sample.key_ ? 4.8f : 1.65f,
                        sample.key_ ? diamond : circle,
                        sample.key_ ? white : color,
                        sample.key_ ? ink : color,
                        sample.key_ ? 1.2f : 0.f);
                }
                dot = point;
            }
            prior    = point;
            previous = sample.time_;
        }
        ghosts.Flush(frame, 1.45f, opacity * .62f);
        shadows.Flush(frame, 3.3f, opacity * .54f);
        path.Flush(frame, 1.65f, opacity);
        marks.Flush(frame, opacity * .94f);
    }

    // Draw the active bone last. Connected children share their parent's tip slot.
    for (int pass = 0; pass <= int(bones_.size()); ++pass) {
        int i = pass == int(bones_.size()) ? active_ : pass;
        if (i < 0 || i >= int(bones_.size()) || pass == active_) {
            continue;
        }
        const auto& bone = bones_[i];
        if (bone.hidden_) {
            continue;
        }
        auto a = project(bone.head_), b = project(bone.tail_);
        if (!a || !b) {
            continue;
        }

        const bool active = i == active_;
        const bool selected =
            active ? (pose_ || painting_ || joint_ == BoneControl::SHAFT) : bone.selected_;
        const auto hot          = i == hover_.index_ ? hover_.part_ : BoneControl::NONE;
        const bool transforming = active && selected && pose_ && !painting_ && !bone.goal_;
        const auto color        = selected ? (active ? ice : Tint(blue, .64f)) : silver;
        const auto border       = selected ? marine : ink;
        const bool widget       = pose_ && bone.widget_ && !painting_;
        if (widget) {
            auto                           shape = bone.Widget(*a, *b);
            constexpr std::array<Color, 6> palette{
                {silver,
                 {.20f, .55f, 1.f},
                 {1.f, .34f, .25f},
                 {.20f, .88f, .56f},
                 {.99f, .73f, .19f},
                 {.75f, .48f, 1.f}}
            };
            const auto tint =
                hot != BoneControl::NONE ? white
                : active                 ? Color{.16f, .89f, 1.f}
                : selected               ? ice
                : bone.style_.tint_ > 0 && unsigned(bone.style_.tint_) < palette.size()
                    ? palette[bone.style_.tint_]
                : bone.side_ < 0 ? Color{.20f, .55f, 1.f}
                : bone.side_ > 0 ? Color{1.f, .34f, .25f}
                                 : silver;
            for (size_t k = 0; k < shape.rim_.size(); ++k) {
                auto p = shape.rim_[k], q = shape.rim_[(k + 1) % shape.rim_.size()];
                rims.Add(p, q, ink);
                (selected || hot != BoneControl::NONE ? highlights : edges).Add(p, q, tint);
            }
            if (active && unsigned(bone.target_) < bones_.size() && !bones_[bone.target_].hidden_) {
                if (auto p = project(bones_[bone.target_].head_)) {
                    links.Add(*a, *p, palette[3]);
                    caps.Badge(*p, 4.f, circle, palette[3], ink);
                }
            }
            if (selected || hot != BoneControl::NONE) {
                caps.Badge(*a, 4.2f, circle, tint, ink);
                if (!bone.configure_ && !bone.goal_ && active &&
                    bone.Resolve(tool_) != BoneControl::Tool::SCALE && !blend_) {
                    auto d = bone.ScaleHandles(frame.view_, world_)[1];
                    if (glm::length(d) > 1.f) {
                        bool hover = hot == BoneControl::SCALE_HANDLE;
                        handles.Badge(
                            *a + d, hover ? 7.f : 5.7f, square, hover ? white : axes[1], ink);
                    }
                }
            }
        } else {
            int head = 2 * i;
            if (unsigned(bone.parent_) < bones_.size()) {
                if (auto parent = project(bones_[bone.parent_].tail_)) {
                    if (glm::distance(*parent, *a) < .75f) {
                        head = 2 * bone.parent_ + 1;
                    } else {
                        links.Add(*parent, *a, silver);
                    }
                }
            }
            const float length = glm::distance(*a, *b);
            const auto  fill   = hot == BoneControl::SHAFT ? Tint(color, 1.22f) : color;
            const bool  stick =
                stick_ || painting_ || length < 15 ||
                !Octahedron(frame.view_, world_, bone, *a, *b, fill, border, surface, outline);
            if (stick && painting_ && (active || hot != BoneControl::NONE)) {
                // Keep the heat map legible under the selected shaft. The outline
                // stays visible against both saturated reds and dark blues.
                rims.Add(*a, *b, ink);
                highlights.Add(*a, *b, hot != BoneControl::NONE ? white : ice);
                if (length > 22.f) {
                    handles.Badge(
                        glm::mix(*a, *b, .32f),
                        4.f,
                        diamond,
                        hot != BoneControl::NONE ? white : ice,
                        ink);
                }
            } else if (stick) {
                sticks.Add(*a, *b, border);
                cores.Add(*a, *b, fill);
            }
            const float root = stick ? 3.4f : std::clamp(length * .056f, 4.f, 5.7f);
            const float tip  = stick ? 2.8f : std::max(3.2f, root * .69f);
            joints[head].Merge(
                *a,
                root,
                selected || (active && joint_ == BoneControl::HEAD),
                hot == BoneControl::HEAD);
            joints[2 * i + 1].Merge(
                *b,
                tip,
                selected || (active && joint_ == BoneControl::TAIL),
                hot == BoneControl::TAIL);
        }

        if (axes_ && !painting_) {
            auto mid = glm::mix(bone.head_, bone.tail_, .6f);
            if (auto pivot = project(mid)) {
                for (int n = 0; n < 3; ++n) {
                    if (auto end = project(
                            mid + bone.basis_[n] * glm::distance(bone.head_, bone.tail_) * .24f)) {
                        arcs.Add(*pivot, *end, axes[n]);
                        caps.Badge(*end, 2, circle, axes[n], axes[n], 0);
                    }
                }
            }
        }
        if (active && constraint_ >= 0 && constraint_ < 3) {
            const auto pivot  = bone.goal_                             ? *bone.goal_
                                : pose_ || joint_ == BoneControl::HEAD ? bone.head_
                                : joint_ == BoneControl::TAIL
                                    ? bone.tail_
                                    : glm::mix(bone.head_, bone.tail_, .5f);
            auto       dir    = local_ ? bone.basis_[constraint_]
                                       : glm::normalize(glm::inverse(glm::mat3(world_))[constraint_]);
            auto       origin = project(pivot);
            auto       along  = project(pivot + dir * glm::distance(bone.head_, bone.tail_));
            if (origin && along && glm::distance(*along, *origin) > 1.f) {
                auto d = glm::normalize(*along - *origin) *
                         std::hypot(frame.view_.size_.x_, frame.view_.size_.y_);
                links.Add(*origin - d, *origin + d, axes[constraint_]);
            }
        }
        if (!pose_ || painting_ || blend_ || bone.configure_) {
            continue;
        }
        const auto tool = bone.Resolve(tool_);
        if (transforming && tool == BoneControl::Tool::SCALE) {
            const auto offsets = bone.ScaleHandles(frame.view_, world_);
            for (int n : {0, 2, 1}) {
                auto d = offsets[n];
                if (glm::length(d) < 1.f) {
                    continue;
                }
                const bool hover = hot == BoneControl::SCALE_HANDLE && hover_.axis_ == n;
                const auto tint  = hover ? white : axes[n];
                const auto dir   = glm::normalize(d);
                const auto end   = *a + d;
                // A single square on the shared joint takes precedence over the round cap.
                if (n != 1 || glm::distance(end, *b) > 1.f) {
                    (hover ? focus : arcs).Add(*a + dir * 9.f, end - dir * 5.f, tint);
                }
                handles.Badge(
                    end,
                    (n == 1 ? 6.f : 5.f) + (hover ? 1.f : 0.f),
                    square,
                    tint,
                    hover ? marine : ink);
            }
        } else if (active && tool == BoneControl::Tool::MOVE) {
            BoneControl anchor;
            anchor.head_ = bone.goal_.value_or(bone.head_);
            auto center  = project(anchor.head_);
            auto arrows  = anchor.Arrows(frame.view_, world_);
            for (int n = 0; n < 3; ++n) {
                if (!center || !arrows[n].pixels_per_unit_) {
                    continue;
                }
                const auto dir   = arrows[n].direction_;
                bool       hover = hot == BoneControl::ARROW && hover_.axis_ == n;
                auto       color = hover ? white : axes[n];
                const auto tip   = *center + dir * BoneControl::kArrowLength;
                const auto base  = tip - dir * 11.f;
                const auto side  = glm::vec2(-dir.y, dir.x) * (hover ? 5.4f : 4.4f);
                (hover ? focus : arcs).Add(*center + dir * 10.f, base, color);
                caps.Triangle(base - side, base + side, tip, color);
            }
        } else if (transforming) {
            Rotation(
                bone,
                *a,
                frame.view_,
                world_,
                axis_,
                hot == BoneControl::RING        ? hover_.axis_
                : hot == BoneControl::VIEW_RING ? 3
                                                : -1,
                arcs,
                focus);
        }
        auto handle = [&](const std::optional<glm::vec3>& position,
                          glm::vec2                       anchor,
                          BoneControl::Part               part) {
            if (!position) {
                return;
            }
            if (auto point = project(*position)) {
                const bool  goal   = part == BoneControl::GOAL;
                const bool  hover  = hot == part;
                const float radius = (goal ? 8.f : 7.f) * (hover ? 1.16f : selected ? 1.f : .8f);
                if ((selected || hover) && glm::distance(*point, anchor) > radius) {
                    links.Add(anchor, *point, silver);
                }
                const auto face = Tint(goal ? target : pole, hover ? 1.45f : selected ? 1.f : .66f);
                handles.Badge(
                    *point,
                    radius,
                    goal ? square : diamond,
                    face,
                    selected || hover ? white : silver,
                    1.35f);
                if (goal) {
                    handles.Badge(*point, 2.f, circle, white, white, 0);
                }
            }
        };
        handle(bone.goal_, *b, BoneControl::GOAL);
        handle(bone.pole_, *a, BoneControl::POLE);
    }

    caps.ReserveCaps(
        std::count_if(joints.begin(), joints.end(), [](const Joint& j) { return j.radius > 0; }));
    for (const auto& joint : joints) {
        if (joint.radius > 0) {
            const auto color = joint.hovered ? white : joint.selected ? blue : silver;
            caps.Badge(
                joint.center,
                joint.radius + (joint.hovered ? 1.2f : 0.f),
                circle,
                color,
                joint.selected ? marine : ink);
        }
    }
    if (painting_ && cursor_ && radius_ > 0) {
        glm::vec2 prev = *cursor_ + glm::vec2(radius_, 0);
        for (int i = 1; i <= 64; ++i) {
            const float angle = i * 6.2831853f / 64.f;
            auto        next  = *cursor_ + radius_ * glm::vec2(std::cos(angle), std::sin(angle));
            sticks.Add(prev, next, ink);
            cores.Add(prev, next, white);
            prev = next;
        }
    }
    if (box_) {
        auto [a, b] = *box_;
        glm::vec2 x(a.x, b.y), y(b.x, a.y);
        arcs.Add(a, x, ice);
        arcs.Add(x, b, ice);
        arcs.Add(b, y, ice);
        arcs.Add(y, a, ice);
    }
    links.Flush(frame, 1.15f, opacity * .56f);
    surface.Flush(frame, opacity);
    outline.Flush(frame, 1.1f, opacity);
    sticks.Flush(frame, 3.1f, opacity * (painting_ ? .66f : 1.f));
    cores.Flush(frame, 1.55f, opacity);
    rims.Flush(frame, 3.9f, opacity * .70f);
    edges.Flush(frame, 1.55f, opacity * .92f);
    highlights.Flush(frame, 2.45f, opacity);
    arcs.Flush(frame, 1.75f, opacity);
    focus.Flush(frame, hover_.part_ == BoneControl::RING ? 3.f : 2.35f, opacity);
    caps.Flush(frame, opacity);
    handles.Flush(frame, opacity);
    if (blend_) {
        // Short, screen-space percentage ruler. Avoid covering the active joint.
        Lines bar, ticks, progress;
        Faces thumb;
        auto  mid  = glm::vec2(frame.view_.size_.x_ * .5f, frame.view_.size_.y_ - 32.f);
        float r    = std::min(124.f, frame.view_.size_.x_ * .27f);
        auto  left = mid - glm::vec2(r, 0), right = mid + glm::vec2(r, 0);
        auto  at = glm::mix(left, right, *blend_);
        bar.Add(left, right, ink);
        bar.Flush(frame, 10.f, opacity * .85f);
        for (int i = 0; i <= 10; ++i) {
            auto mark = glm::mix(left, right, i * .1f);
            auto h    = glm::vec2(0, i % 5 ? 2.f : 5.f);
            ticks.Add(mark - h, mark + h, silver);
        }
        progress.Add(left, at, ice);
        progress.Flush(frame, 4.f, opacity);
        ticks.Flush(frame, 1.1f, opacity * .9f);
        thumb.Badge(at, 7.f, circle, white, marine, 1.4f);
        thumb.Flush(frame, opacity);
    }
}
}
