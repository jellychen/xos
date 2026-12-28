/**
 * @file spectrum.cc
 * @brief Evaluate spectral nodes for ray shading and filtered forward previews.
 */

#include "spectrum.h"

#include <glm/common.hpp>
#include <glm/geometric.hpp>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace XOS::Nerion::Detail {
namespace {

/*
 * CIE 1931 2 degree XYZ standard observer, DOI 10.25039/CIE.DS.xvudnb9b.
 * Every fifth sample from 380 to 780 nm, quantized in units of 0.0001.
 */
constexpr std::array<std::array<std::uint16_t, 3>, 81> kObserver{
    {{14, 0, 65},        {22, 1, 105},       {42, 1, 201},       {76, 2, 362},
     {143, 4, 679},      {232, 6, 1102},     {435, 12, 2074},    {776, 22, 3713},
     {1344, 40, 6456},   {2148, 73, 10391},  {2839, 116, 13856}, {3285, 168, 16230},
     {3483, 230, 17471}, {3481, 298, 17826}, {3362, 380, 17721}, {3187, 480, 17441},
     {2908, 600, 16692}, {2511, 739, 15281}, {1954, 910, 12876}, {1421, 1126, 10419},
     {956, 1390, 8130},  {580, 1693, 6162},  {320, 2080, 4652},  {147, 2586, 3533},
     {49, 3230, 2720},   {24, 4073, 2123},   {93, 5030, 1582},   {291, 6082, 1117},
     {633, 7100, 782},   {1096, 7932, 573},  {1655, 8620, 422},  {2257, 9149, 298},
     {2904, 9540, 203},  {3597, 9803, 134},  {4334, 9950, 87},   {5121, 10000, 57},
     {5945, 9950, 39},   {6784, 9786, 27},   {7621, 9520, 21},   {8425, 9154, 18},
     {9163, 8700, 17},   {9786, 8163, 14},   {10263, 7570, 11},  {10567, 6949, 10},
     {10622, 6310, 8},   {10456, 5668, 6},   {10026, 5030, 3},   {9384, 4412, 2},
     {8544, 3810, 2},    {7514, 3210, 1},    {6424, 2650, 0},    {5419, 2170, 0},
     {4479, 1750, 0},    {3608, 1382, 0},    {2835, 1070, 0},    {2187, 816, 0},
     {1649, 610, 0},     {1212, 446, 0},     {874, 320, 0},      {636, 232, 0},
     {468, 170, 0},      {329, 119, 0},      {227, 82, 0},       {158, 57, 0},
     {114, 41, 0},       {81, 29, 0},        {58, 21, 0},        {41, 15, 0},
     {29, 10, 0},        {20, 7, 0},         {14, 5, 0},         {10, 4, 0},
     {7, 2, 0},          {5, 2, 0},          {3, 1, 0},          {2, 1, 0},
     {2, 1, 0},          {1, 0, 0},          {1, 0, 0},          {1, 0, 0},
     {0, 0, 0}}
};

/*
 * Least-squares fits to 32 linear emission measurements per interval in Blender 5.1.2.
 * Columns are the first kelvin value, two quadratics divided by kilokelvin
 * (red and green), and a cubic (blue). The low-temperature bands retain
 * signed channels measured through the unit slab in volume-spectrum.py.
 */
constexpr std::array<std::array<float, 11>, 7> kTemperatures{
    {{8.0000000000e+02f,
      1.6191928356e+00f,
      5.0299535903e+00f,
      -2.0501067954e+00f,
      -4.8900084578e-01f,
      -7.5579517364e-02f,
      6.0433022627e-01f,
      -4.0815404429e-03f,
      -9.7055522013e-02f,
      -4.8580897419e-02f,
      5.9696725189e-02f},
     {9.6500000000e+02f,
      2.4884555869e+00f,
      3.2262139159e+00f,
      -1.1133085435e+00f,
      -7.5599308681e-01f,
      4.7830387532e-01f,
      3.1673117438e-01f,
      2.8926418420e-02f,
      -1.9848973300e-01f,
      5.5488966287e-02f,
      2.4047186741e-02f},
     {1.1670000000e+03f,
      3.3414297558e+00f,
      1.7648717223e+00f,
      -4.8655298193e-01f,
      -1.0236375257e+00f,
      9.3665899927e-01f,
      1.2022469258e-01f,
      9.1070332359e-02f,
      -3.5661754738e-01f,
      1.8986713168e-01f,
      -1.4091907954e-02f},
     {1.4490000000e+03f,
      4.0946221743e+00f,
      7.2572612584e-01f,
      -1.2744501311e-01f,
      -1.2657137616e+00f,
      1.2705457085e+00f,
      4.8732145448e-03f,
      1.5672412289e-01f,
      -4.9321236399e-01f,
      2.8482270390e-01f,
      -3.6146230071e-02f},
     {1.9020000000e+03f,
      4.6702792828e+00f,
      1.2670415990e-01f,
      2.9125691863e-02f,
      -1.4252939208e+00f,
      1.4397282145e+00f,
      -4.0115120473e-02f,
      -2.2276314985e-02f,
      -2.5054499920e-01f,
      1.7536012441e-01f,
      -1.9707666656e-02f},
     {3.3150000000e+03f,
      4.5950939724e+00f,
      1.5034419774e-01f,
      2.8749639743e-02f,
      -1.1755486000e+00f,
      1.3040804128e+00f,
      -2.1637822118e-02f,
      -7.3808034006e-01f,
      3.8621820759e-01f,
      -1.6422017469e-02f,
      -1.6196868554e-04f},
     {6.3650000000e+03f,
      3.7871743876e+00f,
      3.9907589830e-01f,
      9.3590764413e-03f,
      -5.0080012026e-01f,
      1.0909877961e+00f,
      -4.5983256759e-03f,
      -7.5233327073e-01f,
      4.2409745569e-01f,
      -2.7307792771e-02f,
      6.7264714033e-04f}}
};

/**
 * @brief Evaluate the closed form for one temperature band.
 * @param kelvin Input temperature before band selection.
 * @return Relative linear RGB radiance.
 */
glm::vec3 SignedThermal(float kelvin) noexcept {
    if (!(kelvin >= 800.f)) {
        return {5.41329432f, -0.20319443f, -0.08225345f};
    }
    if (kelvin >= 12000.f) {
        return {0.826295495f, 0.994508f, 1.56630766f};
    }

    /*
     * Search the seven bands from the warmest end. Scale before evaluation
     * to keep the powers of temperature close to unity.
     */
    std::size_t index = 0;
    while (index + 1 < kTemperatures.size() && kelvin >= kTemperatures[index + 1][0]) {
        ++index;
    }
    const auto& c = kTemperatures[index];
    const float k = kelvin * 0.001f;
    return {
        (c[1] + k * (c[2] + k * c[3])) / k,
        (c[4] + k * (c[5] + k * c[6])) / k,
        c[7] + k * (c[8] + k * (c[9] + k * c[10]))};
}

/**
 * @brief Limit the standalone color and forward table to displayable primaries.
 * @param kelvin Temperature before endpoint handling.
 * @return Nonnegative linear RGB, preserving values above one.
 */
glm::vec3 Thermal(float kelvin) noexcept {
    return glm::max(SignedThermal(kelvin), 0.f);
}

/**
 * @brief Interpolate XYZ samples and convert with the D65 linear sRGB matrix.
 * @param nanometers Wavelength in nanometers.
 * @return Signed linear RGB before the wavelength node's intensity scale.
 */
glm::vec3 Monochromatic(float nanometers) noexcept {
    /*
     * Match truncation toward zero just below 380 nm. Check the open
     * interval before casting so infinities and NaNs never become indices.
     */
    const float position = (nanometers - 380.f) * 0.2f;
    if (!(position > -1.f && position < 80.f)) {
        return {};
    }

    /*
     * Decode two adjacent triples before interpolating. Transform the blended
     * XYZ value so clipping never distorts the interval between adjacent knots.
     */
    const auto i   = static_cast<int>(position);
    const auto xyz = [](int index) {
        const auto& sample = kObserver[index];
        return glm::vec3(sample[0], sample[1], sample[2]) * 0.0001f;
    };
    const auto a = xyz(i);
    const auto v = a + (position - i) * (xyz(i + 1) - a);
    return {
        glm::dot(v, {3.24096994f, -1.53738318f, -0.49861076f}),
        glm::dot(v, {-0.96924364f, 1.8759675f, 0.04155506f}),
        glm::dot(v, {0.05563008f, -0.20397696f, 1.05697151f})};
}

/**
 * @brief Round the bounded wavelength lookup to the forward texture format.
 * @param rgb Linear color before display scaling.
 * @return RGB rounded to half precision.
 */
glm::vec3 RoundSpectrum(glm::vec3 rgb) noexcept {
    for (int channel = 0; channel < 3; ++channel) {
        rgb[channel] = glm::unpackHalf1x16(glm::packHalf1x16(rgb[channel]));
    }
    return rgb;
}

/**
 * @brief Sample at normalized texture coordinates with a half-texel center offset.
 * @tparam Evaluate Color function at one sample position.
 * @tparam First Minimum spectral input.
 * @tparam Span Width of the spectral input interval.
 * @tparam Half Use half-float texels and eight fractional bits for the filter weight.
 * @param value Unnormalized input.
 * @return Linear interpolation with edge clamping, as in the forward spectrum texture.
 */
template <auto Evaluate, int First, int Span, bool Half = false>
glm::vec3 Filtered(float value) noexcept {
    /*
     * Build the table once per spectral operator, shared across graphs and workers.
     */
    static const auto kTable = [] {
        std::array<glm::vec3, 257> samples;
        for (std::size_t i = 0; i < samples.size(); ++i) {
            samples[i] = Evaluate(First + (float(Span) / samples.size()) * i);
            if constexpr (Half) {
                samples[i] = RoundSpectrum(samples[i]);
            }
        }
        return samples;
    }();
    const float u = (value - First) / Span;
    const float x = std::clamp(u * kTable.size() - 0.5f, 0.f, float(kTable.size() - 1));
    if (!(x > 0.f)) {
        return kTable.front();
    }
    const auto i = static_cast<std::size_t>(x);
    const auto j = std::min(i + 1, kTable.size() - 1);
    if constexpr (Half) {
        const float weight = glm::roundEven((x - i) * 256.f) / 256.f;
        return RoundSpectrum(glm::mix(kTable[i], kTable[j], weight));
    }
    return glm::mix(kTable[i], kTable[j], x - i);
}

}  // namespace

/**
 * @brief Evaluate continuous thermal radiance or sample its forward approximation.
 * @param kelvin Absolute temperature before endpoint handling.
 * @param forward Filter only when rasterizing a varying thermal input.
 * @return Scene-linear RGB relative to the thermal node's normalization.
 */
glm::vec3 BlackbodyColor(float kelvin, bool forward) noexcept {
    return forward ? Filtered<Thermal, 800, 11200>(kelvin) : Thermal(kelvin);
}

/**
 * @brief Evaluate the unclipped spectral color of a thermal volume source.
 * @param kelvin Temperature before endpoint handling.
 * @return Signed linear RGB excluding the fourth-power intensity.
 */
glm::vec3 VolumeBlackbodyColor(float kelvin) noexcept {
    /*
     * Unit-depth emission and the standalone spectrum have slightly
     * different RGB gains. Derive each ratio over the positive channels
     * of the seven bands, independently of the temperature test set.
     */
    constexpr glm::vec3 kVolumeGain{1.00015845f, 0.99997588f, 0.99975972f};
    return SignedThermal(kelvin) * kVolumeGain;
}

/**
 * @brief Evaluate a monochromatic light signal in the selected shading mode.
 * @param nanometers Input wavelength expressed in nanometers.
 * @param forward Apply filtered spectral lookup and bound the forward output.
 * @return Nonnegative scene-linear RGB.
 */
glm::vec3 WavelengthColor(float nanometers, bool forward) noexcept {
    /*
     * The forward texture stores unscaled RGB. Apply the intensity factor
     * after filtering so half precision acts on the same range as the GPU.
     */
    if (forward) {
        const auto rgb = Filtered<Monochromatic, 380, 400, true>(nanometers);
        return glm::clamp(rgb / 2.52f, 0.f, 1.f);
    }
    return glm::max(Monochromatic(nanometers), 0.f) / 2.52f;
}

}  // namespace XOS::Nerion::Detail
