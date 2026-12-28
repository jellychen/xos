/**
 * @file tile-tape.cc
 * @brief Compare two resident tile maps and their branched reverse pass to Warp CPU.
 */

#include <parallix/core/nodes/tile-view.h>
#include <parallix/core/tape.h>

#include <array>
#include <bit>
#include <cstdint>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace XOS::Parallix {
namespace {

using Columns = std::array<std::vector<float>, 8>;

/**
 * @brief Check a shared transpose, a repeated intermediate and a direct leaf contribution.
 * @param computer Explicit resident execution target.
 * @param data Three input columns, two primals and three independent gradients.
 * @param seed Input generation seed for the report.
 * @throws std::runtime_error For unintended transfers, incorrect results or dispatch failures.
 */
void Check(const Computer& computer, const Columns& data, std::uint32_t seed) {
    const auto x       = computer.Upload(data[0]);
    const auto y       = computer.Upload(data[1]);
    const auto weights = computer.Upload(data[2]);
    const auto start   = computer.ArrayTransfers();
    Tape       tape(computer);
    const auto p            = tape.Map(x, y, [](Value a, Value b) {
        return TileTranspose(TileReshape(a, {8, 8}) * TileReshape(b, {8, 8}));
    });
    const auto out          = tape.Map(p, x, [](Value a, Value b) {
        const auto grid = TileReshape(a, {8, 8});
        return grid * grid + TileReshape(b, {8, 8});
    });
    const auto recorded     = computer.ArrayTransfers();
    const auto [dx, dy, dp] = tape.Gradients(out, std::array{x, y, p}, weights);
    const auto batches      = computer.ArrayTransfers().submissions_ - recorded.submissions_;
    const auto reused       = computer.Map(dx, dy, [](Value a, Value b) { return a + b; });
    const auto pending      = computer.ArrayTransfers();
    if (pending.downloaded_bytes_ != start.downloaded_bytes_ ||
        pending.uploaded_bytes_ != start.uploaded_bytes_ ||
        (recorded.submissions_ > start.submissions_ && batches != 1)) {
        throw std::runtime_error("Unexpected tile tape staging or reverse submission count");
    }

    /*
     * Do not fetch any intermediate until all dependent kernels have run.
     * The extra resident sum checks reuse separately from the Warp words.
     */
    const auto outputs = std::array{p, out, dx, dy, dp, reused};
    const auto count   = data.front().size();
    for (std::size_t i = 0; i < outputs.size(); ++i) {
        const auto actual = outputs[i].Get();
        for (std::size_t j = 0; j < count; ++j) {
            const auto expected = i == 5 ? data[5][j] + data[6][j] : data[3 + i][j];
            if (std::bit_cast<std::uint32_t>(actual.at(j)) !=
                std::bit_cast<std::uint32_t>(expected)) {
                throw std::runtime_error(
                    "Tile tape mismatch at column " + std::to_string(i) + " lane " +
                    std::to_string(j));
            }
        }
    }
    if (computer.ArrayTransfers().downloaded_bytes_ !=
        start.downloaded_bytes_ + outputs.size() * count * sizeof(float)) {
        throw std::runtime_error("Unexpected tile tape download size");
    }
    /*
     * A short result occupies the first eight lanes of each workgroup.
     * Seven valid inputs in the tail contribute to just its first row.
     */
    const auto ones = computer.Upload(std::vector<float>(71, 1.f));
    Tape       rows(computer);
    const auto sums   = rows.Map(ones, [](Value a) { return TileSum(TileReshape(a, {8, 8}), 1); });
    const auto slopes = rows.Gradient(sums, ones);
    const auto values = sums.Get();
    if (slopes.Get() != std::vector<float>(71, 1.f)) {
        throw std::runtime_error("Short tile tape gradient mismatch");
    }
    for (unsigned i = 0; i < 71; ++i) {
        if (values.at(i) != (i < 8 ? 8.f : i == 64 ? 7.f : 0.f)) {
            throw std::runtime_error("Short tile tape padding mismatch");
        }
    }
    const auto& target = computer.Target();
    std::cout << "PARALLIX_TILE_TAPE," << Name(target.backend_) << ',' << target.index_ << ','
              << count / 64 << ',' << seed << ',' << 5 * count << ',' << count << ',' << batches
              << ",0,0" << std::endl;
}
}  // namespace
}  // namespace XOS::Parallix

/**
 * @brief Read a complete Warp fixture and check every selected device.
 * @param argc Number of arguments.
 * @param argv Optional cpu or all mode and fixture path.
 * @return Zero after all checks pass.
 */
int main(int argc, char** argv) {
    using namespace XOS::Parallix;
    try {
        const std::string_view mode = argc > 1 ? argv[1] : "cpu";
        if (argc > 3 || (mode != "cpu" && mode != "all")) {
            throw std::invalid_argument("Expected cpu or all and an optional fixture");
        }
        std::ifstream stream(argc == 3 ? argv[2] : "benchmark/parallix/tile-tape-reference.txt");
        std::uint64_t groups = 0, seed = 0;
        if (!(stream >> groups >> seed) || groups == 0 || groups > 4096 || seed > UINT32_MAX) {
            throw std::runtime_error("Invalid tile tape header");
        }
        Columns data;
        for (std::size_t j = 0; j < groups * 64; ++j) {
            for (auto& column : data) {
                std::uint64_t bits = 0;
                if (!(stream >> bits) || bits > UINT32_MAX) {
                    throw std::runtime_error("Incomplete tile tape fixture");
                }
                column.push_back(std::bit_cast<float>(static_cast<std::uint32_t>(bits)));
            }
        }
        if ((stream >> std::ws).peek() != std::char_traits<char>::eof()) {
            throw std::runtime_error("Trailing tile tape data");
        }
        Check(Computer(Backend::CPU), data, static_cast<std::uint32_t>(seed));
        if (mode == "all") {
            for (const auto& device : Devices()) {
                if (device.backend_ != Backend::CPU && !IsTensorBackend(device.backend_)) {
                    Check(Computer(device), data, static_cast<std::uint32_t>(seed));
                }
            }
        }
        std::cout << "Tile tape checks passed\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
