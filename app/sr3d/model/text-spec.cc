/**
 * @file text-spec.cc
 * @brief Generate planar or solid text off the UI thread using the font pipeline.
 */
#include "text-spec.h"
#include "topology.h"
#include "components/font/pipeline.h"
#include "components/system-fonts/system-fonts.h"
#include <algorithm>
#include <glm/common.hpp>

namespace XOS::Sr3d::Detail {
namespace {
/** @brief Retain just the last face, outlines and triangulation on the serial text worker. */
struct TextBuilder {
    const SystemFonts::Font* active_ = nullptr;
    Font::Pipeline           pipeline_;

    bool Select(const SystemFonts::Font* face) {
        if (!face) {
            return false;
        }
        if (face == active_) {
            return true;
        }
        auto font = Font::Face::FromFile(face->path_, face->index_);
        if (!font) {
            return false;
        }
        pipeline_.SetFont(std::move(font));
        active_ = face;
        return true;
    }

    bool Resolve(TextSpec& spec) {
        if (!spec.face_.empty()) {
            return Select(SystemFonts::Find(spec.face_));
        }
        for (auto name :
             {"PingFang SC",
              "Microsoft YaHei",
              "Noto Sans CJK SC",
              "Arial",
              "DejaVu Sans",
              "Liberation Sans"}) {
            if (Select(SystemFonts::Find(name))) {
                break;
            }
        }
        if (!active_) {
            for (const auto& face : SystemFonts::List()) {
                if (face.family_.starts_with(".") || !Select(&face)) {
                    continue;
                }
                if (pipeline_.SetText(spec.content_).GetMesh()) {
                    break;
                }
            }
        }
        if (!active_) {
            return false;
        }
        spec.face_ =
            active_->postscript_name_.empty() ? active_->full_name_ : active_->postscript_name_;
        return !spec.face_.empty();
    }
};
}

std::shared_ptr<const MeshVersion> MakeTextMesh(TextSpec spec) {
    try {
        thread_local TextBuilder builder;
        if (!spec.Valid() || !builder.Resolve(spec)) {
            return {};
        }
        auto& pipeline = builder.pipeline_;
        pipeline.SetText(spec.content_)
            .SetSize(spec.size_)
            .SetTolerance(spec.tolerance_)
            .SetMaxCurveSegments(spec.segments_)
            .SetExtrusion(spec.extrude_, spec.depth_)
            .SetBevel(static_cast<Font::Bevel>(spec.rim_), spec.radius_, spec.rounds_);
        auto mesh = pipeline.GetMesh();
        if (!mesh || mesh->positions_.empty() || mesh->triangles_.empty()) {
            return {};
        }
        auto cage = std::make_shared<Cage>();
        auto low = mesh->positions_.front(), high = low;
        for (const auto& p : mesh->positions_) {
            for (int axis = 0; axis < 3; ++axis) {
                low[axis]  = std::min(low[axis], p[axis]);
                high[axis] = std::max(high[axis], p[axis]);
            }
        }
        cage->points_.reserve(mesh->positions_.size());
        for (const auto& p : mesh->positions_) {
            cage->points_.emplace_back(
                p[0] - (low[0] + high[0]) * .5,
                p[1] - (low[1] + high[1]) * .5,
                p[2] - (low[2] + high[2]) * .5);
        }
        cage->corners_.reserve(mesh->triangles_.size() * 3);
        cage->offsets_.reserve(mesh->triangles_.size() + 1);
        for (const auto& t : mesh->triangles_) {
            cage->corners_.insert(cage->corners_.end(), t.begin(), t.end());
            cage->offsets_.push_back(cage->corners_.size());
        }
        auto evaluated = EvaluateMesh(cage, {.smooth_ = false});
        if (!evaluated) {
            return {};
        }
        auto version   = std::make_shared<MeshVersion>(*evaluated);
        version->text_ = std::make_shared<TextSpec>(std::move(spec));
        return version;
    } catch (const std::exception&) {
        return {};
    }
}
}
