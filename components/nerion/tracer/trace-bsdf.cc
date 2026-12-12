/**
 * @file trace-bsdf.cc
 * @brief Shared diffuse and microfacet reflection evaluation and importance sampling.
 */

#include "trace-bsdf.h"
#include "trace-texture.h"

#include <glm/geometric.hpp>
#include <glm/trigonometric.hpp>

#include <algorithm>
#include <cmath>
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
    if (roughness <= 1e-7f) {
        return surface.color_ / kPi;
    }
    const auto normalization = 1 / (1 + (0.5f - 2 / (3 * kPi)) * roughness);
    const auto average       = normalization * (1 + (2.0f / 3 - 28 / (15 * kPi)) * roughness);
    const auto albedo        = [&](float cosine) {
        const auto m = 1 - cosine;
        const auto fit =
            m * (0.05710853f + m * (0.49188187f + m * (-0.33218144f + m * 0.071442995f)));
        return normalization * (1 + roughness * fit);
    };
    const auto color = glm::clamp(surface.color_, 0.0f, 1.0f);
    const auto trapped =
        color * color * average / glm::max(glm::vec3{1e-7f}, 1.0f - color * (1 - average));
    auto tangentAlignment = alignment - nl * nv;
    if (tangentAlignment > 0) {
        tangentAlignment /= std::max({1e-7f, nl, nv});
    }
    const auto single   = color * normalization * (1 + roughness * tangentAlignment);
    const auto multiple = trapped * std::max(1e-7f, 1 - albedo(nl)) *
                          (std::max(1e-7f, 1 - albedo(nv)) / std::max(1e-7f, 1 - average));
    return (single + multiple) / kPi;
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
    const auto alpha        = roughness * roughness;
    const auto alpha2       = alpha * alpha;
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
    const auto alpha           = surface.roughness_ * surface.roughness_;
    const auto ax              = glm::mix(alpha, 1.0f, surface.anisotropy_ * surface.anisotropy_);
    const auto hx              = glm::dot(half, tangent) / ax;
    const auto hy              = glm::dot(half, bitangent) / alpha;
    const auto hz              = glm::dot(half, n);
    const auto d               = hx * hx + hy * hy + hz * hz;
    const auto distribution    = 1 / (kPi * ax * alpha * d * d);
    const auto nv              = glm::dot(n, view);
    const auto nl              = glm::dot(n, light);
    const auto projectedLength = [&](glm::vec3 direction, float cosine) {
        const auto x = ax * glm::dot(tangent, direction);
        const auto y = alpha * glm::dot(bitangent, direction);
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
 * @return Visible unit microfacet normal.
 */
glm::vec3 SampleVisibleGgx(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec2           radial,
    float               elevation,
    float               roughness,
    bool                coat) noexcept {
    const auto n    = coat ? surface.coat_normal_ : surface.normal_;
    const auto axis = std::abs(n.z) < 0.99f ? glm::vec3{0, 0, 1} : glm::vec3{1, 0, 0};
    const auto tangent =
        !coat && surface.anisotropy_ > 0 ? surface.tangent_ : glm::normalize(glm::cross(axis, n));
    const auto bitangent = glm::cross(n, tangent);
    const auto alpha     = roughness * roughness;
    const auto ax = coat ? alpha : glm::mix(alpha, 1.0f, surface.anisotropy_ * surface.anisotropy_);
    const auto stretched = glm::normalize(glm::vec3{
        ax * glm::dot(view, tangent), alpha * glm::dot(view, bitangent), glm::dot(view, n)});
    const auto length2   = glm::dot(glm::vec2{stretched}, glm::vec2{stretched});
    const auto axis1 = length2 > 0 ? glm::vec3{-stretched.y, stretched.x, 0} / std::sqrt(length2)
                                   : glm::vec3{1, 0, 0};
    const auto axis2 = glm::cross(stretched, axis1);
    auto       disk  = radial * std::sqrt(elevation);
    disk.y =
        glm::mix(std::sqrt(std::max(0.0f, 1 - disk.x * disk.x)), disk.y, 0.5f * (1 + stretched.z));
    const auto projected = disk.x * axis1 + disk.y * axis2 +
                           std::sqrt(std::max(0.0f, 1 - glm::dot(disk, disk))) * stretched;
    const auto microfacet = glm::normalize(
        glm::vec3{ax * projected.x, alpha * projected.y, std::max(0.0f, projected.z)});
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
    return surface.ior_ > 1 && (surface.roughness_ > 0.015f || surface.anisotropy_ > 0);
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
 * @brief Color a transmitted event once as it exits the material.
 * @param surface Material color and boundary orientation.
 * @return Surface transmittance before Beer-Lambert absorption along the ray.
 */
glm::vec3 DielectricTint(const TraceSurface& surface) noexcept {
    return surface.thin_walled_ ? surface.color_ : glm::sqrt(surface.color_);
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
    pdf                  = 0;
    const auto n         = surface.normal_;
    const auto nv        = glm::dot(n, view);
    const auto nl        = glm::dot(n, outgoing);
    const auto geometric = glm::dot(surface.geometric_, outgoing);
    if (nv <= 0 || nl * geometric <= 0) {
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
    if (vh <= 0 || (refracted ? lh >= 0 : lh <= 0)) {
        return {};
    }
    const auto cosine = std::abs(nl);
    const auto terms             = surface.anisotropy_ > 0
                                       ? EvaluateAnisotropicGgx(surface, view, visible, half)
                                       : EvaluateGgx(surface.roughness_, nv, cosine, n, half);
    const auto reflectedFraction = DielectricReflectance(vh, eta, surface.thin_walled_);
    const auto fresnel           = reflectedFraction < 1
                                       ? ApplyThinFilm(surface, glm::vec3{reflectedFraction}, vh)
                                       : glm::vec3{1};
    const auto response          = terms.x * terms.y * cosine;
    if (reflected) {
        pdf = reflectedFraction * terms.z;
        return fresnel * response;
    }
    if (reflectedFraction == 1) {
        return {};
    }
    pdf             = (1 - reflectedFraction) * terms.z;
    auto throughput = response;
    if (refracted) {
        // Convert the reflected-direction density back to the microfacet density, then apply
        // the refraction Jacobian. The radiance response also changes with the relative IOR.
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
    if (surface.diffuse_only_) {
        pdf = nl / kPi;
        return surface.color_ * pdf;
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
        const auto base    = surface.anisotropy_ > 0
                                 ? EvaluateAnisotropicGgx(surface, view, light, half)
                                 : EvaluateGgx(surface.roughness_, nv, nl, surface.normal_, half);
        // The lower diffuse layer sees the view-dependent reflectance of the entire glossy lobe.
        const auto grazingView =
            (1 - std::min(nv, 1.0f)) * (1 - surface.roughness_ * surface.roughness_);
        const auto grazingView2 = grazingView * grazingView;
        const auto layer        = surface.film_ > 0 ? 1.0f - fresnel
                                                    : (1.0f - surface.specular_) *
                                                   (1 - grazingView2 * grazingView2 * grazingView);
        const auto diffuse      = (1 - surface.metalness_) * layer *
                             RoughTraceDiffuse(surface, nv, nl, glm::dot(view, light));
        const auto gloss = surface.gloss_scale_ * fresnel * base.x * base.y;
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
 * @return Sampled outgoing heading.
 */
glm::vec3
SampleTraceReflection(const TraceSurface& surface, glm::vec3 view, glm::vec3 random) noexcept {
    const auto phi     = 2 * kPi * random.y;
    const auto radial  = glm::vec2{std::cos(phi), std::sin(phi)};
    const auto weights = surface.diffuse_only_ ? glm::vec3{1, 0, 0} : LobeWeights(surface);
    if (random.x < weights.x) {
        return ToWorld(
            glm::vec3{radial * std::sqrt(random.z), std::sqrt(1 - random.z)}, surface.normal_);
    }
    const bool coat      = random.x >= weights.x + weights.y;
    const auto roughness = coat ? surface.coat_roughness_ : surface.roughness_;
    const auto half      = SampleVisibleGgx(surface, view, radial, random.z, roughness, coat);
    return glm::reflect(-view, half);
}

glm::vec3 EvaluateTraceScattering(
    const TraceSurface& surface,
    glm::vec3           view,
    glm::vec3           outgoing,
    float&              pdf) noexcept {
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

TraceScatterSample
SampleTraceDielectric(const TraceSurface& surface, glm::vec3 view, glm::vec3 random) noexcept {
    const auto eta = TraceRelativeIor(surface);
    if (eta == 1) {
        return {.direction_ = -view, .weight_ = DielectricTint(surface), .delta_ = true};
    }
    const auto rough = IsRoughDielectric(surface);
    auto       half  = surface.normal_;
    if (rough) {
        const auto azimuth = 2 * kPi * random.y;
        half               = SampleVisibleGgx(
            surface,
            view,
            {std::cos(azimuth), std::sin(azimuth)},
            random.z,
            surface.roughness_,
            false);
    }
    const auto vh = glm::dot(view, half);
    if (!(vh > 0)) {
        return {};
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
    if (probability == 1) {
        return {.direction_ = outgoing, .delta_ = true};
    }
    const auto fresnel = ApplyThinFilm(surface, glm::vec3{probability}, vh);
    const auto ratio   = surface.thin_walled_ ? 1.0f : eta;
    const auto weight  = reflected ? fresnel / probability
                                   : (1.0f - fresnel) * DielectricTint(surface) /
                                        ((1 - probability) * ratio * ratio);
    return {.direction_ = outgoing, .weight_ = weight, .delta_ = true};
}

}  // namespace XOS::Nerion::Detail
