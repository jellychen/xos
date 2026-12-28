/**
 * @file project-part.cc
 * @brief Versioned, bounded project storage with explicit channel streams.
 */
#include "project-part.h"
#include "surface/model.h"
#include "file-write.h"
#include "text-spec.h"
#include "components/nerion/scene/texture.h"
#include "panorama.h"
#include "topology.h"
#include "sculpt.h"
#include "sculpt-levels.h"
#include "sculpt-tiles.h"
#include "surface/mesh.h"
#include <algorithm>
#include <bit>
#include <cmath>
#include <fstream>
#include <glm/gtc/type_ptr.hpp>
#include <glm/matrix.hpp>
#include <stdexcept>
#include <unordered_map>

namespace XOS::Sr3d::Detail {
namespace {
static_assert(
    std::endian::native == std::endian::little && sizeof(float) == 4 && sizeof(glm::vec3) == 12);
constexpr uint32_t kMagic   = 0x44335253;
constexpr uint32_t kCameraVersion = 13;
constexpr uint32_t kAnimationVersion = 14;
constexpr uint32_t kCurveVersion = 15;
constexpr uint32_t kShadingVersion = 16;
constexpr uint32_t kRigVersion = 17;
constexpr uint32_t kRigFlag = 1u << 9;
constexpr uint32_t kSurfaceVersion = 18;
constexpr uint32_t kSurfaceFlag = 1u << 10;
constexpr uint32_t kSketchVersion = 19;
constexpr uint32_t kBlendVersion = 20;
constexpr uint32_t kDrawingVersion = 21;
constexpr uint32_t kWorkplaneVersion = 22;
constexpr uint32_t kBridgeVersion = 23;
constexpr uint32_t kSplineVersion = 24;
constexpr uint32_t kPoleVersion = 25;
constexpr uint32_t kStrokeVersion = 26;
constexpr uint32_t kExtrusionVersion = 27;
constexpr uint32_t kRegionMapVersion = 28;
constexpr uint32_t kSpatialStrokeVersion = 29;
constexpr uint32_t kBooleanVersion = 30;
constexpr uint32_t kCircularVersion = 31;
constexpr uint32_t kPickedCutVersion = 32;
constexpr uint32_t kFaceExtrudeVersion = 33;
constexpr uint32_t kConicVersion = 34;
constexpr uint32_t kExtrudeAxisVersion = 35;
constexpr uint32_t kExtrudeDraftVersion = 36;
constexpr uint32_t kExtrudeWallVersion = 37;
constexpr uint32_t kCurveOutputVersion = 38;
constexpr uint32_t kRefineVersion = 39;
constexpr uint32_t kChainVersion = 40;
constexpr uint32_t kOffsetVersion = 41;
constexpr uint32_t kRebuildVersion = 42;
constexpr uint32_t kVersion = kRebuildVersion;
constexpr uint32_t kEmissionVersion = 11;
constexpr size_t kLegacyChannels = size_t(Channel::EMISSION);
static_assert(kLegacyChannels == 25);
constexpr uint32_t kTextFlag = 1u << 8;
constexpr uint32_t kProjectObjectLimit = 100000;
constexpr uint32_t kReferenceFlag = 1u << 7;

/** @brief Write only fixed-width values or contiguous scalar arrays. */
template <class T>
void Put(std::ostream& out, const T& value) {
    static_assert(std::is_trivially_copyable_v<T>);
    out.write(reinterpret_cast<const char*>(&value), sizeof(T));
}

template <class T>
T Get(std::istream& in) {
    T value{};
    in.read(reinterpret_cast<char*>(&value), sizeof(T));
    return value;
}

void Require(bool ok) {
    if (!ok) {
        throw std::runtime_error("Invalid Sr3D document");
    }
}

/** @brief Check the same quantized ranges used by the inspector. */
void ValidateFinish(const Finish& f) {
    Require(f.preset_ >= 0 && f.preset_ < 4);
    for (size_t i = 0; i < f.values_.size(); ++i) {
        const auto limits = Range(static_cast<Channel>(i));
        Require(f.values_[i] >= limits.low_ && f.values_[i] <= limits.high_);
    }
}

/** @brief Inactive material choices retain their emission parameters as well. */
bool HasEmissionData(const ProjectPart& part) {
    return std::ranges::any_of(part.finishes_.choices_, [](const auto& choice) {
        return choice && (choice->Get(Channel::EMISSION) != 0xffffff ||
                          choice->Get(Channel::EMISSION_POWER) != 0 ||
                          choice->maps_[int(Channel::EMISSION)].kind_ ||
                          choice->maps_[int(Channel::EMISSION_POWER)].kind_);
    });
}

/** @brief Keep the original channel layout unless the new channels contain authored data. */
void WriteFinishes(std::ostream& out, const Project& project, uint32_t version) {
    std::unordered_map<const FinishImage*, uint32_t> ids;
    for (const auto& part : project) {
        const auto& book = part.finishes_;
        Require(unsigned(book.active_) < book.choices_.size());
        Put(out, uint8_t(book.active_));
        for (size_t i = 0; i < book.choices_.size(); ++i) {
            const auto& choice = book.choices_[i];
            Put(out, uint8_t(bool(choice)));
            if (!choice) {
                continue;
            }
            Require(unsigned(choice->kind_) == i);
            ValidateFinish(*choice);
            Put(out, uint8_t(choice->preset_));
            const size_t channels = version >= kEmissionVersion ? choice->values_.size() : kLegacyChannels;
            out.write(reinterpret_cast<const char*>(choice->values_.data()),channels * sizeof(int32_t));
            for (size_t key = 0; key < channels; ++key) {
                const auto& map = choice->maps_[key];
                Require(map.kind_ <= 4 && (map.kind_ == 4) == bool(map.image_));
                Put(out, map.kind_);
                if (!map.image_) {
                    continue;
                }
                const auto [it, added] = ids.try_emplace(map.image_.get(), uint32_t(ids.size()));
                Put(out, it->second);
                if (!added) {
                    continue;
                }
                const auto& image = *map.image_;
                Require(
                    image.width_ > 0 && image.height_ > 0 && image.width_ <= 4096 &&
                    image.height_ <= 4096);
                Require(image.rgba_.size() == size_t(image.width_ * image.height_ * 4));
                Put(out, uint16_t(image.width_));
                Put(out, uint16_t(image.height_));
                out.write(reinterpret_cast<const char*>(image.rgba_.data()), image.rgba_.size());
            }
        }
    }
}

/** @brief Validate dimensions, remaining bytes and references before allocating image storage. */
void ReadFinishes(std::istream& in, Project& parts, uint64_t bytes, uint32_t version) {
    std::vector<std::shared_ptr<const FinishImage>> images;
    for (auto& part : parts) {
        auto&      book   = part.finishes_;
        const auto active = Get<uint8_t>(in);
        Require(active < book.choices_.size());
        for (size_t i = 0; i < book.choices_.size(); ++i) {
            const auto present = Get<uint8_t>(in);
            Require(present <= 1);
            if (!present) {
                continue;
            }
            Finish f{static_cast<FinishKind>(i), Get<uint8_t>(in)};
            const size_t channels = version >= kEmissionVersion ? f.values_.size() : kLegacyChannels;
            f.Set(Channel::EMISSION, 0xffffff);
            in.read(reinterpret_cast<char*>(f.values_.data()), channels * sizeof(int32_t));
            ValidateFinish(f);
            for (size_t key = 0; key < channels; ++key) {
                auto& map = f.maps_[key];
                map.kind_ = Get<uint8_t>(in);
                Require(map.kind_ <= 4);
                if (map.kind_ != 4) {
                    continue;
                }
                const auto index = Get<uint32_t>(in);
                Require(index <= images.size());
                if (index == images.size()) {
                    const auto w = Get<uint16_t>(in), h = Get<uint16_t>(in);
                    Require(w > 0 && h > 0 && w <= 4096 && h <= 4096);
                    const auto length = size_t(4 * w * h);
                    Require(uint64_t(in.tellg()) + length <= bytes);
                    auto image     = std::make_shared<FinishImage>();
                    image->width_  = w;
                    image->height_ = h;
                    image->rgba_.resize(length);
                    in.read(reinterpret_cast<char*>(image->rgba_.data()), length);
                    images.push_back(std::move(image));
                }
                map.image_ = images[index];
            }
            book.Store(std::move(f));
        }
        Require(active == unsigned(FinishKind::METAL) || book.choices_[active]);
        book.active_ = static_cast<FinishKind>(active);
    }
}

/** @brief Reject malformed parameters before using them in the GPU scene or inspector. */
void ValidateLighting(const Lighting& rig) {
    Require(rig.rotation_ >= 0 && rig.rotation_ <= 360);
    Require(rig.lamps_.size() <= Lighting::kLimit && rig.environment_ >= 0 &&
            rig.environment_ <= 2 && rig.ibl_energy_ >= 0 && rig.ibl_energy_ <= 300 &&
            rig.ibl_color_ >= 0 && rig.ibl_color_ <= 0xffffff &&
            rig.ambient_ >= 0 && rig.ambient_ <= 0xffffff && rig.energy_ >= 0 && rig.energy_ <= 300);
    for (const auto& lamp : rig.lamps_) {
        Require(
            lamp.kind_ >= Lamp::POINT && lamp.kind_ <= Lamp::AREA && lamp.width_ > 0 &&
            lamp.width_ <= 5000 && lamp.height_ > 0 && lamp.height_ <= 5000 && lamp.color_ >= 0 &&
            lamp.color_ <= 0xffffff && lamp.energy_ >= 0 && lamp.energy_ <= 500 &&
            lamp.azimuth_ >= -180 && lamp.azimuth_ <= 180 && lamp.elevation_ >= -90 &&
            lamp.elevation_ <= 90 && lamp.angle_ > 0 && lamp.angle_ <= 85 &&
            lamp.distance_ >= .01f && lamp.distance_ <= 1.e8f &&
            (lamp.reference_ == 0 || (lamp.reference_ >= .01f && lamp.reference_ <= 1.e8f)));
        for (const float coordinate : lamp.target_) {
            Require(std::isfinite(coordinate) && std::abs(coordinate) <= 1.e10f);
        }
    }
}

/** @brief Serialize fixed-width fields, excluding selection and renderer state. */
void WriteLighting(std::ostream& out,const Lighting& rig) {
    ValidateLighting(rig);
    Put(out, uint8_t(rig.enabled_));
    Put(out, uint8_t(rig.environment_));
    Put(out, uint32_t(rig.ibl_color_));
    Put(out, uint16_t(rig.ibl_energy_));
    Put(out, uint32_t(rig.ambient_));
    Put(out, uint16_t(rig.energy_));
    Put(out, uint8_t(rig.lamps_.size()));
    for (const auto& lamp : rig.lamps_) {
        Put(out,uint8_t(lamp.kind_));
        Put(out,uint8_t(lamp.hidden_));
        Put(out,uint32_t(lamp.color_));
        Put(out,uint16_t(lamp.energy_));
        Put(out, int16_t(lamp.azimuth_));
        Put(out, int16_t(lamp.elevation_));
        Put(out,uint8_t(lamp.angle_));
        Put(out,uint16_t(lamp.width_));
        Put(out,uint16_t(lamp.height_));
        Put(out,lamp.target_);
        Put(out,lamp.distance_);
    }
}

/** @brief Decode a bounded lighting block and validate it before publishing. */
Lighting ReadLighting(std::istream& in) {
    const auto flag = [&] {
        const auto bit = Get<uint8_t>(in);
        Require(bit <= 1);
        return bit != 0;
    };
    Lighting rig;
    rig.enabled_ = flag();
    rig.environment_ = Get<uint8_t>(in);
    rig.ibl_color_ = Get<uint32_t>(in);
    rig.ibl_energy_ = Get<uint16_t>(in);
    rig.ambient_ = Get<uint32_t>(in);
    rig.energy_ = Get<uint16_t>(in);
    const auto count = Get<uint8_t>(in);
    Require(count <= Lighting::kLimit);
    rig.lamps_.resize(count);
    for (auto& lamp : rig.lamps_) {
        const auto kind = Get<uint8_t>(in);
        Require(kind <= Lamp::AREA);
        lamp.kind_ = static_cast<Lamp::Kind>(kind);
        lamp.hidden_ = flag();
        lamp.color_ = Get<uint32_t>(in);
        lamp.energy_ = Get<uint16_t>(in);
        lamp.azimuth_ = Get<int16_t>(in);
        lamp.elevation_ = Get<int16_t>(in);
        lamp.angle_ = Get<uint8_t>(in);
        lamp.width_ = Get<uint16_t>(in);
        lamp.height_ = Get<uint16_t>(in);
        lamp.target_ = Get<std::array<float,3>>(in);
        lamp.distance_ = Get<float>(in);
    }
    ValidateLighting(rig);
    return rig;
}

template <class C>
void WriteArray(std::ostream& out, const C& values) {
    Require(values.size() <= UINT32_MAX);
    Put(out, uint32_t(values.size()));
    out.write(
        reinterpret_cast<const char*>(values.data()),
        values.size() * sizeof(typename C::value_type));
}

template <class C>
void ReadArray(std::istream& in, C& values, size_t limit, uint64_t bytes) {
    const auto count = Get<uint32_t>(in);
    const auto size  = sizeof(typename C::value_type) * size_t(count);
    Require(count <= limit && uint64_t(in.tellg()) + size <= bytes);
    values.resize(count);
    in.read(reinterpret_cast<char*>(values.data()), size);
}

/**
 * @brief Append only new fields after the unchanged version-three material table.
 * @param out Binary project stream.
 * @param rig Committed light collection and optional panorama.
 * @param version Preserve sub-degree emitter positions starting in version six.
 */
void WriteEnvironment(std::ostream& out, const Lighting& rig, uint32_t version) {
    Put(out, uint16_t(rig.rotation_));
    Put(out, uint8_t(rig.ibl_on_ | (rig.ambient_on_ << 1) | (bool(rig.panorama_) << 2)));
    for (const auto& lamp : rig.lamps_) {
        Put(out, lamp.reference_);
        if (version >= 6) {
            Put(out, lamp.azimuth_);
            Put(out, lamp.elevation_);
        }
    }
    if (const auto& image = rig.panorama_) {
        Require(image->map_ && image->width_ > 0 && image->width_ <= Panorama::max_width_ &&
                image->height_ > 0 && image->height_ <= Panorama::max_height_ &&
                image->rgb_.size() == size_t(3 * image->width_ * image->height_));
        WriteArray(out, image->name_);
        Put(out, uint16_t(image->width_));
        Put(out, uint16_t(image->height_));
        WriteArray(out, image->rgb_);
        Put(out, uint16_t(image->source_width_));
        Put(out, uint16_t(image->source_height_));
        Put(out, uint8_t(image->hdr_ | (image->builtin_ << 1)));
    }
}

/**
 * @brief Rebuild IBL from the embedded pixels without opening arbitrary paths.
 * @param in Binary project stream.
 * @param rig Local candidate, published only after all checks succeed.
 * @param bytes Total file size limiting each allocation.
 * @param version Document version, with original source dimensions since version 5.
 */
void ReadEnvironment(std::istream& in, Lighting& rig, uint64_t bytes, uint32_t version) {
    rig.rotation_ = Get<uint16_t>(in);
    const auto flags = Get<uint8_t>(in);
    Require(flags <= 7);
    rig.ibl_on_     = flags & 1;
    rig.ambient_on_ = flags & 2;
    for (auto& lamp : rig.lamps_) {
        lamp.reference_ = Get<float>(in);
        if (version >= 6) {
            lamp.azimuth_   = Get<float>(in);
            lamp.elevation_ = Get<float>(in);
        }
    }
    ValidateLighting(rig);
    if (flags & 4) {
        auto image = std::make_shared<Panorama>();
        ReadArray(in, image->name_, 1024, bytes);
        image->width_ = Get<uint16_t>(in);
        image->height_ = Get<uint16_t>(in);
        ReadArray(in, image->rgb_, 3 * Panorama::max_width_ * Panorama::max_height_, bytes);
        if (version >= 5) {
            image->source_width_ = Get<uint16_t>(in);
            image->source_height_ = Get<uint16_t>(in);
            const auto source = Get<uint8_t>(in);
            Require(source <= 3 && image->source_width_ && image->source_height_);
            image->hdr_     = source & 1;
            image->builtin_ = source & 2;
        }
        image->Bake();
        rig.panorama_ = std::move(image);
    }
}

template <class T>
void Finite(const T& values) {
    for (auto x : values) {
        Require(std::isfinite(x));
    }
}

/** @brief Store one indexed surface without any level metadata. */
void WriteCage(std::ostream& out, const Cage& c) {
    Require(
        c.points_.size() <= 20000000 && c.corners_.size() <= 100000000 &&
        c.offsets_.size() <= 33000001);
    WriteArray(out, c.points_);
    WriteArray(out, c.corners_);
    WriteArray(out, c.offsets_);
    if (!c.channels_) {
        Put(out, uint32_t(0));
        return;
    }
    const auto& mesh = *c.channels_;
    Require(mesh.VerticesSize() == c.points_.size() && mesh.FacesSize() + 1 == c.offsets_.size());
    const auto mask   = mesh.GetVertexProperty<float>("v:sculpt:mask");
    const auto paint  = mesh.GetVertexProperty<glm::vec3>("v:topo:color");
    const auto groups = mesh.GetFaceProperty<int>("f:sculpt:set");
    Put(out, uint32_t(bool(mask) | bool(paint) << 1 | bool(groups) << 2));
    if (mask) {
        for (auto v : mesh.Vertices()) {
            Put(out, mask[v]);
        }
    }
    if (paint) {
        for (auto v : mesh.Vertices()) {
            Put(out, paint[v]);
        }
    }
    if (groups) {
        for (auto f : mesh.Faces()) {
            Put(out, int32_t(groups[f]));
        }
    }
}

/** @brief Verify positions, polygon ranges and channel streams for an independent level. */
std::shared_ptr<Cage> ReadCageData(std::istream& in, uint64_t bytes) {
    auto cage = std::make_shared<Cage>();
    ReadArray(in, cage->points_, 20000000, bytes);
    ReadArray(in, cage->corners_, 100000000, bytes);
    ReadArray(in, cage->offsets_, 33000001, bytes);
    Require(
        cage->points_.size() >= 3 && cage->offsets_.size() > 1 && cage->offsets_[0] == 0 &&
        cage->offsets_.back() == cage->corners_.size());
    for (auto p : cage->points_) {
        Require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
    }
    for (auto id : cage->corners_) {
        Require(id < cage->points_.size());
    }
    for (size_t i = 1; i < cage->offsets_.size(); ++i) {
        Require(
            cage->offsets_[i] <= cage->corners_.size() &&
            cage->offsets_[i] >= cage->offsets_[i - 1] + 3);
    }
    auto channels = Get<uint32_t>(in);
    if (channels) {
        auto mesh = SculptSurface(*cage);
        Require(
            channels < 8 && mesh && mesh->VerticesSize() == cage->points_.size() &&
            mesh->FacesSize() + 1 == cage->offsets_.size());
        if (channels & 1) {
            auto mask = mesh->AddVertexProperty<float>("v:sculpt:mask", 0);
            for (auto v : mesh->Vertices()) {
                float m = Get<float>(in);
                Require(m >= 0 && m <= 1);
                mask.Set(v, m);
            }
        }
        if (channels & 2) {
            auto paint = mesh->AddVertexProperty<glm::vec3>("v:topo:color", glm::vec3(1));
            for (auto v : mesh->Vertices()) {
                auto color = Get<glm::vec3>(in);
                Require(std::isfinite(color.x) && std::isfinite(color.y) && std::isfinite(color.z));
                paint.Set(v, color);
            }
        }
        if (channels & 4) {
            auto groups = mesh->AddFaceProperty<int>("f:sculpt:set", 0);
            for (auto f : mesh->Faces()) {
                groups.Set(f, Get<int32_t>(in));
            }
        }
        cage->channels_ = mesh;
    }
    return cage;
}

/** @brief Positions and attributes use the same dense vertex and polygon order. */
void WritePart(std::ostream& out, const ProjectPart& part, uint32_t version) {
    Require(part.shading_.angle_ >= 0 && part.shading_.angle_ <= SurfaceShading::kMaximum);
    Require(!part.reference_ || part.shading_ == SurfaceShading{});
    Require(!part.reference_ || (part.kind_ == -1 && !part.generator_ && !part.version_));
    const auto resolved =
        part.version_ && part.version_->tiles_ ? ResolveCage(*part.version_) : part.cage_;
    Require(part.name_.size() <= 65536 && (resolved || part.reference_));
    WriteArray(out, part.name_);
    Put(out, int32_t(part.kind_));
    Put(out,
        uint32_t(
            part.hidden_ | part.locked_ << 1 | part.selected_ << 2 | part.active_ << 3 |
            bool(part.generator_) << 4 |
            (part.version_ ? part.version_->smooth_ : part.pose_.index_ == 0) << 5 |
            bool(part.version_ && part.version_->levels_) << 6 |
            (part.reference_ ? kReferenceFlag : 0u) |
            (part.version_ && part.version_->surface_ ? kSurfaceFlag : 0u) |
            (part.version_ && part.version_->rig_ ? kRigFlag : 0u) |
            (part.version_ && part.version_->text_ ? kTextFlag : 0u)));
    if (version >= kShadingVersion) {
        Put(out, uint16_t((part.shading_.angle_ << 1) | part.shading_.automatic_));
    }
    if (part.version_ && part.version_->rig_) {
        Require(part.kind_ == -1 && !part.generator_ && !part.reference_ &&
                !part.version_->levels_ && !part.version_->level_ && !part.version_->text_ &&
                !part.version_->rig_->empty() && part.version_->rig_->size() <= (256u << 20));
        WriteArray(out, *part.version_->rig_);
    }
    if (part.version_ && part.version_->text_) {
        const auto& text = *part.version_->text_;
        Require(
            text.Valid() && !text.face_.empty() && part.kind_ == -1 && !part.generator_ &&
            !part.version_->levels_);
        WriteArray(out, text.content_);
        WriteArray(out, text.face_);
        Put(out, text.size_);
        Put(out, text.tolerance_);
        Put(out, uint8_t(text.segments_));
        Put(out, uint8_t(text.extrude_));
        Put(out, text.depth_);
        Put(out, uint8_t(text.rim_));
        Put(out, text.radius_);
        Put(out, uint16_t(text.rounds_));
    }
    if (part.generator_) {
        Put(out, part.generator_->values_);
    }
    Put(out, part.pose_.position_);
    Put(out, part.pose_.rotation_);
    Put(out, part.pose_.scale_);
    Put(out, part.pose_.residual_);
    out.write(reinterpret_cast<const char*>(glm::value_ptr(part.world_)), 64);
    if (part.reference_) {
        // Store pixels, not a machine-local path or the temporary display triangles.
        const auto& image          = part.reference_->GetImage();
        const auto [width, height] = image.size_;
        Require(width > 0 && height > 0 && width <= kReferenceLimit && height <= kReferenceLimit);
        Require(image.pixels_.size() == 4ull * width * height);
        Put(out, uint32_t(width));
        Put(out, uint32_t(height));
        WriteArray(out, image.pixels_);
        if (version >= 9) {
            Require(part.reference_opacity_ >= 0 && part.reference_opacity_ <= 100);
            Put(out, uint8_t(part.reference_opacity_));
        }
        return;
    }
    if (part.version_ && part.version_->surface_) {
        const auto& model = *part.version_->surface_;
        Require(part.kind_ == -1 && !part.generator_ && !part.version_->text_ &&
                !part.version_->rig_ && !part.version_->levels_ && model.source_ &&
                model.source_->size() <= (64u << 20) && model.history_.size() <= 4096);
        WriteArray(out, *model.source_);
        Put(out, uint32_t(model.history_.size()));
        for (const auto& op : model.history_) {
            Put(out, uint8_t(op.tool_));
            Put(out, uint8_t(op.domain_));
            Put(out, op.piece_);
            WriteArray(out, op.ids_);
            Put(out, uint8_t(op.axis_));
            Put(out, op.amount_);
            if (op.tool_ == SurfaceTool::REBUILD_CURVE) {
                Require(version >= kRebuildVersion && op.rebuild_ && op.rebuild_->Valid());
                const auto& fit = *op.rebuild_;
                Put(out, uint8_t(fit.method_));
                Put(out, uint8_t(fit.corners_));
                Put(out, uint16_t(fit.points_));
                Put(out, uint8_t(fit.degree_));
                Put(out, uint16_t(fit.spans_));
                Put(out, fit.tolerance_);
                Put(out, fit.weight_);
            }
            if (version >= kPickedCutVersion && op.tool_ == SurfaceTool::SLICE) {
                Put(out, uint8_t(op.cut_.has_value()));
                if (op.cut_) {
                    const auto& cut = *op.cut_;
                    Require(!cut.tools_.empty() && cut.tools_.size() <= 256);
                    Put(out, uint8_t(cut.extend_ | (cut.direction_.has_value() << 1)));
                    if (cut.direction_) {
                        for (int i = 0; i < 3; ++i) Put(out, (*cut.direction_)[i]);
                    }
                    Put(out, uint32_t(cut.tools_.size()));
                    for (const auto& tool : cut.tools_) {
                        Put(out, tool.id_);
                        Put(out, tool.piece_.value_or(UINT32_MAX));
                    }
                }
            }
            if (version >= kExtrusionVersion && op.tool_ == SurfaceTool::EXTRUDE)
                Put(out, uint8_t(op.source_));
            if (version >= kExtrudeAxisVersion && op.TwoSided()) {
                Put(out, uint8_t(op.extrude_axis_.has_value()));
                if (op.extrude_axis_) {
                    for (int i = 0; i < 3; ++i) Put(out, (*op.extrude_axis_)[i]);
                }
            }
            if (version >= kExtrudeDraftVersion && op.SolidExtrude()) Put(out, op.extrude_draft_);
            if (version >= kExtrudeWallVersion && op.SolidExtrude()) Put(out, op.extrude_wall_);
            if (op.Paired()) Put(out, op.secondary_);
            if (op.tool_ == SurfaceTool::MOVE_POLE) {
                Require(version >= kPoleVersion && op.pole_.has_value());
                for (int i = 0; i < 3; ++i) Put(out, (*op.pole_)[i]);
            }
            if (version >= kDrawingVersion) {
                if (op.Stroke()) {
                    if (CircularTool(op.tool_)) {
                        Require(version >= kCircularVersion);
                        Put(out, uint8_t(op.flip_arc_ | (op.tilt_circle_ << 1)));
                    }
                    if (version >= kStrokeVersion) Put(out, uint8_t(op.knife_));
                    Require(op.path_.size() <= 4096);
                    Put(out,uint32_t(op.path_.size()));
                    for (const auto& point : op.path_) { Put(out, point.x); Put(out, point.y); }
                    if (version >= kSpatialStrokeVersion) {
                        Require(op.depths_.empty() || op.depths_.size() == op.path_.size());
                        Put(out, uint8_t(!op.depths_.empty()));
                        for (auto depth : op.depths_) Put(out, depth);
                    }
                    if ((version >= kSplineVersion && op.tool_ == SurfaceTool::SPLINE) ||
                        (version >= kCurveOutputVersion && op.tool_ == SurfaceTool::SPIRAL)) {
                        Require(op.spline_ <= (version >= kSpatialStrokeVersion ? SplineMode::CENTRIPETAL :
                                              version >= kRegionMapVersion ? SplineMode::NATURAL :
                                              version >= kStrokeVersion ? SplineMode::CLOSED_CONTROL : SplineMode::CONTROL));
                        Put(out, uint8_t(op.spline_));
                    }
                }
                if (op.Array()) {
                    Put(out, uint8_t(op.extent_));
                    Put(out, uint8_t(op.rows_));
                    Put(out, op.pitch_);
                }
                if (op.Boolean()) {
                    Put(out, uint8_t(op.keep_));
                    if (version >= kBooleanVersion) {
                        Put(out, op.targets_);
                        Put(out, uint8_t(op.slice_));
                    }
                }
                if (op.tool_ == SurfaceTool::HEXAGON) Put(out, uint8_t(op.sides_));
            }
            if (version >= kWorkplaneVersion && (op.Sketch() || op.Stroke())) {
                Put(out, uint8_t(op.plane_.has_value()));
                if (op.plane_) {
                    Require(op.plane_->Valid());
                    for (auto axis : {op.plane_->origin_, op.plane_->u_, op.plane_->v_}) {
                        Put(out, axis.x);
                        Put(out, axis.y);
                        Put(out, axis.z);
                    }
                }
            }
            if (version >= kBridgeVersion && op.tool_ == SurfaceTool::BRIDGE) {
                Put(out, uint8_t(op.bridge_.has_value()));
                if (op.bridge_) {
                    Require(op.bridge_->Valid());
                    Put(out, uint8_t(op.bridge_->trim_));
                    for (const auto& end : op.bridge_->ends_) {
                        Put(out, end.parameter_);
                        Put(out, end.tension_);
                        Put(out, end.order_);
                        Put(out, uint8_t(end.forward_));
                    }
                }
            }
            if (op.Sketch()) {
                const auto& p = op.profile_.value();
                Put(out, p.u_);
                Put(out, p.v_);
                Put(out, p.width_);
                Put(out, p.height_);
                Put(out, p.angle_);
                Put(out, uint8_t(p.mode_));
            }
        }
        return;
    }
    Put(out, uint32_t(part.version_ ? part.version_->level_ : 0));
    WriteCage(out, *resolved);
    if (part.version_ && part.version_->levels_) {
        const auto& levels = *part.version_->levels_;
        Require(
            !part.generator_ && !part.version_->level_ && levels.active_ >= 0 &&
            levels.active_ <= levels.highest_ && levels.highest_ > 0 &&
            levels.highest_ <= SculptLevels::kMaximum);
        Put(out, uint32_t(levels.active_));
        Put(out, uint32_t(levels.highest_));
        for (int i = 0; i <= levels.highest_; ++i) {
            const auto& layer = i == levels.active_ ? resolved : levels.layers_[i];
            Require(
                layer && levels.reference_[i] &&
                levels.reference_[i]->size() == layer->points_.size());
            if (i != levels.active_) {
                WriteCage(out, *layer);
            }
            WriteArray(out, *levels.reference_[i]);
        }
    }
}

/** @brief Reconstruct an isolated mesh only after verifying all array boundaries. */
ProjectPart ReadPart(std::istream& in, int index, uint64_t bytes, uint32_t version) {
    ProjectPart part;
    ReadArray(in, part.name_, 65536, bytes);
    part.kind_       = Get<int32_t>(in);
    const auto flags = Get<uint32_t>(in);
    Require(
        flags < (version >= kSurfaceVersion ? 2048u
                 : version >= kRigVersion ? 1024u
                 : version >= 10  ? 512u
                 : version >= 7 ? 256u
                                : 128u) &&
        part.kind_ >= -1 && part.kind_ < 8);
    if (version >= kShadingVersion) {
        const auto shading = Get<uint16_t>(in);
        part.shading_ = {bool(shading & 1), shading >> 1};
        Require(part.shading_.angle_ <= SurfaceShading::kMaximum &&
                (!(flags & kReferenceFlag) || part.shading_ == SurfaceShading{}));
    }
    std::shared_ptr<std::string> rig;
    if (flags & kSurfaceFlag) {
        Require(part.kind_ == -1 && !(flags & (16 | 64 | kReferenceFlag | kTextFlag | kRigFlag)));
    }
    if (flags & kRigFlag) {
        Require(part.kind_ == -1 && !(flags & (16 | 64 | kReferenceFlag | kTextFlag)));
        rig = std::make_shared<std::string>();
        ReadArray(in, *rig, 256u << 20, bytes);
        Require(!rig->empty());
    }
    std::shared_ptr<TextSpec> text;
    if (flags & kTextFlag) {
        Require(part.kind_ == -1 && !(flags & (16 | 64 | kReferenceFlag)));
        text = std::make_shared<TextSpec>();
        ReadArray(in, text->content_, 512, bytes);
        ReadArray(in, text->face_, 1024, bytes);
        text->size_        = Get<float>(in);
        text->tolerance_   = Get<float>(in);
        text->segments_    = Get<uint8_t>(in);
        const auto extrude = Get<uint8_t>(in);
        text->extrude_     = extrude != 0;
        text->depth_       = Get<float>(in);
        text->rim_         = Get<uint8_t>(in);
        text->radius_      = Get<float>(in);
        text->rounds_      = Get<uint16_t>(in);
        Require(extrude <= 1 && text->Valid() && !text->face_.empty());
    }
    part.hidden_   = flags & 1;
    part.locked_   = flags & 2;
    part.selected_ = flags & 4;
    part.active_   = flags & 8;
    if (flags & 16) {
        Require(part.kind_ >= 0);
        Primitive p{part.kind_, Get<std::array<float, 3>>(in)};
        Finite(p.values_);
        for (int i = 0; i < 3; ++i) {
            if (!p.Label(i).empty()) {
                Require(p.Set(i, p.values_[i]));
            }
        }
        part.generator_ = p;
    }
    auto& pose     = part.pose_;
    pose.index_    = index;
    pose.position_ = Get<std::array<float, 3>>(in);
    pose.rotation_ = Get<std::array<float, 3>>(in);
    pose.scale_    = Get<std::array<float, 3>>(in);
    pose.residual_ = Get<std::array<float, 16>>(in);
    Finite(pose.position_);
    Finite(pose.rotation_);
    Finite(pose.scale_);
    Finite(pose.residual_);
    pose.child_      = pose.residual_;
    const auto world = Get<std::array<float, 16>>(in);
    Finite(world);
    part.world_ = glm::make_mat4(world.data());
    if (flags & kReferenceFlag) {
        Require(part.kind_ == -1 && !(flags & (16 | 64)));
        const auto width  = Get<uint32_t>(in);
        const auto height = Get<uint32_t>(in);
        Require(width > 0 && height > 0 && width <= kReferenceLimit && height <= kReferenceLimit);
        const auto    length = 4ull * width * height;
        Nerion::Image image;
        image.size_ = {int(width), int(height)};
        ReadArray(in, image.pixels_, length, bytes);
        Require(image.pixels_.size() == length);
        if (version >= 9) {
            part.reference_opacity_ = Get<uint8_t>(in);
            Require(part.reference_opacity_ <= 100);
        }
        part.reference_ = std::make_shared<Nerion::Texture>(
            std::move(image), Nerion::TextureColorSpace::SRGB);
        return part;
    }
    if (flags & kSurfaceFlag) {
        std::string source;
        ReadArray(in, source, 64u << 20, bytes);
        const auto count = Get<uint32_t>(in);
        Require(count <= 4096);
        std::vector<SurfaceOperation> edits(count);
        for (auto& op : edits) {
            op.tool_ = SurfaceTool(Get<uint8_t>(in));
            op.domain_ = SurfaceDomain(Get<uint8_t>(in));
            op.piece_ = Get<uint32_t>(in);
            ReadArray(in, op.ids_, 65536, bytes);
            op.axis_ = Get<uint8_t>(in);
            op.amount_ = Get<double>(in);
            if (op.tool_ == SurfaceTool::REBUILD_CURVE) {
                Require(version >= kRebuildVersion);
                auto& fit = op.rebuild_.emplace();
                fit.method_ = RebuildMethod(Get<uint8_t>(in));
                auto corners = Get<uint8_t>(in);
                Require(corners <= 1);
                fit.corners_ = corners;
                fit.points_ = Get<uint16_t>(in);
                fit.degree_ = Get<uint8_t>(in);
                fit.spans_ = Get<uint16_t>(in);
                fit.tolerance_ = Get<double>(in);
                fit.weight_ = Get<double>(in);
                Require(fit.Valid());
            }
            if (version >= kPickedCutVersion && op.tool_ == SurfaceTool::SLICE) {
                auto picked = Get<uint8_t>(in);
                Require(picked <= 1);
                if (picked) {
                    auto& cut = op.cut_.emplace();
                    auto options = Get<uint8_t>(in);
                    Require(options <= 3);
                    cut.extend_ = (options & 1) != 0;
                    if (options & 2) {
                        auto& direction = cut.direction_.emplace();
                        for (int i = 0; i < 3; ++i) direction[i] = Get<double>(in);
                    }
                    auto n = Get<uint32_t>(in);
                    Require(n > 0 && n <= 256);
                    cut.tools_.resize(n);
                    for (auto& tool : cut.tools_) {
                        tool.id_ = Get<uint32_t>(in);
                        auto piece = Get<uint32_t>(in);
                        if (piece != UINT32_MAX) tool.piece_ = piece;
                    }
                }
            }
            if (version >= kExtrusionVersion && op.tool_ == SurfaceTool::EXTRUDE) {
                op.source_ = ExtrudeSource(Get<uint8_t>(in));
                Require(op.source_ <= (version >= kRegionMapVersion ? ExtrudeSource::PROFILE : ExtrudeSource::REGION));
            }
            Require(!op.FaceExtrude() || version >= kFaceExtrudeVersion);
            if (version >= kExtrudeAxisVersion && op.TwoSided()) {
                auto present = Get<uint8_t>(in);
                Require(present <= 1);
                if (present) {
                    auto& axis = op.extrude_axis_.emplace();
                    for (int i = 0; i < 3; ++i) axis[i] = Get<double>(in);
                    Require(std::abs(glm::length(axis) - 1.) < 1.e-10);
                }
            }
            if (version >= kExtrudeDraftVersion && op.SolidExtrude()) {
                op.extrude_draft_ = Get<double>(in);
                Require(std::abs(op.extrude_draft_) <= 89.999);
                if (version >= kExtrudeWallVersion) {
                    op.extrude_wall_ = Get<double>(in);
                    Require(std::isfinite(op.extrude_wall_));
                }
            }
            if (op.Paired()) op.secondary_ = Get<double>(in);
            if (version >= kPoleVersion && op.tool_ == SurfaceTool::MOVE_POLE) {
                op.pole_.emplace();
                for (int i = 0; i < 3; ++i) (*op.pole_)[i] = Get<double>(in);
            }
            Require(op.tool_ <= (version >= kRebuildVersion ? SurfaceTool::REBUILD_CURVE :
                                 version >= kOffsetVersion ? SurfaceTool::OFFSET_CURVE :
                                 version >= kChainVersion ? SurfaceTool::UNJOIN_CURVE :
                                 version >= kConicVersion ? SurfaceTool::CONIC :
                                 version >= kCircularVersion ? SurfaceTool::TANGENT_ARC :
                                 version >= kPoleVersion ? SurfaceTool::MOVE_POLE :
                                 version >= kDrawingVersion ? SurfaceTool::SPLIT_CURVE :
                                 version >= kBlendVersion ? SurfaceTool::ANGLED : SurfaceTool::HEXAGON));
            if (version >= kDrawingVersion) {
                if (op.Stroke()) {
                    if (CircularTool(op.tool_)) {
                        const auto flags = Get<uint8_t>(in);
                        Require(flags < 4);
                        op.flip_arc_ = (flags & 1) != 0;
                        op.tilt_circle_ = (flags & 2) != 0;
                    }
                    if (version >= kStrokeVersion) {
                        const auto knife = Get<uint8_t>(in);
                        Require(knife <= 1);
                        op.knife_ = knife != 0;
                    }
                    auto n = Get<uint32_t>(in);
                    Require(n <= 4096);
                    op.path_.resize(n);
                    for (auto& point : op.path_) { point.x = Get<double>(in); point.y = Get<double>(in); }
                    if (version >= kSpatialStrokeVersion) {
                        auto spatial = Get<uint8_t>(in);
                        Require(spatial <= 1);
                        if (spatial) {
                            op.depths_.resize(n);
                            for (auto& depth : op.depths_) depth = Get<double>(in);
                        }
                    }
                    if ((version >= kSplineVersion && op.tool_ == SurfaceTool::SPLINE) ||
                        (version >= kCurveOutputVersion && op.tool_ == SurfaceTool::SPIRAL)) {
                        op.spline_ = SplineMode(Get<uint8_t>(in));
                        Require(op.spline_ <= (version >= kSpatialStrokeVersion ? SplineMode::CENTRIPETAL :
                                              version >= kRegionMapVersion ? SplineMode::NATURAL :
                                              version >= kStrokeVersion ? SplineMode::CLOSED_CONTROL : SplineMode::CONTROL));
                    }
                }
                if (op.Array()) {
                    op.extent_ = Get<uint8_t>(in) != 0;
                    op.rows_ = Get<uint8_t>(in);
                    op.pitch_ = Get<double>(in);
                }
                if (op.Boolean()) {
                    op.keep_ = Get<uint8_t>(in) != 0;
                    if (version >= kBooleanVersion) {
                        op.targets_ = Get<uint32_t>(in);
                        auto slice = Get<uint8_t>(in);
                        Require(slice <= 1);
                        op.slice_ = slice != 0;
                    } else {
                        Require(op.ids_.size() == 2);
                    }
                }
                if (op.tool_ == SurfaceTool::HEXAGON) op.sides_ = Get<uint8_t>(in);
            }
            if (version >= kWorkplaneVersion && (op.Sketch() || op.Stroke())) {
                auto present = Get<uint8_t>(in);
                Require(present <= 1);
                if (present) {
                    auto& frame = op.plane_.emplace();
                    for (auto* axis : {&frame.origin_, &frame.u_, &frame.v_}) {
                        axis->x = Get<double>(in);
                        axis->y = Get<double>(in);
                        axis->z = Get<double>(in);
                    }
                    Require(frame.Valid());
                }
            }
            if (version >= kBridgeVersion && op.tool_ == SurfaceTool::BRIDGE) {
                auto flag = [&] {
                    auto value = Get<uint8_t>(in);
                    Require(value <= 1);
                    return value != 0;
                };
                if (flag()) {
                    auto& bridge = op.bridge_.emplace();
                    bridge.trim_ = flag();
                    for (auto& end : bridge.ends_) {
                        end.parameter_ = Get<double>(in);
                        end.tension_ = Get<double>(in);
                        end.order_ = Get<uint8_t>(in);
                        end.forward_ = flag();
                    }
                    Require(bridge.Valid());
                }
            }
            Require(version >= kRefineVersion || !op.RefineCurve());
            Require(version >= kCurveOutputVersion || !op.ReverseCurve());
            if (op.Sketch()) {
                Require(version >= kSketchVersion);
                auto& p = op.profile_.emplace();
                p.u_ = Get<double>(in);
                p.v_ = Get<double>(in);
                p.width_ = Get<double>(in);
                p.height_ = Get<double>(in);
                p.angle_ = Get<double>(in);
                p.mode_ = ProfileMode(Get<uint8_t>(in));
                Require(version >= kCurveOutputVersion || p.mode_ != ProfileMode::OUTLINE);
            }
        }
        part.version_ = ReadSurface(std::move(source), edits);
        Require(bool(part.version_));
        part.cage_ = part.version_->cage_;
        return part;
    }
    const auto level = Get<uint32_t>(in);
    Require(level <= 6);
    auto cage = ReadCageData(in, bytes);
    if (flags & 64) {
        Require(!part.generator_ && level == 0);
        auto levels  = std::make_shared<SculptLevels>();
        auto active  = Get<uint32_t>(in);
        auto highest = Get<uint32_t>(in);
        Require(active <= highest && highest > 0 && highest <= SculptLevels::kMaximum);
        levels->active_        = active;
        levels->highest_       = highest;
        size_t previousCorners = 0;
        for (uint32_t i = 0; i <= highest; ++i) {
            auto layer = i == active ? cage : ReadCageData(in, bytes);
            Require(
                i == 0 || (layer->offsets_.size() == previousCorners + 1 &&
                           layer->corners_.size() == previousCorners * 4));
            previousCorners = layer->corners_.size();
            if (i != active) {
                const auto surface = SculptSurface(*layer);
                Require(
                    surface && surface->IsManifoldSurface(false) &&
                    surface->FacesSize() + 1 == layer->offsets_.size());
                levels->layers_[i] = layer;
            }
            auto reference = std::make_shared<SculptLevels::Points>();
            ReadArray(in, *reference, layer->points_.size(), bytes);
            Require(reference->size() == layer->points_.size());
            for (const auto& p : *reference) {
                Require(std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z));
            }
            levels->reference_[i] = std::move(reference);
        }
        part.version_ = DisplaySculptLevel(*cage, levels);
        Require(bool(part.version_));
        part.cage_ = part.version_->cage_;
        return part;
    }
    part.cage_ = cage;
    if (!part.generator_) {
        part.version_ =
            EvaluateMesh(cage, {.level_ = static_cast<int>(level), .smooth_ = bool(flags & 32)});
        Require(bool(part.version_));
        if (text || rig) {
            Require(level==0);
            auto restored=std::make_shared<MeshVersion>(*part.version_);
            restored->text_=std::move(text);
            restored->rig_=std::move(rig);
            part.version_=std::move(restored);
        }
    }
    return part;
}
}

/**
 * @brief Write the earliest format that can round-trip the complete scene.
 * @param project Document rows captured on the UI thread.
 * @param path File to replace after a complete write.
 * @param lighting Lights and environment for this scene.
 * @param tree Optional saved hierarchy, flat when absent.
 * @param simulation Scene physics.
 * @param camera Perspective optics and projection, independent of orbit gestures.
 * @return True after validating and replacing the destination.
 */
bool SaveProject(
    const Project&               project,
    const std::filesystem::path& path,
    const Lighting&              lighting,
    const SceneOutline*          tree,
    const Simulation&            simulation,
    ProjectCamera                camera) {
    if (project.size() > kProjectObjectLimit || !camera.lens_.Valid()) {
        return false;
    }
    return CommitFile(path, [&](const auto& tmp) {
        std::ofstream out;
        out.exceptions(std::ios::badbit | std::ios::failbit);
        out.open(tmp, std::ios::binary);
        Put(out, kMagic);
        const bool references = std::ranges::any_of(
            project, [](const ProjectPart& part) { return bool(part.reference_); });
        const bool styled = std::ranges::any_of(
            project, [](const ProjectPart& part) { return part.finishes_ != FinishBook{}; });
        const bool lit = styled || lighting != Lighting{};
        /*
         * Continue writing the oldest lossless format for integer-angle scenes.
         */
        const bool precise  = std::ranges::any_of(lighting.lamps_, [](const Lamp& lamp) {
            return std::trunc(lamp.azimuth_) != lamp.azimuth_ ||
                   std::trunc(lamp.elevation_) != lamp.elevation_;
        });
        const bool extended = precise || lighting.panorama_ || lighting.rotation_ != 0 ||
                              !lighting.ibl_on_ || !lighting.ambient_on_ ||
                              std::ranges::any_of(lighting.lamps_, [](const Lamp& lamp) {
                                  return lamp.reference_ != 0;
                              });
        // Older readers can still open projects with all guides at full strength.
        const bool faded = references && std::ranges::any_of(project, [](const ProjectPart& part) {
                               return part.reference_ && part.reference_opacity_ != 100;
                           });
        const bool hasText = std::ranges::any_of(
            project, [](const ProjectPart& part) { return part.version_ && part.version_->text_; });
        const bool emission = styled && std::ranges::any_of(project, HasEmissionData);
        const bool motion =
            simulation != Simulation{} ||
            std::ranges::any_of(project, [](const auto& part) { return part.motion_ != Motion{}; });
        const bool animation = simulation.range_ != PlayRange{} ||
            std::ranges::any_of(project, [](const auto& part) {
                const auto& m = part.motion_;
                return m.easing_ != Easing::LINEAR || m.baked_ ||
                    (m.keys_ && !m.keys_->empty() && m.keys_->rbegin()->first > kDefaultEnd);
            });
        const bool curves = std::ranges::any_of(project, [](const auto& part) {
            return bool(part.motion_.curves_);
        });
        const bool shading = std::ranges::any_of(project, [](const auto& part) {
            return part.shading_ != SurfaceShading{};
        });
        const bool rigged = std::ranges::any_of(project, [](const auto& part) {
            return part.version_ && part.version_->rig_;
        });
        const bool surfaces = std::ranges::any_of(project, [](const auto& part) {
            return part.version_ && part.version_->surface_;
        });
        const bool sketches = surfaces && std::ranges::any_of(project, [](const auto& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::Sketch);
        });
        const bool blends = surfaces && std::ranges::any_of(project, [](const auto& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, [](const auto& op) {
                       return op.tool_ >= SurfaceTool::CHORD;
                   });
        });
        const bool drawing = surfaces && std::ranges::any_of(project, [](const auto& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::Extended);
        });
        const bool workplanes = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.plane_.has_value(); });
        });
        const bool bridges = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.bridge_.has_value(); });
        });
        const bool splines = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.spline_ != SplineMode::LEGACY; });
        });
        const bool movedPoles = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.tool_ == SurfaceTool::MOVE_POLE; });
        });
        const bool strokeFeatures = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.knife_ || ClosedSpline(op.spline_); });
        });
        const bool extrusions = std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.FromCurve(); });
        });
        const bool drawings = (extrusions || splines) && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.source_ == ExtrudeSource::PROFILE || op.spline_ == SplineMode::NATURAL; });
        });
        const bool spatial = drawing && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return !op.depths_.empty() || op.spline_ == SplineMode::CENTRIPETAL; });
        });
        const bool grouped = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::GroupBoolean);
        });
        const bool circular = drawing && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return CircularTool(op.tool_); });
        });
        const bool pickedCut = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.cut_.has_value(); });
        });
        const bool faceExtrude = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::FaceExtrude);
        });
        const bool conic = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.tool_ == SurfaceTool::CONIC; });
        });
        const bool directed = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.extrude_axis_.has_value(); });
        });
        const bool tapered = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.extrude_draft_ != 0.; });
        });
        const bool walled = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_,
                                       [](const auto& op) { return op.extrude_wall_ != 0.; });
        });
        const bool curveOutput = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, [](const auto& op) {
                       return op.Outline() || op.ReverseCurve() ||
                              (op.tool_ == SurfaceTool::SPIRAL && op.spline_ == SplineMode::NATURAL);
                   });
        });
        const bool refined = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::RefineCurve);
        });
        const bool chains = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, &SurfaceOperation::ChainEdit);
        });
        const bool offsets = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, [](const auto& op) {
                       return op.tool_ == SurfaceTool::OFFSET_CURVE;
                   });
        });
        const bool rebuild = surfaces && std::ranges::any_of(project, [](const ProjectPart& part) {
            return part.version_ && part.version_->surface_ &&
                   std::ranges::any_of(part.version_->surface_->history_, [](const auto& op) {
                       return op.tool_ == SurfaceTool::REBUILD_CURVE;
                   });
        });
        const uint32_t version = rebuild ? kRebuildVersion
                                 : offsets ? kOffsetVersion
                                 : chains ? kChainVersion
                                 : refined ? kRefineVersion
                                 : curveOutput ? kCurveOutputVersion
                                 : walled ? kExtrudeWallVersion
                                 : tapered ? kExtrudeDraftVersion
                                 : directed ? kExtrudeAxisVersion
                                 : conic ? kConicVersion
                                 : faceExtrude ? kFaceExtrudeVersion
                                 : pickedCut ? kPickedCutVersion
                                 : circular ? kCircularVersion
                                 : grouped ? kBooleanVersion
                                 : spatial ? kSpatialStrokeVersion
                                 : drawings ? kRegionMapVersion
                                 : extrusions ? kExtrusionVersion
                                 : strokeFeatures ? kStrokeVersion
                                 : movedPoles ? kPoleVersion
                                 : splines ? kSplineVersion
                                 : bridges ? kBridgeVersion
                                 : workplanes ? kWorkplaneVersion
                                 : drawing ? kDrawingVersion
                                 : blends ? kBlendVersion
                                 : sketches ? kSketchVersion
                                 : surfaces ? kSurfaceVersion
                                 : rigged ? kRigVersion
                                 : shading                   ? kShadingVersion
                                 : curves                    ? kCurveVersion
                                 : animation                 ? kAnimationVersion
                                 : camera != ProjectCamera{} ? kCameraVersion
                                 : motion                  ? 12u
                                 : emission                ? kEmissionVersion
                                 : hasText                 ? 10u
                                 : faded                   ? 9u
                                 : tree                    ? 8u
                                 : references              ? 7u
                                 : precise                 ? 6u
                                 : lighting.panorama_      ? 5u
                                 : extended                ? 4u
                                 : styled                  ? 3u
                                 : lit                     ? 2u
                                                           : 1u;
        Put(out, version);
        if (version >= kCameraVersion) {
            Put(out, uint8_t(camera.perspective_));
            Put(out, camera.lens_.sensor_mm_);
            Put(out, camera.lens_.focal_mm_);
        }
        if (version >= 12) {
            Require(simulation.Valid());
            const auto& g = simulation.gravity_;
            Put(out, std::array<int32_t, 8>{g[0], g[1], g[2], simulation.quality_,
                simulation.ground_, simulation.friction_, simulation.bounce_, simulation.enabled_});
        }
        if (version >= kAnimationVersion) {
            const auto& range = simulation.range_;
            Put(out, std::array<int32_t, 3>{range.start_, range.end_, range.fps_});
        }
        Put(out, uint32_t(project.size()));
        for (const auto& part : project) {
            WritePart(out, part, version);
            if (version >= 12) {
                const auto& m = part.motion_;
                Require(m.Valid());
                Put(out, std::array<int32_t, 8>{m.enabled_, m.body_, m.shape_, m.mass_,
                                                m.friction_, m.bounce_, m.drag_, m.spin_});
                // The union of sparse channels is a derived index, never a second source of data.
                Put(out, uint32_t(!m.curves_ && m.keys_ ? m.keys_->size() : 0));
                if (!m.curves_ && m.keys_) {
                    for (const auto& [frame, pose] : *m.keys_) {
                        Require(unsigned(frame) <= kLastFrame);
                        for (float x : pose) Require(std::isfinite(x));
                        Put(out, int32_t(frame));
                        Put(out, pose);
                    }
                }
                if (version >= kAnimationVersion) {
                    Put(out, uint8_t(m.easing_));
                    Put(out, uint32_t(m.baked_ ? m.baked_->size() : 0));
                    if (m.baked_) {
                        Require(m.baked_->size() <= kLastFrame + 1);
                        int next = 0;
                        for (const auto& [frame, pose] : *m.baked_) {
                            Require(frame == next++);
                            for (float x : pose) Require(std::isfinite(x));
                            Put(out, pose);
                        }
                    }
                }
                if (version >= kCurveVersion) {
                    Put(out, uint8_t(bool(m.curves_)));
                    if (m.curves_) {
                        Require(m.curves_->Valid());
                        Put(out, m.curves_->locked_);
                        Put(out, m.curves_->muted_);
                        for (const auto& line : m.curves_->channels_) {
                            Put(out, uint32_t(line.size()));
                            for (const auto& [frame, k] : line) {
                                Put(out, uint16_t(frame));
                                Put(out, uint8_t(k.mode_));
                                Put(out, std::array<float, 5>{k.value_, k.left_.weight_,
                                    k.left_.offset_, k.right_.weight_, k.right_.offset_});
                            }
                        }
                    }
                }
            }
        }
        if (version >= 2) {
            WriteLighting(out, lighting);
        }
        if (version >= 3) {
            WriteFinishes(out, project, version);
        }
        if (version >= 4) {
            WriteEnvironment(out, lighting, version);
        }
        SceneOutline flat;
        const auto*  outline = tree;
        if (version >= 8 && !outline) {
            flat    = SceneOutline::Flat(int(project.size()), int(lighting.lamps_.size()));
            outline = &flat;
        }
        if (outline) {
            Require(outline->Valid(int(project.size()), int(lighting.lamps_.size())));
            Put(out, uint32_t(outline->rows_.size()));
            for (const auto& row : outline->rows_) {
                Put(out, uint8_t(row.kind_));
                Put(out, int32_t(row.index_));
                Put(out, uint8_t(row.depth_));
                Put(out, uint8_t(row.expanded_));
                WriteArray(out, row.alias_);
            }
        }
        Require(uint64_t(out.tellp()) <= 2ull * 1024 * 1024 * 1024);
        out.close();
        return true;
    });
}

/**
 * @brief Decode the whole document before exposing its settings to the caller.
 * @param path File to read.
 * @param lighting Optional destination for light settings.
 * @param tree Optional destination for the scene hierarchy.
 * @param simulation Optional destination for scene physics.
 * @param camera Optional destination for physical optics, defaulted for pre-v13 documents.
 * @return Validated document rows or nullopt on malformed input or an I/O error.
 */
std::optional<Project> LoadProject(
    const std::filesystem::path& path,
    Lighting*                    lighting,
    SceneOutline*                tree,
    Simulation*                  simulation,
    ProjectCamera*               camera) {
    try {
        const auto bytes = std::filesystem::file_size(path);
        if (bytes > 2ull * 1024 * 1024 * 1024) {
            return {};
        }
        std::ifstream in;
        in.exceptions(std::ios::badbit | std::ios::failbit);
        in.open(path, std::ios::binary);
        Require(Get<uint32_t>(in) == kMagic);
        const auto version = Get<uint32_t>(in);
        Require(version >= 1 && version <= kVersion);
        ProjectCamera optics;
        if (version >= kCameraVersion) {
            const auto projection = Get<uint8_t>(in);
            optics.perspective_    = projection != 0;
            optics.lens_           = {Get<float>(in), Get<float>(in)};
            Require(projection <= 1 && optics.lens_.Valid());
        }
        Simulation world;
        if (version >= 12) {
            const auto v = Get<std::array<int32_t, 8>>(in);
            world = Simulation{{v[0], v[1], v[2]}, v[3], v[4] != 0, v[5], v[6], v[7] != 0};
            Require(world.Valid() && unsigned(v[4]) <= 1 && unsigned(v[7]) <= 1);
        }
        if (version >= kAnimationVersion) {
            const auto r = Get<std::array<int32_t, 3>>(in);
            world.range_ = {r[0], r[1], r[2]};
            Require(world.range_.Valid());
        }
        auto n = Get<uint32_t>(in);
        Require(n <= kProjectObjectLimit);
        Project parts;
        for (uint32_t i = 0; i < n; ++i) {
            parts.push_back(ReadPart(in, i, bytes, version));
            if (version >= 12) {
                const auto v = Get<std::array<int32_t, 8>>(in);
                auto& m = parts.back().motion_;
                m = Motion{nullptr, v[0] != 0, v[1], v[2], v[3], v[4], v[5], v[6], v[7]};
                Require(unsigned(v[0]) <= 1 && m.Valid());
                const auto count = Get<uint32_t>(in);
                Require(count <= kLastFrame + 1);
                if (count) {
                    auto keys = std::make_shared<MotionKeys>();
                    for (uint32_t j = 0; j < count; ++j) {
                        const auto frame = Get<int32_t>(in);
                        const auto pose = Get<MotionPose>(in);
                        Require(unsigned(frame) <= kLastFrame && keys->emplace(frame, pose).second);
                        for (float x : pose) Require(std::isfinite(x));
                    }
                    m.keys_ = std::move(keys);
                }
                if (version >= kAnimationVersion) {
                    m.easing_ = Easing(Get<uint8_t>(in));
                    const auto length = Get<uint32_t>(in);
                    Require(m.Valid() && length <= kLastFrame + 1);
                    if (length) {
                        auto bake = std::make_shared<MotionKeys>();
                        for (uint32_t j = 0; j < length; ++j) {
                            const auto p = Get<MotionPose>(in);
                            for (float x : p) Require(std::isfinite(x));
                            bake->emplace_hint(bake->end(), int(j), p);
                        }
                        m.baked_ = std::move(bake);
                    }
                }
                if (version >= kCurveVersion) {
                    const auto hasCurves = Get<uint8_t>(in);
                    Require(hasCurves <= 1 && (!hasCurves || !count));
                    if (hasCurves) {
                        auto curves = std::make_shared<MotionCurves>();
                        curves->locked_ = Get<uint16_t>(in);
                        curves->muted_ = Get<uint16_t>(in);
                        for (auto& line : curves->channels_) {
                            const auto nkeys = Get<uint32_t>(in);
                            Require(nkeys <= kLastFrame+1);
                            for (uint32_t j=0; j<nkeys; ++j) {
                                const int frame = Get<uint16_t>(in);
                                const auto mode = Easing(Get<uint8_t>(in));
                                const auto a = Get<std::array<float,5>>(in);
                                Require(frame <= kLastFrame && (line.empty() || line.rbegin()->first < frame));
                                line.emplace_hint(line.end(), frame,
                                    CurveKnot{a[0], mode, {a[1],a[2]}, {a[3],a[4]}});
                            }
                        }
                        Require(curves->Valid());
                        m.SetCurves(std::move(curves));
                    }
                }
            }
        }
        auto rig = version == 1 ? Lighting{} : ReadLighting(in);
        if (version >= 3) {
            ReadFinishes(in, parts, bytes, version);
        }
        if (version >= 4) {
            ReadEnvironment(in, rig, bytes, version);
        }
        SceneOutline outline;
        if (version >= 8) {
            const auto count = Get<uint32_t>(in);
            Require(count <= n + rig.lamps_.size() + SceneOutline::kMaxFolders);
            for (uint32_t i = 0; i < count; ++i) {
                auto& row     = outline.rows_.emplace_back();
                row.id_       = SceneOutline::NewId();
                row.kind_     = SceneKind(Get<uint8_t>(in));
                row.index_    = Get<int32_t>(in);
                row.depth_    = Get<uint8_t>(in);
                row.expanded_ = Get<uint8_t>(in) != 0;
                ReadArray(in, row.alias_, 4096, bytes);
            }
            Require(outline.Valid(int(n), int(rig.lamps_.size())));
        } else if (tree) {
            outline = SceneOutline::Flat(int(n), int(rig.lamps_.size()));
        }
        Require(uint64_t(in.tellg()) == bytes);
        if (camera) {
            *camera = optics;
        }
        if (simulation) *simulation = world;
        if (tree) {
            *tree = std::move(outline);
        }
        if (lighting) {
            *lighting = std::move(rig);
        }
        return parts;
    } catch (...) {
        return {};
    }
}
}
