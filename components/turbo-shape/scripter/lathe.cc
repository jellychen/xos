/**
 * @file lathe.cc
 * @brief Builds closed surfaces of revolution and capped tubes with optional rounded ends.
 */

#include "modules.h"

#include "lathe/performer.h"
#include "lathe/tube.h"

namespace XOS::TS::Scripter::Detail {

/**
 * @brief Registers native cubic profiles and swept centerlines.
 * @param module Python package receiving the bindings.
 * @param types Native classes registered in the same interpreter.
 * @throws std::exception If the interpreter rejects a binding.
 */
void BindLathe(const Py::Object& module, Types& types) {
    const auto& type = types.soup_;
    module
        .Bind(
            "revolve",
            [type](const std::vector<std::array<float, 2>>& profile, const Py::Arguments& args) {
                CheckArguments(args, {"segments", "steps"});
                if (profile.size() < 4 || (profile.size() - 1) % 3) {
                    throw std::invalid_argument(
                        "expected a start point and three points per cubic");
                }
                Lathe::Path path;
                path.MoveTo(profile[0][0], profile[0][1]);
                for (size_t i = 1; i < profile.size(); i += 3) {
                    const auto& a = profile[i];
                    const auto& b = profile[i + 1];
                    const auto& c = profile[i + 2];
                    path.BezierTo(a[0], a[1], b[0], b[1], c[0], c[1]);
                }
                return SolidSoup(
                    type,
                    Lathe::Performer::Do(
                        path, args.GetOr(0, "segments", 8u), args.GetOr(1, "steps", 32u)));
            })
        .Bind("tube", [type](const Points& path, float radius, const Py::Arguments& args) {
            CheckArguments(
                args,
                {"sides",
                 "divisions",
                 "closed",
                 "rounding",
                 "round_segments",
                 "inner_ratio",
                 "uv",
                 "twist"});
            Lathe::TubeOptions options;
            options.sides_          = args.GetOr(0, "sides", options.sides_);
            options.divisions_      = args.GetOr(1, "divisions", options.divisions_);
            options.closed_         = args.GetOr(2, "closed", options.closed_);
            const auto rounding     = args.GetOr<std::array<float, 2>>(3, "rounding", {});
            options.rounding_       = {rounding[0], rounding[1]};
            options.round_segments_ = args.GetOr(4, "round_segments", options.round_segments_);
            options.inner_ratio_    = args.GetOr(5, "inner_ratio", options.inner_ratio_);
            options.uv_             = args.GetOr(6, "uv", options.uv_);
            options.twist_          = args.GetOr(7, "twist", options.twist_);
            std::vector<glm::vec3> positions;
            positions.reserve(path.size());
            for (const auto& point : path) {
                positions.push_back(Vector(point));
            }
            return SolidSoup(type, Lathe::Tube::Build(positions, Positive(radius), options));
        });
}

}
