/**
 * @file tube.cc
 * @brief Writes welded tube walls, independent UV seams and oriented caps.
 */

#include "tube.h"

#include "tube-cap.h"

#include "base/parallel/parallel.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>
#include <vector>

namespace XOS::TS::Lathe {

namespace {

using Detail::TubeFrame;
using Profile          = std::span<const glm::vec2>;
using Path             = std::span<const TubePoint>;
constexpr double kTurn = 2 * std::numbers::pi;

/**
 * @brief Checks for a single counterclockwise turn around the center.
 * @param profile Perimeter without the duplicated last point.
 * @return True when every cap triangle has strictly positive orientation.
 */
bool ValidProfile(Profile profile) {
    unsigned crossings = 0;
    auto     a         = profile.back();
    for (auto b : profile) {
        if (!(double(a.x) * b.y > double(a.y) * b.x) || !std::isfinite(b.x) ||
            !std::isfinite(b.y)) {
            return false;
        }
        crossings += a.y <= 0 && b.y > 0;
        a = b;
    }
    return crossings == 1;
}

/**
 * @brief Rejects invalid controls and discontinuous closure settings before allocation.
 * @param path Supplied curve controls.
 * @param options Shape and topology constraints.
 * @param sides Resolved number of vertices per ring.
 * @return True when all input attributes can be interpolated.
 */
bool Valid(Path path, const TubeOptions& options, size_t sides) {
    if (path.size() < (options.closed_ ? 3u : 2u) || sides < 3 ||
        sides > std::min<size_t>(options.max_faces_, (UINT32_MAX - 1) / 4) ||
        !(options.rounding_.x >= 0 && options.rounding_.x <= 1 && options.rounding_.y >= 0 &&
          options.rounding_.y <= 1) ||
        (options.rounding_ != glm::vec2(0) &&
         (!options.round_segments_ || options.round_segments_ > (UINT32_MAX - 1) / 4 / sides)) ||
        !(options.inner_ratio_ >= 0 && options.inner_ratio_ < 1) ||
        !(options.end_scale_ > 0 && std::isfinite(options.end_scale_)) ||
        !(options.spiral_scale_ >= 0 && std::isfinite(options.spiral_scale_)) ||
        !std::isfinite(options.twist_) || !std::isfinite(options.spiral_phase_) ||
        !std::isfinite(options.spiral_offset_) || !std::isfinite(options.spiral_angle_)) {
        return false;
    }
    if (options.closed_ && (options.end_scale_ != 1 || !options.end_profile_.empty() ||
                            std::abs(std::remainder(options.twist_, kTurn)) > 1.e-5 ||
                            (options.spiral_offset_ != 0 &&
                             (options.spiral_scale_ != 1 ||
                              std::abs(std::remainder(options.spiral_angle_, kTurn)) > 1.e-5)))) {
        return false;
    }
    const auto valid = [sides](Profile profile) {
        return profile.empty() || (profile.size() == sides && ValidProfile(profile));
    };
    if (!valid(options.profile_) || !valid(options.end_profile_)) {
        return false;
    }
    for (const auto& point : path) {
        if (!(point.radius_ > 0 && std::isfinite(point.radius_)) || !std::isfinite(point.tilt_) ||
            !valid(point.profile_)) {
            return false;
        }
    }
    return true;
}

/**
 * @brief Chooses the section at each angular subdivision, with control overrides.
 * @param frame Current interpolated frame.
 * @param path Editable curve.
 * @param options Global section settings.
 * @param profile Default circle or supplied cross section.
 * @param side Angular index.
 * @return Local planar position before scaling.
 */
glm::vec2 Section(
    const TubeFrame&   frame,
    Path               path,
    const TubeOptions& options,
    Profile            profile,
    size_t             side) {
    const auto a     = path[frame.segment_].profile_;
    const auto b     = path[(frame.segment_ + 1) % path.size()].profile_;
    auto       point = profile[side];
    if (!options.end_profile_.empty()) {
        point = glm::mix(point, options.end_profile_[side], float(frame.distance_));
    }
    if (a.empty() && b.empty()) {
        return point;
    }
    return glm::mix(
        a.empty() ? point : a[side], b.empty() ? point : b[side], float(frame.fraction_));
}

/**
 * @brief Writes one outward ring of quads or the corresponding reversed inner wall.
 * @param soup Preallocated destination.
 * @param face First polygon of this band.
 * @param a Start of the current vertex ring.
 * @param b Start of the next vertex ring.
 * @param sides Number of sectors per ring.
 * @param v Start and end texture coordinates along the path.
 * @param inner True when winding must point into the bore.
 */
void Band(
    Soup&     soup,
    size_t    face,
    uint32_t  a,
    uint32_t  b,
    uint32_t  sides,
    glm::vec2 v,
    bool      inner) {
    auto        indices = soup.FacesIndices().View().data() + 4 * face;
    auto        uv      = soup.FacesVerticesUv().View();
    auto*       texture = uv.empty() ? nullptr : uv.data() + 4 * face;
    const float step    = 1.f / float(sides);
    for (uint32_t j = 0; j < sides; ++j) {
        const auto next  = j + 1 == sides ? 0 : j + 1;
        const auto left  = inner ? next : j;
        const auto right = inner ? j : next;
        indices[0]       = a + left;
        indices[1]       = a + right;
        indices[2]       = b + right;
        indices[3]       = b + left;
        indices += 4;
        if (texture) {
            const float u = j * step, w = next ? next * step : 1.f;
            texture[0] = {inner ? w : u, v.x};
            texture[1] = {inner ? u : w, v.x};
            texture[2] = {inner ? u : w, v.y};
            texture[3] = {inner ? w : u, v.y};
            texture += 4;
        }
    }
}

/**
 * @brief Allocates a packed surface once and fills its disjoint rows.
 * @param path Control attributes.
 * @param options Topology and texture options.
 * @param profile Resolved section template.
 * @param frames Ordered sections with torsion already removed.
 * @return A complete mesh, or null if the budget or geometry checks fail.
 */
std::shared_ptr<Soup>
Sweep(Path path, const TubeOptions& options, Profile profile, std::span<const TubeFrame> frames) {
    const size_t sides  = profile.size();
    const size_t rows   = frames.size();
    const bool   hollow = options.inner_ratio_ > 0;
    const bool   start  = !options.closed_ && options.cap_start_;
    const bool   end    = !options.closed_ && options.cap_end_;
    const size_t first  = hollow && start && !options.hole_start_;
    const size_t last   = rows - 1 - (hollow && end && !options.hole_end_);
    if (hollow && last <= first) {
        return {};
    }
    const size_t outside = rows - !options.closed_;
    const size_t inside  = hollow ? last - first + options.closed_ : 0;
    const size_t walls   = (outside + inside) * sides;
    const auto   outer   = [sides](size_t row) { return uint32_t(row * sides); };
    const auto   inner   = [=](size_t row) { return uint32_t((rows + row - first) * sides); };
    std::array<Detail::TubeCap, 4> caps;
    size_t                         count = 0;
    if (start) {
        const uint32_t bore = hollow && !first ? inner(0) : UINT32_MAX;
        caps[count++] = {0, outer(0), bore, true, options.rounding_.x, options.round_segments_};
        if (first) {
            caps[count++] = {first, inner(first), UINT32_MAX, false, 0, 0, options.inner_ratio_};
        }
    }
    if (end) {
        const uint32_t bore = hollow && last == rows - 1 ? inner(last) : UINT32_MAX;
        caps[count++]       = {
            rows - 1, outer(rows - 1), bore, false, options.rounding_.y, options.round_segments_};
        if (last != rows - 1) {
            caps[count++] = {last, inner(last), UINT32_MAX, true, 0, 0, options.inner_ratio_};
        }
    }

    const size_t body  = (rows + (hollow ? last - first + 1 : 0)) * sides;
    size_t       quads = walls, disks = 0, vertices = body;
    for (size_t i = 0; i < count; ++i) {
        const bool pole = caps[i].bore_ == UINT32_MAX;
        quads += (caps[i].Rings() + !pole) * sides;
        vertices += caps[i].Rings() * sides + pole;
        disks += pole;
    }
    const size_t faces   = quads + disks * sides;
    const size_t corners = 4 * quads + 3 * disks * sides;
    if (faces > options.max_faces_ || corners >= UINT32_MAX || vertices >= UINT32_MAX) {
        return {};
    }

    auto soup =
        std::make_shared<Soup>(vertices, 0, 0, 0, 0, corners, 0, faces, options.uv_ ? corners : 0);
    auto positions = soup->Vertices().View();
    auto degrees   = soup->FacesVerticesCount().View();
    std::fill_n(degrees.begin(), quads, 4u);
    std::fill(degrees.begin() + quads, degrees.end(), 3u);

    Base::ParallelFor(rows, std::max<size_t>(1, 2048 / sides), [&](size_t i) {
        const auto& frame = frames[i];
        const bool  bore  = hollow && i >= first && i <= last;
        const auto  x = frame.x_ * frame.radius_, y = frame.y_ * frame.radius_;
        for (size_t j = 0; j < sides; ++j) {
            const auto point        = Section(frame, path, options, profile, j);
            const auto delta        = x * double(point.x) + y * double(point.y);
            positions[outer(i) + j] = glm::vec3(frame.center_ + delta);
            if (bore) {
                positions[inner(i) + j] =
                    glm::vec3(frame.center_ + delta * double(options.inner_ratio_));
            }
        }
        if (i < outside) {
            const auto      next = i + 1 == rows ? 0 : i + 1;
            const glm::vec2 v(float(frame.distance_), next ? float(frames[next].distance_) : 1.f);
            Band(*soup, i * sides, outer(i), outer(next), sides, v, false);
            if (bore && i - first < inside) {
                Band(*soup, (outside + i - first) * sides, inner(i), inner(next), sides, v, true);
            }
        }
    });

    size_t                 quad = walls * 4, disk = quads * 4, vertex = body;
    std::vector<glm::vec2> section(count ? sides : 0);
    for (size_t i = 0; i < count; ++i) {
        const auto& cap   = caps[i];
        const auto& frame = frames[cap.row_];
        for (size_t j = 0; j < sides; ++j) {
            section[j] = Section(frame, path, options, profile, j);
        }
        if (!ValidProfile(section)) {
            return {};
        }
        cap.Emit(*soup, frame, section, options.inner_ratio_, vertex, quad, disk);
    }
    if (vertex != vertices || quad != 4 * quads || disk != corners) {
        return {};
    }
    const bool closed = options.closed_ || (start && end);
    /*
     * Both checks only read finished buffers. Start the serial fan traversal
     * first so it can overlap tree construction and the parallel pair queries.
     */
    bool manifold = false;
    if (faces >= 1024 && Base::Concurrency() > 1) {
        Base::TaskGroup validation;
        validation.Run([&] { manifold = soup->IsManifoldSurface(closed); });
        const bool embedded = Detail::EmbeddedTube(*soup);
        validation.Wait();
        return manifold && embedded ? soup : nullptr;
    }
    return soup->IsManifoldSurface(closed) && Detail::EmbeddedTube(*soup) ? soup : nullptr;
}

}

/**
 * @brief Expands a constant-radius path into editable controls.
 * @param path Centerline in object space.
 * @param radius Common section radius.
 * @param options Sampling and surface settings.
 * @return Checked mesh, or null on invalid geometry.
 */
std::shared_ptr<Soup>
Tube::Build(std::span<const glm::vec3> path, float radius, const TubeOptions& options) {
    if (path.size() > options.max_faces_ || !(radius > 0 && std::isfinite(radius))) {
        return {};
    }
    std::vector<TubePoint> points;
    points.reserve(path.size());
    for (auto position : path) {
        points.push_back({position, radius});
    }
    return Build(points, options);
}

/**
 * @brief Builds a tube with a single reusable section template.
 * @param path Ordered editable controls.
 * @param options Optional density, shape and topology overrides.
 * @return Checked mesh, or null on invalid geometry.
 */
std::shared_ptr<Soup> Tube::Build(std::span<const TubePoint> path, const TubeOptions& options) {
    const size_t sides = options.profile_.empty() ? options.sides_ : options.profile_.size();
    if (!Valid(path, options, sides)) {
        return {};
    }
    std::vector<TubeFrame> frames;
    if (!Detail::SampleTube(path, options, sides, frames)) {
        return {};
    }
    if (!options.profile_.empty()) {
        return Sweep(path, options, options.profile_, frames);
    }
    std::vector<glm::vec2> circle(sides);
    for (size_t j = 0; j < sides; ++j) {
        const double angle = kTurn * j / sides;
        circle[j]          = {float(std::cos(angle)), float(std::sin(angle))};
    }
    return Sweep(path, options, circle, frames);
}

}
