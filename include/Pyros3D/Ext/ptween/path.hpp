// pTween - a small, header-only tweening library for C++17.
// SPDX-License-Identifier: MIT
//
// Curved motion paths made of bezier segments, for moving things along a
// curve at an even speed:
//
//     ptween::Path<Vec2> path;
//     path.moveTo({0, 0}).curveTo({50, -80}, {150, -80}, {200, 0});
//     engine.tween(coin.pos).along(path).duration(0.6f).orient(coin.angle).start();
//
// V is a vector type with x and y members (z too, for 3D), or a number, and
// supports V + V, V - V and V * float. glm, raylib (with raymath.h) and SFML
// vectors all qualify.

#ifndef PTWEEN_PATH_HPP
#define PTWEEN_PATH_HPP

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <cstddef>
#include <type_traits>
#include <utility>
#include <vector>

namespace ptween {

namespace detail {

template <class V, class = void> struct HasXY : std::false_type {};
template <class V>
struct HasXY<V, std::void_t<decltype(std::declval<const V&>().x), decltype(std::declval<const V&>().y)>>
    : std::true_type {};

template <class V, class = void> struct HasZ : std::false_type {};
template <class V>
struct HasZ<V, std::void_t<decltype(std::declval<const V&>().z)>> : std::true_type {};

// a + b, a - b and a * float: what Path's maths needs.
template <class V, class = void> struct HasArithmetic : std::false_type {};
template <class V>
struct HasArithmetic<V, std::void_t<decltype(V(std::declval<const V&>() + std::declval<const V&>())),
                                    decltype(V(std::declval<const V&>() - std::declval<const V&>())),
                                    decltype(V(std::declval<const V&>() * 1.0f))>> : std::true_type {};

template <class V> inline constexpr bool alwaysFalse = false;

// Whether Path<V> can be built: a floating-point number, or a vector type.
template <class V>
inline constexpr bool canPath = std::is_floating_point_v<V> || (HasXY<V>::value && HasArithmetic<V>::value);

// Euclidean length of a vector (or absolute value of a number).
template <class V> float norm(const V& v) {
    if constexpr (std::is_arithmetic_v<V>) {
        return std::fabs(static_cast<float>(v));
    } else if constexpr (HasXY<V>::value) {
        const float x = static_cast<float>(v.x);
        const float y = static_cast<float>(v.y);
        float z = 0.0f;
        if constexpr (HasZ<V>::value) z = static_cast<float>(v.z);
        return std::sqrt(x * x + y * y + z * z);
    } else {
        static_assert(alwaysFalse<V>, "ptween::Path needs a number or a vector type with x and y members");
        return 0.0f;
    }
}

} // namespace detail

template <class V> class Path {
    static_assert(!std::is_integral_v<V>, "ptween::Path needs a floating-point or vector type");

public:
    Path() = default;
    explicit Path(const V& start) { moveTo(start); }

    // A smooth curve that passes through every point (a Catmull-Rom spline
    // turned into cubic bezier segments). Handy for waypoints.
    static Path through(const std::vector<V>& points) {
        Path path;
        if (points.empty()) return path;
        path.moveTo(points.front());
        const std::size_t n = points.size();
        for (std::size_t i = 0; i + 1 < n; ++i) {
            const V& p0 = points[i == 0 ? 0 : i - 1];
            const V& p1 = points[i];
            const V& p2 = points[i + 1];
            const V& p3 = points[i + 2 < n ? i + 2 : n - 1];
            path.curveTo(p1 + (p2 - p0) * (1.0f / 6.0f), p2 - (p3 - p1) * (1.0f / 6.0f), p2);
        }
        return path;
    }

    // Starts the path at p, discarding anything added before.
    Path& moveTo(const V& p) {
        points_.clear();
        tables_.clear();
        ends_.clear();
        total_ = 0.0f;
        points_.push_back(p);
        return *this;
    }

    // A straight segment to p.
    Path& lineTo(const V& p) {
        if (points_.empty()) return moveTo(p);
        const V a = points_.back();
        return cubic(a + (p - a) * (1.0f / 3.0f), a + (p - a) * (2.0f / 3.0f), p);
    }

    // A quadratic bezier segment to p, bending towards `control`.
    Path& quadTo(const V& control, const V& p) {
        if (points_.empty()) return moveTo(p);
        const V a = points_.back();
        return cubic(a + (control - a) * (2.0f / 3.0f), p + (control - p) * (2.0f / 3.0f), p);
    }

    // A cubic bezier segment to p, with two control points, as in SVG and
    // most drawing tools.
    Path& curveTo(const V& control1, const V& control2, const V& p) {
        if (points_.empty()) return moveTo(p);
        return cubic(control1, control2, p);
    }

    // A straight segment back to the start, for loops.
    Path& close() {
        if (segments() > 0) lineTo(V(points_.front()));
        return *this;
    }

    bool empty() const { return points_.empty(); }
    std::size_t segments() const { return points_.empty() ? 0 : (points_.size() - 1) / 3; }
    float length() const { return total_; }
    V start() const { return points_.front(); }
    V end() const { return points_.back(); }

    // The point a fraction t of the way along the path, by distance, so
    // equal steps in t cover equal distances. t is clamped to [0, 1].
    V point(float t) const {
        assert(!empty());
        std::size_t seg = 0;
        float u = 0.0f;
        locate(t, seg, u);
        return bezier(seg, u);
    }

    // The unit direction of travel at t. Zero only for a path of one point.
    V tangent(float t) const {
        assert(!empty());
        std::size_t seg = 0;
        float u = 0.0f;
        locate(t, seg, u);
        V d = derivative(seg, u);
        if (detail::norm(d) < 1e-6f) {
            // A control point sits on an end point: look a little either side.
            const float h = 1e-3f;
            d = bezier(seg, std::min(1.0f, u + h)) - bezier(seg, std::max(0.0f, u - h));
        }
        return normalized(d);
    }

    // `count` evenly spaced points from start to end, e.g. for drawing.
    std::vector<V> polyline(std::size_t count) const {
        std::vector<V> out;
        if (empty() || count == 0) return out;
        if (count == 1) {
            out.push_back(start());
            return out;
        }
        out.reserve(count);
        for (std::size_t i = 0; i < count; ++i)
            out.push_back(point(static_cast<float>(i) / static_cast<float>(count - 1)));
        return out;
    }

    // A copy whose end point is moved to `end`. The last control point moves
    // with it, so the curve keeps its approach direction: this is how a
    // tween's track() follows a moving target. A path of one point becomes a
    // straight line to `end`.
    Path withEnd(const V& end) const {
        if (empty()) return Path(end);
        if (segments() == 0) {
            Path line(points_.front());
            line.lineTo(end);
            return line;
        }
        Path moved = *this;
        const std::size_t n = moved.points_.size();
        moved.points_[n - 2] = moved.points_[n - 2] + (end - moved.points_[n - 1]);
        moved.points_[n - 1] = end;
        moved.total_ -= moved.tables_.back()[kSamples];
        moved.tables_.pop_back();
        moved.ends_.pop_back();
        moved.measure(moved.segments() - 1);
        return moved;
    }

    // Like point(), but carries on in a straight line past either end, so
    // overshooting easings (back, elastic) keep moving instead of sticking.
    V sample(float t) const {
        if (t < 0.0f) return start() + tangent(0.0f) * (t * total_);
        if (t > 1.0f) return end() + tangent(1.0f) * ((t - 1.0f) * total_);
        return point(t);
    }

private:
    static constexpr std::size_t kSamples = 32; // per segment, for arc length

    // Takes copies: a caller may pass one of our own points (close() does),
    // which push_back could otherwise leave dangling.
    Path& cubic(V c1, V c2, V p) {
        points_.push_back(c1);
        points_.push_back(c2);
        points_.push_back(p);
        measure(segments() - 1);
        return *this;
    }

    // Measures the arc length of segment `seg`, which must be the last one.
    void measure(std::size_t seg) {
        std::array<float, kSamples + 1> table{};
        V previous = points_[seg * 3];
        float length = 0.0f;
        for (std::size_t i = 1; i <= kSamples; ++i) {
            const V q = bezier(seg, static_cast<float>(i) / static_cast<float>(kSamples));
            length += detail::norm(q - previous);
            table[i] = length;
            previous = q;
        }
        tables_.push_back(table);
        total_ += length;
        ends_.push_back(total_);
    }

    V bezier(std::size_t seg, float u) const {
        const V& p0 = points_[seg * 3];
        if (segments() == 0) return p0;
        const V& p1 = points_[seg * 3 + 1];
        const V& p2 = points_[seg * 3 + 2];
        const V& p3 = points_[seg * 3 + 3];
        const float v = 1.0f - u;
        return p0 * (v * v * v) + p1 * (3.0f * v * v * u) + p2 * (3.0f * v * u * u) + p3 * (u * u * u);
    }

    V derivative(std::size_t seg, float u) const {
        const V& p0 = points_[seg * 3];
        if (segments() == 0) return p0 - p0;
        const V& p1 = points_[seg * 3 + 1];
        const V& p2 = points_[seg * 3 + 2];
        const V& p3 = points_[seg * 3 + 3];
        const float v = 1.0f - u;
        return (p1 - p0) * (3.0f * v * v) + (p2 - p1) * (6.0f * v * u) + (p3 - p2) * (3.0f * u * u);
    }

    static V normalized(const V& d) {
        const float n = detail::norm(d);
        return n > 0.0f ? d * (1.0f / n) : d;
    }

    // Maps a fraction of the total length to a segment and its bezier u.
    void locate(float t, std::size_t& seg, float& u) const {
        t = t < 0.0f ? 0.0f : (t > 1.0f ? 1.0f : t);
        const std::size_t count = segments();
        if (count == 0) {
            seg = 0;
            u = 0.0f;
            return;
        }
        if (total_ <= 0.0f) { // every point in the same place
            seg = std::min(count - 1, static_cast<std::size_t>(t * static_cast<float>(count)));
            u = 0.0f;
            return;
        }
        const float d = t * total_;
        seg = static_cast<std::size_t>(std::upper_bound(ends_.begin(), ends_.end(), d) - ends_.begin());
        if (seg >= count) seg = count - 1;
        const float local = d - (seg == 0 ? 0.0f : ends_[seg - 1]);
        const auto& table = tables_[seg];
        if (table[kSamples] <= 0.0f) {
            u = 0.0f;
            return;
        }
        std::size_t k = static_cast<std::size_t>(std::upper_bound(table.begin(), table.end(), local) - table.begin());
        if (k == 0) k = 1;
        if (k > kSamples) {
            u = 1.0f;
            return;
        }
        const float span = table[k] - table[k - 1];
        const float frac = span > 0.0f ? (local - table[k - 1]) / span : 0.0f;
        u = (static_cast<float>(k - 1) + frac) / static_cast<float>(kSamples);
    }

    std::vector<V> points_; // start, then (control1, control2, end) per segment
    std::vector<std::array<float, kSamples + 1>> tables_;
    std::vector<float> ends_; // cumulative length at the end of each segment
    float total_ = 0.0f;
};

} // namespace ptween

#endif // PTWEEN_PATH_HPP
