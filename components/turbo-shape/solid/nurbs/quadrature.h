/**
 * @file quadrature.h
 * @brief Shares embedded Gauss and Kronrod weights for native spline integration.
 * @details C++20 adaptation of SolidCore geometry. See solid/NOTICE.
 */

#ifndef TS_SOLID_NURBS_QUADRATURE_H
#define TS_SOLID_NURBS_QUADRATURE_H

namespace XOS::TS::Solid::Detail::Quadrature {

/**
 * @brief Embedded seven- and fifteen-point Gauss-Kronrod rule on a symmetric interval.
 */
inline constexpr double kNodes[] = {
    0.,
    .2077849550078984676,
    .4058451513773971669,
    .5860872354676911303,
    .7415311855993944399,
    .8648644233597690728,
    .9491079123427585245,
    .9914553711208126392};
inline constexpr double kKronrod[] = {
    .209482141084727828,
    .204432940075298892,
    .190350578064785410,
    .169004726639267903,
    .140653259715525919,
    .104790010322250184,
    .063092092629978553,
    .022935322010529225};
inline constexpr double kGauss[] = {
    .417959183673469388,
    0.,
    .381830050505118945,
    0.,
    .279705391489276668,
    0.,
    .129484966168869693,
    0.};

}

#endif
