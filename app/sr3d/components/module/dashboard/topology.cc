/**
 * @file topology.cc
 * @brief Keep the editable control polygons independent of the display surface.
 */
#include "renderer.h"
#include "face-tint.h"
#include "app/sr3d/event/cut-feedback.h"
#include "app/sr3d/model/rig-view.h"
#include "shaded-surface.h"
#include "view-fit.h"
#include "xray-style.h"
#include "app/sr3d/model/pick-mesh.h"
#include "app/sr3d/model/sculpt-tiles.h"
#include "app/sr3d/model/topology.h"
#include "components/nerion/renderable/line-2.h"
#include "components/nerion/renderable/line.h"
#include "components/nerion/renderable/points.h"
#include "components/nerion/scene/group.h"
#include "components/nerion/scene/mesh.h"
#include "components/nerion/scene/material/inspect.h"
#include "components/nerion/scene/material/basic.h"
#include "components/nerion/scene/object-transform.h"
#include <algorithm>
#include <cmath>
#include <glm/gtc/type_ptr.hpp>

namespace XOS::Sr3d::Detail {
namespace {

/**
 * @brief Flatten a retained mesh hierarchy once, in the object's own basis.
 * @param node Root of one branch.
 * @param parent Transform from branch parent to editable local space.
 * @param cage Polygon accumulator.
 * @param shading Original geometry lookup during a display-only shading override.
 */
void Collect(const Nerion::Object3D& node, glm::mat4 parent, Cage& cage, const ShadedSurface* shading) {
    const auto matrix = parent * Nerion::Detail::LocalTransform(node);
    if (const auto* mesh = dynamic_cast<const Nerion::Mesh*>(&node)) {
        const auto* original = shading ? shading->Source(*mesh) : mesh->GetGeometry().get();
        if (!original) {
            return;
        }
        const auto& geometry = *original;
        const auto  base     = cage.points_.size();
        const auto  vertices = geometry.Vertices();
        cage.points_.reserve(base + vertices.size());
        for (const auto& vertex : vertices) {
            const auto p = vertex.position_;
            cage.points_.emplace_back(matrix * glm::vec4{p.x_, p.y_, p.z_, 1});
        }
        const auto indices = geometry.Indices();
        const auto count   = indices.empty() ? vertices.size() : indices.size();
        for (std::size_t i = 0; i + 2 < count; i += 3) {
            for (int j = 0; j < 3; ++j) {
                cage.corners_.push_back(base + (indices.empty() ? i + j : indices[i + j]));
            }
            cage.offsets_.push_back(cage.corners_.size());
        }
    }
    for (const auto& child : node.Children()) {
        Collect(*child, matrix, cage, shading);
    }
}

/**
 * @brief Match the transform remainder used by the document's mesh child.
 * @param node New geometry or overlay.
 * @param matrix Residual shear.
 */
void SetRemainder(Nerion::Object3D& node, const glm::mat4& matrix) {
    std::array<float, 16> values{};
    std::copy_n(glm::value_ptr(matrix), 16, values.begin());
    node.matrix_ = values;
}

constexpr Nerion::Color kGold{1, .64f, .04f, 1};
constexpr Nerion::Color kGrey{.30f, .30f, .30f, 1};
constexpr Nerion::Color kWhite{1, 1, 1, 1};

/**
 * @brief Share one stroke buffer for both depth comparisons.
 * @param group Parent in editable local space.
 * @param geometry Retained line instances.
 * @param width Stroke width in points.
 * @param order First pass draw order.
 * @param accent Draw a grey hidden pass followed by the visible gold pass.
 * @param through Display the ordinary white cage through the surface.
 * @return Weak link to the visible stroke node.
 */
std::weak_ptr<Nerion::Line2> DrawStrokes(
    Nerion::Group&                                 group,
    const std::shared_ptr<const Nerion::Geometry>& geometry,
    float                                          width,
    int                                            order,
    bool                                           accent,
    bool                                           through = false) {
    Nerion::LineMaterial stroke;
    stroke.width_                 = width;
    stroke.antialias_             = true;
    stroke.compact_               = true;
    stroke.fog_                   = false;
    stroke.transparent_           = true;
    stroke.depth_write_           = false;
    stroke.depth_test_            = accent || !through;
    stroke.polygon_offset_        = true;
    stroke.polygon_offset_factor_ = -1;
    stroke.polygon_offset_units_  = -2;
    if (accent) {
        stroke.color_           = kGrey;
        stroke.depth_func_      = Nerion::DepthFunction::GREATER;
        const auto hidden       = group.CreateChild<Nerion::Line2>(geometry, stroke);
        hidden->frustum_culled_ = false;
        hidden->render_order_   = order++;
    }
    stroke.color_      = accent ? kGold : kWhite;
    stroke.opacity_    = accent ? 1.f : through ? .36f : .62f;
    stroke.depth_func_ = Nerion::DepthFunction::LESS_EQUAL;
    auto line          = group.CreateChild<Nerion::Line2>(geometry, stroke);
    // Keep each pass in one contiguous instance range, including during camera motion.
    line->frustum_culled_ = false;
    line->render_order_   = order;
    return line;
}

/**
 * @brief Share a single indexed position stream for dense, unselected cage edges.
 * @param cage Immutable control vertices.
 * @param edges Undirected edge keys, ordered by their first vertex for GPU cache locality.
 * @return One line-list geometry without expanded stroke attributes or duplicated endpoints.
 */
[[nodiscard]] std::shared_ptr<const Nerion::Geometry> IndexedCage(
    const Cage&    cage,
    const PartIds& edges) {
    std::vector<Nerion::Vertex> vertices(cage.points_.size());
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        const auto& point     = cage.points_[i];
        vertices[i].position_ = {point.x, point.y, point.z};
    }
    std::vector<std::uint32_t> indices;
    indices.reserve(2 * edges.size());
    for (const auto edge : edges) {
        indices.push_back(static_cast<std::uint32_t>(edge >> 32));
        indices.push_back(static_cast<std::uint32_t>(edge));
    }
    return std::make_shared<Nerion::Geometry>(
        Nerion::PrimitiveTopology::LINE_SEGMENTS, std::move(vertices), std::move(indices));
}

/**
 * @brief Draw every dense base edge as a native line, keeping accent widths independent.
 * @param group Parent sharing the same model transform as the triangles.
 * @param geometry Retained indexed cage.
 * @param through Bypass depth testing for through selection.
 * @return Non-owning opacity control for the base layer.
 */
std::weak_ptr<Nerion::Object3D> DrawIndexedCage(
    Nerion::Group&                                 group,
    const std::shared_ptr<const Nerion::Geometry>& geometry,
    bool                                           through) {
    Nerion::LineBasicMaterial style;
    style.color_                 = kWhite;
    style.fog_                   = false;
    style.depth_test_            = !through;
    style.depth_write_override_  = false;
    style.transparent_           = true;
    style.opacity_               = through ? .36f : .62f;
    style.polygon_offset_        = true;
    style.polygon_offset_factor_ = -1;
    style.polygon_offset_units_  = -2;
    auto line                    = group.CreateChild<Nerion::Line>(geometry, style);
    line->frustum_culled_        = false;
    line->render_order_          = 2;
    return line;
}

/**
 * @brief Draw the immutable white cage and sparse selected geometry independently.
 * @param group Transformed parent for this frame.
 * @param mesh Active indexed control mesh.
 * @param input Selection and visibility policy.
 * @param buffers Reusable geometry for this mesh only.
 */
void DrawParts(
    Nerion::Group&           group,
    PickMesh&                mesh,
    const ObjectInteraction& input,
    WireBuffers&             buffers) {
    const auto& cage  = mesh.Source();
    const auto  point = [&](std::uint32_t id) {
        const auto& p = cage.points_[id];
        return Nerion::Vec3{p.x, p.y, p.z};
    };
    const auto segment = [&](std::uint64_t id) {
        return Nerion::LineSegment{point(id >> 32), point(static_cast<std::uint32_t>(id))};
    };
    PartIds highlighted;
    PartIds boundary;
    if (input.domain_ == 2) {
        for (auto id : input.parts_) {
            if (id >= cage.offsets_.size() - 1) {
                continue;
            }
            highlighted.push_back(id);
            const auto face = cage.Face(id);
            for (std::size_t j = 0; j < face.size(); ++j) {
                boundary.push_back(EdgeId(face[j], face[(j + 1) % face.size()]));
            }
        }
        std::sort(boundary.begin(), boundary.end());
        boundary.erase(std::unique(boundary.begin(), boundary.end()), boundary.end());
    }
    const auto& accents = input.domain_ == 1 ? input.parts_ : boundary;
    /*
     * Selection never changes the base buffers. A click on a dense mesh should
     * allocate only the selected patch, even when the display surface is subdivided.
     */
    if (input.show_cage_ && !buffers.lines_) {
        const auto& edges = mesh.Edges();
        // Limit the expanded base stream to 48 MiB. Large cages keep every edge,
        // but share endpoint positions and use the device's one-pixel line rasterizer.
        constexpr std::size_t kStrokeLimit = (48u << 20) / sizeof(Nerion::LineSegment);
        if (edges.size() > kStrokeLimit) {
            buffers.lines_ = IndexedCage(cage, edges);
        } else if (!edges.empty()) {
            std::vector<Nerion::LineSegment> lines;
            lines.reserve(edges.size());
            for (const auto edge : edges) {
                lines.push_back(segment(edge));
            }
            buffers.lines_ = std::make_shared<Nerion::Geometry>(std::move(lines));
        }
    }
    if (!highlighted.empty()) {
        if (const auto patch = HighlightFaces(cage, highlighted)) {
            const auto tint = FaceTint(input.pick_through_);
            group.CreateChild<Nerion::Mesh>(patch, Nerion::MeshMaterial(tint))->render_order_ = 1;
        }
    }
    constexpr float width = .68f;
    if (input.show_cage_ && buffers.lines_) {
        if (buffers.lines_->IsLine()) {
            buffers.strokes_ = DrawIndexedCage(group, buffers.lines_, input.pick_through_);
        } else {
            buffers.strokes_ =
                DrawStrokes(group, buffers.lines_, width, 2, false, input.pick_through_);
        }
    }
    if (!accents.empty()) {
        std::vector<Nerion::LineSegment> lines;
        lines.reserve(accents.size());
        for (const auto edge : accents) {
            if ((edge >> 32) < cage.points_.size() &&
                static_cast<std::uint32_t>(edge) < cage.points_.size()) {
                lines.push_back(segment(edge));
            }
        }
        if (!lines.empty()) {
            const float accentWidth = input.domain_ == 1 ? width * 1.4f : width;
            DrawStrokes(
                group, std::make_shared<Nerion::Geometry>(std::move(lines)), accentWidth, 4, true);
        }
    }
}
}

/**
 * @brief Attenuate unselected geometry only when many samples cover the same pixels.
 * @param scale Logical points per world unit. No topology or GPU buffers are rebuilt.
 */
void WireBuffers::SetScale(float scale) const {
    const float weight = WireVisibility(spacing_ * scale);
    if (const auto lines = strokes_.lock()) {
        lines->SetOpacity(weight);
    }
    if (const auto dots = markers_.lock()) {
        dots->material_.opacity_ = weight * (.5f + .5f * weight);
        if (lines_ && lines_->IsLine()) {
            // At overview scale a native pixel per point avoids repeated coverage of the
            // same sample. Grow back to full-size disks as the cage opens up. This changes
            // two uniforms, never the point stream or the full-size selection overlay.
            const float fullSize  = face_centers_ ? 2.5f : 2.75f;
            const float diameter  = std::clamp(spacing_ * scale, .5f, fullSize);
            dots->material_.size_ = diameter;
            dots->material_.opacity_ *= std::min(4.f, fullSize / diameter);
        }
    }
}

/**
 * @brief Recover the original polygon rings once, even after previewing subdivision.
 * @param index Stable document row.
 * @return Immutable editing source.
 */
std::shared_ptr<const Cage> DashboardRenderer::CageFor(int index) {
    if (index < 0 || index >= static_cast<int>(entries_.size())) {
        return {};
    }
    auto& entry = entries_[index];
    if (entry.version_) {
        if (!entry.resolved_) {
            entry.resolved_ = ResolveCage(*entry.version_);
        }
        return entry.resolved_;
    }
    if (!entry.cage_) {
        auto cage = std::make_shared<Cage>();
        Collect(*entry.root_->Children().front(), glm::inverse(entry.residual_), *cage, entry.shading_.get());
        if (entry.source_) {
            ReadPolygons(*cage, *entry.source_);
        }
        if (cage->corners_.empty()) {
            return {};
        }
        entry.cage_ = std::move(cage);
    }
    return entry.cage_;
}

/**
 * @brief Swap complete display meshes and restore the original hierarchy on undo.
 * @param input New interaction and document snapshot.
 * @return Whether bounds or transformer bindings need refresh.
 */
bool DashboardRenderer::UpdateTopology(const ObjectInteraction& input) {
    if (wire_) {
        wire_->Remove();
        wire_.reset();
    }
    if (!input.edit_ || !input.show_cage_) {
        wire_buffers_ = {};
    }
    bool changed = false;
    for (std::size_t i = 0; i < std::min(entries_.size(), input.objects_.size()); ++i) {
        auto&       entry   = entries_[i];
        const auto& next    = input.objects_[i].version_;
        const auto  editing = [i](const ObjectInteraction& view) {
            return view.edit_ && view.active_ == static_cast<int>(i);
        };
        const bool restyle = next && next->level_ > 0 && editing(input) != editing(input_);
        if (!input.render_ || next != entry.version_ || restyle) {
            entry.finish_.reset();
        }
        if (next == entry.version_ && !restyle) {
            continue;
        }
        picker_.Dirty(i);
        changed          = true;
        entry.shading_.reset();
        const auto child = entry.root_->Children().front();
        if (!entry.version_) {
            entry.original_       = child;
            entry.initial_size_   = entry.extents_;
            entry.initial_center_ = entry.center_;
        }
        entry.xray_.reset();
        // Changing the mirror axis or subdivision surface leaves source picking intact.
        const bool sameCage = next && entry.version_ && !next->tiles_ && !entry.version_->tiles_ &&
                              next->cage_ && next->cage_ == entry.version_->cage_;
        if (!sameCage) {
            entry.picks_.reset();
            entry.resolved_.reset();
        }
        if (next && next->tiles_ && entry.version_ && entry.version_->tiles_ &&
            next->tiles_->layout_ == entry.version_->tiles_->layout_) {
            const auto& previous = entry.version_->tiles_->pieces_;
            const auto& pieces   = next->tiles_->pieces_;
            size_t      cursor   = 0;
            for (size_t p = 0; p < pieces.size(); ++p) {
                if (!pieces[p]) {
                    continue;
                }
                if (previous[p] != pieces[p]) {
                    auto patch = std::static_pointer_cast<Nerion::Mesh>(child->Children()[cursor]);
                    patch->SetGeometry(pieces[p]);
                }
                ++cursor;
            }
            entry.version_ = next;
            entry.extents_ = next->size_;
            entry.center_  = next->center_;
            continue;
        }
        child->Remove();
        if (next) {
            Nerion::MeshInspectMaterial clay;
            // Smooth and flat buffers share the same shader, with zero normals for face shading.
            clay.flat_shaded_ = false;
            clay.color_ = editing(input) && next->level_ > 0 ? Nerion::Color{.035f, .24f, .94f, 1}
                                                             : Nerion::Color{.78f, .84f, .94f, 1};
            clay.roughness_ = .38f;
            clay.metalness_ = .08f;
            if (next->tiles_) {
                auto group = entry.root_->CreateChild<Nerion::Group>();
                SetRemainder(*group, entry.residual_);
                for (const auto& piece : next->tiles_->pieces_) {
                    if (piece) {
                        static_cast<void>(
                            group->CreateChild<Nerion::Mesh>(piece, Nerion::MeshMaterial(clay)));
                    }
                }
            } else if (next->display_->IsLine()) {
                auto line = entry.root_->CreateChild<Nerion::Line>(next->display_);
                SetRemainder(*line, entry.residual_);
            } else {
                const auto mesh = entry.root_->CreateChild<Nerion::Mesh>(
                    next->display_, input.rig_ && input.rig_->Painting() && i == size_t(input.active_)
                        ? Nerion::MeshMaterial(Nerion::MeshBasicMaterial{})
                        : Nerion::MeshMaterial(clay));
                SetRemainder(*mesh, entry.residual_);
            }
            entry.extents_ = next->size_;
            entry.center_  = next->center_;
        } else {
            entry.root_->Add(std::move(entry.original_));
            entry.extents_ = entry.initial_size_;
            entry.center_  = entry.initial_center_;
        }
        entry.version_ = next;
    }
    for (auto& entry : entries_) {
        // Subdivision already has its own blue Inspect preview. Do not flatten it.
        const bool inspect = input.edit_ && !input.rig_ && !input.surface_ &&
                             input.active_ >= 0 && size_t(input.active_) < entries_.size() &&
                             &entry == &entries_[input.active_] &&
                             (!entry.version_ || entry.version_->level_ == 0);
        const bool through = input.edit_ && input.pick_through_;
        if (entry.xray_ && !entry.xray_->Matches(inspect, through)) {
            entry.xray_.reset();
        }
        if ((inspect || through) && !entry.xray_ && !entry.root_->Children().empty()) {
            entry.xray_ = std::make_shared<XrayStyle>(
                entry.root_->Children().front(), inspect, through);
        }
        if (!input.edit_ && !input.surface_) {
            entry.picks_.reset();
        }
    }
    if (input.edit_ &&
        (input.show_cage_ || !input.parts_.empty() || input.handle_tool_ == MeshHandle::LOOP_CUT)) {
        if (const auto mesh = IndexFor(input.active_)) {
            auto& entry = entries_[input.active_];
            auto  group = entry.root_->CreateChild<Nerion::Group>();
            SetRemainder(*group, entry.residual_);
            if (input.show_cage_ && entry.version_ && entry.version_->control_) {
                Nerion::MeshBasicMaterial veil;
                veil.color_                = {.70f, .81f, .94f, 1};
                veil.opacity_              = .11f;
                veil.transparent_          = true;
                veil.depth_write_override_ = false;
                veil.depth_test_           = true;
                // Keep coplanar cage panels in front of the smoothed surface.
                veil.polygon_offset_        = true;
                veil.polygon_offset_factor_ = -1;
                veil.polygon_offset_units_  = -4;
                static_cast<void>(group->CreateChild<Nerion::Mesh>(
                    entry.version_->control_, Nerion::MeshMaterial(veil)));
            }
            if (wire_buffers_.source_.lock() != mesh) {
                wire_buffers_         = {};
                wire_buffers_.source_ = mesh;
            }
            DrawParts(*group, *mesh, input, wire_buffers_);
            wire_ = std::move(group);
            RefreshMarkers(input);
            if (wire_buffers_.lines_) {
                /*
                 * Keep stroke width fixed while adjusting the opacity to the projected density.
                 */
                const auto& s = entry.root_->scale_;
                const auto& d = entry.extents_;
                const float span =
                    std::max({std::abs(d[0] * s.x_), std::abs(d[1] * s.y_), std::abs(d[2] * s.z_)});
                const auto& lines = *wire_buffers_.lines_;
                const auto  count =
                    lines.IsLine() ? lines.Indices().size() / 2 : lines.WideLineSegments().size();
                wire_buffers_.spacing_ = span / std::sqrt(static_cast<float>(count));
                wire_buffers_.SetScale(wire_scale_);
            }
        }
    }
    return changed;
}

/** @brief Place the cut on the original cage in the same basis as the wire overlay. */
void DashboardRenderer::DrawLoop(std::vector<Nerion::LineSegment> segments) {
    const int count = segments.empty() || input_.handle_tool_ == MeshHandle::KNIFE
                          ? 0 : input_.segments_;
    if (count != visible_cuts_) {
        visible_cuts_ = count;
        if (const auto bus = events_.lock()) {
            bus->Publish(CutFeedback{count});
        }
    }
    if (preview_lines_) {
        preview_lines_->Remove();
        preview_lines_.reset();
        Invalidate();
    }
    if (segments.empty()) {
        return;
    }
    const auto& entry = entries_[input_.active_];
    auto        group = entry.root_->CreateChild<Nerion::Group>();
    SetRemainder(*group, entry.residual_);
    DrawStrokes(*group, std::make_shared<Nerion::Geometry>(std::move(segments)), 1.45f, 10, true);
    preview_lines_ = std::move(group);
    Invalidate();
}
}
