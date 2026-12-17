/**
 * @file
 * @brief Exports shared triangular benchmark fixtures for reproducing external comparisons.
 */

#ifndef BENCHMARK_PRINTER_SLICER_WRITE_STL_H
#define BENCHMARK_PRINTER_SLICER_WRITE_STL_H

#include "fixtures.h"

#include <bit>
#include <filesystem>
#include <fstream>

#include <glm/geometric.hpp>

namespace XOS::PrinterSlicer::Tests {

/**
 * @brief Writes one number as little-endian bytes in a binary STL.
 * @param output Destination stream.
 * @param value Bits of an unsigned integer or IEEE 754 float.
 */
inline void WriteWord(std::ostream& output, std::uint32_t value) {
    for (unsigned shift = 0; shift < 32; shift += 8) {
        output.put(static_cast<char>((value >> shift) & 0xffu));
    }
}

/**
 * @brief Writes the shared input in the STL format accepted by external slicers.
 * @param output Binary stream receiving a single self-delimiting STL.
 * @param model Fixture already quantized to STL precision.
 */
inline void WriteStl(std::ostream& output, const Fixture& model) {
    constexpr std::array<char, 80> kHeader{
        'P', 'r', 'i', 'n', 't', 'e', 'r', ' ', 'S', 'l', 'i', 'c', 'e', 'r'};
    output.write(kHeader.data(), kHeader.size());
    WriteWord(output, static_cast<std::uint32_t>(model.triangles_.size()));
    for (const auto& face : model.triangles_) {
        const auto a      = model.vertices_[face[0]];
        const auto b      = model.vertices_[face[1]];
        const auto c      = model.vertices_[face[2]];
        const auto normal = glm::normalize(glm::cross(b - a, c - a));
        for (const auto point : {normal, a, b, c}) {
            for (const double coordinate : {point.x, point.y, point.z}) {
                WriteWord(output, std::bit_cast<std::uint32_t>(static_cast<float>(coordinate)));
            }
        }
        output.put(0).put(0);
    }
}

/**
 * @brief Saves one binary mesh for another slicer.
 * @param file Destination for the fixture.
 * @param model Fixture already quantized to STL precision.
 * @return True when the file was fully written.
 */
inline bool WriteStl(const std::filesystem::path& file, const Fixture& model) {
    std::ofstream output(file, std::ios::binary);
    WriteStl(output, model);
    output.close();
    return static_cast<bool>(output);
}

}

#endif
