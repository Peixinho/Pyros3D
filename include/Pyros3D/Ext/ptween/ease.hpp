// pTween - a small, header-only tweening library for C++17.
// SPDX-License-Identifier: MIT
//
// Easing functions. Each one maps normalized time t in [0, 1] to progress,
// with f(0) == 0 and f(1) == 1. Progress may leave [0, 1] in between
// (back and elastic overshoot). Formulas follow Robert Penner's easing
// equations in their normalized form.

#ifndef PTWEEN_EASE_HPP
#define PTWEEN_EASE_HPP

#include <cmath>

namespace ptween {
namespace ease {

namespace detail {
constexpr float pi = 3.14159265358979323846f;
constexpr float backC1 = 1.70158f;
constexpr float backC2 = backC1 * 1.525f;
constexpr float backC3 = backC1 + 1.0f;
constexpr float elasticC4 = (2.0f * pi) / 3.0f;
constexpr float elasticC5 = (2.0f * pi) / 4.5f;

inline float bounce(float t) {
    constexpr float n1 = 7.5625f;
    constexpr float d1 = 2.75f;
    if (t < 1.0f / d1) {
        return n1 * t * t;
    }
    if (t < 2.0f / d1) {
        const float u = t - 1.5f / d1;
        return n1 * u * u + 0.75f;
    }
    if (t < 2.5f / d1) {
        const float u = t - 2.25f / d1;
        return n1 * u * u + 0.9375f;
    }
    const float u = t - 2.625f / d1;
    return n1 * u * u + 0.984375f;
}
} // namespace detail

inline float linear(float t) { return t; }

inline float inQuad(float t) { return t * t; }
inline float outQuad(float t) { return 1.0f - (1.0f - t) * (1.0f - t); }
inline float inOutQuad(float t) {
    return t < 0.5f ? 2.0f * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 2.0f) / 2.0f;
}

inline float inCubic(float t) { return t * t * t; }
inline float outCubic(float t) { return 1.0f - std::pow(1.0f - t, 3.0f); }
inline float inOutCubic(float t) {
    return t < 0.5f ? 4.0f * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) / 2.0f;
}

inline float inQuart(float t) { return t * t * t * t; }
inline float outQuart(float t) { return 1.0f - std::pow(1.0f - t, 4.0f); }
inline float inOutQuart(float t) {
    return t < 0.5f ? 8.0f * t * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 4.0f) / 2.0f;
}

inline float inQuint(float t) { return t * t * t * t * t; }
inline float outQuint(float t) { return 1.0f - std::pow(1.0f - t, 5.0f); }
inline float inOutQuint(float t) {
    return t < 0.5f ? 16.0f * t * t * t * t * t : 1.0f - std::pow(-2.0f * t + 2.0f, 5.0f) / 2.0f;
}

inline float inSine(float t) { return 1.0f - std::cos(t * detail::pi / 2.0f); }
inline float outSine(float t) { return std::sin(t * detail::pi / 2.0f); }
inline float inOutSine(float t) { return -(std::cos(detail::pi * t) - 1.0f) / 2.0f; }

inline float inExpo(float t) { return t <= 0.0f ? 0.0f : std::pow(2.0f, 10.0f * t - 10.0f); }
inline float outExpo(float t) { return t >= 1.0f ? 1.0f : 1.0f - std::pow(2.0f, -10.0f * t); }
inline float inOutExpo(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return t < 0.5f ? std::pow(2.0f, 20.0f * t - 10.0f) / 2.0f
                    : (2.0f - std::pow(2.0f, -20.0f * t + 10.0f)) / 2.0f;
}

inline float inCirc(float t) { return 1.0f - std::sqrt(1.0f - t * t); }
inline float outCirc(float t) { return std::sqrt(1.0f - (t - 1.0f) * (t - 1.0f)); }
inline float inOutCirc(float t) {
    if (t < 0.5f) {
        const float u = 2.0f * t;
        return (1.0f - std::sqrt(1.0f - u * u)) / 2.0f;
    }
    const float u = -2.0f * t + 2.0f;
    return (std::sqrt(1.0f - u * u) + 1.0f) / 2.0f;
}

inline float inBack(float t) { return detail::backC3 * t * t * t - detail::backC1 * t * t; }
inline float outBack(float t) {
    const float u = t - 1.0f;
    return 1.0f + detail::backC3 * u * u * u + detail::backC1 * u * u;
}
inline float inOutBack(float t) {
    if (t < 0.5f) {
        const float u = 2.0f * t;
        return (u * u * ((detail::backC2 + 1.0f) * u - detail::backC2)) / 2.0f;
    }
    const float u = 2.0f * t - 2.0f;
    return (u * u * ((detail::backC2 + 1.0f) * u + detail::backC2) + 2.0f) / 2.0f;
}

inline float inElastic(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return -std::pow(2.0f, 10.0f * t - 10.0f) * std::sin((10.0f * t - 10.75f) * detail::elasticC4);
}
inline float outElastic(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return std::pow(2.0f, -10.0f * t) * std::sin((10.0f * t - 0.75f) * detail::elasticC4) + 1.0f;
}
inline float inOutElastic(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    const float s = std::sin((20.0f * t - 11.125f) * detail::elasticC5);
    return t < 0.5f ? -(std::pow(2.0f, 20.0f * t - 10.0f) * s) / 2.0f
                    : (std::pow(2.0f, -20.0f * t + 10.0f) * s) / 2.0f + 1.0f;
}

// CSS-style cubic-bezier(x1, y1, x2, y2), the curves design tools export.
// x1 and x2 are clamped to [0, 1]. For example the CSS keywords:
//   ease        cubicBezier(0.25f, 0.1f, 0.25f, 1.0f)
//   ease-in     cubicBezier(0.42f, 0.0f, 1.0f, 1.0f)
//   ease-out    cubicBezier(0.0f, 0.0f, 0.58f, 1.0f)
//   ease-in-out cubicBezier(0.42f, 0.0f, 0.58f, 1.0f)
class CubicBezier {
public:
    CubicBezier(float x1, float y1, float x2, float y2) {
        x1 = x1 < 0.0f ? 0.0f : (x1 > 1.0f ? 1.0f : x1);
        x2 = x2 < 0.0f ? 0.0f : (x2 > 1.0f ? 1.0f : x2);
        cx_ = 3.0f * x1;
        bx_ = 3.0f * (x2 - x1) - cx_;
        ax_ = 1.0f - cx_ - bx_;
        cy_ = 3.0f * y1;
        by_ = 3.0f * (y2 - y1) - cy_;
        ay_ = 1.0f - cy_ - by_;
    }

    float operator()(float x) const {
        if (x <= 0.0f) return 0.0f;
        if (x >= 1.0f) return 1.0f;
        const float t = solveX(x);
        return ((ay_ * t + by_) * t + cy_) * t;
    }

private:
    float sampleX(float t) const { return ((ax_ * t + bx_) * t + cx_) * t; }
    float slopeX(float t) const { return (3.0f * ax_ * t + 2.0f * bx_) * t + cx_; }

    // Newton's method, falling back to bisection where the slope is flat.
    float solveX(float x) const {
        constexpr float epsilon = 1e-6f;
        float t = x;
        for (int i = 0; i < 8; ++i) {
            const float error = sampleX(t) - x;
            if (std::fabs(error) < epsilon) return t;
            const float slope = slopeX(t);
            if (std::fabs(slope) < 1e-6f) break;
            t -= error / slope;
        }
        float lo = 0.0f, hi = 1.0f;
        t = x;
        for (int i = 0; i < 40; ++i) {
            const float value = sampleX(t);
            if (std::fabs(value - x) < epsilon) break;
            (value < x ? lo : hi) = t;
            t = (lo + hi) / 2.0f;
        }
        return t;
    }

    float ax_, bx_, cx_, ay_, by_, cy_;
};

inline CubicBezier cubicBezier(float x1, float y1, float x2, float y2) {
    return CubicBezier(x1, y1, x2, y2);
}

inline float outBounce(float t) { return detail::bounce(t); }
inline float inBounce(float t) { return 1.0f - detail::bounce(1.0f - t); }
inline float inOutBounce(float t) {
    return t < 0.5f ? (1.0f - detail::bounce(1.0f - 2.0f * t)) / 2.0f
                    : (1.0f + detail::bounce(2.0f * t - 1.0f)) / 2.0f;
}

} // namespace ease
} // namespace ptween

#endif // PTWEEN_EASE_HPP
