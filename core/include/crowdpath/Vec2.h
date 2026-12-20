#pragma once

#include <cmath>

namespace crowdpath {

struct Vec2 {
    float x{};
    float y{};

    constexpr Vec2() = default;
    constexpr Vec2(float x_, float y_) : x{x_}, y{y_} {}

    constexpr Vec2 operator+(Vec2 o) const { return {x + o.x, y + o.y}; }
    constexpr Vec2 operator-(Vec2 o) const { return {x - o.x, y - o.y}; }
    constexpr Vec2 operator*(float s) const { return {x * s, y * s}; }
    constexpr Vec2 operator/(float s) const { return {x / s, y / s}; }
    constexpr Vec2& operator+=(Vec2 o) { x += o.x; y += o.y; return *this; }
    constexpr Vec2& operator-=(Vec2 o) { x -= o.x; y -= o.y; return *this; }
    constexpr Vec2& operator*=(float s) { x *= s; y *= s; return *this; }
    constexpr bool operator==(const Vec2&) const = default;

    constexpr float LengthSq() const { return x * x + y * y; }
    float Length() const { return std::sqrt(LengthSq()); }

    Vec2 Normalized() const {
        const float len = Length();
        return len > 1e-6f ? Vec2{x / len, y / len} : Vec2{};
    }
};

constexpr float Dot(Vec2 a, Vec2 b) { return a.x * b.x + a.y * b.y; }

} // namespace crowdpath
