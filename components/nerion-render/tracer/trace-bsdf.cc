/**
 * @file trace-bsdf.cc
 * @brief Shared diffuse and microfacet reflection evaluation and importance sampling.
 */

#include "trace-bsdf.h"
#include "trace-anisotropy.h"
#include "../scene/image-sampler.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <numbers>

namespace XOS::Nerion::Detail {
namespace {

/**
 * @brief Angular normalization constant used by the scattering densities.
 */
constexpr float kPi = std::numbers::pi_v<float>;

/**
 * @brief Compute mixture probabilities for diffuse, base gloss and clearcoat.
 * @param surface Material scattering parameters.
 * @return Probabilities summing to one.
 */
glm::vec3 LobeWeights(const TraceSurface& surface) noexcept {
    constexpr glm::vec3 kLuminance{0.2126f, 0.7152f, 0.0722f};
    const auto          color = glm::mix(surface.specular_, surface.color_, surface.metalness_);
    const glm::vec3     weights{
        glm::dot((1 - surface.metalness_) * surface.color_ + surface.sheen_, kLuminance),
        glm::dot(color, kLuminance) * 2,
        surface.coat_ * 0.15f};
    const auto sum = weights.x + weights.y + weights.z;
    return sum > 0 ? weights / sum : glm::vec3{1, 0, 0};
}

/**
 * @brief Evaluate one-sided GGX masking for a perturbed diffuse normal.
 * @param surface Shading frame and variance measured from the unperturbed normal.
 * @param outgoing Light or continuation direction, pointing away from the surface.
 * @return Attenuation of the diffuse contribution without changing its sampling density.
 */
float BumpVisibility(const TraceSurface& surface, glm::vec3 outgoing) noexcept {
    if (surface.bump_alpha_squared_ < 0) {
        return 1.f;
    }

    // Reject diffuse light below the original surface, including nearly grazing rays.
    const float projected = glm::dot(surface.smooth_normal_, outgoing);
    if (projected <= 1.e-6f) {
        return 0.f;
    }

    // The projected GGX width determines the visible fraction of the diffuse lobe.
    const float squared = std::min(1.f, projected * projected);
    const float root    = std::sqrt(squared + surface.bump_alpha_squared_ * (1 - squared));
    return (2 * projected) / (projected + root);
}

/**
 * @brief Evaluate energy-preserving rough diffuse with the same albedo fit as Nerion PBR.
 * @param surface Authored base reflectance and diffuse roughness.
 * @param nv Cosine of the view direction with the base normal.
 * @param nl Cosine of the light direction with the base normal.
 * @param alignment Dot product of the view and light directions.
 * @return Diffuse BRDF before Fresnel and metallic weighting.
 */
glm::vec3
RoughTraceDiffuse(const TraceSurface& surface, float nv, float nl, float alignment) noexcept {
    const auto roughness = surface.diffuse_roughness_;
    if (roughness < 1.e-5f) {
        return surface.color_ / kPi;
    }

    /*
     * Integrate Fujii's tangential term in projected solid angle.
     * Rewriting (1 - sin^3) / cos avoids cancellation at grazing angles.
     */
    constexpr float kPeak    = 0.5f * kPi - 2.f / 3.f;
    constexpr float kMean    = (2.f * kPi - 5.6f) / 3.f;
    const auto      residual = [](float cosine) {
        const float c     = std::clamp(cosine, 0.f, 1.f);
        const float s     = std::sqrt((1.f - c) * (1.f + c));
        const float ratio = c * (1.f + s * s / (1.f + s));
        const float g     = s * (std::acos(c) - c * s + (2.f / 3.f) * (ratio - 1.f));
        return std::max(kPeak - g, 0.f) / (kPeak - kMean);
    };
    const float amplitude = 1.f / (kPi + roughness * kPeak);
    float       tangent   = alignment - nl * nv;
    if (tangent > 0.f) {
        tangent /= std::max(nl, nv);
    }
    /*
     * Only the multiple-scattering albedo is saturated. Cancel the
     * common sigma before dividing by the average energy loss so the
     * smooth limit remains well conditioned even for bright closures.
     */
    const float single = amplitude * (1.f + roughness * tangent);
    const float loss   = roughness * amplitude * (kPeak - kMean);
    const float bounce = (loss * (1.f - loss) / kPi) * residual(nv) * residual(nl);
    const auto  albedo = glm::clamp(surface.color_, 0.f, 1.f);
    return surface.color_ * (single + bounce * albedo * albedo / (1.f - albedo * loss));
}

/**
 * @brief Layer Nerion's Charlie sheen over the base reflection.
 * @param surface Authored fiber color and roughness.
 * @param base Combined diffuse and gloss before adding sheen.
 * @param nv Cosine of the view direction with the base normal.
 * @param nl Cosine of the light direction with the base normal.
 * @param nh Cosine of the half vector with the base normal.
 * @return Layered BRDF with Neubelt masking and fitted energy attenuation.
 */
glm::vec3 ApplyTraceSheen(
    const TraceSurface& surface,
    glm::vec3           base,
    float               nv,
    float               nl,
    float               nh) noexcept {
    const auto strength = std::max({surface.sheen_.r, surface.sheen_.g, surface.sheen_.b});
    if (!(strength > 0)) {
        return base;
    }
    const auto roughness = surface.sheen_roughness_;
    const auto squared   = roughness * roughness;
    const auto inverse   = 1 / (roughness + 0.1f);
    const auto slope     = -1.9362f + 1.0678f * roughness + 0.4573f * squared - 0.8469f * inverse;
    const auto offset    = -0.6014f + 0.5538f * roughness - 0.4670f * squared - 0.1255f * inverse;
    const auto absorbed  = strength * std::min(std::exp(slope * std::min(nv, nl) + offset), 1.0f);
    const auto alpha     = 1 / squared;
    const auto distribution =
        (2 + alpha) * std::pow(std::max(1 - nh * nh, 0.0078125f), 0.5f * alpha) / (2 * kPi);
    const auto visibility = 0.25f / std::max(nl + nv - nl * nv, 0.25f);
    return base * (1 - absorbed) + surface.sheen_ * distribution * visibility;
}

/**
 * @brief Evaluate the GGX normal density and correlated Smith visibility.
 * @param roughness Perceptual roughness.
 * @param nv Cosine of the view direction with the normal.
 * @param nl Cosine of the light direction with the normal.
 * @param normal Oriented surface normal.
 * @param half Unit half vector.
 * @return Distribution in X, visibility in Y and reflected visible-normal density in Z.
 */
glm::vec3
EvaluateGgx(float roughness, float nv, float nl, glm::vec3 normal, glm::vec3 half) noexcept {
    const auto alpha  = roughness * roughness;
    const auto alpha2 = alpha * alpha;
    // Retain the squared sine even when the half-angle cosine rounds to one.
    const auto tangent      = glm::cross(normal, half);
    const auto denominator  = alpha2 + (1 - alpha2) * glm::dot(tangent, tangent);
    const auto distribution = alpha2 / (kPi * denominator * denominator);
    const auto viewMask     = std::sqrt(nv * nv * (1 - alpha2) + alpha2);
    const auto a            = nl * viewMask;
    const auto b            = nv * std::sqrt(nl * nl * (1 - alpha2) + alpha2);
    return {distribution, 0.5f / (a + b), distribution / (2 * (nv + viewMask))};
}

/**
 * @brief Match GGX sampling and evaluation to the authored anisotropy axes.
 * @param surface Surface with a normalized authored tangent.
 * @param view Unit view direction.
 * @param light Unit light direction.
 * @param half Unit half vector.
 * @return Distribution, masked visibility and reflected-direction density.
 */
glm::vec3 EvaluateAnisotropicGgx(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           light,
    glm::vec3           half) noexcept {
    const auto n               = surface.normal_;
    const auto tangent         = surface.tangent_;
    const auto bitangent       = glm::cross(n, tangent);
    const auto [ax, ay]        = GgxWidths(surface.roughness_, surface.anisotropy_);
    const auto hx              = glm::dot(half, tangent) / ax;
    const auto hy              = glm::dot(half, bitangent) / ay;
    const auto hz              = glm::dot(half, n);
    const auto d               = hx * hx + hy * hy + hz * hz;
    const auto distribution    = 1 / (kPi * ax * ay * d * d);
    const auto nv              = glm::dot(n, view);
    const auto nl              = glm::dot(n, light);
    const auto projectedLength = [&](glm::vec3 direction, float cosine) {
        const auto x = ax * glm::dot(tangent, direction);
        const auto y = ay * glm::dot(bitangent, direction);
        return std::sqrt(x * x + y * y + cosine * cosine);
    };
    const auto sv = projectedLength(view, nv);
    const auto sl = projectedLength(light, nl);
    return {distribution, 0.5f / (nl * sv + nv * sl), distribution / (2 * (nv + sv))};
}

/**
 * @brief Approximate RGB thin-film interference using three representative wavelengths.
 * @param surface Film IOR, thickness in nanometers and authored intensity.
 * @param fresnel Existing base-lobe Fresnel reflectance.
 * @param cosine View cosine of the half vector.
 * @return Fresnel reflectance with the authored thin-film modulation.
 */
glm::vec3 ApplyThinFilm(const TraceSurface& surface, glm::vec3 fresnel, float cosine) noexcept {
    if (!(surface.film_ > 0 && surface.film_thickness_ > 0)) {
        return fresnel;
    }
    constexpr glm::vec3 kWavelengths{610.0f, 550.0f, 460.0f};
    const auto          eta = surface.film_ior_;
    const auto transmitted  = std::sqrt(std::max(0.0f, 1 - (1 - cosine * cosine) / (eta * eta)));
    const auto interface =
        (cosine - eta * transmitted) / std::max(1e-6f, cosine + eta * transmitted);
    const auto internal = glm::sqrt(glm::clamp(fresnel, 0.0f, 1.0f));
    const auto phase    = (4 * kPi * eta * surface.film_thickness_ * transmitted) / kWavelengths;
    const auto cross    = 2.0f * interface * internal * glm::cos(phase);
    const auto reflection =
        (interface * interface + internal * internal + cross) /
        glm::max(1.0f + interface * interface * internal * internal + cross, glm::vec3{1e-6f});
    return glm::mix(fresnel, glm::clamp(reflection, 0.0f, 1.0f), surface.film_);
}

/**
 * @brief Align the fiber transform with the view projected into the tangent plane.
 * @param normal Unit shading normal.
 * @param view Unit direction toward the previous vertex.
 * @return A unit tangent with a deterministic frame at either pole.
 */
glm::vec3 FiberTangent(glm::vec3 normal, glm::vec3 view) noexcept {
    /*
     * Computing the bitangent first avoids subtracting nearly parallel vectors.
     */
    auto side = glm::cross(normal, view);
    if (glm::dot(side, side) < 1.e-12f) {
        side = std::abs(normal.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    }
    return glm::normalize(glm::cross(side, normal));
}

/**
 * @brief Transform a local direction around Z into a frame formed around the normal.
 * @param direction Sample in the hemisphere frame.
 * @param normal Unit world normal.
 * @return World direction.
 */
glm::vec3 ToWorld(glm::vec3 direction, glm::vec3 normal) noexcept {
    const auto axis    = std::abs(normal.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const auto tangent = glm::normalize(glm::cross(axis, normal));
    return tangent * direction.x + glm::cross(normal, tangent) * direction.y + normal * direction.z;
}

/**
 * @brief Sample a GGX microfacet visible from the current path direction.
 * @param surface Material normal and anisotropy axes.
 * @param view Unit direction toward the previous vertex.
 * @param radial Sine and cosine of a uniformly sampled azimuth.
 * @param elevation Uniform sample used to draw a point on the projected disk.
 * @param roughness Perceptual roughness for the selected lobe.
 * @param coat Whether to use the independent isotropic clearcoat normal.
 * @param isotropic Suppress the reflective tangent stretch for a separate glass lobe.
 * @return Visible unit microfacet normal.
 */
glm::vec3 SampleVisibleGgx(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec2           radial,
    float               elevation,
    float               roughness,
    bool                coat,
    bool                isotropic = false) noexcept {
    const auto  n         = coat ? surface.coat_normal_ : surface.normal_;
    const auto  axis      = std::abs(n.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const float stretch   = coat || isotropic ? 0.f : surface.anisotropy_;
    const auto  tangent   = stretch != 0 ? surface.tangent_ : glm::normalize(glm::cross(axis, n));
    const auto  bitangent = glm::cross(n, tangent);
    const auto [ax, ay]   = GgxWidths(roughness, stretch);
    const auto stretched  = glm::normalize(
        glm::vec3{ax * glm::dot(view, tangent), ay * glm::dot(view, bitangent), glm::dot(view, n)});
    const auto length2 = glm::dot(glm::vec2{stretched}, glm::vec2{stretched});
    const auto axis1   = length2 > 0 ? glm::vec3{-stretched.y, stretched.x, 0} / std::sqrt(length2)
                                     : glm::vec3{1, 0, 0};
    const auto axis2   = glm::cross(stretched, axis1);
    auto       disk    = radial * std::sqrt(elevation);
    disk.y =
        glm::mix(std::sqrt(std::max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    const auto projected = disk.x * axis1 + disk.y * axis2 +
                           std::sqrt(std::max(0.0f, 1 - glm::dot(disk, disk))) * stretched;
    const auto microfacet =
        glm::normalize(glm::vec3{ax * projected.x, ay * projected.y, std::max(0.0f, projected.z)});
    return tangent * microfacet.x + bitangent * microfacet.y + n * microfacet.z;
}

/**
 * @brief Return the destination IOR divided by the incident IOR.
 * @param surface Material IOR and oriented side.
 * @return Relative IOR for an air/material boundary.
 */
float TraceRelativeIor(const TraceSurface& surface) noexcept {
    return surface.front_ || surface.thin_walled_ ? surface.ior_ : 1 / surface.ior_;
}

/**
 * @brief Decide whether a dielectric has a continuous directional density.
 * @param surface Material roughness, anisotropy and IOR.
 * @return True for glossy reflection and transmission.
 */
bool IsRoughDielectric(const TraceSurface& surface) noexcept {
    if (IsOpticalBoundary(surface.microfacet_)) {
        const float alpha = surface.roughness_ * surface.roughness_;
        return std::abs(TraceRelativeIor(surface) - 1.f) >= 1.e-4f && alpha * alpha > 2.e-10f;
    }
    /*
     * Only native stretched interfaces use anisotropy to broaden a
     * delta transmission. A Principled solid stretches reflection alone.
     */
    const bool stretched =
        surface.anisotropy_ != 0.f &&
        (surface.microfacet_ != MicrofacetModel::PRINCIPLED || surface.thin_walled_);
    return surface.ior_ > 1 && (surface.roughness_ > 0.015f || stretched);
}

/**
 * @brief Evaluate unpolarized Fresnel reflectance including total internal reflection.
 * @param cosine Cosine of the viewing direction with the microfacet.
 * @param relativeIor Destination-medium IOR divided by incident-medium IOR.
 * @param thin Whether to account for both interfaces of an optically thin sheet.
 * @return Fraction of energy reflected by the dielectric.
 */
float DielectricReflectance(float cosine, float relativeIor, bool thin) noexcept {
    cosine          = std::clamp(cosine, 0.0f, 1.0f);
    const auto sin2 = (1 - cosine * cosine) / (relativeIor * relativeIor);
    if (sin2 >= 1) {
        return 1;
    }
    const auto transmitted = std::sqrt(1 - sin2);
    const auto sr = (cosine - relativeIor * transmitted) / (cosine + relativeIor * transmitted);
    const auto pr = (relativeIor * cosine - transmitted) / (relativeIor * cosine + transmitted);
    const auto reflection = (sr * sr + pr * pr) * 0.5f;
    return thin ? (2 * reflection) / (1 + reflection) : reflection;
}

/**
 * @brief Resolve the transmitted tint for one dielectric boundary.
 * @param surface Material color and boundary orientation.
 * @return Surface transmittance before Beer-Lambert absorption along the ray.
 */
glm::vec3 DielectricTint(const TraceSurface& surface) noexcept {
    return surface.thin_walled_ || surface.tint_interface_ ? surface.color_
                                                           : glm::sqrt(surface.color_);
}

/**
 * @brief Sample the visible Beckmann slope distribution at an isotropic boundary.
 * @param n Oriented shading normal.
 * @param view Unit direction towards the previous vertex.
 * @param alpha Root-mean-square slope, equal to squared perceptual roughness.
 * @param u Three independent variates for the mixture and its two slopes.
 * @return Unit half vector in the incident hemisphere.
 */
glm::vec3 SampleVisibleBeckmann(glm::vec3 n, glm::vec3 view, float alpha, glm::vec3 u) noexcept {
    /*
     * In the view-aligned tangent frame the projected Gaussian density is
     * proportional to exp(-x*x-y*y) * max(0, c + s*x). Its positive envelope
     * is a mixture of a circular Gaussian and a one-sided Rayleigh slope.
     * The conditional selector is uniform within either component. In the
     * second component its remapped value supplies the positive slope.
     */
    const float c       = std::clamp(glm::dot(n, view), 0.f, 1.f);
    const auto  lateral = view - c * n;
    const float length  = glm::length(lateral);
    const auto  axis    = std::abs(n.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const auto  tangent = length > 1.e-6f ? lateral / length : glm::normalize(glm::cross(axis, n));
    const float s       = alpha * length;
    const float total   = c + 0.28209479177f * s;
    /*
     * Only negative slopes can be rejected. Draw fresh coordinates locally
     * so a rejection cannot perturb other paths or the next bounce.
     */
    auto seed = static_cast<std::uint32_t>(u.y * 16777216.f) ^
                (static_cast<std::uint32_t>(u.z * 16777216.f) << 8);
    const auto draw = [&] {
        seed = seed * 1664525u + 1013904223u;
        return float(seed >> 8u) * 0x1p-24f;
    };
    for (unsigned attempt = 0; attempt < 16; ++attempt) {
        const float selector = u.x * total;
        const float radius   = std::sqrt(-std::log(std::max(1.f - u.z, 1.e-8f)));
        const float angle    = 2 * kPi * u.y;
        float       x        = radius * std::cos(angle);
        if (selector >= c && total > c) {
            x = std::sqrt(-std::log(std::max((selector - c) / (total - c), 1.e-8f)));
        } else if (selector > c + s * x) {
            u = {draw(), draw(), draw()};
            continue;
        }
        const float y = radius * std::sin(angle);
        return glm::normalize(n + alpha * (x * tangent + y * glm::cross(n, tangent)));
    }
    return {};
}

/**
 * @brief Evaluate the shared visible-normal density for a graph interface.
 * @param surface Oriented interface, roughness and slope distribution.
 * @param nv Incident cosine with the normal.
 * @param nl Absolute outgoing cosine with the normal.
 * @param half Reflecting or refracting microfacet normal.
 * @param jacobian Direction conversion including the probability of selecting this lobe.
 * @param pdf Receives the outgoing solid-angle density.
 * @return Scalar response multiplied by the absolute outgoing cosine.
 */
float EvaluateBoundary(
    const TraceSurface& surface,
    float               nv,
    float               nl,
    glm::vec3           half,
    float               jacobian,
    float&              pdf) noexcept {
    /*
     * The microfacet distribution and incident Smith term also determine
     * the density used for multiple importance sampling. Tint and multiscatter
     * recovery affect only energy, since they are identical on both sides.
     */
    const float alpha    = surface.roughness_ * surface.roughness_;
    const float a2       = alpha * alpha;
    const bool  gaussian = surface.microfacet_ == MicrofacetModel::REFRACTION_BECKMANN ||
                          surface.microfacet_ == MicrofacetModel::GLASS_BECKMANN;
    const auto  tangent = glm::cross(surface.normal_, half);
    const float sin2    = glm::dot(tangent, tangent);
    const float cos2    = std::max(1.f - sin2, 1.e-12f);
    const float width   = a2 + (1.f - a2) * sin2;
    const float density = gaussian ? std::exp(-sin2 / (a2 * cos2)) / (kPi * a2 * cos2 * cos2)
                                   : a2 / (kPi * width * width);
    const auto  lambda  = [=](float cosine) {
        const float variance = a2 * std::max(0.f, 1.f / (cosine * cosine) - 1.f);
        if (!gaussian) {
            return 0.5f * (std::sqrt(1.f + variance) - 1.f);
        }
        if (variance < 0.39f) {
            return 0.f;
        }
        const float t = 1.f / std::sqrt(variance);
        return (1.f + t * (0.396f * t - 1.259f)) / (t * (3.535f + 2.181f * t));
    };
    const float common    = density * jacobian / nv;
    const float incidence = 1.f + lambda(nv);
    pdf                   = common / incidence;
    return common / (incidence + lambda(nl));
}

/**
 * @brief Apply a Principled interface's spectral tint to a scalar Fresnel proposal.
 * @param surface Prepared glass response, independent of opaque dielectric settings.
 * @param fresnel Untinted power reflectance at the microfacet.
 * @param reflected Select the reflected side of the boundary.
 * @return RGB lobe weight divided by the probability of selecting that side.
 */
glm::vec3 GlassWeight(const TraceSurface& surface, float fresnel, bool reflected) noexcept {
    /*
     * Fresnel interpolation uses the physical IOR. A solid transmits
     * the square root of base color at each of its two interfaces.
     */
    const float amplitude = (surface.ior_ - 1.f) / (surface.ior_ + 1.f);
    const float f0        = amplitude * amplitude;
    const float t         = std::clamp((fresnel - f0) / (1.f - f0), 0.f, 1.f);
    const auto  power     = glm::mix(surface.glass_f0_, glm::vec3{1}, t);
    if (reflected) {
        return surface.glass_scale_ * power / fresnel;
    }
    const auto tint = glm::sqrt(glm::clamp(surface.color_, 0.f, 1.f));
    return surface.glass_scale_ * tint * (1.f - power) / (1.f - fresnel);
}

/**
 * @brief Evaluate the dielectric lobe and its matching visible-normal directional density.
 * @param surface Dielectric inputs.
 * @param view Direction to the previous vertex in the visible half space.
 * @param outgoing Direction to the next vertex.
 * @param pdf Directional density of this lobe alone.
 * @return Cosine-weighted response along the sampled direction.
 */
glm::vec3 EvaluateDielectric(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           outgoing,
    float&              pdf) noexcept {
    pdf                   = 0;
    const auto n          = surface.normal_;
    const auto nv         = glm::dot(n, view);
    const auto nl         = glm::dot(n, outgoing);
    const auto geometric  = glm::dot(surface.geometric_, outgoing);
    const bool refraction = IsRefraction(surface.microfacet_);
    const bool mixedGlass = surface.microfacet_ == MicrofacetModel::PRINCIPLED &&
                            !surface.thin_walled_ && surface.film_ == 0.f;
    const bool glass = IsGlass(surface.microfacet_) || mixedGlass;
    if (nv <= 0 || nl == 0 || (refraction && nl > 0) ||
        (!glass && !refraction && nl * geometric <= 0)) {
        return {};
    }
    const auto eta       = TraceRelativeIor(surface);
    const auto reflected = nl > 0;
    // A thin sheet mirrors the rough reflection distribution into the opposite hemisphere.
    const auto visible   = reflected ? outgoing : glm::reflect(outgoing, n);
    const auto refracted = !reflected && !surface.thin_walled_;
    const auto sum       = refracted ? view + eta * outgoing : view + visible;
    const auto norm2     = glm::dot(sum, sum);
    if (!(norm2 > 0)) {
        return {};
    }
    const auto half = (glm::dot(sum, n) < 0 ? -sum : sum) / std::sqrt(norm2);
    const auto vh   = glm::dot(view, half);
    const auto lh   = glm::dot(refracted ? outgoing : visible, half);

    /*
     * Direct lighting includes configurations outside the sampling cone.
     * The absolute conversion remains finite at the critical angle. Only
     * glass splits energy and probability between its two directions.
     */
    if (refraction || glass) {
        const float conversion = reflected ? 0.25f : eta * eta * std::abs(vh * lh) / norm2;
        if (refraction) {
            if (1.f - vh * vh >= eta * eta) {
                return {};
            }
            return surface.color_ * EvaluateBoundary(surface, nv, -nl, half, conversion, pdf);
        }
        const float fresnel = DielectricReflectance(std::abs(vh), eta, false);
        const float mass    = reflected ? fresnel : 1.f - fresnel;
        if (!(mass > 0)) {
            return {};
        }
        const auto weight = mixedGlass ? GlassWeight(surface, fresnel, reflected)
                                       : surface.color_ * surface.gloss_scale_;
        return weight * EvaluateBoundary(surface, nv, std::abs(nl), half, mass * conversion, pdf);
    }
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return {};
    }
    const auto cosine            = std::abs(nl);
    const auto terms             = surface.anisotropy_ != 0
                                       ? EvaluateAnisotropicGgx(surface, view, visible, half)
                                       : EvaluateGgx(surface.roughness_, nv, cosine, n, half);
    const auto reflectedFraction = DielectricReflectance(vh, eta, surface.thin_walled_);
    const auto fresnel           = reflectedFraction < 1
                                       ? ApplyThinFilm(surface, glm::vec3{reflectedFraction}, vh)
                                       : glm::vec3{1};
    const auto response          = terms.x * terms.y * cosine;

    if (reflected) {
        pdf = reflectedFraction * terms.z;
        return (surface.tint_interface_ ? surface.color_ : glm::vec3{1}) * fresnel * response;
    }
    if (reflectedFraction == 1) {
        return {};
    }
    pdf             = (1 - reflectedFraction) * terms.z;
    auto throughput = response;
    if (refracted) {
        /*
         * Convert the reflected-direction density back to the microfacet density, then apply
         * the native material radiance conversion at a solid boundary.
         */
        const auto denominator = lh + vh / eta;
        const auto jacobian    = -lh / std::max(denominator * denominator, 1e-20f);
        const auto conversion  = (4 * vh) * jacobian;
        pdf *= conversion;
        throughput *= conversion / (eta * eta);
    }
    return (1.0f - fresnel) * DielectricTint(surface) * throughput;
}

}  // namespace

/**
 * @brief Evaluate the mixture using the same lobe densities used for sampling.
 * @param surface Material scattering inputs.
 * @param view Unit direction toward the previous path vertex.
 * @param light Unit direction toward the light.
 * @param pdf Output directional probability density.
 * @return Linear response including the normal cosine.
 */
glm::vec3 EvaluateTraceReflection(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           light,
    float&              pdf) noexcept {
    pdf           = 0;
    const auto nv = glm::dot(surface.normal_, view);
    const auto nl = glm::dot(surface.normal_, light);
    if (nv <= 0 || (nl <= 0 && surface.coat_ == 0) || glm::dot(surface.geometric_, light) <= 0) {
        return {};
    }
    if (surface.microfacet_ == MicrofacetModel::MICROFIBER) {
        /*
         * Project the outgoing ray into the inverse LTC. The transformed
         * cosine density already includes the outgoing surface cosine.
         * Directional albedo is part of the tint prepared at the hit.
         */
        const auto tangent = FiberTangent(surface.normal_, view);
        const auto a       = surface.specular_.x;
        if (a == 0.f) {
            return {};
        }
        const auto warped =
            light * a + nl * ((1.f - a) * surface.normal_ + surface.specular_.y * tangent);
        const auto jacobian = a / glm::dot(warped, warped);
        pdf                 = nl * jacobian * jacobian / kPi;
        return surface.color_ * pdf;
    }
    if (surface.microfacet_ == MicrofacetModel::ASHIKHMIN) {
        /*
         * The inverted Gaussian is singular at a normal half-vector.
         * Its limiting response there is zero. Uniform hemisphere sampling
         * keeps the density independent of the velvet width.
         */
        const auto half = glm::normalize(view + light);
        const auto nh   = glm::dot(surface.normal_, half);
        const auto vh   = std::abs(glm::dot(view, half));
        if (!(std::abs(nh) < 1.f - 1.e-5f && vh > 1.e-5f)) {
            return {};
        }
        const float invSin2   = 1.f / (1.f - nh * nh);
        const float precision = surface.specular_.x;
        const float density =
            std::exp(-nh * nh * invSin2 * precision) * precision * invSin2 * invSin2 / kPi;
        const float visibility = std::min(1.f, 2.f * std::max(nh / vh, 1.e-5f) * std::min(nv, nl));
        pdf                    = 0.5f / kPi;
        return surface.color_ * (0.25f * density * visibility / nv);
    }
    if (IsToon(surface.microfacet_)) {
        /*
         * The uniform cap density already includes the projected response.
         * Keep the PDF uniform across the fade so that direct sampling and
         * continuation use the same measure in a mixed closure.
         */
        const auto  cone  = surface.specular_;
        const auto  axis  = surface.microfacet_ == MicrofacetModel::TOON_GLOSSY
                                ? glm::reflect(-view, surface.normal_)
                                : surface.normal_;
        const float angle = std::acos(std::clamp(glm::dot(axis, light), 0.f, 1.f));
        if (angle >= std::min(cone.x + cone.y, 0.5f * kPi)) {
            return {};
        }
        const float gain = angle < cone.x ? 1.f : (1.f - (angle - cone.x) / cone.y);
        pdf              = 1.f / (2.f * kPi * cone.z);
        return surface.color_ * (pdf * gain);
    }
    if (surface.diffuse_only_) {
        pdf = nl / kPi;
        /*
         * A graph Diffuse closure has no dielectric interface. Sampling the
         * cosine lobe must not introduce a grazing GGX reflection.
         */
        return RoughTraceDiffuse(surface, nv, nl, glm::dot(view, light)) *
               (nl * BumpVisibility(surface, light));
    }
    const auto half        = glm::normalize(view + light);
    const auto vh          = std::clamp(glm::dot(view, half), 0.0f, 1.0f);
    const auto grazing     = 1 - vh;
    const auto grazing2    = grazing * grazing;
    const auto schlick     = grazing2 * grazing2 * grazing;
    const auto coatFresnel = surface.coat_ * (0.04f + 0.96f * schlick);
    const auto weights     = LobeWeights(surface);
    glm::vec3  response{};
    if (nl > 0) {
        const auto nh      = std::clamp(glm::dot(surface.normal_, half), 0.0f, 1.0f);
        const auto f0      = glm::mix(surface.specular_, surface.color_, surface.metalness_);
        const auto fresnel = ApplyThinFilm(surface, f0 + (1.0f - f0) * schlick, vh);
        const auto base    = surface.anisotropy_ != 0
                                 ? EvaluateAnisotropicGgx(surface, view, light, half)
                                 : EvaluateGgx(surface.roughness_, nv, nl, surface.normal_, half);

        /*
         * The lower diffuse layer sees the view-dependent reflectance of the entire glossy lobe.
         */
        const auto grazingView =
            (1 - std::min(nv, 1.0f)) * (1 - surface.roughness_ * surface.roughness_);
        const auto grazingView2 = grazingView * grazingView;
        auto       diffuseLayer = surface.film_ > 0 ? 1.0f - fresnel
                                                    : (1.0f - surface.specular_) *
                                                    (1 - grazingView2 * grazingView2 * grazingView);
        auto       reflection   = surface.gloss_scale_ * fresnel;
        if (surface.microfacet_ == MicrofacetModel::GLOSSY) {
            reflection = surface.color_ * surface.gloss_scale_;
        } else if (surface.conductor_) {
            reflection = surface.conductor_->Reflectance(vh) * surface.gloss_scale_;
        } else if (surface.microfacet_ == MicrofacetModel::PRINCIPLED && surface.film_ <= 0) {
            /*
             * Metal and dielectric closures have distinct Fresnel curves and energy loss.
             */
            const auto metal = surface.color_ + (1.f - surface.color_) * schlick -
                               surface.f82_ * (vh * schlick * grazing);
            const auto eta = surface.specular_ior_;
            glm::vec3  dielectric{};
            if (eta > 1 && surface.metalness_ < 1) {
                const float amplitude = (eta - 1) / (eta + 1);
                const float f         = DielectricReflectance(vh, eta, false);
                const float blend =
                    std::clamp((f - amplitude * amplitude) / (1 - amplitude * amplitude), 0.f, 1.f);
                dielectric = surface.specular_ + (1.f - surface.specular_) * blend;
            }
            reflection = glm::mix(
                dielectric * surface.dielectric_scale_,
                metal * surface.gloss_scale_,
                surface.metalness_);
            diffuseLayer = glm::vec3{surface.diffuse_weight_};
        }
        const auto diffuse = (1 - surface.metalness_) * BumpVisibility(surface, light) *
                             diffuseLayer *
                             RoughTraceDiffuse(surface, nv, nl, glm::dot(view, light));
        const auto gloss = reflection * base.x * base.y;
        pdf              = weights.x * nl / kPi + weights.y * base.z;
        response = ApplyTraceSheen(surface, diffuse + gloss, nv, nl, nh) * ((1 - coatFresnel) * nl);
    }
    if (surface.coat_ > 0) {
        const auto coatNv = glm::dot(surface.coat_normal_, view);
        const auto coatNl = glm::dot(surface.coat_normal_, light);
        if (coatNv > 0 && coatNl > 0) {
            const auto coat =
                EvaluateGgx(surface.coat_roughness_, coatNv, coatNl, surface.coat_normal_, half);
            pdf += weights.z * coat.z;
            response += coatFresnel * coat.x * coat.y * coatNl;
        }
    }
    return response;
}

/**
 * @brief Generate a cosine hemisphere sample or reflect around a GGX half vector.
 * @param surface Material scattering inputs.
 * @param view Unit direction toward the previous path vertex.
 * @param random Three independent uniform values for lobe, azimuth and elevation.
 * @return Sampled outgoing heading and lobe selection.
 */
TraceScatterSample
SampleTraceReflection(const TraceSurface& surface, glm::vec3 view, glm::vec3 random) noexcept {
    const auto phi    = 2 * kPi * random.y;
    const auto radial = glm::vec2{std::cos(phi), std::sin(phi)};
    if (IsSheen(surface.microfacet_)) {
        /*
         * Transform a cosine-weighted disk for fibers. Velvet uses a uniform
         * solid angle. An occluded direction consumes the sample as drawn.
         */
        const auto n = surface.normal_;
        glm::vec3  direction;
        if (surface.microfacet_ == MicrofacetModel::MICROFIBER) {
            const auto fit = surface.specular_;
            if (fit.x == 0.f) {
                return {};
            }
            const auto tangent = FiberTangent(n, view);
            const auto disk    = radial * std::sqrt(random.z);
            const auto z       = std::sqrt(1.f - random.z);
            direction          = glm::normalize(
                tangent * (disk.x - fit.y * z) + glm::cross(n, tangent) * disk.y + n * (fit.x * z));
        } else {
            const auto z = 1.f - random.z;
            direction    = ToWorld({radial * std::sqrt(1.f - z * z), z}, n);
        }
        if (glm::dot(direction, surface.geometric_) <= 0.f) {
            return {};
        }
        return {.direction_ = direction, .diffuse_ = true};
    }
    if (IsToon(surface.microfacet_)) {
        /*
         * Draw a uniform solid angle within the cap.
         * Clipping the glossy cone at the horizon is a rejection event.
         * Resampling would change the directional density.
         */
        const bool  diffuse   = surface.microfacet_ == MicrofacetModel::TOON_DIFFUSE;
        const auto  axis      = diffuse ? surface.normal_ : glm::reflect(-view, surface.normal_);
        const float height    = random.z * surface.specular_.z;
        const float radius    = std::sqrt(height * (2.f - height));
        const auto  direction = ToWorld({radial * radius, 1.f - height}, axis);
        if (glm::dot(surface.geometric_, direction) <= 0.f ||
            glm::dot(surface.normal_, direction) <= 0.f) {
            return {};
        }
        return {.direction_ = direction, .diffuse_ = diffuse};
    }
    const auto weights = surface.diffuse_only_ ? glm::vec3{1, 0, 0} : LobeWeights(surface);
    if (random.x < weights.x) {
        /*
         * The incident frame still controls normal mapping and view signals.
         * Only the sampled outgoing hemisphere changes for a thin diffuser.
         */
        const bool through = surface.microfacet_ == MicrofacetModel::TRANSLUCENT;
        const auto axis    = through ? -surface.normal_ : surface.normal_;
        const auto direction =
            ToWorld(glm::vec3{radial * std::sqrt(random.z), std::sqrt(1 - random.z)}, axis);
        if (through && glm::dot(direction, surface.geometric_) >= 0) {
            return {};
        }
        return {.direction_ = direction, .diffuse_ = true};
    }
    const bool coat      = random.x >= weights.x + weights.y;
    const auto roughness = coat ? surface.coat_roughness_ : surface.roughness_;
    const auto half      = SampleVisibleGgx(surface, view, radial, random.z, roughness, coat);
    return {.direction_ = glm::reflect(-view, half)};
}

/**
 * @brief Combine opaque and transmissive scattering in the same angular measure.
 * @param surface Optical state prepared for this vertex.
 * @param view Unit vector toward the previous vertex.
 * @param outgoing Unit vector toward the light or next vertex.
 * @param pdf Receives the weighted directional density of non-delta lobes.
 * @return BSDF multiplied by the absolute outgoing cosine.
 */
glm::vec3 EvaluateTraceScattering(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           outgoing,
    float&              pdf) noexcept {
    if (surface.microfacet_ == MicrofacetModel::TRANSLUCENT) {
        /*
         * Keep value and PDF in the same solid-angle measure for light
         * sampling and for the sum over mixed reflection and transmission.
         */
        pdf = glm::dot(surface.geometric_, outgoing) < 0
                  ? std::max(0.f, -glm::dot(surface.normal_, outgoing)) / kPi
                  : 0.f;
        return surface.color_ * pdf;
    }
    if (surface.transmission_ == 0) {
        return EvaluateTraceReflection(surface, view, outgoing, pdf);
    }
    pdf = 0;
    glm::vec3 response{};
    if (surface.transmission_ < 1) {
        response =
            EvaluateTraceReflection(surface, view, outgoing, pdf) * (1 - surface.transmission_);
        pdf *= 1 - surface.transmission_;
    }
    if (IsRoughDielectric(surface)) {
        float dielectricPdf{};
        response +=
            EvaluateDielectric(surface, view, outgoing, dielectricPdf) * surface.transmission_;
        pdf += dielectricPdf * surface.transmission_;
    }
    return response;
}

/**
 * @brief Sample a reflection or refraction from the dielectric interface.
 * @param surface Prepared boundary including the incident side.
 * @param view Unit vector toward the previous vertex.
 * @param random Independent uniform variates for lobe and normal selection.
 * @param slopeSelector Independent uniform variate for Beckmann glass, ignored otherwise.
 * @return Outgoing direction and delta throughput, or an empty sample on rejection.
 */
TraceScatterSample SampleTraceDielectric(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           random,
    float               slopeSelector) noexcept {
    const auto eta              = TraceRelativeIor(surface);
    const bool onlyTransmission = IsRefraction(surface.microfacet_);
    if (eta == 1 || (onlyTransmission && std::abs(eta - 1.f) < 1.e-4f)) {
        return {.direction_ = -view, .weight_ = DielectricTint(surface), .delta_ = true};
    }
    const auto rough = IsRoughDielectric(surface);
    auto       half  = surface.normal_;
    if (rough && (surface.microfacet_ == MicrofacetModel::REFRACTION_BECKMANN ||
                  surface.microfacet_ == MicrofacetModel::GLASS_BECKMANN)) {
        /*
         * The Gaussian proposal needs a third sample for rejection. Keep the
         * independently stratified Fresnel selector separate from its slopes.
         */
        const glm::vec3 proposal{onlyTransmission ? random.x : slopeSelector, random.y, random.z};
        half = SampleVisibleBeckmann(
            surface.normal_, view, surface.roughness_ * surface.roughness_, proposal);
    } else if (rough) {
        const auto azimuth = 2 * kPi * random.y;
        half               = SampleVisibleGgx(
            surface,
            view,
            {std::cos(azimuth), std::sin(azimuth)},
            random.z,
            surface.roughness_,
            false,
            surface.microfacet_ == MicrofacetModel::PRINCIPLED && !surface.thin_walled_);
    }
    const auto vh = glm::dot(view, half);
    if (!(vh > 0)) {
        return {};
    }
    if (onlyTransmission) {
        /*
         * A totally internally reflected ray carries zero energy for this
         * closure. A separate glossy closure can still describe reflection.
         */
        const auto direction = glm::refract(-view, half, 1.f / eta);
        if (!(glm::dot(surface.geometric_, direction) < 0 &&
              glm::dot(surface.normal_, direction) < 0)) {
            return {};
        }
        return {.direction_ = direction, .weight_ = surface.color_, .delta_ = !rough};
    }
    const auto probability = DielectricReflectance(vh, eta, surface.thin_walled_);
    const auto reflected   = random.x < probability;
    auto       outgoing    = glm::reflect(-view, half);
    if (!reflected) {
        outgoing = surface.thin_walled_ ? glm::reflect(outgoing, surface.normal_)
                                        : glm::refract(-view, half, 1 / eta);
    }
    const auto sign = reflected ? 1.0f : -1.0f;
    if (!(sign * glm::dot(surface.normal_, outgoing) > 0 &&
          sign * glm::dot(surface.geometric_, outgoing) > 0)) {
        return {};
    }
    if (rough) {
        return {.direction_ = outgoing};
    }

    /*
     * A delta event skips the continuous evaluation, so recover its energy here.
     */
    if (surface.microfacet_ == MicrofacetModel::PRINCIPLED && !surface.thin_walled_ &&
        surface.film_ == 0.f) {
        return {
            .direction_ = outgoing,
            .weight_    = GlassWeight(surface, probability, reflected),
            .delta_     = true};
    }
    const bool graphGlass     = IsGlass(surface.microfacet_);
    const auto gain           = graphGlass ? surface.gloss_scale_ : glm::vec3{1};
    const auto reflectionTint = surface.tint_interface_ ? surface.color_ : glm::vec3{1};
    if (probability == 1) {
        return {.direction_ = outgoing, .weight_ = gain * reflectionTint, .delta_ = true};
    }
    const auto fresnel = ApplyThinFilm(surface, glm::vec3{probability}, vh);
    const auto ratio   = surface.thin_walled_ || graphGlass ? 1.0f : eta;
    const auto weight  = reflected ? reflectionTint * fresnel / probability
                                   : (1.0f - fresnel) * DielectricTint(surface) /
                                        ((1 - probability) * ratio * ratio);
    return {.direction_ = outgoing, .weight_ = gain * weight, .delta_ = true};
}

}  // namespace XOS::Nerion::Detail
